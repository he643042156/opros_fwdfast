# wp12s11r9 mesh 厂商模块源码恢复（S-7：REA → 恢复源码）

- 日期：2026-12-05
- 范围：XG-040G-MD（Airoha EN7581）官方 RouterOS 7.26beta7 arm64 用户态所依赖的厂商 `mesh.ko` 的**完整 REA 取证 + 源码恢复 + 构建/QEMU/板级验收设计**。
- 约束：仅服务器侧；**未在 kernel tree 构建**（并行 macsec 波次独占 kernel tree）；**未构建本模块**（集成波次执行）；**未上板**；未 git/push。二进制分析一律使用 REA（server CLI 6.10.1 + Ghidra 12.2）；objdump/readelf 仅作带标注交叉核对。
- 交付目录：`$S/mom_impl/mesh/`，`$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`。
- 恢复源码树：`$R/mesh/`，`$R = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；同步镜像 `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\mesh\`（R-08）。
- 本报告是验收记录：每条行为均给出 REA 函数地址/语料路径/证据 ID；未能证实的一律进入第 14 节“待证”，绝不以猜测代替。

---

## 0. 结论摘要

| 项 | 结论 | 关键证据 |
|---|---|---|
| 官方模块 | `lib/modules/5.6.3/misc/mesh.ko`，30,632 B，sha256 `5dea8195650c1a0cb83a1e711a2085719a996f0126c5afb48953f0505142c4bb`，vermagic `5.6.3 SMP mod_unload aarch64`，`depends=`、无 license/description、`__ksymtab` 不存在（不导出符号） | REA `inspect-kernel-module` ev_43fcef5d…；`mesh.json` ev_98300793… |
| 依赖（**修正调研报告**） | mesh.ko **不是自包含**：它导入 `register_rx_handler` / `unregister_rx_handler`（由 **packet_hook.ko** 导出，vendor packet_hook 0x101b30/0x101a80）与 `per_cpu_port`（vmlinux `net/core/dev.c` `EXPORT_PER_CPU_SYMBOL_GPL`），另有 `init_net`、`kmalloc_caches` | `work/module_api_usage.tsv:26`；packet_hook 语料 0x101b30/0x101a80；mesh.ko `.strtab` 的 `per_cpu_port`/`init_net`/`kmalloc_caches` |
| 用户态通道 | `nv::kernelSocket()` = `socket(AF_INET, SOCK_DGRAM, 0)` 单例 fd；`ioctl(fd, 0x89f1/0x89f5/0x89f6/0x89f7, &ifreq)`；`ifr_name` 选设备、`ifr_data` 指向参数区。**不是 misc 设备** | libumsg.so 0x5b1c0；nova/bin/mesh 0x1fb7c（32-bit ARM 用户态，经 compat ioctl） |
| 控制/通知 | 内核→用户态：NETLINK unit **25**，`cfg.groups=0x20`，`input=notify_sock_rx`（空）；用户态建两个 socket 分别 bind group 1 与 group 2；消息头 `{u32 mesh_ifindex, u32 type, u32 port_ifindex, u32 len}` + 帧 | m_notify_init 0x101e18；nova/bin/mesh 0x1bba0/0x14ce0/0x18f34 |
| 0x89f5/0x89f6 | 固定 dummy netdev **"mesh"** 的 `ndo_do_ioctl`（6.18 → `ndo_siocdevprivate`）：0x89f5 建实例、0x89f6 删实例，参数 0x14 B（name[16]+u32），**双向拷贝** | mesh_dummy_ioctl 0x1007d0；dummy 名串 0x1033c9；用户态 0x1d440（add）/0x1bea4（del） |
| 0x89f7 | mesh 实例 netdev 的 ioctl：拷贝 0x214 B 结构，16 条 `io_*` 命令查表 `DAT_00102cf0`；**REA 显示仅拷入、不回写结构**（见 §5.3/待证 1） | mesh_ioctl 0x101770；表 read-bytes ev_eef45136…；用户态 0x155cc |
| 0x89f1 | **不在 mesh.ko**；用户态对端口设备发 0x89f1（“local seqnum”）。厂商 switch.ko 0x89f1 返回 `switch_priv+0x890`，mtk_eth 0x89f1 是交换机寄存器读；本移植的 en7581_fp 端口是否实现该语义 = 待证 2 | nova/bin/mesh 0x1c190:208、0x153f4:37；switch 0x107240；mtk_eth 0x10c5c4 |
| 端口接入 | `netdev_master_upper_dev_link(port, mesh_dev)` + `dev_set_promiscuity(port,1)`，端口对象存入 `dev->rx_handler_data`；**没有** 为端口注册 per-port rx_handler；数据面靠 packet_hook 全局 raw RX handler（mesh_receive，prio 0x4b0）遍历所有 skb 后按 `skb->dev->rx_handler_data` 识别端口 | io_port_add 0x100b68；mesh_receive 0x101a60；handler 节点 0x1032e8（prio=0x4b0，cb=0x101a60） |
| 封装 | 端口线上帧 = `内层dst(6) ‖ 内层src(6) ‖ u16 0xAA9A(CPU序，线上字节 9a aa = EtherType 0x9AAA) ‖ u32 seq ‖ 内层EtherType+payload`；即“6 字节 shim”，seq 为 FDB 项的 `seq_tx`（随机初值、逐帧 +1） | m_encap_same 0x1022f8（strh 0xffffaa9a @0x102390）；m_encap_copy 0x10223c；m_decap 0x1021ac |
| 控制帧 | 本机生成的控制帧 EtherType 常量 0xAB9A（线上 9a ab = 0x9AAB），dst=ff:ff:ff:ff:ff:ff，src=mesh 接口 MAC；用户态按同序常量解析 | io_send 0x10147c / io_flood 0x101550；用户态 0x18f34 比较 0xab9a |
| 恢复规模 | 87 个真实代码函数（0x100368–0x103688）全部映射；50 个函数导入 + 3 个数据导入。恢复 5 个功能 C 文件 + 1 个 ABI 断言 C 文件 + mesh.h + Makefile/Kbuild，共 2,373 行（含注释） | 第 9/10 节 |

**一句话**：mesh.ko 是 packet_hook 的 raw-RX 客户端兼 L2 转发/封装模块；REA 已完整给出 ioctl ABI、netlink 格式、端口生命周期、6/18 字节 shim 与转发状态机。恢复源码在 `$R/mesh/`，集成波次按第 10–13 节构建与验收即可。

---

## 1. 方法与证据源

### 1.1 REA 环境与命令

服务器 `/home/free/xg-040g-md/fwdfast_rea`：REA 6.10.1，Ghidra 12.2，JDK25。本波次实际使用的 REA 命令（全部为 REA，无裸 objdump/readelf 结论）：

| 命令 | 用途 | 证据 ID / 产物 |
|---|---|---|
| `rea decompile-all`（既有语料） | 87 个函数伪代码 | `work/pseudocode/lib__modules__5.6.3__misc__mesh/`，`mesh.json` ev_98300793c0edf3dfa07f595266f903064318335b91e79cf2ca4557808c5843d3 |
| `rea inspect-kernel-module mesh.ko` | modinfo/init/exit/ksymtab | ev_43fcef5daabddb7f72f5942edbb9e7143c26c3961b7d38baeef1594c43cdf22a |
| `rea read-bytes mesh.ko 0x102cf0 384` | 16 条 io 命令表原文 | ev_eef45136476a2842aac4f35ee45d3f3ba6001b294cce9dac280a010d9d97320c |
| `rea read-bytes mesh.ko 0x1032e0 96` | raw RX handler 节点（40 B 有效） | ev_084311c676bb2f97952460699f954dc3ecc5c66228e5c0764c525c835c4c6d3d |
| `rea read-bytes mesh.ko 0x1030b8 512` | mesh 实例 `netdev_ops` | ev_fb6364aeb4b74216d0f5082195c89a661b66267cf99a5e1a5d5aea7e9d03bb4e |
| `rea read-bytes mesh.ko 0x102e70 512` | dummy `netdev_ops` | ev_63c09e4e4037402b038c8acaab85f4460e0063338266198f7cbefc857f09c170 |
| `rea read-bytes mesh.ko 0x1030a0 512` | `mesh_notifier` | ev_f8641904e4393b5c9d70143469672ad5714040bd9d75ca0462f7d5981c7ad2ef |
| `rea read-bytes mesh.ko 0x1033c0 160` | dummy 名 `"mesh"` 等字符串 | ev_ad5ed3bb090159e7b38aa89b89e07a0afa1510ad9c312d6253429736fcb9ab63 |
| `rea instructions --procedure 0x101770/0x1022f8/0x1021ac/0x101b98/0x100b68/0x1035c8/0x101e18` | 关键函数的指令级核对（shim 偏移、ops 槽、注册参数） | 本报告 §5–§8 |
| `rea search mesh.ko --kind strings …` | 字符串与 `.strtab` 导入名 | §2.2 |

### 1.2 语料与源码路径

| 类别 | 路径 |
|---|---|
| mesh.ko 二进制 | `work/rootfs/lib/modules/5.6.3/misc/mesh.ko` |
| mesh.ko 伪代码 | `work/pseudocode/lib__modules__5.6.3__misc__mesh/functions/0x*.c`（137 个 .c，其中 87 个真实代码函数） |
| 用户态 mesh | `work/pseudocode_user/nova__bin__mesh/`（540 函数；32-bit ARM，ELF32） |
| libumsg（kernelSocket/insmod） | `work/pseudocode_user/lib__libumsg.so/` |
| vendor 5.6.3 packet_hook | `work/pseudocode/lib__modules__5.6.3__drivers__net__packet_hook/` |
| vendor switch / mtk_eth | `work/pseudocode/lib__modules__5.6.3__drivers__net__switch/`、`…__mtk_eth/` |
| 恢复内核 vmlinux 伪代码 | `work/kernel726/pseudo_core/`（8,164 函数）、`pseudo_netcore/`（128 函数） |
| 6.18.60 树（#142 基线，含 vendor 字段） | `ros-kernel/linux-6.18.60-realdev/` |
| 模块 API 使用台账 | `work/module_api_usage.tsv` |
| 恢复源码（本波次） | `$R/mesh/`；镜像 `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\mesh\` |

### 1.3 交叉核对（带标注）

- 2.4 节 net_device 字段偏移用 vmlinux REA 伪代码核对：`dev_get_stats` 0x6037a0（`stats` 在 dev+0x108，`memcpy 0xb8`）、`dev_set_mtu` 核心 0x60dd10（`mtu` dev+0x228）、`dev_open` 0x60d6e0（`flags` dev+0x218）、`dev_close` 0x603a84（`close_list` dev+0x78）。
- 物理层字节序结论由指令原文 `mov w1,#0xffffaa9a; strh w1,[x0,#0xc]`（0x102390）与用户态比较常量 0xab9a（0x18f34）互证，未使用 objdump。

