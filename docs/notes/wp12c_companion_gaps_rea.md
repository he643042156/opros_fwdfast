# WP12c 伴随缺口只读 REA 勘察报告（§6-B.1 隧道 `0x89f1` / §6-B.3 WireGuard）

- 子代理：Subagent 5B
- 日期：2026-11-30（UTC）
- 任务来源：`HANDOFF.md`（2026-11-30 09:23 版）§6-B.1 / §6-B.3 / §7.3；`VENDOR_ENGINE_PORT_PLAN.md` §4.1/§4.4（对应本文件 B.1/B.3）、§4.5/§4.6（附加快勘）
- 纪律声明：
  - **未接触板卡**：未访问 `192.168.50.136`、串口、relay 或 `.lock`；板卡由 Subagent 5A 持有。
  - **未改服务器源码/未构建**：只读访问 `$R`/`$K`/`$W`；未修改 `$K`、`$W` 任何源文件；未执行内核或模块构建。
  - SSH 一律 `ssh -F C:/Users/hwb/.ssh/config ax3lab`（R-07）。
  - 本报告为只读勘察结论，不含板上动作；引用反编译伪代码/反汇编处均给出地址，属“官方二进制行为证据”，不是原始源码。

路径缩写：`$R=/home/free/xg-040g-md/fwdfast_rea`，`$K=$R/ros-kernel/linux-6.18.60-realdev`，`$W=$R/work/fwdfast_kmod`，`$S=$W/realdevice_merge/staging/wp12`。

---

## 0. 结论速览

| 项 | 结论 | 依据强度 |
|---|---|---|
| R-08 镜像同步（任务 1） | 同步前唯一漂移 = `cls_fw/cls_fw.c`（旧 `2571efbb…` → C3v2 `9fba2861…`）；同步后两边 **197/197 源文件逐字节一致**，C-locale 排序 manifest 完全相同（sha256 `3bd5a273…`）；Windows 镜像 **0 构建产物** | 机器校验 |
| §6-B.1 `0x89f1` 隧道 | **不是 32 位 compat 拒绝**；6.18.60 的 `compat_sock_ioctl_trans→sock_ioctl→get_user_ifreq→dev_ioctl→dev_ifsioc→ndo_siocdevprivate` 链路完整。真实失败原因：(a) `net` 用**用户新建接口名**做 `ifr_name`，内核 `dev_ifsioc` 先 `__dev_get_by_name()`，设备不存在 → `-ENODEV`；(b) 其 88 字节私有 payload 与内核 `struct ip_tunnel_parm`（52 字节、name@0）不兼容，且 RouterOS `0x89f2=delete/0x89f3=change` 与 Linux 宏语义相反；(c) **官方 7.26beta7 arm64 镜像本身不含任何 tunnel 驱动/模块**，官方内核也没有 `0x89f1` 工厂。故官方同平台行为同样是失败，7 个 DIFF 属基线平台限制，非本移植回归 | 强（静态全链） |
| §6-B.3 WireGuard | B4 的 `Unknown symbol chacha20poly1305_*/curve25519` 根因是 **initrd 未放入 6.18 的 `libchacha20poly1305.ko` 与 `libcurve25519.ko`**（wireguard.ko 已放入），而 `finit_module` 不会自动解析依赖模块。**无需重编内核**：6.18 配置已满足（`CONFIG_WIREGUARD=m` 自动 select 两个库；BLAKE2s 在 6.18 恒为内建）。只需把两个已构建 `.ko` 放入 `/lib/modules/6.18.60/kernel/lib/crypto/`，不动 256 B `ros.insmodlate` 预算 | 强（配置+产物+符号） |
| B.3 残余差异 | 厂商 5.6.3 `wireguard.ko` 自带 RouterOS `wglog` generic-netlink family；6.18 原生 WG 只有 `wireguard` family。`net` 的 `wglog` 仅用于日志 socket，解析失败会打印 `error: could not get wglog generic netlink family` 但继续配置；接口创建走 rtnetlink `kind="wireguard"`、配置走 genl `"wireguard"`，6.18 均具备 | 强（静态）；动态待实测 |
| B.5/B.6 附加快勘 | 物理 `lan2↔lan3` 直连使前面板测试不再依赖外部对端，但若启用口间转发会形成物理环路；且 B4 已知 bridge `lan2+lan3` + RSTP 切换会触发 `fast_path_rx_slow` 双重释放崩溃。仅给出勘察起点与风险，不下结论 | 中（代码+历史证据） |

---

## 1. 任务 1：R-08 Windows 镜像同步与 197 文件逐字节校验

### 1.1 范围与排除项

按要求排除：`realdevice_merge/`、`*.ko`、`*.o`、`*.cmd`、`*.d`、`*.mod`、`*.mod.c`、`Module.symvers`、`modules.order`、`*.pyc`。

- 服务器端：`$W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
- Windows 端：`E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod`
- 两端按上述规则枚举，均得到 **197** 个源文件，且**文件名集合完全相同**（无缺失/无多余）。

### 1.2 同步前漂移

仅 1 个文件不同：

| 文件 | 服务器 `$W` | Windows 镜像（同步前） |
|---|---|---|
| `./cls_fw/cls_fw.c` | `9fba2861714b9339a2416e651d4ba0a9b2c03aaebc4bd44ec2d3ffc3d38f3ee1`（C3v2） | `2571efbb6c4a4d3b00640b37f56e053973d3378a6beb69a8da2b6e9d851b17cc`（旧） |

其余 196 个源文件同步前已经逐字节一致。

### 1.3 同步动作

- 以 `scp -F C:/Users/hwb/.ssh/config` 从服务器取回 `cls_fw/cls_fw.c`，覆盖 Windows 镜像同名文件。
- 同步后 Windows 端：`9fba2861…3ee1`，大小 **21,727 B**，与服务器一致。
- 未同步任何构建产物；服务器 `$W` 下 `mpls_fp/`、`traffic_gen/` 存在 `.ko/.o/.cmd` 等产物，但按 R-08 排除规则不进入镜像。

### 1.4 最终校验（机器可复算）

两端各自执行（C-locale 排序）：

```sh
find . -type f -not -path './realdevice_merge/*' \
  ! -name '*.ko' ! -name '*.o' ! -name '*.cmd' ! -name '*.d' \
  ! -name '*.mod' ! -name '*.mod.c' ! -name 'Module.symvers' \
  ! -name 'modules.order' ! -name '*.pyc' \
  | LC_ALL=C sort | xargs sha256sum | LC_ALL=C sort
