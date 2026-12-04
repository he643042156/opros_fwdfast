# WP12g B.3-F2 — 官方 7.26 `NHA_SOME_DST`（厂商 nexthop attr 12）语义与 6.18 compat 补丁

- 日期：2026-12-01
- 波次：B.3-F2（#138 基线之上，F1 之后）
- 范围：服务器端 REA + 源码补丁暂存；**未构建、未上板、未 git、未改内核配置**
- 证据根：
  - `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
  - `$K = /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`（#138 构建树，F1 已在其上）
- 官方内核 REA 目标：`/home/free/xg-040g-md/fwdfast_rea/work/kernel726/Image726.elf`，sha256 `2c79f464b5857123443de79d5f8914e713441ae3d14deb6a0ffef4dc978baa86`（Linux 5.6.3 vendor 基线 + 回移；与板载 7.26beta7 对应）
- 官方用户态证据：板载 `route`（sha256 `ee7cc3ad…`）的 REA 语料 `$S/wg/rea_evidence_route/`、`$S/wg/wp12e_wg_route_rea.md`（sha256 `b8e68d55e55222046d4745027cf4359ffd24ec5dff227c3c1a0b7af91f48265b`）
- 板级证据：`$S/board12_wp12f/20_wg/`（`trace_D_ret_replay.txt` sha256 `d2bd7424…`、`G2_final.json` sha256 `1a42d913…`）
- 厂商 GPL 源：`E:\project\ipq_router\fwdfast\gpl-7.25.1-src\mikrotik-gpl-7.25.1\2025-03-19\linux-5.6.3.patch`（sha256 `fb56d073…`）及其基线树 `linux-5.6.3/`

---

## 0. 结论摘要（TL;DR）

1. **attr 12 的身份已定：RouterOS 厂商属性 `NHA_SOME_DST`，policy 类型 `NLA_U32`，载荷为 4 字节（`__be32`）的“示例目的地址”，用于无网关（device-only）nexthop 的源地址选择。** 名称与语义出自 GPL 7.25.1 补丁：UAPI 行 736366（`NHA_SOME_DST, /* an example dst address to help select source */`）、policy 行 747265（`{ .type = NLA_U32 }`）、消费行 747326-747327。
2. **官方 7.26 内核确实“消费”而非“忽略”。** 其 `RTM_NEWNEXTHOP` 处理函数（Ghidra `FUN_006ca72c`，旧 REA 记为 `rtm_to_nh_config`，实际含内联的 rtm_to_nh_config/nh_create_ipv4 代码）：
   - policy 表 `0x859af8` 第 12 项 = `0x03`（`NLA_U32`），`__nla_parse` 实参 maxtype=0xc、validate=0x1f（strict 全集）；
   - AF_INET 时把 attr-12 载荷写入 `cfg->gw` 的第 2 个 32 位字：`0x6caf5c` 取 tb[12]、`0x6caf6c` 判 AF_INET、`0x6cb43c ldr w0,[x2,#4]`、`0x6cb440 str w0,[sp,#156]`；
   - `nh_create_ipv4`（被内联）把它复制进 `fib_nh->nh_common.nhc_gw` 第 2 字：`0x6cb04c ldr w0,[sp,#156]`、`0x6cb050 str w0,[x25,#28]`（在 fib_check_nh 与 `fib_info_update_nhc_saddr` 调用之前）；
   - `fib_info_update_nhc_saddr()` @`0x6bd6a0` 在 `fib_nh_gw4 == 0` 时用该字作为 `inet_select_addr()` 的目的地址：`0x6bd6c8/0x6bd6cc` 判 gw4、`0x6bd6f4 ldr w1,[x3,#28]`；`fib_result_prefsrc()` @`0x6bd710` 内联了同一回退（`0x6bd794`）。
3. **组消息没有“成员内 attr-12”问题。** `NHA_GROUP` 的 policy 是 `NLA_BINARY`（policy 表项 2 = `0x0b`），载荷是固定 8 字节 `struct nexthop_grp` 数组，不存在成员级 nlattr 嵌套；attr-12 只是顶层 nexthop 属性。板上 `member=1` 组 `ret=0`、`member=real-id` 组 `ret=-EINVAL`，后者是**成员 id 不存在**（`nexthop_find_by_id` 语义，错误串 “Invalid nexthop id”），是单 nexthop 被拒后的后果，不是组解析失败。F2 使真实成员建立后，同一组消息即可成功，无需改组解析。
4. **F2 实现（镜像官方消费语义，非 ignore）：**
   - `net/ipv4/nexthop.c`：新增仅用于厂商形状的 policy 表 `rtm_nh_policy_new_ros`（slot 12 = `NLA_U32`，其余与 6.18 一致）+ 形状预扫描 `rtm_nh_ros_some_dst()`；仅当消息携带“非嵌套、4 字节 attr 12”时选用该表。**未全局放宽 `NL_VALIDATE_NESTED`/strict 校验**；普通 6.18 消息（含 resilient group 的嵌套 `NHA_RES_GROUP`）继续走原表。
   - `net/ipv4/nexthop.c`：AF_INET 消费进 `cfg->gw` 第 2 字；`nh_create_ipv4` 复制进 `fib_nh->nh_common.nhc_gw` 第 2 字。
   - `net/ipv4/fib_semantics.c`：`fib_info_update_nhc_saddr()` 的 `gw4 ?: nhc_gw word1` 回退（官方同函数 0x6bd6a0 的同一语义链末端）。
5. **其他属性：** 抓包集中未发现其它被静默拒绝的厂商属性（详见 §5）；本波只修有证据的 attr 12。
6. **本波无构建。** 内核配置未改、无结构体布局/导出符号变化，**预期无模块 ABI 影响**。补丁将与 PPPoE 修复一起进入下一内核波次构建。

---

## 1. attr-12 身份与编号

### 1.1 名称、类型、载荷

| 项 | 值 | 证据 |
|---|---|---|
| 厂商 UAPI 名 | `NHA_SOME_DST` | GPL 7.25.1 patch 行 736366（diff `include/uapi/linux/nexthop.h`） |
| 注释 | “an example dst address to help select source” | 同上 |
| policy 类型 | `NLA_U32`（表中字节 `0x03`） | GPL patch 行 747265；官方 7.26 policy 表 `0x859af8[12] = 03 00 00 00` |
| 载荷 | 4 字节，`__be32`，非嵌套（无 `NLA_F_NESTED`） | 板级抓包：attr 头 `0x000C0008`（len 8、type 0x0c），随后 4 字节载荷；route 侧 `FUN_0005551c:136` 调 `FUN_00054530(0xc, …)` |
| 消费条件 | `cfg->nh_family == AF_INET` | GPL patch 行 747326-327；官方反汇编 `0x6caf6c cmp w0,#2` |

板级抓包中 attr-12 载荷示例（小端字 → 网络序字节 → 地址）：

- `w3=21407936 = 0x0146A8C0` → 字节 `C0 A8 46 01` → **192.168.70.1**（eth1/lab 路径）
- `w3=16833546 = 0x0100DC0A` → 字节 `0A DC 00 01` → **10.220.0.1**（wg9 路径）

这与“帮助选择源地址”的语义吻合：官方把该示例目的地址交给 `inet_select_addr(dev, dst, scope)`，以便选中该设备上的正确源地址。

### 1.2 为什么 7.26 二进制里是 12，而 GPL 7.25.1 源码里是 11

- 基线 5.6.3 的 UAPI（GPL 树 `linux-5.6.3/include/uapi/linux/nexthop.h`）：`NHA_MASTER = 10`、`__NHA_MAX = 11`。
- GPL 7.25.1 补丁在该基线末尾添加 `NHA_SOME_DST`，因此**在 7.25.1 源码中它 = 11**。
- 官方 **7.26 内核**进一步回移了上游 `NHA_FDB`（5.7 引入）作为 11，因此 `NHA_SOME_DST` 顺延为 **12**。这由 7.26 二进制 policy 表直接证实（见 §2.1）。板上 route 发送的也正是 12。

> 结论：F2 以“数值 12 + NLA_U32 + 非嵌套 4 字节”为准，名称/语义取自 GPL 7.25.1 中的 `NHA_SOME_DST`，编号取自 7.26 二进制的 policy 表与板级抓包。二者相互闭合。

---

## 2. 官方 7.26 语义（附地址）

### 2.1 policy 表与解析调用

官方 `RTM_NEWNEXTHOP` 处理函数 @`0x6ca72c` 中：

```
__nla_parse(tb, maxtype=0xc, attrs, len, policy=0x859af8, validate=0x1f, extack)
```

policy 表 `0x859af8` 前 13 项（每项 16 字节）实测：

| idx | type 字节 | 名称 | 说明 |
|---|---|---|---|
| 0 | 0x00 | NHA_UNSPEC | — |
| 1 | 0x03 | NHA_ID | U32 |
| 2 | 0x0b | NHA_GROUP | BINARY（8 字节成员数组） |
| 3 | 0x02 | NHA_GROUP_TYPE | U16 |
| 4 | 0x06 | NHA_BLACKHOLE | FLAG |
| 5 | 0x03 | NHA_OIF | U32 |
| 6 | 0x0b | NHA_GATEWAY | BINARY |
| 7 | 0x02 | NHA_ENCAP_TYPE | U16 |
| 8 | 0x08 | NHA_ENCAP | NESTED |
| 9 | 0x06 | NHA_GROUPS | FLAG |
| 10 | 0x03 | NHA_MASTER | U32 |
| 11 | 0x06 | NHA_FDB | FLAG |
| 12 | 0x03 | **NHA_SOME_DST** | **U32** |

关键点：官方 maxtype=0xc，slot 12 是 **U32**，没有 `NHA_RES_GROUP`；官方 strict 解析（validate=0x1f）因此接受非嵌套 4 字节 attr 12。6.18 的 slot 12 是 `NHA_RES_GROUP`（`NLA_NESTED`），`NL_VALIDATE_NESTED` 对“policy=NESTED 但 attr 无 `NLA_F_NESTED`”直接返回 `-EINVAL`（`lib/nlattr.c` 的 “NLA_F_NESTED is missing”），这就是板上解析阶段 `-22` 的来源。

### 2.2 消费：写入 `cfg->gw` 第 2 字

官方反汇编（AF_INET 分支）：

| 地址 | 指令 | 语义 |
|---|---|---|
| `0x6caf5c` | `ldr x2,[sp,#320]` | 取 `tb[12]` 指针（非空才继续） |
| `0x6caf68` | `ldrb w0,[sp,#132]` | `cfg->nh_family` |
| `0x6caf6c` | `cmp w0,#0x2` | AF_INET？ |
| `0x6caf70` | `b.eq 0x6cb43c` | 是则消费 |
| `0x6cb43c` | `ldr w0,[x2,#4]` | 取 attr-12 载荷（4 字节原样） |
| `0x6cb440` | `str w0,[sp,#156]` | 写入 `cfg->gw` 第 2 个 32 位字（`gw.ipv6.in6_u.u6_addr32[1]`） |

GPL 7.25.1 源码同一逻辑（行 747326-327）：

```c
if (tb[NHA_SOME_DST] && cfg->nh_family == AF_INET) {
    cfg->gw.ipv6.in6_u.u6_addr32[1] = nla_get_be32(tb[NHA_SOME_DST]);
}
```

AF_INET6/其它 family：policy 仍接受该 U32 属性，但官方不消费（忽略）。组消息：在组分支直接结束，不会走到 §2.2 的消费路径；且组消息若额外携带 attr 12，会被 “No other attributes can be set in nexthop groups” 拒绝（FDB 组除外）。

### 2.3 传播：复制进 `fib_nh->nh_common.nhc_gw` 第 2 字

`nh_create_ipv4()` 被内联进同一函数，官方指令：

| 地址 | 指令 | 语义 |
|---|---|---|
| `0x6cb040` | `bl 0x6bcb90` | `fib_nh_init()` |
| `0x6cb04c` | `ldr w0,[sp,#156]` | 取 `cfg->gw` 第 2 字 |
| `0x6cb050` | `str w0,[x25,#28]` | 写入 `fib_nh->nh_common.nhc_gw` 第 2 字（+0x1c） |
| `0x6cb054-0x58` | `ldrb/tbnz` | `if (nhi->fdb_nh) goto out` |
| `0x6cb070` | `bl 0x6bd588` | `fib_check_nh()` |
| `0x6cb090` | `bl 0x6bd6a0` | `fib_info_update_nhc_saddr()` |

即：**先落 `nhc_gw` 第 2 字，再 check_nh，再算源地址**。GPL 补丁行 747311 为同一语句。

### 2.4 使用：无网关时作为 `inet_select_addr()` 的目的地址

`fib_info_update_nhc_saddr()` @`0x6bd6a0`（3 参：net、nhc、scope）：

| 地址 | 指令 | 语义 |
|---|---|---|
| `0x6bd6b8` | `ldr x0,[x1]` | `nhc_dev` |
| `0x6bd6bc` | `ldrb w1,[x1,#13]` | `nhc_family`；非 AF_INET 走 `inet_select_addr(dev, 0, scope)` |
| `0x6bd6c8` | `ldr w1,[x3,#24]` | `nhc_gw.ipv4`（gw4） |
| `0x6bd6cc` | `cbz w1,0x6bd6f4` | gw4==0 → 用 word1 |
| `0x6bd6f4` | `ldr w1,[x3,#28]` | `nhc_gw` 第 2 字（+0x1c）= SOME_DST |
| `0x6bd6d4/0x6bd700` | `bl 0x6af050` | `inet_select_addr(dev, dst, scope)` |

`fib_result_prefsrc()` @`0x6bd710` 内联了同一回退：`0x6bd748` 取 gw4、`0x6bd754 cbz`、`0x6bd794` 取 word1，然后 `0x6bd79c` 调 `inet_select_addr`。

GPL 补丁行 745819 原文：

```c
nh->nh_saddr = inet_select_addr(nh->fib_nh_dev,
        nh->fib_nh_gw4 ? nh->fib_nh_gw4 : nhc->nhc_gw.ipv6.in6_u.u6_addr32[1],
        scope);
```

> 因此官方语义是“**解析→存储→传播→源地址选择**”的完整消费链，而不是 validate-and-ignore。F2 必须镜像全链（R-01）。

---

## 3. 官方组（NHA_GROUP）成员路径

- policy 表项 2 = `0x0b`（`NLA_BINARY`）。载荷不是嵌套 nlattr，而是固定 8 字节记录数组：
  ```c
  struct nexthop_grp { __u32 id; __u8 weight; __u8 weight_high; __u16 resvd2; };
  ```
- 官方处理（`0x6ca72c` 函数内组分支）：
  - `(nla_len - 4) & 7 != 0` → “Invalid length for nexthop group attribute”；
  - 逐成员校验 weight≠0、resvd=0、id 不重复；
  - 逐成员按 id 在 nexthop 红黑树中查找；不存在 → “Invalid nexthop id”（`0x6cb604` 起的分支）。
- 板上组消息实测：`msglen=44 = 16(nlmsghdr)+8(nhmsg)+8(NHA_ID)+12(NHA_GROUP)`；`NHA_GROUP` len 12 = 4(头)+8(一个成员)。**消息中不存在成员级 attr，更不可能有“成员内 attr 12”。**
- `member=1`：保留 blackhole nexthop id 1 在启动时已建立（`FUN_00054bec`），故组 `ret=0`。
- `member=real-id`（如 0x10005）：该 id 的单 nexthop 消息因 attr 12 被拒而未建立，组查找失败 → `ret=-EINVAL`。这是**后果**，不是组解析问题。
- 结论：**组路径无需任何修改**；F2 让真实成员建立后，同结构组消息即应成功。官方对“组 + 顶层 attr 12”也是拒绝（组内不允许其它属性），本实现保持该行为。

---

## 4. 实现决定与改动

### 4.1 决定：镜像官方消费语义（mirror），不是 tolerate-and-ignore

依据：§2 的官方消费链完整、可观测（源地址选择），R-01 要求以官方二进制行为为准。因此：

1. 解析层接受与官方相同的形状（非嵌套 4 字节 attr 12 = U32）；
2. 把值存到官方相同的位置（`cfg->gw` 第 2 字 → `fib_nh->nh_common.nhc_gw` 第 2 字）；
3. 在官方相同的末端消费者（`fib_info_update_nhc_saddr`）使用该值。

### 4.2 改动清单（补丁 `wp12g_f2_nexthop_attr12.patch`）

| # | 文件 / 位置 | 改动 | 官方证据 |
|---|---|---|---|
| 1 | `net/ipv4/nexthop.c`，`rtm_nh_policy_new` 之后 | 新增 `rtm_nh_policy_new_ros[]`：slot 12 = `NLA_U32`，其余项与 6.18 完全一致；新增 `rtm_nh_ros_some_dst()` 形状预扫描 | policy 表 `0x859af8[12]=0x03`；parse `0x6ca72c`（maxtype 0xc、validate 0x1f）；板级 `trace_D_ret_replay` |
| 2 | 同文件 `rtm_new_nexthop()` | 仅当预扫描命中“非嵌套、4 字节 attr 12”时选用 `rtm_nh_policy_new_ros`，否则仍用 `rtm_nh_policy_new` | 同上 |
| 3 | 同文件 `rtm_to_nh_config()`（OIF 必需检查之后、gateway 解析之前） | AF_INET 时 `cfg->gw.ipv6.s6_addr32[1] = nla_get_be32(tb[NHA_RES_GROUP])` | `0x6caf5c/0x6caf68/0x6caf6c/0x6caf70/0x6cb43c/0x6cb440` |
| 4 | 同文件 `nh_create_ipv4()`（`fib_nh_init` 成功后、`fdb`/`fib_check_nh` 之前） | 复制到 `fib_nh->nh_common.nhc_gw.ipv6.s6_addr32[1]` | `0x6cb04c/0x6cb050`（后续 `0x6cb070` check_nh、`0x6cb090` saddr） |
| 5 | `net/ipv4/fib_semantics.c` `fib_info_update_nhc_saddr()` | `inet_select_addr(dev, nh->fib_nh_gw4 ?: nhc->nhc_gw.ipv6.s6_addr32[1], scope)` | 官方函数 `0x6bd6a0`；gw4==0 → `0x6bd6f4` 取 word1；`fib_result_prefsrc` `0x6bd710` 同回退 `0x6bd794`；GPL patch 行 745819 |

> 第 5 项是同一官方语义链的末端消费点。若后续评审要求把本波文件严格限定在 `nexthop.c`，该 hunk 可单独回退（解析接纳/路由建立不受影响，但 device-only nexthop 的源地址提示将变为惰性，偏离官方 `nh_saddr` 行为）。本波按 R-01“镜像官方消费”保留该项。

### 4.3 为什么不是更省事的做法

| 方案 | 否决原因 |
|---|---|
| 把 `rtm_nh_policy_new[NHA_RES_GROUP]` 全局改成 `NLA_U32` | 破坏 6.18 上游 resilient nexthop group（嵌套 `NHA_RES_GROUP`）；且改变所有用户的 ABI |
| 把 slot 12 改成 `NLA_UNSPEC` | `NL_VALIDATE_STRICT` 含 `NL_VALIDATE_UNSPEC`（BIT(2)），present 属性会被 “Unsupported attribute” 拒绝；且丢失 4 字节定长校验 |
| 整个 nexthop 消息改用 `nlmsg_parse_deprecated`（liberal） | 全局弱化校验，违反任务约束 |
| 只“接受并忽略” | 与官方消费语义不符（R-01） |
| 改官方用户态/加 bootarg 绕过 | 禁止；根因在内核 ABI |

### 4.4 兼容性/ABI

- 未改 `include/uapi/linux/nexthop.h`、未改任何结构体布局、未改导出符号、未改 `.config`。
- 新增的 `static const` policy 表与 `static bool` 辅助函数不进入 ABI。
- `fib_info_update_nhc_saddr()` 的表达式对“未携带厂商属性”的 nexthop 完全等价（word1 为 0，行为与旧式一致）。
- F1（`RTNH_F_NO_OFFLOAD(0x40)` 接纳并清位）保持不变；两补丁相互独立、可分别回退。
- **预期无模块 ABI 影响**；本波不构建。

---

## 5. 其他厂商属性枚举（仅基于捕获集）

### 5.1 捕获集内容

`$S/board12_wp12f/20_wg/` 中 route 守护进程的实际消息捕获只有 `RTM_NEWNEXTHOP`（kprobe `p:nh_req` @ `rtm_new_nexthop` + kretprobe `nh_ret`），另有 rtnl 状态 dump（`rtnl_A/B/D/E`）与结果 JSON。逐条约束核对：

| 消息 | 字段 | 6.18 policy/检查 | 结果 |
|---|---|---|---|
| 单 device nexthop | family=AF_INET，nh_flags=0x40，attrs: NHA_ID(1,U32)、attr 12(non-nested,U32)、NHA_OIF(5,U32) | F1 接纳 0x40；F2 前 attr 12 在 strict 解析阶段被 `NLA_NESTED` 校验拒绝 | F2 后全部接纳；ret 应为 0 |
| 组（占位成员） | family=AF_UNSPEC，attrs: NHA_ID(1,U32)、NHA_GROUP(2,BINARY,len12,成员 id=1) | 标准 policy 已接纳（板上 ret=0） | 无需改动 |
| 组（真实成员） | 同上，成员 id=0x10005/0x10006/0x10007/0x10008 | 成员 id 查找失败（因该单 nexthop 未建立） | F2 使成员存在后应 ret=0；非属性解析问题 |
| dump 路由/nexthop | nhid/proto/scope/metric/group 等 | 仅 dump 渲染，非请求消息 | 无异常 |

### 5.2 结论

- **未发现其它被静默拒绝的厂商属性。** 抓包集中仅 attr 12 一处触发 strict 解析拒绝；`NHA_ID`、`NHA_GROUP`、`NHA_OIF` 均为 6.18 标准属性。
- 本波**只修 attr 12**，未对其它属性做任何“预防性”放宽（符合“先证据后补丁”）。
- 证据缺口：本捕获集未截获 `RTM_NEWROUTE`/`RTM_NEWADDR` 消息体（route 的 `RTA_NH_ID/RTA_PRIORITY/RTA_TABLE/RTA_PREFSRC` 仅有 REA 源码与 dump 间接证据，均为 6.18 标准属性）。若下一板仍有异常，应在 `rtnetlink_rcv_msg` 或 `ip monitor route` 上扩展捕获后再决定。

---

## 6. 回退

- 独立回退：`cd $K && patch -p1 -R < $S/kernel/wp12g_f2_nexthop_attr12.patch`。
- 或从 #138 基线快照恢复（本波预编辑快照与哈希）：
  - `nexthop.c` 基线 sha256 `90825530db81f6f2cbdcaba9542228e4f38dd53ba8ee76a7439bdca803135c82`
  - `fib_semantics.c` 基线 sha256 `54f5ebecf97095ac60471048cada40795b5f8c5f45f0bb073ba4c2737e88ccc9`
- 回退后 F1 仍在；不影响 #138 既有行为。补丁无持久状态、无配置/用户态残留。

---

## 7. 下一板验证序列（与 PPPoE 修复同批构建）

前置：新内核（#139+，F1+F2+PPPoE）RAM-only、`write-sect=0`、单飞；串口与镜像哈希入账。

| 门 | 步骤 | 通过判据 |
|---|---|---|
| G1 | boot、18/18 模块、banner、mgmt 3/3 | 与 #138 基线一致，0 oops |
| G2 | 抓 `RTM_NEWNEXTHOP`（kprobe/kretprobe 或 iproute2 7.3.0 `ip monitor route nexthop`），复现建 wg + peer + 地址 | 单 nexthop 消息（attrs 1/12/5、nh_flags=0x40）**ret=0**；真实成员组消息 **ret=0**；保存原始 trace |
| G3 | `ip nexthop show` / `ip -d route show table all` | 真实 nexthop `id 0x300xx dev wg9`；无 blackhole；`10.220.0.0/24 … dev wg9 proto static` |
| G4 | `ip route get 10.220.0.2` | 正常返回 `dev wgN`（无 `Invalid argument`）；如输出 `src`，应与官方 hint 选择一致（10.220.0.1） |
| G5 | 容器 → 板 `ping 10.220.0.1 count=3` | 3/3，0% loss |
| G6 | ROS `/ping 10.220.0.2 count=3` | STATUS 0，3/3，0% loss |
| G7 | `/ip route print detail` | wg 前缀真实路由存在且 active；与内核一致；无 blackhole |
| G8 | 生命周期：删 peer → 删 wg 接口 → 清地址 | 路由/nexthop 全消失；`ip nexthop show` 无残留；`/export` diff 0；dmesg 0 oops；`write-sect=0` |
| G9 | 回归：ether3 peer 转发、管理面、容器清理、既有 imq/qos | 与 #138 逐项一致；0 新 WARN/Oops |

任一门失败：保留现场（trace/`ip nexthop show`/`ip route show`/dmesg），按证据再决策；不得改官方用户态或加 bootarg 绕过。

---

## 8. 自检与交付

- **补丁可应用/可回退（已在服务器验证）**
  - `patch -p1 --dry-run` 对 #138 基线副本：两文件均 `checking file` 通过；
  - 实打后与当前 `$K` 编辑结果逐字节一致（`cmp` 通过）；
  - 在 F2 状态 `patch -p1 -R --dry-run`：两文件均通过（反向干净）；
  - 补丁未包含任何绝对路径/临时目录标签，使用 `a/`、`b/` 标签，`-p1` 适用。
- **工作树状态**：`$K` 仅 `net/ipv4/nexthop.c`、`net/ipv4/fib_semantics.c` 两个文件被修改，补丁已应用、无半完成状态；`.config`、UAPI 头、其它源码未动；无构建产物。
- **未构建**（按简报）；语法/宏已对照 6.18 树核实：`nla_get_be32()`、`nla_for_each_attr()`、`nla_len()/nla_type()`、`s6_addr32`、`NLA_POLICY_MAX`、`NHA_HW_STATS_ENABLE` 均存在且用法与树内其它代码一致。
- **未上板、未 git**；未修改 `$S/ppp`、`$S/wg` 下任何 REA 文档。
- **交付物哈希**：见 `$S/kernel/SHA256SUMS.wp12g_f2`（含 patch、本笔记、`$K` 编辑后两文件、官方 REA 目标镜像；`sha256sum -c` 自校验）。
- **已知限制**：本波不编译，实际编译告警/错误需下一内核波次确认；`fib_semantics.c` 末端消费 hunk 的文件范围见 §4.2 注记。
- **补丁哈希**：`wp12g_f2_nexthop_attr12.patch` = `fdc22dff5e1fee6894996a0ff496b108f584288017e6c11e6cfdefa4c81dbafe`（生成后；若本笔记写入后补丁未再变动，此值即最终值，并以 SHA256SUMS 为准）。
- **$K 编辑后哈希**：
  - `nexthop.c` = `7595e90e91b6a4edf54bcaf54cc2a54ca26afea9fcb0807c141578c9e76d3c8c`
  - `fib_semantics.c` = `d2f60ee7e51c088b476e02b0c14d7387364a41afca316fd74ffc35f6f4f1e9cf`

---

## 9. 一页证据索引

| 主题 | 地址/路径 |
|---|---|
| 官方 policy 表 | Image726.elf `0x859af8`（13×16B；[11]=0x06 NHA_FDB，[12]=0x03 NHA_SOME_DST） |
| 官方解析调用 | `0x6ca72c`：`__nla_parse(… maxtype=0xc … policy=0x859af8 … validate=0x1f …)` |
| attr-12 消费 | `0x6caf5c/0x6caf68/0x6caf6c/0x6caf70/0x6cb43c/0x6cb440` |
| 传播到 fib_nh | `0x6cb04c/0x6cb050`（后接 `0x6cb070` fib_check_nh、`0x6cb090` fib_info_update_nhc_saddr） |
| saddr 消费 | `0x6bd6a0`（`0x6bd6c8/0x6bd6cc/0x6bd6f4`）、`0x6bd710`（`0x6bd748/0x6bd754/0x6bd794`） |
| 组解析 | policy slot 2 = 0x0b NLA_BINARY；`0x6ca72c` 组分支（长度/权重/重复 id 校验；`0x6cb604` 起成员查找，“Invalid nexthop id”） |
| 厂商 UAPI/语义 | GPL 7.25.1 patch 行 736366 / 747265 / 747311 / 747326-327 / 745819 |
| 板级拒绝证据 | `$S/board12_wp12f/20_wg/trace_D_ret_replay.txt`、`G2_final.json` |
| 前置根因（F1） | `$S/wg/wp12e_wg_route_rea.md` §5.1；`$K/net/ipv4/nexthop.c` RTNH_F_NO_OFFLOAD |