---

## 2. 模块身份、导入符号与依赖

### 2.1 身份（REA `inspect-kernel-module`）

| 字段 | 值 |
|---|---|
| 路径 | `lib/modules/5.6.3/misc/mesh.ko` |
| 大小/sha256 | 30,632 B / `5dea8195650c1a0cb83a1e711a2085719a996f0126c5afb48953f0505142c4bb` |
| 格式 | ELF64 little-endian aarch64，relocatable |
| modinfo | `depends=`（空）、`intree=Y`、`name=mesh`、`vermagic=5.6.3 SMP mod_unload aarch64` |
| license/description | 无（元数据被剥离） |
| `__ksymtab` | 不存在（不导出符号） |
| init_text/exit_text | 192 B / 152 B |
| 签名 | 无 |

> 注意：`depends=` 为空并不表示无依赖；`module_api_usage.tsv:26` 与 `.strtab` 证明它导入 packet_hook 的两个函数与内核 `per_cpu_port`（见 §2.2）。

### 2.2 导入符号（`.strtab` + decompile-index 外部表）

函数导入（50 个，REA 语料外部地址 0x104000–0x1041b8）：
`rtnl_unlock, skb_put, dev_queue_xmit, jiffies_to_clock_t, memcpy, kfree, dev_set_promiscuity, __netlink_kernel_create, unregister_rx_handler, unregister_netdevice_queue, ether_setup, eth_type_trans, alloc_netdev_mqs, kfree_skb, queued_spin_lock_slowpath, __arch_copy_to_user, netlink_broadcast, __alloc_skb, kmem_cache_alloc, skb_copy_expand, skb_pull, register_rx_handler, prandom_u32, mod_timer, dev_get_by_index, dev_close, skb_push, netdev_upper_dev_unlink, netif_receive_skb, register_netdev, free_netdev, netlink_kernel_release, memcmp, __local_bh_enable_ip, printk, clock_t_to_jiffies, memset, del_timer_sync, netdev_master_upper_dev_link, strcmp, unregister_netdevice_notifier, skb_realloc_headroom, init_timer_key, register_netdevice_notifier, skb_copy, skb_clone, __arch_copy_from_user, rtnl_lock, synchronize_net, register_netdevice`.

数据导入（`.strtab` 搜索）：`init_net`、`kmalloc_caches`、`per_cpu_port`。

**关键依赖修正**：`register_rx_handler` / `unregister_rx_handler` 由 packet_hook.ko 导出（vendor packet_hook 0x101b30 / 0x101a80；本项目恢复的 `packet_hook/handler.c` 已 `EXPORT_SYMBOL_GPL` 同名函数），`per_cpu_port` 由内核导出（6.18 树 `net/core/dev.c:493-494` `DEFINE_PER_CPU`+`EXPORT_PER_CPU_SYMBOL_GPL`）。故：
1. mesh.ko 必须 **在 packet_hook.ko 之后加载**；
2. mesh Kbuild 需要 packet_hook 的 `Module.symvers`（本树 Makefile 已配 `KBUILD_EXTRA_SYMBOLS`）；
3. 调研报告 §2.4/§5.2 的“mesh 不依赖 packet_hook”结论作废（R-10 记录）。

### 2.3 全局数据对象（REA）

| 地址 | 内容 | 证据 |
|---|---|---|
| 0x1032e8 | `struct fp_rx_handler`：list(0x00)、prio=0x4b0(0x10)、cb=0x101a60 mesh_receive(0x18) | read-bytes ev_084311c6… |
| 0x1030a0 | `struct notifier_block mesh_notifier`：notifier_call=0x100770，next=NULL，priority=0 | read-bytes ev_f8641904… |
| 0x1030b8 | `mesh_netdev_ops`（见 §6.1） | read-bytes ev_fb6364ae… |
| 0x102e70 | `mesh_dummy_ops`（见 §6.1） | read-bytes ev_63c09e4e… |
| 0x103308 | 全局实例链表头（init 时自指） | init_module 0x1035c8 指令 |
| 0x103318 | dummy netdev 指针 | 同上 |
| 0x103320 | 已打开 mesh 实例计数（mesh_open/close） | 0x101b98/0x101b38 |
| 0x103328 | netlink sock 指针 | m_notify_init 0x101e18 |
| 0x1033c9 | 字符串 `"mesh"`（dummy 设备名） | read-bytes ev_ad5ed3bb… |
| 0x1033ac / 0x1034df / 0x10350b / 0x10352c | `"mesh: failed to init notify\n"` / `"mesh: cmd %u bad len %u (len %u, flags %u)\n"` / `"mesh: cmd %u bad outlen %u (%u)\n"` / `"mesh: MIO cmd %d\n"` | REA 字符串搜索 |
| 0x1033ce / 0x1033f6 / 0x103575 / 0x1035a2 | `"BUG: cannot fix MTU, not a PREQ packet\n"` / `"…invalid PREQ packet\n"` / `"m_encap_copy: BUG - WE DO NOT encap for him\n"` / `"m_receive_encap: BUG - two roots!\n"` | 同上 |
| 0x103420/0x103454/0x10347a/0x1034b1/0x10353e/0x10355f | io_fdb_del/add 与 m_iface_add/devunreg 的 printk 串 | 同上 |

---

## 3. 用户态契约与设备发现

### 3.1 `nv::kernelSocket()` 与 ioctl

- libumsg.so **0x5b1c0**（`nv::kernelSocket`）：单例 `socket(2,2,0)` = `AF_INET, SOCK_DGRAM, 0`。
- nova/bin/mesh **0x1fb7c**（`kernelDevIoctl`）：构造 0x20 字节 **struct ifreq**：`name[16]`（目标设备名）+ `ifr_data` 指针（+0x10），然后 `ioctl(fd, cmd, &ifreq)`。
- 官方 `/nova/bin/mesh` 是 **ELF32 ARM**（sha256 `32361d9146297c5a39d94d5ec6c89a9c112bae5e629052bb1b55215e81ee025f`），运行在 arm64 内核上走 compat ioctl。6.18 `net/socket.c:3374` 的 `get_user_ifreq()` 在 `in_compat_syscall()` 分支按 `struct compat_ifreq`（0x20 B）拷贝并用 `compat_ptr()` 转换 `ifr_data`，`put_user_ifreq()` 按 compat 大小回拷；因此 32-bit 官方二进制不会触发 64-bit `ifreq`（0x28 B）的边界问题，模块只处理 `data`（即 `ifr_data`）用户指针。
- **无 misc 设备、无 netlink 握手**：mesh.ko 的“注册契约”就是 `init_module` 注册固定 dummy netdev `"mesh"`；用户态用 `ifr_name` 找到它。

### 3.2 netlink unit 25