```

结果：

- 行数：服务器 **197**，Windows **197**。
- 两份 manifest `diff` 输出为空；两份 manifest 文件的 sha256 均为
  **`3bd5a2731e19fbcaffdb9be4e8db7aa3571c00c6e6bc44e2fd66d5dddd69a834`**。
- 判定：**197/197 文件 0 漂移**。
- Windows 镜像构建产物扫描（`.ko/.o/.cmd/.d/.mod/.mod.c/Module.symvers/modules.order/.pyc`）：
  - 排除 `realdevice_merge/` 后：**0**；
  - 连同 `realdevice_merge/` 全树：**0**。

### 1.5 任务 1 结论

R-08 要求的本波重同步已完成并通过机器校验：C3v2 `cls_fw.c` 已落盘，197/197 源文件无漂移，Windows 镜像无任何构建产物。

---

## 2. §6-B.1 隧道创建 `0x89f1` ioctl（7 个隧道 DIFF）

### 2.1 `net` 用户态：请求如何构造、发给谁

**二进制事实**：`$R/work/rootfs/nova/bin/net` 为 **ELF 32-bit LSB ARM EABI5**，sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`，大小 1,846,012 B。官方内核为 arm64（`CONFIG_COMPAT=y`），因此 `net` 的 ioctl 走 32 位 compat 路径。

**`nv::ifreqDataIoctl` 契约**（`libumsg.so` 伪代码 `0x5e7c4.c`）：

- `kernelSocket()` = `socket(AF_INET, SOCK_DGRAM, 0)`（`0x5b1c0.c`）。
- 构造 32 字节 `struct compat_ifreq`：`name[16]` 在 +0x00，`ifr_data`（32 位指针）在 +0x10，其余清零。
- 调用 `ioctl(fd, cmd, &ifr)`；返回 `-1` 即失败，并打印 `ifreqDataIoctl#<cmd>` 错误串。
- 结论：这是 socket `SIOCDEVPRIVATE` 私有命令族（`0x89f0..0x89fe`）。`0x89f1` 只是**数值上**等于 Linux 的 `SIOCADDTUNNEL`；RouterOS 的私有语义并不遵循 Linux 宏编号（见下，`0x89f2/0x89f3` 甚至相反），因此不能按标准 `ip_tunnel_parm` 契约去理解它。

**调用点（`$R/work/pseudocode_user/nova__bin__net/functions/`）**：

| 函数 | 命令 | 失败串 | 说明 |
|---|---|---|---|
| `0xcf094.c` | `0x89f1` | `"adding tunnel failed"` | 通用 tunnel add；其函数指针出现在 **6** 个 .rodata 函数指针序列中（add 指针 VA `0x19f304/0x19fac0/0x19fb30/0x19fba0/0x19fc10/0x19fc80`），每条序列紧随 `0xceffc`、`0xcf168`，构成 add/set/delete 三连 |
| `0x4bad8.c` | `0x89f1` | `"failed to add tunnel"` | EoIP/EoIPv6 add（随机 MAC、tunnel-id 唯一性检查）；add 指针出现在 **3** 个序列（VA `0x19fdd0/0x19fe40/0x19feb0`） |
| `0x4bd48.c` | `0x89f2` | `"failed to remove tunnel"` | **delete/remove**：`secmap_node::unlink`、`FUN_0003bbf0` 销毁对象；数值等于 Linux `SIOCCHGTUNNEL`，但语义相反 |
| `0x4bc08.c` | `0x89f3` | `"failed to set tunnel"` | **set/change**：`FUN_000cb368` 覆盖配置、重建 secmap；数值等于 Linux `SIOCDELTUNNEL`，但语义相反 |
| `0xe9afc.c` | `0x89f1`（经 `0x29dd4` 包装） | — | 启动/同步时遍历列表，对每个对象用零初始化 payload 调 `0x89f1` |
| `0x63410.c` | `0x89f1` | — | **switch 路径**（先 `memcmp(type,"switch",6)`，成功则改用 `0x89fa`）；与隧道同名不同设备，不冲突 |

**7 个 DIFF 与 handler 的对应（板上 transcript 的 failure 行）**：

- `adding tunnel failed`（`0xcf094` 家族，5 例）：`TC-INTERFACE-GRE`、`GRE6`、`IPIP`、`IPIPV6`、`6TO4`。
- `failed to add tunnel`（`0x4bad8` 家族，2 例）：`TC-INTERFACE-EOIP`、`EOIPV6`。
- 合计 **5 + 2 = 7**，与 HANDOFF §6-B.1 的“7 个隧道 DIFF”一致。
- 证据目录：`E:\project\ipq_router\XG-040G-MD\fwdfast\doc\cli_test\evidence-726\evidence\TC-INTERFACE-*\transcript.txt`。

**私有命令编号语义（重要）**：RouterOS 的 `0x89f1/0x89f2/0x89f3` = **add / delete / change**；而 Linux 宏 `SIOCADDTUNNEL/SIOCCHGTUNNEL/SIOCDELTUNNEL` = 1/2/3 = add / change / delete。即 `0x89f1` 数值相同只是巧合，`0x89f2/0x89f3` 的语义与 Linux **相反**。这进一步说明它不是标准 tunnel API，不能直接交给上游 `ip_gre/ipip`（后者会把 delete 当 change、把 change 当 delete）。

**payload 构造 `FUN_000cea84`**：

- 在栈上 `memset(&local,0,0x58)` 填一个 **88 字节（0x58）** 结构，再用 `vector<unsigned char>` 区间构造（`FUN_00034180`，`0x34180.c`：`vector<unsigned_char>::insert(this,0,range)`）拷贝到 vector；调用方把 `vector.begin()` 作为 `ifr_data` 传给 `ifreqDataIoctl`。因此 ioctl 数据就是这 0x58 字节，**没有额外的长度头/偏移**。
- 候选字段映射（静态推断；偏移均相对 payload 起点）：

| 偏移 | 来源/写入 | 候选语义 |
|---|---|---|
| +0x00 | `*(param_2+8)`（观测值 0/2） | 地址族/类型选择 |
| +0x04 | `strcpy(..., nv::string@(iVar4+0xc)+4)`（最多 16 B） | 接口名 |
| +0x14 | `*(iVar4+0x1c)` | link / 父接口索引类 |
| +0x18 | IPv4：`*(param_2+0x1c)`；IPv6：`param_2+0x10` 起 16 B | 本地地址（union，4/16 B） |
| +0x28 | IPv4：`*(param_2+0x7c)`；IPv6：`param_2+0x70` 起 16 B | 对端地址（union，4/16 B） |
| +0x38 | 条件写入某对象 ifindex | 父/绑定接口索引 |
| +0x3c | `*(param_2+0x48)`（u16） | frag/flags 类 |
| +0x3e | `*(param_2+0x50)`（u8） | TTL/协议类 |
| +0x40 | 由 `param_2+0xc` 按族推导的 u16 | 端口/标志类 |
| +0x44 | `param_2+0x38==0x100 ? 1 : val<<2` | MTU/标志类 |
| +0x48 / +0x4c | `*(param_2+0x40/0x44)`（条件） | key / 选项 |
| +0x50 | `kernelGetIfindex("vrf…")` | VRF ifindex |
| +0x54..0x57 | 0 | 尾部填充（总 0x58） |

> 该映射仅用于说明“不是内核 `ip_tunnel_parm`”；若未来要做转换器，需按字段级 REA + 动态验证再定名。

**`ifr_name` 是什么？** 静态证据链指向“**用户新建接口名**”，而不是 `gre0/tunl0/sit0/ip6tnl0/ip6gre0`：

1. `0xcf094`、`0x4bad8` 的 `ifreqDataIoctl` 名字参数均取自接口对象的 `nv::string` 字段（`*(param_2+0x1c)+4`）；该对象就是 add 操作的目标接口对象。
2. 全部 userspace 二进制（`nova/bin/net`、`lib*.so`、`bndl/*/nova/bin/*`、`bndl/*/lib/*.so`）中**不存在** `tunl0/gre0/sit0/ip6tnl0/ip6gre0/gretap0` 任一字符串；不存在“按类型构造基设备名”的格式串。
3. add 路径在 ioctl 之前**没有 netlink 建链**：`0xcf094` 仅做 `FUN_000cb230`（校验名字 DNS 合法性、fastpath/ipsec 互斥）→ `0xcea84`（构造 payload）→ ioctl；`0x4bad8` 仅做 `FUN_00046a14`（`tunnel-id < 0x10000`、`already have such tunnel` 去重）→ MAC 生成 → payload → ioctl。两者都没有 `rtnl`/netlink 创建动作。
4. 这与 B4 的现场观察一致：`/proc/net/dev` 120 次紧采样无瞬时 netdev，ioctl 失败即中止。

> 残余不确定：本轮无法在板上做动态 trace（5A 持板），因此 `ifr_name` 的最终确认留给下一次诊断 boot（可在 compat 内核加 kprobe/探针记录 `dev_ioctl` 的 `ifr_name`）。但即使退一步假设它指向 `tunl0/gre0`，下面的 payload 不兼容与官方镜像无驱动两条仍然成立。

### 2.2 官方 7.26beta7 内核侧：`0x89f1` 到底由谁处理

**官方内核镜像**：`$R/work/kernel726/Image726.elf`（arm64，Linux 5.6.3 #2 SMP，2026-11-19；REA evidence sha256 `7d6c4071…`）。

**(a) 通用 `dev_ifsioc` 语义（反编译 `FUN_0062c2d0`，地址 0x62c2d0–0x62c67b）**：

- 函数入口先 `__dev_get_by_name()`；为 NULL 直接返回 `-0x13`（`-ENODEV`）。
- 私有命令范围判定：`param_3 - 0x89f0`，`> 0xe` 且 `!= 0xf` 判 `-EINVAL` → 实际接受 **0x89f0..0x89ff**。
- 命中后检查 `dev->netdev_ops->ndo_do_ioctl`（本 5.6.3 构建中偏移 **+0x68**）非空、设备 present，再调用 `ndo_do_ioctl(dev, ifr, cmd)`。
- 结论：**官方内核没有“设备不存在时按名字创建 tunnel”的工厂**；`0x89f1` 必须落到一个**已存在的 netdev** 的 `ndo_do_ioctl`。

**(b) 官方 vmlinux 中所有 `0x89f1` 立即数站点**（扫描 `0x52913e20|Rd` 全文件编码，仅 2 处）：

| 地址 | 函数 | 行为 |
|---|---|---|
| `0x6ceb50` | `FUN_006ceaa8`（ipmr/dvmrp 路径） | 先 `__dev_get_by_name(net,"tunl0")`；构造**标准 52 字节 `ip_tunnel_parm`**（`memset 0x34`、`sprintf(name,"dvmrp%d")`、iph.version=4/ihl=5/…），再调 `tunl0` 的 `ndo_do_ioctl(dev,&parm,0x89f1)` |
| `0x6fbea0` | `FUN_006fbdd4`（IPv6 辅助路径） | 按 ifindex 找设备、校验 `ARPHRD` 0x308，构造标准 parm 后调该设备的 `ndo_do_ioctl(...,0x89f1)` |