- 内核 `m_notify_init`（0x101e18）：`__netlink_kernel_create(&init_net, 25, &__this_module, &cfg)`，`cfg={groups=0x20, input=notify_sock_rx(0x101da0)}`；`notify_sock_rx` 为空（内核不消费用户消息）。
- 用户态 nova/bin/mesh **0x1bba0** 调用 **0x14ce0(0x19,1)** 与 **(0x19,2)** 建立两个 `socket(AF_NETLINK, SOCK_RAW, 25)`，分别 `bind(nl_groups=1/2)`；另有 `0x14ce0(0x11,8)`（unit 17, group 8；无线通路，非本模块）。
- 接收/解析在 **0x18f34**：`read(fd,buf,0x1000)` 后按 `buf+0` mesh ifindex、`+4` type、`+8` port ifindex、`+0xc` len、`+0x10` 帧解析（详见 §8）。

---

## 4. 0x89f5 / 0x89f6 与 dummy 设备

### 4.1 0x14 B 参数结构

```c
struct mesh_iface_arg {   /* 0x14 */
    char name[16];        /* +0x00，用户填接口名 */
    __u32 value;          /* +0x10，add 成功时内核回填 ifindex */
};
```

REA 0x1007d0：`copy_from_user(0x14)` → 分派 → `copy_to_user(0x14)`；`copy_from_user` 失败返回 `-EFAULT`（0xffffffea）。命令只接受 `0x89f5/0x89f6`，其余 `-EINVAL`（0xffffffea）。

### 4.2 0x89f5 建实例

1. `m_iface_add(name)`：`alloc_netdev_mqs(priv=0x870, name, 0, mesh_setup, 1, 1)`；memset priv；`priv->dev=dev`；两个 list 自初始化；`m_fdb_init`；`register_netdevice`；`init_timer_key(priv+0x848, mesh_fdbage,…)` + `mod_timer(+100)`。
2. 成功后把实例挂入全局链表（**list_add 头部**，节点为 `priv->iface_list` = priv+0x10），并把 `arg.value = dev->ifindex`；回写 0x14 B。
3. 失败返回 `-EINVAL`，`arg` 原样回写。

### 4.3 0x89f6 删实例

1. 按 `dev->name` 在全局链表查找；找不到 `-ESRCH`（0xffffffed）。
2. `netif_running(dev)`（vendor 检查 netdev state bit0 = `__LINK_STATE_START`，dev+0x40）为真 → `-EBUSY`（0xfffffff0），不删除。
3. 否则 `list_del` + `m_iface_del(priv)`：`del_timer_sync` → 循环 `mesh_delport`（等同 `io_port_del`）→ `m_fdb_cleanup` → `unregister_netdevice_queue(dev,NULL)`。
4. 回写 0x14 B。

---

## 5. 0x89f7：0x214 B 结构与 16 条 io_* 命令

### 5.1 结构（REA 0x101770 + 用户态 0x155cc 互证）

```c
struct mesh_ioc {          /* 0x214 */
    __u32 cmd;             /* +0x000 */
    __s32 ifindex;         /* +0x004；<=0 表示无设备 */
    __u8  data[512];       /* +0x008 */
    __u32 len;             /* +0x208；用户态上限 0x200 */
    __u32 out;             /* +0x20c；唯一 4 B 输出槽 */
    __u32 outlen;          /* +0x210 */
};
```

`mesh_ioctl`：`cmd != 0x89f7 → -EOPNOTSUPP(0xffffffa1)`；`copy_from_user(0x214)` 失败 → `-EFAULT`；`ifindex>0` 时 `dev_get_by_index(&init_net, ifindex)`，失败 `-ESRCH`；16 项表 `DAT_00102cf0`（stride 0x18）查 `cmd`；未命中 `-EOPNOTSUPP`。所有路径最后 `dev_put(odev)`。

### 5.2 16 条命令表（DAT_00102cf0，REA read-bytes ev_eef45136…）

| idx | cmd | minlen | outlen | flags | 处理函数 | 厂商地址 |
|---:|---:|---:|---:|---:|---|---:|
| 0 | 9 (`SEND`) | 6 | 0 | 0x7 | io_send | 0x10147c |
| 1 | 10 (`FLOOD`) | 6 | 0 | 0x6 | io_flood | 0x101550 |
| 2 | 11 (`REXMIT`) | 4 | 0 | 0x4 | io_rexmit | 0x1010bc |
| 3 | 12 (`RERECEIVE`) | 4 | 0 | 0x7 | io_rereceive | 0x1016c4 |
| 4 | 5 (`FDB_ADD`) | 0x14 | 0 | 0x2 | io_fdb_add | 0x100f88 |
| 5 | 6 (`FDB_DEL`) | 6 | 0 | 0x0 | io_fdb_del | 0x100ee8 |
| 6 | 7 (`FDB_SETCFG`) | 0x10 | 0 | 0x2 | io_fdb_setcfg | 0x100e30 |
| 7 | 8 (`FDB_GETCFG`) | 0x10 | 4 | 0x0 | io_fdb_getcfg | 0x100db8 |
| 8 | 2 (`PORT_ADD`) | 4 | 0 | 0x1 | io_port_add | 0x100b68 |
| 9 | 3 (`PORT_DEL`) | 0 | 0 | 0x3 | io_port_del | 0x100d1c |
| 10 | 4 (`PORT_SETCFG`) | 4 | 0 | 0x3 | io_port_setcfg | 0x100a44 |
| 11 | 1 (`SETCFG`) | 4 | 0 | 0x0 | io_setcfg | 0x100a64 |
| 12 | 13 (`FLOOD_REQUEST`) | 4 | 0 | 0x4 | io_flood_request | 0x101380 |
| 13 | 14 (`RECEIVE_LOCAL`) | 4 | 0 | 0x4 | io_receive_local | 0x101300 |
| 14 | 15 (`FORWARD_LOCAL`) | 4 | 0 | 0x6 | io_forward_local | 0x10115c |
| 15 | 16 (`TX_SLAVE`) | 4 | 0 | 0x7 | io_tx_slave | 0x1011e8 |

flags：bit0 = 必须有 dev；bit1 = dev 必须是本 mesh 的端口；bit2 = len≥minlen（否则必须相等）；bit3 = outlen≥要求（否则必须相等）。校验失败分别打印 `"mesh: cmd %u bad len…"` / `"…bad outlen…"` 并 `-EINVAL`；成功调用前打印 `"mesh: MIO cmd %d\n"`。

### 5.3 输出回写（重要观察）

REA 0x101770 的完整指令序列（0x101770–0x101980）中，`copy_from_user(0x214)` 之后**没有任何 `__arch_copy_to_user`**；处理函数写入的 4 B 输出位于内核栈（`&ioc.out`），随后被丢弃。用户态 0x155cc 仍然按“内核已回写”的假设从 `struct+0x20c` 取 4 B（如 0x1f64c 的 MIO_FDB_GETCFG 读取 `local_1c`），但该槽在内核侧从未被写回用户内存。**恢复源码保持官方行为（不回写）**；是否需要补齐取决于 QEMU/上板实测（待证 1）。

### 5.4 io_* 语义要点（恢复源码第 9 节逐条对应）

- `io_setcfg`：`priv->cfg = data[0]`（priv+0x20）。
- `io_port_setcfg`：`port->cfg = data[0]`；重算 `priv->port_flags = (port_flags&~3) | (任一port bit8→1) | (任一port bit9→2)`（0x1009fc）。
- `io_port_add`：见 §6.2。
- `io_port_del`：见 §6.2。
- `io_fdb_add`：data = `mac[6] | flags u32(+8) | age u32(+0xc) | override u32(+0x10)`；不存在则 `m_fdb_add`，已存在且 override≠0 则覆盖 flags/age/port/last_used。
- `io_fdb_del`：按 MAC 删除，打印结果。
- `io_fdb_setcfg`：更新 flags/age/port；bit23=root 时维护 `fdb.root`，清位时若 root==e 则清空。
- `io_fdb_getcfg`：`*out = jiffies_to_clock_t((e->last_used - jiffies) + e->age)`（剩余寿命）。
- `io_rexmit`：data = `u32 len | frame`；建 skb、`dev=priv->dev`、`local_bh_disable()+m_xmit(...,1)`。
- `io_send`：本机控制帧（14 B 头 + payload），`dev` 必填，`dev_queue_xmit`。
- `io_flood`：控制帧泛洪到 cfg bit9（0x200）端口，排除 ioctl 指定端口；每个 TX 前过 `mesh_preq_fix`。
- `io_flood_request`：payload 原样建帧，泛洪到 cfg bit10（0x400）端口，不过 PREQ 修正。
- `io_forward_local`：payload 原样建帧，`skb->dev=dev`，直接 `dev_queue_xmit`。
- `io_receive_local`：payload 建帧后 `m_local(priv,skb)`。
- `io_rereceive`：payload 建帧后以该端口 `m_receive(port,skb,1)`。
- `io_tx_slave`：查源 MAC FDB；flags bit10 命中且端口 cfg bit9 时 `m_encap_same` 后发送；端口无 bit9 时按未封装帧直接发送。

---

## 6. 实例/端口生命周期

### 6.1 netdev_ops（REA read-bytes）