这两处都是 **stock 5.6.3 内部调用者**：它们用“基设备名 + 标准 parm”，与 RouterOS `net` 的“新接口名 + 88 字节私有结构”完全不同。

**(c) 官方 rootfs 是否有 tunnel 驱动/模块**：

- 7.26beta7 rootfs：`lib/modules/5.6.3` 共 **268** 个 `.ko`；`kernel/net/ipv4/` 只有 `ip_tunnel.ko`、`udp_tunnel.ko`、`netfilter/`；**没有** `ip_gre.ko`/`gre.ko`/`ipip.ko`/`sit.ko`/`ip6_tunnel.ko`/`ip6_gre.ko`；整个 rootfs 也搜不到这些文件名。
- 7.25.2 官方 rootfs（`/home/free/xg-040g-md/pon/rootfs`）：**260** 个 `.ko`，同样没有上述 tunnel 驱动（唯一含 “tunnel” 文件名的是 `ip6_udp_tunnel.ko`）。
- 官方 vmlinux：无 `gre/gre6/ipip/ip6tnl/ip6gre/eoip/gretap/erspan` 精确字符串，无 tunnel 类 `rtnl_link_ops` 符号；字符串 `tunl0` 仅出现在 `net/ipv4/ipmr.c` 上下文（编译进来的 ipmr 会尝试找 `tunl0`，找不到即返回），不能证明 ipip 驱动存在。
- 官方 `ip_tunnel.ko` 是 stock 5.6.3 辅助模块（sha256 `b93e9206…f38a21e`，vermagic 5.6.3）：反编译 `ip_tunnel_ioctl`（`0x101cf8`）与反汇编均显示 `memcpy(...,0x34)`、字段访问在 +0x14/+0x16/+0x18/+0x1c/+0x26/+0x28/+0x30，即标准 `struct ip_tunnel_parm`（name@0，52 B）；它只提供 helper，**必须由 ipip/ip_gre/sit/… 驱动调用**，而官方镜像没有这些驱动。

**结论（官方行为）**：官方 7.26beta7 arm64 的“用户态 `net` + 官方内核”组合也没有 `0x89f1` 隧道创建能力：既无基设备（无驱动），也无 88 字节私有结构的解析器。官方 `/interface gre|ipip|eoip|… add` 在同平台上必然失败；这与 CLI 记录中的 “7.23.8 baseline: PARTIAL, same unsupported class” 一致。**因此 7 个隧道 DIFF 是官方基线平台限制，不是本移植引入的回归。**

### 2.3 6.18.60 侧：compat 不是失败原因，且模块“加载了也不够”

**(a) 32 位 compat 路径在 6.18.60 是完整正确的**：

- `net/socket.c`：`compat_sock_ioctl_trans()` 对 `cmd ∈ [SIOCDEVPRIVATE, SIOCDEVPRIVATE+15]` 直接转 `sock_ioctl(file, cmd, compat_ptr(arg))`。
- `sock_ioctl()` → `get_user_ifreq()`：在 `in_compat_syscall()` 下按 `struct compat_ifreq`（32 B）拷贝，`*ifrdata = compat_ptr(ifr32->ifr_data)`，零填 64 位 `ifreq`。
- `dev_ioctl()` → `dev_ifsioc()`：私有范围走 `dev_siocdevprivate()` → `ndo_siocdevprivate(dev, ifr, data, cmd)`（`net/core/dev_ioctl.c`）。
- 结论：**6.18.60 不会因为“32 位进程 + 0x89f1”而拒绝**；B4 的失败不是 `CONFIG_COMPAT`/`ndo_siocdevprivate` 缺失。

**(b) 为什么板上“ipip/gre/sit/ip6_tunnel/ip6_gre 已装载”仍失败**：

1. **名字不存在**：这些模块只创建默认基设备（`tunl0/sit0/ip6tnl0/ip6gre0`，`CONFIG_NET_IPGRE=y` 时还有 `gre0`）。`net` 却拿**用户新建接口名**（如 `tc-gre`）做 `ifr_name`；`dev_ifsioc` 第一步 `__dev_get_by_name()` 就返回 `-ENODEV`，根本走不到任何 tunnel 驱动的 `ndo_siocdevprivate`。
2. **payload 不兼容**：即使 `net` 改成对基设备发，RouterOS payload 是 **88 B、name@+4、laddr/raddr@+0x18/+0x28** 的私有统一结构；6.18 上游 `ip_tunnel_siocdevprivate()` 先 `ip_tunnel_parm_from_user()` **固定拷贝 52 B**，然后 `ipip_tunnel_ctl()` 检查 `p->iph.version==4`、`ihl==5`、协议 ∈ {0, IPPROTO_IPIP, MPLS}、`frag_off` 等（`net/ipv4/ipip.c:341-347`）。RouterOS 结构的 `iph` 落在无意义字节上，必然 `-EINVAL`。
3. **命令编号语义相反**：RouterOS `0x89f2=delete`、`0x89f3=change`；上游 `ip_tunnel` 是 `0x89f2=change`、`0x89f3=delete`。即使名字/payload 都被适配，change/delete 仍会执行相反动作。
4. **没有可仿照的“官方 0x89f1 工厂”**：官方内核的私有命令只下发到目标设备；官方镜像又没有 tunnel 驱动。加载我们自建的 6.18 隧道模块只是补齐“基设备”，并不能把 RouterOS 的私有 payload/名字契约变成上游契约。

**(c) switch 的同号 ioctl 不冲突**：`switch/switch_port.c` 在 `switch1` netdev 上把 `0x89f1` 解释为 `switch_index`（`switch_port.c:1917-1919`），`0x89fa` 为 stat group/CPU-port map，`0x89fe` 为子命令多路复用。`0x89f1` 的语义由**目标设备**决定；`net` 的隧道路径目标是隧道接口名，不是 `switch1`。

### 2.4 裁决与建议

- **裁决**：§6-B.1 的失败是“官方 arm64 平台无 kernel tunnel 支持 + 用户态私有 ABI”共同导致；compat 层无缺陷。按 R-01（与官方二进制行为对齐）与 R-02/R-03（只恢复必要模块、冻结通用层），**不建议实现一个“最小 compat netdev/ioctl shim”**：
  - 无法在标准内核里“预注册一个用户尚未命名的 netdev”；
  - `dev_ifsioc` 在拿到名字前就查设备，用户态 add 路径又不先建链；
  - 若伪造 ioctl 成功，会让 `net` 认为隧道已存在而内核无对应设备，违反 HANDOFF 明示的风险；
  - 真正的实现需要改**内核核心 `dev_ifsioc`/rtnl**，把 88 B payload 翻译成 `rtnl_link_ops` 创建（或改用户态），这已超出“compat shim”，且不属于官方行为。
- **建议**：把 7 个隧道 DIFF 按“基线平台限制/豁免”登记（与 DHCP option ×7、VRF 同类处理），**不排实现波次**。若用户明确要求该板具备 GRE/IPIP/EoIP 能力（超出官方 arm64 行为），应作为**显式扩展**单独立项：设计内核侧翻译（按设备名/类型严格白名单，避免碰到 switch 的 `0x89f1`）、可回退 patch、豁免条目、串口兜底与 RAM-only 验证。
- **残余验证（可选，不占本轮板时）**：若未来要实施，先在诊断 boot 用 kprobe/探针记录 `dev_ioctl` 的 `ifr_name` 与 `ifr_data[0..0x58]`，确认本报告对名字/payload 的静态推断；再决定是否值得开发。

---

## 3. §6-B.3 WireGuard crypto 依赖

### 3.1 `net` 的 WireGuard 路径（`0xdc5d4.c`）

1. **insmod 列表（硬编码、按序执行，返回值全部忽略）**：

```
kernel/lib/crypto/libblake2s-generic.ko
kernel/lib/crypto/libblake2s.ko
kernel/lib/crypto/libchacha.ko
kernel/arch/arm64/crypto/chacha-neon.ko
kernel/arch/arm/crypto/chacha-neon.ko
kernel/arch/arm64/crypto/poly1305-neon.ko
kernel/arch/arm/crypto/poly1305-arm.ko
kernel/lib/crypto/libpoly1305.ko
kernel/lib/crypto/libchacha20poly1305.ko
kernel/lib/crypto/libcurve25519-generic.ko
kernel/lib/crypto/libcurve25519.ko
kernel/arch/arm/crypto/curve25519-neon.ko
kernel/net/ipv4/udp_tunnel.ko
kernel/net/ipv6/ipv6.ko
kernel/net/ipv6/ip6_udp_tunnel.ko
kernel/drivers/net/wireguard/wireguard.ko
```

2. **`insmod` 的真实实现**（`lib__libumsg.so` 伪代码 `0x52c40`）：`uname()` 取 release → 组路径 `/lib/modules/<release>/<给定相对路径>` → `open` → **`finit_module(fd, param2, 0)`** → `close`。打开 ENOENT 静默；其他错误打印 `insmod: … failed`。
   - 关键：`finit_module` **不会**像 `modprobe` 那样解析/自动加载依赖模块；依赖必须已在内核（内建）或已被前面的 insmod 加载。
3. **`wglog` generic-netlink**：随后用 `genl` 解析 family `"wglog"`，`socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC)`，`bind` 后 `setsockopt(SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, …)` 加入组，注册到 `ThinRunner` 收日志。解析失败仅打印 `error: could not get wglog generic netlink family`，**不中止**；之后进入 `FUN_000db13c` 配置路径。
4. **配置/建接口用的是标准 WG UAPI**：
   - 建接口：`FUN_000dc418` 发 rtnetlink `RTM_NEWLINK`，`IFLA_INFO_KIND = "wireguard"`（`nv::NetlinkMessage::insert(…,"wireguard")`）。
   - 配置：`0xd4398` 构造 genl 消息，family 名 `"wireguard"`。
   - 因此 `wglog` 只是 RouterOS 厂商日志扩展；6.18 原生 WG 的 `"wireguard"` rtnl kind + genl family 就能满足配置面。

### 3.2 6.18.60 现状（配置与产物）

| 符号/配置 | 值 | 说明 |
|---|---|---|
| `CONFIG_WIREGUARD` | `=m` | `wireguard.ko` 已构建（sha256 `615bdfe6…c25a`，staged 于 initrd） |
| `CONFIG_CRYPTO_LIB_CURVE25519` | `=m` | `libcurve25519.ko` 已构建（274,216 B，sha256 `3dcb3525…105e`） |
| `CONFIG_CRYPTO_LIB_CURVE25519_GENERIC` | `=y` | 6.18 中 generic 实现并入 `libcurve25519.ko` 自身（`nm` 显示 `curve25519/curve25519_generate_public/curve25519_generic` 均为模块内 `T`），无需单独 `.ko` |
| `CONFIG_CRYPTO_LIB_CHACHA20POLY1305` | `=m` | `libchacha20poly1305.ko` 已构建（84,112 B，sha256 `81d1902d…01a0`） |
| `CONFIG_CRYPTO_LIB_CHACHA` | `=y` | `chacha_crypt/hchacha_block` 由 vmlinux 提供 |
| `CONFIG_CRYPTO_LIB_POLY1305` | `=y` | `poly1305_init/update/final` 由 vmlinux 提供 |
| BLAKE2s | **恒内建** | 6.18 `lib/crypto/Kconfig` 明示 “BLAKE2s support is always built-in, so there's no CRYPTO_LIB_BLAKE2S option”；`Module.symvers` 中 `blake2s_update/final` 由 `vmlinux` 导出 |
| `CONFIG_CRYPTO_CURVE25519` | **6.18 无此符号** | 旧 5.x 遗留名；计划 §4.4 的“开 `CONFIG_CRYPTO_CURVE25519=m`”描述需修正 |
| `CONFIG_COMPAT` / `CONFIG_IPV6` / `CONFIG_BRIDGE_VLAN_FILTERING` | 均 `=y` | 32 位 net 可运行；ipv6 内建；bridge VLAN 过滤编译启用 |
| NEON 加速 | 未开 | `CHACHA20_NEON/POLY1305_NEON/CURVE25519_NEON` 均未设；非正确性必需 |