vendor `struct net_device_ops` 在 `ndo_start_xmit` 之后插入了两个 RouterOS 私有回调（`ndo_fast_path_xmit`、`ndo_xmit_commit`，vendor patch 第 727523–727534 行），因此槽位整体后移 0x10：

| 槽偏移 | vendor 字段 | mesh_netdev_ops | mesh_dummy_ops |
|---:|---|---|---|
| +0x10 | ndo_open | 0x101b98 mesh_open | 0x100768 mesh_dummy_open（返回 -EIO） |
| +0x18 | ndo_stop | 0x101b38 mesh_close | – |
| +0x20 | ndo_start_xmit | 0x101a20 mesh_xmit | – |
| +0x58 | ndo_set_mac_address | 0x101a04 | – |
| +0x68 | ndo_do_ioctl | 0x101770 mesh_ioctl | 0x1007d0 mesh_dummy_ioctl |

6.18 移植用命名初始化（`.ndo_open/.ndo_stop/.ndo_start_xmit/.ndo_set_mac_address/.ndo_siocdevprivate`），与 vendor 偏移无关；`ndo_do_ioctl` 已由 `ndo_siocdevprivate(dev, ifr, data, cmd)` 取代（6.18 `dev_ioctl.c:649`）。

### 6.2 端口对象与接入

```c
struct mesh_port {          /* 0x28 */
    struct net_device *dev; /* +0x00 */
    struct mesh_priv *mesh; /* +0x08 */
    u32 cfg;                /* +0x10 */
    u32 pad;
    struct list_head node;  /* +0x18 */
};
```

`io_port_add`（0x100b68）：
1. `dev->rx_handler_data != NULL` → `-EBUSY`；`kmalloc(0x28, GFP_ATOMIC)`。
2. `dev_hold`（vendor 是 this_cpu_inc(*dev->pcpu_refcnt)，REA dev+0x478）。
3. `netdev_master_upper_dev_link(port, priv->dev, NULL,NULL,NULL)`；失败 `dev_put+free`。
4. `dev_set_promiscuity(port, +1)`；失败 `upper_dev_unlink+dev_put+free`。
5. `list_add_tail(&port->node, &priv->ports)`；`rcu_assign_pointer(dev->rx_handler_data, port)`。
6. 端口 cfg bit8/bit9 直接 OR 到 `priv->port_flags`。

`io_port_del`（0x100d1c）：`dev_set_promiscuity(-1)` → `rx_handler_data=NULL` → `upper_dev_unlink` → `list_del` → `spin_lock_bh` 下 `m_fdb_delete_byport` → `spin_unlock_bh` → `synchronize_net` → `dev_put+kfree`。

**注意**：vendor 不注册 per-port `netdev_rx_handler_register`；“端口收包”完全依赖 §7.1 的 packet_hook 全局 raw handler。

### 6.3 mesh 实例私有区（0x870）

| 偏移 | 字段 | 说明 |
|---:|---|---|
| +0x000 | `struct net_device *dev` | mesh 实例自身 |
| +0x008 | `spinlock_t lock` | 所有 FDB/端口操作 |
| +0x010 | `struct list_head iface_list` | 全局链表节点（dummy ioctl 维护） |
| +0x020 | `u32 cfg` | io_setcfg（bit0 参与 root 判定） |
| +0x024 | `u32 port_flags` | 端口 bit8/bit9 的派生位（bit0/bit1） |
| +0x028 | `struct list_head ports` | 端口链表 |
| +0x038 | `struct mesh_fdb fdb` | 0x800 桶 + root(+0x800) + count(+0x808) |
| +0x848 | `struct timer_list fdbage_timer` | 周期 100 jiffies |

`mesh_open`：首个 open 时 `register_rx_handler(&mesh_rx_handler)`；计数 +1；`netif_tx_start_queue(dev->_tx[0])`（vendor 清 netdev_queue+0x90 bit0）。`mesh_close`：`netif_tx_stop_queue`；计数 -1；归零时 `unregister_rx_handler`。

`mesh_setup`：清零 dev_addr；`ether_setup`；`tx_queue_len=0`；`priv_flags |= IFF_NO_QUEUE`（0x80000）；`netdev_ops=&mesh_netdev_ops`；`needs_free_netdev=1`（vendor dev+0x494 置 1）。

`mesh_xmit`（ndo_start_xmit，注意参数序是 (skb, dev)）：`DEV_STATS_INC(tx_packets)`、`DEV_STATS_ADD(tx_bytes,len)`（vendor 0x110/0x120 = vendor net_device stats 字段，已用 vmlinux `dev_get_stats` 0x6037a0 校准），再 `m_xmit(priv,skb,1)`。

### 6.4 通知器与退出

- `mesh_notifier`（0x1030a0，call=0x100770）：只在 `NETDEV_UNREGISTER` 且 `dev->rx_handler_data` 非空时处理；vendor 直接将其当 mesh_port 使用。**恢复源码增加 `port->dev == dev` 回指校验**（安全守卫，见 §15 偏离 D-2）。
- `cleanup_module`（0x103688）：unregister notifier → `rtnl_lock` → 逐实例 `list_del` + `dev_close` + `m_iface_del` → `unregister_netdevice_queue(dummy)` → `rtnl_unlock` → `m_notify_cleanup`。

---

## 7. 数据面

### 7.1 RX 入口（packet_hook 全局 raw handler）

`mesh_receive(skb)`（0x101a60，handler prio 0x4b0）：
1. `port = skb->dev->rx_handler_data`；空 → 返回 0（放行给后续 handler）。
2. `netif_running(port->mesh->dev)` 为假（vendor 检查 mesh dev state bit0）→ 返回 0。
3. `skb_push(skb, 14)`（把 packet_hook 钩子点已 pull 的以太头复位）；`m_receive(port, skb, 1)`；返回 1（消费）。
   该 `push(14)` 与 packet_hook 钩子位于 `eth_type_trans` 之后一致；本项目 packet_hook 恢复的钩子点相同，需在 QEMU 验证（待证 4）。

### 7.2 封装格式（REA 0x1022f8/0x10223c/0x1021ac，指令级）

TX（`m_encap_same` / `m_encap_copy`）：
```
原始内层帧:  dst[6] src[6] type[2] payload
线上帧:      dst[6] src[6] AA9A(host) seq(u32) type[2] payload
             \___________ 6 B shim 语义：仅前置了 dst 副本 ___________/
```
- 实现：`skb_push(6)` 后把原帧前 12 B 拷到新头（`ldr x/st r x` 12 B），再在 +0xc 写 `0xAA9A`（`strh`，线上字节 9a aa = **EtherType 0x9AAA**），+0xe 写 `entry->seq_tx`（u64 自增后取低 32 位），`skb->protocol = 0xAA9A`（CPU 序）。
- `m_encap_copy`：`skb_copy_expand(skb, skb_headroom+6, tailroom, GFP_ATOMIC)` 后同样构造；`m_encap_same` 在 headroom<6 时 `skb_realloc_headroom`。
- 两者均要求 FDB flags bit17（“WE DO NOT encap for him” 否则 printk 并丢弃）。

RX 去封装 `m_decap`（0x1021ac）：保存前 12 B → `skb_pull(6)` → 写回 12 B，即恢复 `dst[6] src[6] type[2] payload`。

### 7.3 重放窗口（m_receive 0xAA9A 分支）

- `seq = *(u32*)(data+0xe)`；按 `data+6`（外源 MAC）查 FDB。
- `diff = e->seq_last - seq`：
  - `diff < 0x20`：`bit=1<<diff`；`e->seq_window |= bit`；若原窗口已含该 bit → 判重丢弃（不更新 seq_last）。
  - 否则：`(s32)diff < 1` → `seq_window = (seq_window << (-diff&31)) | 1`；否则要求 `diff<0x200` 或窗口时间（e+0x38）距今 <3000 jiffies，否则丢弃；然后 `seq_last=seq`、`seq_window=1`。

### 7.4 m_xmit（0x102460）状态机

源 MAC FDB（`data+6`）判定：
- 无项 → reason `0x80003`，按 notify 参数通知；
- flags bit10=0 → 静默丢弃；
- flags bit11 → reason `0x80005`；
- 目的为组播/广播：`port_flags` bit1 时按 bit0 选择 `m_encap_copy`/`m_encap_same` 后 `mesh_fanout(明文, 封装)`；仅 bit0 时 `mesh_fanout(明文,NULL)`；否则静默丢弃；
- 单播：查目的 MAC FDB（`data`）。若存在且 flags bit24=0：
  - bit9=0：bit8=1 → `skb->dev=port->dev`，bit12=1 时再封装，`mesh_xmit_checked` 发送；bit8=0 → 静默丢弃；
  - bit9=1 → reason `0x80004`；
  - 若 `fdb.root` 存在 → `skb->dev=root->port->dev`，`m_encap_same(源项)`，`mesh_xmit_checked`；
  - 否则 unlock，`skb_clone` + `mesh_fanout`，reason `0x80002/0x80004` 通知。