**`wireguard.ko` 的未解析符号与提供者**（`nm -u` + `Module.symvers`）：

- `blake2s_update/blake2s_final` → **vmlinux**（内建）
- `chacha20poly1305_encrypt/decrypt/encrypt_sg_inplace/decrypt_sg_inplace/xchacha20poly1305_encrypt/decrypt` → **lib/crypto/libchacha20poly1305**
- `curve25519/curve25519_generate_public` → **lib/crypto/libcurve25519**
- `udp_tunnel_*`、IPv6 相关 → `udp_tunnel.ko`、`ip6_udp_tunnel.ko`（均已 staged）、ipv6 内建

`modinfo depends`：`udp_tunnel,ip6_udp_tunnel,libchacha20poly1305,libcurve25519`（与上面一致）。

### 3.3 B4 `Unknown symbol` 的直接根因

**initrd wp12c 中 6.18.60 模块共 122 个；`ros/lib/modules/6.18.60/` 下有**：

- `kernel/drivers/net/wireguard/wireguard.ko`
- `kernel/net/ipv4/udp_tunnel.ko`
- `kernel/net/ipv6/ip6_udp_tunnel.ko`（及 ip6_gre/ip6_tunnel/sit 等）

**但没有** `kernel/lib/crypto/` 目录，也没有 6.18 的 `libcurve25519.ko`/`libchacha20poly1305.ko`（cpio 中 `curve25519|chacha|poly1305|blake2` 仅命中 5.6.3 旧条目）。因此：

- `insmod("kernel/lib/crypto/libchacha20poly1305.ko")` → ENOENT（静默）；
- `insmod("kernel/lib/crypto/libcurve25519.ko")` → ENOENT（静默）；
- `insmod("kernel/drivers/net/wireguard/wireguard.ko")` → `finit_module` 失败，内核打印 `Unknown symbol chacha20poly1305_*` / `curve25519`（B4 现场），与报告完全吻合。
- 5.6.3 厂商模块不能顶替：其 vermagic 为 `5.6.3 SMP mod_unload aarch64`（且依赖 5.6.3 的 `libcurve25519-generic`/`libblake2s`），6.18 加载器会以版本不匹配拒绝；厂商 `wireguard.ko` 本身也含 RouterOS `wglog` 私有 family，不能直接换用。

### 3.4 修复方案（纯配置/打包，无需重编内核、无需 256 B bootargs）

1. 把已构建产物放入新 initrd：
   - `$K/lib/crypto/libchacha20poly1305.ko` → `ros/lib/modules/6.18.60/kernel/lib/crypto/libchacha20poly1305.ko`
   - `$K/lib/crypto/libcurve25519.ko` → `ros/lib/modules/6.18.60/kernel/lib/crypto/libcurve25519.ko`
   - 目录 `kernel/lib/crypto/` 需新建；两文件权限 0644、属主与现有 6.18 模块一致（wp12 打包脚本按 newc 逐字节重打包即可）。
2. 无需加入 `ros.insmodlate`：`net` 在 WG 配置时会按上述顺序自行 `finit_module`；`libchacha20poly1305.ko` 在 `libcurve25519.ko` 之前、`wireguard.ko` 最后，顺序满足依赖。`libchacha.ko`/`libpoly1305.ko`/`libcurve25519-generic.ko`/`libblake2s*.ko` 的 insmod 失败是预期且无害（对应符号已内建）。
3. 无需 `CONFIG_CRYPTO_CURVE25519`（6.18 无此选项）；无需重编 `$K`；`Module.symvers` 不变。
4. 可选（性能/对齐）：若后续开启 `CONFIG_CRYPTO_CHACHA20_NEON`/`POLY1305_NEON`/`CURVE25519_NEON`，再 stage 对应 NEON `.ko`；当前不必要。

**预期结果**：WG 配置后 `/proc/modules` 出现 `libchacha20poly1305`、`libcurve25519`、`wireguard`；dmesg 出现 `wireguard: WireGuard 1.0.0 loaded`；`/interface wireguard` 创建/peer 配置可下发，握手与吞吐可测。

### 3.5 残余差异与风险

- **`wglog` 缺失**：6.18 原生 WG 只注册 genl family `"wireguard"`（`drivers/net/wireguard/netlink.c`），没有厂商 `"wglog"`。`net` 的日志 socket 初始化会打印 `error: could not get wglog generic netlink family`，但配置路径继续。影响面：RouterOS WG 日志/WG Log 页面可能为空或缺失；不影响接口创建、peer 配置、握手与数据面。
- 若验收要求 WG 日志字段级对齐官方，再另做一个小型 `wglog` genl 兼容模块（可选，独立波次，风险低）。
- **协议兼容性**：厂商 `wireguard.ko` 为 WireGuard **1.0.0**（版本串一致），6.18 原生亦为 1.0.0，UAPI 属性集稳定；配置面使用 `"wireguard"` rtnl kind + genl，预期兼容。若实测出现属性解析差异，再按官方 7.26 厂商 WG 模块的 netlink op 做字节级 REA（起点：厂商 `wireguard.ko` 的 genl ops 与 `0xdc5d4`/`0xd4398`）。
- **测试建议（下一可用 boot，需 5A 释放板卡）**：RAM-only、`write-sect=0`、串口在跑；先 `cat /proc/modules`/dmesg 确认三模块；再建 WG 接口与 peer，检查 last-handshake 与 ping/iperf；最后清理配置、export 0/0。若失败，抓 `dmesg | tail` 的 unknown symbol 与 `net` 的 insmod 错误串。