- 目的 FDB 不存在或 bit24=1：若有 root 同上；否则 clone+fanout 并通知 `0x80002/0x80004`。

`mesh_fanout`（0x102080）：遍历端口，`port->cfg & 0x200` 的端口收封装帧（走 `mesh_xmit_checked`），`port->cfg & 0x100` 的端口收明文帧（直接 `dev_queue_xmit`），排除传入端口；首个匹配端口收原 skb，其余用 `skb_clone`。

`mesh_xmit_checked`（0x102050）：若 `skb->dev->l2mtu` 非 0 且 `skb->len > l2mtu+14` → `kfree_skb`，否则 `dev_queue_xmit`。

`mesh_preq_fix`（0x100aa8）：当 `(l2mtu?:mtu)+14 < skb->len` 时，若 `data[0x10]&0xf==3`（PREQ），取 `data[0x26]` 计算新 MTU 字段 `val=byte*11+25`，若小于可用长度则写入 `data+0xe`（字节交换）并缩短 `skb->len`；否则打印 BUG 串并丢弃。

### 7.5 m_receive（0x1026a8）分支

1. `skb->protocol == 0xAB9A`（线上 0x9AAB）：端口 cfg bit17 且 from_mesh → 通知 `0x110001` 后丢弃；否则丢弃。
2. 802.1 慢协议目的（01:80:c2:00:00:0x）→ 丢弃。
3. `skb->protocol == 0xAA9A`（线上 0x9AAA）：端口 cfg bit11 必须置位；做 §7.3 重放检查与 FDB 查询；按项 flags 走：
   - bit13 → reason `0x120008`；
   - bit14=0 → 静默；
   - 组播：按 port_flags bit1 选择“decap 原帧/拷贝后 decap”，`mesh_fanout(clone, wire-orig, port)` 后 `m_local` decap 帧；
   - 单播：按目的 FDB（`data`）的 bit15/bit16/bit18/bit12 等走本地交付/直接发送/root 转发；目的不存在时按端口 cfg bit13（0x2000）给 `0x120007`；root 存在且 root 端口 ≠ 入口端口则 root 转发。
4. 普通以太帧（非 0xAA9A/0xAB9A）：端口 cfg bit16 必须置位；源 FDB 查询；按 flags bit19/bit20/bit21/bit22/bit24 走 `0x14000c`、本地交付、直接/封装发送、root 转发；无源项时按端口 cfg bit14 给 `0x14000a`，否则静默。
5. 需要通知时 `m_notify_receive(port, reason, skb)`，最后 `kfree_skb`。

**FDB flags 位表**（REA m_xmit/m_receive；未命名位保留数字）：

| 位 | 值 | 观察到的语义 |
|---:|---:|---|
| 8 | 0x100 | 明文路由 A（fanout bit8 端口） |
| 9 | 0x200 | 封装路由 B / 单播 xmit reason 4 |
| 10 | 0x400 | 转发使能（0 则丢） |
| 11 | 0x800 | xmit reason 5 |
| 12 | 0x1000 | 直接路由需要再封装 |
| 13 | 0x2000 | 0xAA9A 入站 reason 8 |
| 14 | 0x4000 | 0xAA9A 入站允许继续 |
| 15 | 0x8000 | 0xAA9A 目的未知 reason 9 |
| 16 | 0x10000 | 0xAA9A 单播本地/直达 |
| 17 | 0x20000 | “we encap for him”（封装许可） |
| 18 | 0x40000 | 本地交付（配合 bit16/bit22） |
| 19 | 0x80000 | 普通帧 reason 0xc 类 |
| 20 | 0x100000 | 普通帧允许继续 |
| 21 | 0x200000 | 普通帧 reason 0xd |
| 22 | 0x400000 | 普通帧直达/封装 |
| 23 | 0x800000 | root 项（io_fdb_add/setcfg 维护 fdb.root） |
| 24 | 0x1000000 | root 特殊处理（m_xmit/m_receive 判定） |

**端口 cfg 位表**（userspace rtActivatePort 传入 0x18101/0x23a02/0x3c504，REA 0x1c190）：

| 位 | 值 | 语义 |
|---:|---:|---|
| 8 | 0x100 | 明文路由 A / mesh->port_flags bit0 |
| 9 | 0x200 | 可封装路由 B / mesh->port_flags bit1 |
| 10 | 0x400 | io_flood_request 泛洪目标 |
| 11 | 0x800 | 接受 0xAA9A 入站 |
| 12 | 0x1000 | 0xAA9A 源未知 reason 6 |
| 13 | 0x2000 | 0xAA9A 目的未知 reason 7 |
| 14 | 0x4000 | 普通帧源未知 reason 0xa |
| 15 | 0x8000 | 普通帧目的未知 reason 0xb |
| 16 | 0x10000 | 接受普通帧处理 |
| 17 | 0x20000 | 0xAB9A 回馈通知 |

### 7.6 本地交付（m_local 0x1023c0）

- `DEV_STATS_INC(mesh_dev, rx_packets)`、`DEV_STATS_ADD(mesh_dev, rx_bytes, len)`（vendor 0x108/0x118，已用 vmlinux `dev_get_stats` 0x6037a0 校准）。
- `skb->dev = mesh_dev`；`skb->protocol = eth_type_trans(skb, mesh_dev)`；若 `skb->pkt_type == PACKET_OTHERHOST` 改为 `PACKET_HOST`（vendor 清 3 个 pkt_type 位）。
- 把入口端口设备暂存到导出的 `per_cpu_port`（若为空），`netif_receive_skb`，然后清空。

---

## 8. netlink 通知（unit 25）

### 8.1 报文格式（内核 0x101dc8/0x101eb0/0x101f18；用户态 0x18f34 互证）

普通帧消息：
```
+0x00 u32 mesh_ifindex      (mesh_priv->dev->ifindex)
+0x04 u32 type/reason
+0x08 u32 port_ifindex      (xmit 消息为 0；receive 为端口 ifindex)
+0x0c u32 frame_len
+0x10 u8  frame[frame_len]
```
Aged（type=0x0e）：只有 8 B 头 `{mesh_ifindex, 0x0e}`，随后是 12 B 记录数组：
```
+0 u32 ifindex (port->dev->ifindex 或 0)
+4 u8  mac[6]
+10 u16 pad（vendor 未初始化，保持原样）
```
组选择：`m_notify_xmit` 固定 group 2；`m_notify_aged_send` group 1；`m_notify_receive` 在 type==0x110001 时 group 1，否则 group 2。`netlink_broadcast(sk, skb, 0, group, GFP_ATOMIC)`（6.18 group 为 1-based，`af_netlink.c:1591` 用 `group-1`）。

### 8.2 type 字段分类（用户态 0x18f34 分派）

| 位/值 | 含义 | 用户态处理 |
|---|---|---|
| `0x0e`（精确） | aged FDB 记录 | 0x15bac 解析 12 B 记录并删 FDB |
| bit16 `0x10000` | HWMP 控制帧（帧内 EtherType 0xAB9A/线上 0x9AAB） | HWMP 处理路径 |
| bit19 `0x80000` | protoXmit（发送侧事件） | 0x15da8 学习/更新 FDB |
| bit17 `0x20000` | 接收类 B | 0x16208 |
| bit18 `0x40000` | 接收类 C | 0x18370 |
| bit20 `0x100000` | “帧属于某端口”：`+0x08` 用于端口查找 | 查找失败打印 "FRAME for unknown port" |
| 低半字节 | 子类型/原因 | 各 handler 内细分 |

这解释了内核 reason 集合：`0x110001` = 0x100000|0x10000|1（HWMP 回馈）、`0x120006/7/8/9` = 0x100000|0x20000|子码、`0x14000a/b/c/d` = 0x100000|0x40000|子码、`0x80002/3/4/5` = protoXmit 类。

---

## 9. 恢复源码清单与函数映射

### 9.1 文件与 sha256（`$R/mesh/`）

| 文件 | 行数级别 | sha256 |
|---|---|---:|
| `mesh.h` | 301 | `4ebb6db6270973e1638e9880b581c70808d54409b198c6921d09ee0e21097720` |
| `mesh_main.c` | 286 | `b4713240b45c50d927376448f6d487709a418abf8593d480ebc7a6aab374ec76` |
| `mesh_fdb.c` | 191 | `db34e9b0bc909eed84800760e9d41189dab77c2e0c43a3f1336ff263ffc8e476` |
| `mesh_notify.c` | 167 | `b7c66451083b5bda443b7c04d40910ef50270d45d0b51021ce1d2114f2e3e694` |
| `mesh_ioctl.c` | 676 | `39bb9caae6351f2c59b5d726d42d5c3a909c5301ddea1586523c2c64950377ab` |
| `mesh_dp.c` | 680 | `a9d522e2214f01d7d8255487f6000db64eed2c299857af2b818873e79432b7a6` |
| `mesh_abi_check.c` | 42 | `8bb01697257164ba28a292e4e71e0f14442dfeef29cc19b034fab553b7dbeee2` |
| `Makefile` / `Kbuild` | 19 / 11 | `05c3ccf10a138bc022844880196b4889399f78f879124eda62c3064ae0a6ca60` / `828a6c65ea96061bd3dcfb2f61e74c4c217d91b60d01ca2c9172c8f4df72ff93` |

Windows 镜像 `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\mesh\` 哈希一致（R-08）。

### 9.2 函数映射（87 个真实代码函数，无一遗漏）

| 厂商地址 | 函数 | 恢复位置 |
|---|---|---|
| 0x100368 | mesh_fdb_hash（FUN_00100368） | mesh_fdb.c `mesh_fdb_hash` |
| 0x1003fc–0x10074b | m_fdb_init/cleanup/lookup/delete/add/delete_byport/age | mesh_fdb.c |
| 0x100758/0x100760 | 编译桩（user-access/no-op） | 不实现（构建产物，见 §15 O-1） |
| 0x100768 | mesh_dummy_open | mesh_main.c |
| 0x100770 | mesh_device_event | mesh_main.c |
| 0x1007a0 | mesh_dummy_setup | mesh_main.c |
| 0x1007d0 | mesh_dummy_ioctl | mesh_ioctl.c |
| 0x1009b0/0x1009b8 | this_cpu 偏移/原子加 助手 | 标准 `this_cpu_*` |
| 0x1009cc / 0x100ca0 | skb_reset_mac_header / skb_set_network_header | 标准 helper |
| 0x1009dc | dev_put（this_cpu_dec pcpu_refcnt） | `dev_put()` |
| 0x1009fc | mesh_update_port_flags | mesh_ioctl.c |
| 0x100a44 / 0x100a64 | io_port_setcfg / io_setcfg | mesh_ioctl.c |
| 0x100a74 / 0x100a88 / 0x1010a8 | local_bh_enable / spin_unlock_bh / local_bh_disable | 标准 helper |
| 0x100aa8 | mesh_preq_fix | mesh_dp.c |
| 0x100b68 / 0x100d1c | io_port_add / io_port_del | mesh_ioctl.c |
| 0x100cb4 | __alloc_skb 包装 | mesh_skb_from_data / notify_alloc |
| 0x100cc4/0x1019c8/0x1021f8/0x102cd0 | queued spinlock 快路径 | `spin_lock_bh()/spin_lock()` |
| 0x100d00/0x102234 | queued_spin_lock_slowpath | 标准 |
| 0x100d08 | spin_lock_bh | 标准 |
| 0x100db8/0x100e30/0x100ee8/0x100f88 | io_fdb_getcfg/setcfg/del/add | mesh_ioctl.c |
| 0x1010bc/0x10115c/0x1011e8/0x101300/0x101380/0x10147c/0x101550/0x1016c4 | io_rexmit/forward_local/tx_slave/receive_local/flood_request/send/flood/rereceive | mesh_ioctl.c |
| 0x101770 | mesh_ioctl | mesh_ioctl.c |
| 0x1019b0 | mesh_delport | mesh_main.c |
| 0x1019e8/0x1019f0 | 返回 0 的构建桩 | 不实现（§15 O-1） |
| 0x101a04/0x101a20/0x101a60 | mesh_set_mac_address/mesh_xmit/mesh_receive | mesh_main.c / mesh_dp.c |
| 0x101ab8 | mesh_fdbage | mesh_fdb.c |
| 0x101af0/0x101b38/0x101b98 | mesh_setup/close/open | mesh_main.c |
| 0x101b84/0x101bf4/0x101d70/0x101d88 | 计数/位原子助手 | 内联到 open/close |
| 0x101c08/0x101cf8/0x101d48 | m_iface_add/del/devunreg | mesh_main.c |
| 0x101da0/0x101da4/0x101dc8 | notify_sock_rx/broadcast/alloc | mesh_notify.c |
| 0x101e18/0x101e90 | m_notify_init/cleanup | mesh_notify.c |
| 0x101eb0/0x101f18/0x101fac/0x101fb8/0x102040 | m_notify_xmit/receive/aged_alloc/aged_add/aged_send | mesh_notify.c |
| 0x102048/0x102050 | this_cpu 助手 / mesh_xmit_checked | 标准 / mesh_dp.c |
| 0x102080 | mesh_fanout | mesh_dp.c |
| 0x1021ac/0x10223c/0x1022f8/0x1023c0/0x102460/0x1026a8 | m_decap/encap_copy/encap_same/local/xmit/receive | mesh_dp.c |
| 0x1035c8/0x103688 | init_module/cleanup_module | mesh_main.c `mesh_init/mesh_exit` |

50 个函数导入与 3 个数据导入见 §2.2；`mesh_abi_check.c` 用 `static_assert` 固化用户可见的 0x214/0x14/0x50/0x28/0xc 结构布局。

---

## 10. 5.6.3 → 6.18 API 漂移替换

| 5.6.3（vendor） | 6.18.60 对策 | 证据 |
|---|---|---|
| `ndo_do_ioctl(dev, ifr, cmd)` | `ndo_siocdevprivate(dev, ifr, void __user *data, cmd)`；data 即 `ifr->ifr_data` | 6.18 `include/linux/netdevice.h:1449`、`net/core/dev_ioctl.c:649/528` |
| `init_timer_key()` | `timer_setup()` | 漂移表；6.18 timer.h |
| `del_timer_sync()` | `timer_delete_sync()` | 漂移表 |
| `prandom_u32()` | `get_random_u32()`（6.18 仅导出 `prandom_u32_state`） | 6.18 `lib/random32.c:62`、`drivers/char/random.c:540` |
| `kmem_cache_alloc(kmalloc_caches[…], GFP_ATOMIC)` + memset | `kmalloc(sizeof, GFP_ATOMIC)` + memset（同一 kmalloc cache；REA 0x100534/0x100b68） | 6.18 kmalloc 内联 |
| `dev->stats` 直接 ++ | `DEV_STATS_INC/DEV_STATS_ADD` | 漂移表；6.18 `netdevice.h:5688` |
| 直接 `this_cpu_inc/dec(*dev->pcpu_refcnt)`（0x1009b8/0x1009dc） | `dev_hold()/dev_put()`（即 `netdev_hold/put` 内联，最终同一操作） | 6.18 `netdevice.h:4423/4434/4499` |
| `netif_rx_ni` 等 | 本模块未用 | – |
| vendor `net_device_ops` 两个私有槽（`ndo_fast_path_xmit`/`ndo_xmit_commit`） | 6.18 命名初始化，不依赖偏移 | vendor patch 727523–727534；本树 netdevice.h 同名槽 |
| `IFF_NO_QUEUE`/`needs_free_netdev`/`l2mtu` | 6.18 树均存在（`l2mtu` 为 vendor 补丁字段） | 6.18 `netdevice.h:1747/2415/2136` |
| `skb->protocol` 以 host 序常量 0xAA9A/0xAB9A 比较 | 保持原常量与 plain 存储（`*be16` 用 `__force` 赋值）；**线上字节为 9a aa / 9a ab** | 指令 0x102390、用户态 0x18f34 |
| `register_rx_handler/unregister_rx_handler` | 本树 packet_hook.ko 已导出同名 GPL 符号；`struct fp_rx_handler` 布局一致 | packet_hook/handler.c；include/fwdfast.h |
| `per_cpu_port` | 6.18 内核导出，`DECLARE_PER_CPU` 直接使用 | 6.18 `net/core/dev.c:493-494` |

---

## 11. 构建计划（集成波次执行）

前提：
1. kernel #147（含 vendor `net_device.l2mtu`、`ndo_fast_path_xmit/xmit_commit` 与 packet_hook 钩子）已落地；kernel tree 由 macsec 波次释放后再执行。
2. `packet_hook.ko` 已构建（`$R/packet_hook/Module.symvers` 存在）。
3. 本次**不构建**；以下步骤供集成波次照做。

步骤：
1. `make -C <kernel-147-tree> M=$R/mesh modules`（Makefile 已带 `KBUILD_EXTRA_SYMBOLS=$R/packet_hook/Module.symvers`）。
2. 构建后按纪律从备份恢复 kernel tree 的 `Module.symvers`（单模块 modpost 会改写，见 `single-module-modpost-rewrites-symvers`）。
3. 产物校验：`modinfo mesh.ko` 应含 `vermagic=6.18.60 …`、`license=GPL`、`name=mesh`；`nm -u`（交叉核对）应只剩 packet_hook 两符号与内核导出的常用符号。
4. 安装路径（官方守护进程 insmod 参数为 `mesh.ko`，libumsg `insmod()` 解析为 `/lib/modules/$(uname -r)/<path>`，REA `libumsg.so 0x52c40`）：
   - `initrd:/lib/modules/6.18.60/mesh.ko`
   - 5.6.3 官方 `ros/lib/modules/5.6.3/misc/mesh.ko` 保留但不得加载（vermagic 不匹配）。
5. 加载顺序：`packet_hook.ko` 先于 `mesh.ko`；建议在 `ros.insmod`/modprobe 序列中显式排序。加载后 `dmesg` 应无 "mesh: failed to init notify"，且 `/sys/class/net/mesh` 出现（dummy 控制设备）。
6. 回滚：移除 mesh.ko 与加载项即可；无 kernel tree 配置变更（本模块 out-of-tree，不需要 Kconfig）。

---

## 12. QEMU 预验证设计（S-5，先于上板）

环境：既有 `/home/free/xg-ros/qemu-xg/wp12s10rerun/`（SSH 12194 / dbgsh 16122 / REST 12190 / telnet 12193），使用 `ether1↔ether2` QEMU hub 对；内核 #147 + 含 mesh.ko 的 initrd；官方 RouterOS 用户态与 `/nova/bin/mesh`。

前置检查：
1. `ls /lib/modules/6.18.60/mesh.ko`；`dmesg | grep -i mesh` 无失败；`/sys/class/net/mesh` 存在。
2. 确认 `packet_hook.ko` 已加载（无它则 `register_rx_handler` 解析失败，模块 insmod 直接报 Unknown symbol）。
3. 确认 ether1/ether2 为以太网类型且可 `master_upper_dev_link`/promisc（virtio-net 满足）。

命令序列（双实例跨 hub）：
```
/interface mesh add name=s11ma
/interface mesh add name=s11mb
/interface mesh print detail where name=s11ma
/interface mesh print detail where name=s11mb
/interface mesh port add interface=ether1 mesh=s11ma
/interface mesh port add interface=ether2 mesh=s11mb
/interface mesh print detail
/ip address add address=192.168.111.1/24 interface=s11ma
/ip address add address=192.168.111.2/24 interface=s11mb
/ping 192.168.111.2 count=5
/interface print stats where name=s11ma
/interface print stats where name=s11mb
```
观测/抓包：
- dmesg 应出现 `mesh: MIO cmd 1/2/5/...`（每次 0x89f7 调用；REA 0x101770 printk）。
- `/tool sniffer quick interface=ether1`（或 `/tool sniffer` 过滤）应看到 **EtherType 0x9aaa** 的封装帧（不是 0xaa9a）；控制帧为 **0x9aab**。
- mesh 接口 stats 的 rx/tx 计数增长（m_local/m_xmit 维护，REA 0x1023c0/0x101a20）。

判据（REA 引用）：
1. `add` 不再挂起（历史上无 mesh.ko 时 `/interface mesh add` 静默 HANG，调研 §0.1）；对应 0x89f5 成功回填 ifindex（REA 0x1007d0）。
2. `port add` 秒级完成，`print detail` 显示端口；对应 `netdev_master_upper_dev_link`+promisc（REA 0x100b68）。
3. 双向 ping 5/5；ARP 与 ICMP 经封装/解封装真实往返（REA 0x1022f8/0x1021ac/0x1026a8）。
4. FDB 学习：`/interface mesh print detail` 或后续 MIO_FDB_GETCFG 调用不报错；用户态 protoXmit(0x80002/4) 事件可见（REA 0x102460 + 用户态 0x15da8）。
5. 清理后接口/端口/地址删除成功，`dmesg` 无 oops；重复 add/del 无泄漏（`slabinfo` 可选）。

失败分诊：
- `add` 仍挂起 → mesh.ko 未加载（vermagic/insmod 路径/packet_hook 顺序）。
- `port add` 失败 → 端口已被其它子系统占用 `rx_handler_data`（bridge/bond），或 dev_set_promiscuity 失败。
- ping 不通但封装帧可见 → 检查 0xAA9A 入站端口 cfg bit11、FDB flags、重放窗口。

---

## 13. 板级验收门设计（真实数据流）

**拓扑前提（按用户 2026-12-05 最新确认）**：`lan2↔lan3` 短接线**存在**（调研报告 §0/§6.1 的“无电缆”为旧记录误读，本波次按“有短接”设计，并给出执行时回退）。`lan4` 管理链不动；`ether3↔OpenWrt` 为唯一数据面对端；`pon1` 浮空。

执行前预检查（记录原文）：
```
/interface ethernet monitor lan2 once
/interface ethernet monitor lan3 once
```
两者 link-ok 且速率一致 → 确认短接在位；否则进入回退 B/C。

### 13.1 TC-INTERFACE-MESH（真实数据流）

方案 A（短接存在，首选）：
```
/interface mesh add name=s11ma
/interface mesh add name=s11mb
/interface mesh port add interface=lan2 mesh=s11ma
/interface mesh port add interface=lan3 mesh=s11mb
/ip address add address=192.168.111.1/24 interface=s11ma
/ip address add address=192.168.111.2/24 interface=s11mb
/ping 192.168.111.2 count=5
/interface mesh print detail
/tool sniffer quick interface=lan2
```
判据：双向 ICMP 5/5；sniffer 见 0x9aaa 封装帧；mesh stats/FDB 增长；无挂起。REA：0x89f5/0x89f7、0x100b68、0x1022f8、0x1026a8、0x101a20/0x1023c0。

方案 A'（单实例双端口）：一个 mesh 绑定 lan2+lan3，一个地址；以广播/ARP 触发封装→短接→解封装→本地交付，判据为 sniffer 0x9aaa + 计数/FDB。

### 13.2 TC-INTERFACE-MESH-PORT

在 13.1 基础上：`/interface mesh port remove [find interface=lan3]` → ping 停止；重新 add → ping 恢复；`print detail` 反映成员变化；端口 add/remove 均秒级。REA：0x100b68/0x100d1c（link/promisc/list/FDB 清理）。

### 13.3 TC-INTERFACE-MESH-TRACEROUTE

```
/interface mesh traceroute mesh=s11ma address=<s11mb 的 mesh MAC>
```
判据：返回路径/对端/不可达之一且不挂起；QEMU 双实例下应能返回对端（语义待证 7）。REA：用户态 traceroute 走 0x89f7 的 io_send/io_flood/io_flood_request（命令 9/10/13）+ netlink HWMP 类；内核侧 0x10147c/0x101550/0x101380。

### 13.4 回退方案

- **B（不接线，peer 反射器）**：mesh 只用 ether3 一个端口；OpenWrt peer 在 eth4 上把收到的 0x9aaa 帧交换源/目的 MAC 回送（tc ingress mirred 或 lua/交叉编译小程序；peer 内核 4.4 有 act_mirred）。判据：peer 抓到 0x9aaa、板侧解封装并本地交付、计数/FDB 增长。待证 6。
- **C（QEMU hub 对）**：以第 12 节结果作为数据面证据，板级门在短接恢复后补跑。
- 若执行时短接不在位：记录现场并优先申请恢复短接（首选），B 仅作临时替代。

清理：删除 mesh port/实例/地址；确认 lan2/lan3 链路恢复原状；停 peer 反射器并撤规则（B 时）。

---

## 14. 待证（Explicit Unknowns）

| # | 待证项 | 影响 | 验证方式 |
|---:|---|---|---|
| 1 | 0x89f7 的 0x214 结构**无回写**（REA 0x101770 完整指令无 copy_to_user；0x1019a4 区域为字面量池）。用户态 MIO_FDB_GETCFG（0x1f64c）仍读 +0x20c | fdb_getcfg 输出是否永远为 0；若官方实际有回写路径未取证，则恢复源码需补 | QEMU/上板实测 MIO_FDB_GETCFG；若需补回写，先重新 REA 取证 |
| 2 | 0x89f1 “local seqnum” 的实际处理者不在 mesh.ko；switch 0x107240 返回 switch_priv+0x890，mtk_eth 0x10c5c4 为交换机寄存器读；本移植 en7581_fp 端口未实现 | 用户态 rtActivatePort 会打印 “setting mesh local seqnum failed”；是否影响数据面 | QEMU/板级观察；必要时按 REA 在端口驱动补 0x89f1（独立波次） |
| 3 | packet_hook 依赖（已由证据确认，但需在集成 initrd 中锁定加载顺序） | 顺序错误 → insmod Unknown symbol | QEMU `dmesg` / `lsmod` |
| 4 | packet_hook 钩子点位于 eth_type_trans 之后（mesh_receive 需 `skb_push(14)`） | 若钩子点不同，会破坏 L2 解析 | QEMU 实测（正常帧 + 0x9aaa 帧） |
| 5 | QEMU hub 对双实例的 mesh 协议/FDB/重放窗口互通性（两实例同内核、同一 hub） | S-5 预验证能否成立 | QEMU 双实例 ping/FDB/sniffer |
| 6 | 板级执行时 lan2↔lan3 短接是否仍在位（用户最新拓扑称在；调研旧记录称不在） | 方案 A/A' 能否执行 | 现场 link 状态 + 用户确认；回退 B/C |
| 7 | `/interface mesh traceroute` 的确切语义/输出（是否要求真实远端应答） | TRACEROUTE 门判据 | QEMU 双实例/板级实测 |
| 8 | netlink 25 的 group 1/2 实际通知可见性 | 依赖 netlink 的 daemon 事件（protoXmit/aged/HWMP）是否工作 | QEMU 抓 netlink（或 daemon 日志） |
| 9 | 0x89f7 `len` 无上限校验（用户态限 0x200，内核只校验 minlen/相等），超出 512 会读越界内核栈 | 仅恶意调用可触发；官方同行为 | 保持官方行为；如需加固另行评审 |
| 10 | `m_notify_aged_add` 记录的 2 B padding 未初始化（官方同） | 用户态只解析 MAC/ifindex，不影响；但抓包内容不稳定 | QEMU 抓包确认；保持官方行为 |
| 11 | 3 个数据导入 `init_net/kmalloc_caches/per_cpu_port` 在 #147 的 Module.symvers 可见性 | 构建期符号解析 | 集成波次构建时核对（内核已 EXPORT；kmalloc_caches 由 kmalloc 内联替代，不再直接引用） |
| 12 | 5.6.3 `mesh.ko` 的 `depends=` 为空但实际依赖 packet_hook；官方加载顺序由 RouterOS loader 保证 | 集成 initrd 的 ros.insmod 顺序 | QEMU/板级 `dmesg` |

---

## 15. 偏离、修正与观察（R-10 记录）

- **D-1 依赖修正**：调研报告 §2.4/§5.2 称 mesh.ko“无依赖、不触及 packet_hook”；REA 证据（module_api_usage.tsv:26、packet_hook 0x101b30/0x101a80、mesh `.strtab`）证明其导入 `register_rx_handler/unregister_rx_handler` 与 `per_cpu_port`。本报告与恢复源码按真实依赖实现，构建/加载顺序随之修正。
- **D-2 安全守卫**：`mesh_device_event` 在 vendor 仅判 `dev->rx_handler_data != 0`；恢复源码增加 `port->dev == dev` 回指校验，避免 bridge/bond 等复用 `rx_handler_data` 的设备被误当 mesh 端口。对 mesh 端口行为无差异；可回滚。
- **D-3 许可证元数据**：官方 mesh.ko 无 license 字段（专有）；恢复源码必须使用 GPL 才能调用 packet_hook 的 `EXPORT_SYMBOL_GPL` 接口，故声明 `MODULE_LICENSE("GPL")`。属必要适配，不改变行为。
- **D-4 源级等价替换**：`prandom_u32→get_random_u32`、`kmem_cache_alloc(kmalloc_caches)→kmalloc`、`dev->stats++→DEV_STATS_*`、直接 pcpu_refcnt→`dev_hold/put`，均为同一语义的 6.18 接口；逐条列入 §10。
- **O-1 构建桩**：0x100758/0x100760/0x1019e8/0x1019f0 在官方二进制中是编译桩（返回 0 / 空操作，指令 `mov w0,#0; ret` 与 `b` thunk）；恢复源码用标准原语替代，不复刻桩。
- **O-2 线上 EtherType**：调研称“EtherType 0xAA9A”；实际 **host 序常量为 0xAA9A，线上字节 9a aa（规范 EtherType 0x9AAA）**；控制帧同理为 0x9AAB。抓包/过滤必须用 0x9aaa/0x9aab（证据：0x102390 strh 立即数、用户态 0x18f34 比较常量）。
- **O-3 0x89f1 归属**：调研未展开；本报告明确它不属于 mesh.ko，属于端口/交换机侧（见待证 2）。
- **O-4 net_device 偏移交叉核对**：stats=dev+0x108（vmlinux `dev_get_stats` 0x6037a0）、mtu=dev+0x228（0x60dd10）、l2mtu=dev+0x22c（0x102050 使用）、flags=dev+0x218（0x60d6e0）、state=dev+0x40（0x100a60/0x1007d0）、close_list=dev+0x78（0x603a84）。恢复源码全部用 6.18 字段名，不硬编码偏移。
- **O-5 init 失败路径**：vendor 0x1035c8 在 `alloc_netdev_mqs` 失败时不改写返回值，最终以“通知器注册成功（0）”返回，即 dummy 设备缺失也报模块加载成功；恢复源码按官方原样复刻，并在代码注释与本条记录（安全性上属于官方缺陷，集成波次可按需另行评审）。
- **O-6 FDB 释放调试毒化**：vendor m_fdb_cleanup/m_fdb_delete 在 kfree 前写入 0xdead… 毒化值（调试用途）；恢复源码仅做链表摘除与 kfree，不写毒化，行为无差异。
- **O-7 dummy 设备卸载**：vendor cleanup_module 只 `unregister_netdevice_queue(dummy)`，未 `free_netdev`（dummy_setup 也未设 needs_free_netdev）；模块卸载时该控制设备及其 0 字节私有区会泄漏一次。恢复源码保持官方行为（仅卸载路径，不影响运行期）。