---

## 4. §6-B.5 / §6-B.6 附加快勘（物理 `lan2 ↔ lan3` 已连线）

> 本节为“勘察起点 + 测试设计风险”，未做板级动作、未形成实现结论。

### 4.1 B.5 前面板口间矩阵（IT-DP-01）

- **现状代码事实**：
  - 后端 `en7581_fp/en7581_gsw.c:1030` 已实现 `en7581_gsw_port_set_switched()`：`members = BIT(CPU_PORT) | (set[0] & USER_PMAP)`，写 `MT7530_PCR_P(id)` 的 `PCR_MATRIX`（bit16..23）；`en7581_gsw_port_set_enabled()`（`:1054`）在端口使能时把矩阵**初始化为仅 CPU**（`PCR_MATRIX(BIT(CPU_PORT))`）。
  - `switch/switch_port.c` 已实现厂商 `0x89f0..0x89fe` 私有命令面（含 `0x89fa` stat group/CPU-port map、`0x89fe` 子命令、`0x89f9/0x89f8` 寄存器批读写），并已有 `switch_port_sync_stp` 等 membership 辅助（`switch/switch_core.c:252` 起）。
  - 但 RouterOS bridge/端口成员变化 → `set_switched()` 的**控制面链路尚未闭合**（厂商 `switch.ko` 的 ops/子命令语义仍需 REA；`switch_core.c:348-408` 注释表明 bitmap 语义仍按 5.6 推断）。
- **物理连线带来的变化**：`lan2↔lan3` 直连后，前面板测试可完全不碰管理 `lan4`，但要注意：
  - 若把两端口矩阵编程为互相转发，**会形成物理环路**（广播/未知单播风暴），必须用单向矩阵、VLAN 隔离或受控单播测试；
  - B4 已知 **BR-03 崩溃**：bridge `lan2+lan3` + RSTP link 切换触发 `packet_hook` 的 `fast_path_rx_slow` RX 双重释放（`kmem_cache_free <- kfree_skbmem <- br_handle_frame <- fast_path_rx_slow`），板卡复位。任何 lan2/lan3 bridge 测试前应先规避（`allow-fast-path=no`、不做 RSTP 切换、串口兜底）或先修该缺陷。
- **下一步 REA 起点**：厂商 `switch.ko` 的 MT7531 ops 中端口矩阵/PCR 写序列与其 `0x89fe` 子命令语义；`switch_core.c` membership 更新的调用者；以及 RouterOS bridge → switch 的绑定消息（net 的 netlink 27/29/30/31 控制面）。体量中、风险中。

### 4.2 B.6 bridge + VLAN-filtering 地址缺口（IT-BR-01/02）

- **源码事实**：`$W/bridge2/` 与 GPL 厂商 `$R/gpl/bridge2/` 的全部 `.c/.h` 逐文件 `cmp` **无差异**（0 漂移）；`CONFIG_BRIDGE_VLAN_FILTERING=y` 已启用；B4 现场可见 kernel `vlan15` 接口，说明 tagged 帧能到达内核。
- **判断**：既然 bridge2 源码与厂商 GPL 源一致，`vlan-filtering=yes` 时 `br0` 无 inet 更可能出在**地址下发/镜像路径或 netlink 语义**（RouterOS net 的地址对象 → 内核 `RTM_NEWADDR` → `roscompat` 镜像），而不是 bridge2 本体；但本轮未做 netlink 抓包/字节级比对，不能定论。
- **物理连线带来的变化**：可在 `lan2+lan3` 上做 tagged/untagged A/B，不再需要外部 peer，也不碰 `lan4`；同样受 BR-03 崩溃风险约束。
- **下一步 REA 起点**：`net` 的地址 provider 与 `RTM_NEWADDR` 构造；`bridge2/br_vlan.c` 的 `br_vlan_enabled()` 分支与地址添加路径；`br_netlink.c` 的 `IFLA_BR_VLAN_FILTERING` 处理；对照 6.18 上游 `net/bridge` 与厂商 bridge2 的差异（当前端口即厂商源）。体量中、风险中（桥接可能断管理，必须串口兜底）。

---

## 5. 证据清单（可复算）

### 5.1 任务 1（R-08）