---

## 16. 附录：REA 证据索引

### 16.1 证据 ID

| 证据 ID | 内容 |
|---|---|
| `ev_98300793c0edf3dfa07f595266f903064318335b91e79cf2ca4557808c5843d3` | mesh.ko decompile-all 清单（187 函数） |
| `ev_43fcef5daabddb7f72f5942edbb9e7143c26c3961b7d38baeef1594c43cdf22a` | inspect-kernel-module |
| `ev_eef45136476a2842aac4f35ee45d3f3ba6001b294cce9dac280a010d9d97320c` | io 命令表 0x102cf0（384 B） |
| `ev_084311c676bb2f97952460699f954dc3ecc5c66228e5c0764c525c835c4c6d3d` | raw RX handler 节点 0x1032e0（40 B） |
| `ev_fb6364aeb4b74216d0f5082195c89a661b66267cf99a5e1a5d5aea7e9d03bb4e` | mesh_netdev_ops 0x1030b8 |
| `ev_63c09e4e4037402b038c8acaab85f4460e0063338266198f7cbefc857f09c170` | mesh_dummy_ops 0x102e70 |
| `ev_f8641904e4393b5c9d70143469672ad5714040bd9d75ca0462f7d5981c7ad2ef` | mesh_notifier 0x1030a0 |
| `ev_ad5ed3bb090159e7b38aa89b89e07a0afa1510ad9c312d6253429736fcb9ab63` | dummy 名/字符串区 0x1033c0 |