| 证据 | 值/路径 |
|---|---|
| 服务器 `$W` | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod` |
| Windows 镜像 | `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod` |
| `cls_fw/cls_fw.c` C3v2 | `9fba2861714b9339a2416e651d4ba0a9b2c03aaebc4bd44ec2d3ffc3d38f3ee1`（21,727 B） |
| 同步前 Windows 旧值 | `2571efbb6c4a4d3b00640b37f56e053973d3378a6beb69a8da2b6e9d851b17cc` |
| 197 文件 C-locale manifest（两端相同） | sha256 `3bd5a2731e19fbcaffdb9be4e8db7aa3571c00c6e6bc44e2fd66d5dddd69a834` |
| Windows 构建产物 | 0（排除/包含 `realdevice_merge` 均为 0） |

### 5.2 B.1（隧道）

| 证据 | 地址/路径 | sha256 |
|---|---|---|
| 32 位 `net` | `$R/work/rootfs/nova/bin/net` | `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95` |
| 请求构造 | `$R/work/pseudocode_user/lib__libumsg.so/functions/0x5e7c4.c` | — |
| add 处理 | `.../nova__bin__net/functions/0xcf094.c`（0x89f1）、`0x4bad8.c`（EoIP）、`0x4bc08.c`（0x89f3）、`0x4bd48.c`（0x89f2） | — |
| payload | `.../nova__bin__net/functions/0xcea84.c`（0x58 B，vector 构造 `0x34180.c`） | — |
| 7.26 vmlinux `dev_ifsioc` | `$R/work/kernel726/pseudo_core/functions/0x62c2d0.c`（`__dev_get_by_name` → `-ENODEV`；0x89f0..0x89ff → ops+0x68） | Image `7d6c4071…` |
| vmlinux 0x89f1 站点 | `0x6ceb50`（`FUN_006ceaa8`，ipmr/dvmrp + `tunl0`）、`0x6fbea0`（`FUN_006fbdd4`） | — |
| 官方 `ip_tunnel.ko`（stock 5.6.3） | `$R/work/rootfs/lib/modules/5.6.3/kernel/net/ipv4/ip_tunnel.ko`；`ip_tunnel_ioctl` 伪代码 `0x101cf8` | `b93e92064b7fe1f42047c74fcd7280024e0e91dc085cdec89331790f9f38a21e` |
| 官方 7.26 rootfs 模块数 | 268 个 `.ko`；net/ipv4 仅 `ip_tunnel.ko`/`udp_tunnel.ko`/netfilter | — |
| 官方 7.25.2 rootfs 模块数 | 260 个 `.ko`，同样无 tunnel 驱动 | — |
| 6.18 compat 源 | `$K/net/socket.c`（`get_user_ifreq` 3377、`compat_sock_ioctl_trans` 3455/3463）；`$K/net/core/dev_ioctl.c`（`dev_ifsioc` 568、私有范围 649） | — |
| 6.18 tunnel 契约 | `$K/net/ipv4/ip_tunnel.c:997/1039`（52 B copy）；`$K/net/ipv4/ipip.c:341-347`（`iph` 校验）；`include/uapi/linux/if_tunnel.h:48`（`struct ip_tunnel_parm`） | — |
| 板端 7 DIFF 证据 | `doc/cli_test/evidence-726/evidence/TC-INTERFACE-{GRE,GRE6,IPIP,IPIPV6,6TO4,EOIP,EOIPV6}/transcript.txt` | — |

### 5.3 B.3（WireGuard）

| 证据 | 值/路径 |
|---|---|
| net WG 路径 | `.../nova__bin__net/functions/0xdc5d4.c`（insmod 列表 + wglog）；`0xdc418.c`（rtnl kind `wireguard`）；`0xd4398.c`（genl `wireguard`）；`0xd447c.c`（genl family 解析） |
| `insmod()` | `.../lib__libumsg.so/functions/0x52c40.c`：`/lib/modules/<uname release>/<path>` + `finit_module` |
| 6.18 构建产物 | `$K/lib/crypto/libcurve25519.ko` = `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e`；`$K/lib/crypto/libchacha20poly1305.ko` = `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0`；`$K/drivers/net/wireguard/wireguard.ko` = `615bdfe6f35272af8728cf736f36859e3464f0ccc824ca3528d935a3d5c6d25a`；`udp_tunnel.ko` = `7c568b8b03e52af6dcdc1d4051786472c84678bb6941febdc6eb1ff22f13fbf7`；`ip6_udp_tunnel.ko` = `17e5a96bea5f1d5b1c0ffd803948dacb833f758a67ea8762ebccb06bd6f2f9a6` |
| 6.18 配置 | `$K/.config`：`CONFIG_WIREGUARD=m`、`CONFIG_CRYPTO_LIB_CURVE25519=m`、`CONFIG_CRYPTO_LIB_CHACHA20POLY1305=m`、`CONFIG_CRYPTO_LIB_CHACHA=y`、`CONFIG_CRYPTO_LIB_POLY1305=y`、`CONFIG_COMPAT=y`、`CONFIG_IPV6=y` |
| BLAKE2s 恒内建 | `$K/lib/crypto/Kconfig:31` 注释；`Module.symvers`：`blake2s_update/final vmlinux` |
| initrd 现状 | `/home/free/xg-ros/build/initrd-fp-p0-wp12c.cpio`（sha256 `f7987f16…941436d`）：6.18 模块 122 个；有 wireguard/udp_tunnel/ip6_udp_tunnel；**无 `kernel/lib/crypto/`** |
| 厂商 5.6.3 WG | `$R/work/rootfs/lib/modules/5.6.3/kernel/drivers/net/wireguard/wireguard.ko`，vermagic `5.6.3`，版本 1.0.0，depends `libcurve25519-generic,udp_tunnel,libchacha20poly1305,ip6_udp_tunnel,libblake2s`，含 `wglog`；sha256 `af5c9536…9620`（不可用于 6.18） |

---

## 6. 给主 agent 的建议（下一步）

1. **B.3 立即可做（小波次，无内核改动）**：将 `libchacha20poly1305.ko`、`libcurve25519.ko` 打入新 initrd 的 `ros/lib/modules/6.18.60/kernel/lib/crypto/`，按 wp12 newc 重打包流程重新生成 cpio/ITB；RAM-only boot 后按 §3.5 验收。无需动 `ros.insmodlate` 256 B 预算，无需重编 `$K`。
2. **B.1 按基线限制关闭/豁免**：补充“官方 7.26beta7/7.25.2 arm64 镜像均无 tunnel 驱动、官方内核无 0x89f1 工厂”的证据到验收台账；不实现 compat shim。若用户要求超出官方行为，另立扩展项（内核 `dev_ifsioc` 翻译 + 严格白名单 + 回退 patch + 串口兜底）。
3. **B.5/B.6 先勘察后动手**：物理连线可用于 `lan2+lan3` 的前面板/桥接/VLAN 测试，但必须先控制 BR-03 已知崩溃（`fast_path_rx_slow` RX 双重释放）与物理环路风险；建议下一波只做只读 REA（厂商 switch.ko matrix ops、net bridge/VLAN 消息），不与 B.3 同 boot 混跑。
4. **动态确认（可选）**：若主 agent 决定推进 B.1，下一诊断 boot 增加 `dev_ioctl`/`dev_ifsioc` 探针记录 `ifr_name` 与 payload 前 0x58 字节，把本报告的静态推断升级为动态证据。

---

*报告完。本报告未修改板卡、`$K`、`$W` 源码；仅写入 `$S/wp12c_companion_gaps_rea.md`。*