### 16.2 核心地址

- 内核模块：init 0x1035c8、exit 0x103688、notify 0x101e18/0x101eb0/0x101f18/0x101fb8、dummy ioctl 0x1007d0、mesh ioctl 0x101770、port 0x100b68/0x100d1c、fdb 0x10049c/0x100534/0x100698、encap 0x10223c/0x1022f8、decap 0x1021ac、local 0x1023c0、xmit 0x102460、receive 0x1026a8、iface 0x101c08/0x101cf8、open/close 0x101b98/0x101b38、rx handler 0x101a60。
- 用户态：kernelSocket libumsg 0x5b1c0；ioctl 包装 0x1fb7c；0x89f5 0x1d440；0x89f6 0x1bea4；0x89f7 0x155cc；0x89f1 0x1c190/0x153f4；netlink 建 socket 0x1bba0/0x14ce0；netlink 解析 0x18f34；MIO_FDB_GETCFG 0x1f64c；protoXmit 0x15da8；aged 0x15bac。
- vmlinux 交叉：dev_get_stats 0x6037a0、dev_set_mtu 0x60dd10、dev_open 0x60d6e0、dev_close 0x603a84。
- vendor 对照：packet_hook register_rx_handler 0x101b30 / unregister 0x101a80；switch ioctl 0x107240；mtk_eth 0x10c5c4；packet_hook tunnel_manag_ioctl 0x10d020。

### 16.3 关键源码/配置路径

- 6.18 `net/core/dev_ioctl.c:649`（SIOCDEVPRIVATE → ndo_siocdevprivate）、`include/linux/netdevice.h:1449`。
- 6.18 `net/core/dev.c:493-494`（per_cpu_port 定义/导出）、`net/netlink/af_netlink.c:1591`（group 1-based）。
- vendor patch `linux-5.6.3.patch:727523-727534`（net_device_ops 私有槽）。
- 6.18 `net/socket.c:3374-3411`（get_user_ifreq/put_user_ifreq 的 compat 0x20 B 处理）。
- 本树 `packet_hook/handler.c`（register_rx_handler 导出）、`include/fwdfast.h`（fp_rx_handler 布局）。
- 构建基线：#142/#147 `ros-kernel/linux-6.18.60-realdev`；initrd 模块路径解析 `libumsg.so 0x52c40`（调研 §4.2）。

---

## 17. 验收记录声明

- 本报告与恢复源码的全部行为均可追溯到官方 mesh.ko 的 REA 函数/指令/数据、用户态二进制 REA、vmlinux REA 或 6.18 源码；未以猜测代替未证事实；
- 未在 kernel tree 构建、未构建本模块、未上板、未 git；
- 交付内容：本文件 + `src/mesh/`（与 `$R/mesh/` 同步）+ `SHA256SUMS`；哈希自校验通过（见目录内 `sha256sum -c SHA256SUMS`）。
