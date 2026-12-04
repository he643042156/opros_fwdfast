# wp12at — 桥 VLAN 硬件卸载全链路审计（EN7581 / 冻结 switch.ko + en7581_fp）

- 日期：2026-12-03
- 性质：只读审计（不改任何既有文件、不上板、不构建）
- 依据：6.18.60-realdev 内核**源码**（net/bridge、net/switchdev、include/net/switchdev.h、drivers/net/dsa/mt7530.c）+ 官方二进制 **REA** 反编译（switch.ko、bridge2、alder_eth.ko、mtk_eth.ko）+ 既有板级证据（Boot #5/#6/#12）
- 方法合规：**凡二进制结论均以 REA 为主证据**，逐条给出函数地址与 REA 伪代码语料路径；objdump/readelf 仅作交叉核对并显式标注。本次审计开始时 REA CLI 在系统 node v18 下不可用（`ERR_IMPORT_ASSERTION_TYPE_MISSING`），已用项目自带 `tools/node`（v26.13.1）+ `GHIDRA_INSTALL_DIR=tools/ghidra_tmp/ghidra_12.2_PUBLIC` + `JAVA_HOME=tools/jdk25` 恢复，并据此复核了全部关键二进制结论。

---

## §0 三问直答（结论先行）

### 7a. 桥 VLAN 卸载路径今天是否到达 en7581_fp？

**否。** 两处**冻结核心**的拒绝，任一处都足以阻断：

1. `vlan-filtering=yes` → `SWITCHDEV_ATTR_ID_BRIDGE_VLAN_FILTERING` → 冻结核心 `switch_switchdev_attr_set()` 只接受 `SWITCHDEV_ATTR_ID_PORT_MROUTER`，其余一律 `-EOPNOTSUPP`（`switch/switch_dev.c:354`；vendor 对应函数 `0x100ab0`，REA 语料 `.../net__switch/functions/0x100ab0.c`）。
2. `bridge vlan add vid=100 dev=lan2` → `SWITCHDEV_OBJ_ID_PORT_VLAN` → 冻结核心 `switch_port_obj_add()/switch_port_obj_del()` 只接受 `PORT_MDB(2)/HOST_MDB(3)`，`PORT_VLAN(1)` 一律 `-EOPNOTSUPP`（`switch/switch_dev.c:393-395`、`:415-417`；vendor 对应 `0x1027a0/0x102748`，REA 语料 `0x1027a0.c`、`0x102748.c`）。

桥侧对 `-EOPNOTSUPP` 是**静默容忍**的：`br_vlan_filter_toggle()` 带 `SWITCHDEV_F_SKIP_EOPNOTSUPP`（`net/bridge/br_vlan.c:952`），`__vlan_vid_add()` 在 `-EOPNOTSUPP` 时回退 `vlan_vid_add()` 软件 8021q 过滤（`net/bridge/br_vlan.c:129-137`）。所以用户看到的是"配置成功"，实际 VLAN 过滤完全在软件里做，**VTU/PCR/PPBV1 一个寄存器都不会被这条路径写**。

板级证据与之一致：Boot #6（board11）G5 实测 `vlan-filtering=yes` 只打印 `TODO: implement en7581_gsw_port_set_vlan_opts`，VTU/PCR/PPBV1 不变（`board11_wp12e/50_vtu/result.json`、`wp12_board11_wp12e_report.md:31`）。

### 7b. 断点在哪一侧？是否需要 S-1？

- **主断点在冻结核心 → 需要 S-1。** 具体是 `switch_dev.c:354`（attr）与 `switch_dev.c:393/415`（obj）两处白名单。冻结模块按项目纪律不得直接改，必须走 S-1 扩展流程。
- **次断点在自家后端 → 不需要 S-1。** 即使把核心白名单放开，当前 `en7581_gsw_port_set_vlan_opts()` 仍是**只打印的桩**（`en7581_fp/en7581_gsw.c:1730-1745`），且 `st->frame_types` 从未被赋值、`st->vlan_filtering` 从未被置真（全树 grep 只有读、无写）。这部分可以按常规后端返工（REA→源码→QEMU→上板）修。
- 另有一处"没接线"而非"拒绝"：`switchdev_bridge_port_offload()/BRPORT_REPLAY` 的 VLAN 重放通道（`net/bridge/br_switchdev.c:493-530, 827-846`）从未被 switch.ko 调用——vendor 与我们的核心都不调用它（vendor switch.ko 的 UND 符号里根本没有 `switchdev_bridge_port_offload`，REA 侧 `readelf` 交叉核对）。这一条同样属于冻结核心侧（S-1），但对**桥 VLAN add 的常规路径不是必需**（attr/obj notifier 足够）。

### 7c. 接通它算官方奇偶，还是超 parity？

**按"对齐官方二进制"的治理口径：属于超 parity（beyond-parity）偏离，不建议为 parity 目标去做。** 理由：

- 官方 MikroTik 文档确实写"MT7621/MT7531/EN7523 … 自 v7.1 起支持桥 HW vlan-filtering"，但：
  1. 文档列的是 **EN7523**，本板是 **EN7581**（用户确认）；文档没有点名 EN7581。
  2. 我们手上必须对齐的官方二进制是 **5.6.3 基线 switch.ko**（sha256 `f933371f…`）。REA 反编译确认它的 `switch_switchdev_attr_set`（`0x100ab0`）与 `switch_port_obj_add/del`（`0x1027a0/0x102748`）**同样拒绝** `BRIDGE_VLAN_FILTERING` 与 `PORT_VLAN`——与冻结核心行为逐位一致。也就是说，**这个二进制本身就没有内核 bridge-switchdev VLAN 路径**。
  3. 官方在本平台的 VLAN 编程实际走的是**用户态 `/nova/bin/bridge2` 直接下发私有 ioctl `0x89FE sub 4/5/6`**：Boot #12 的 kprobe 归因证明所有 `en7581_gsw_port_add_vlan/del_vlan/set_vlan_opts` 调用的 `comm` 都是 `bridge2`，栈为 `switch_port_ioctl → switch_port_siocdevprivate → dev_ifsioc → dev_ioctl → sock_ioctl → compat_sock_ioctl`（`board12_wp12f/wp12_board12_wp12f_report.md:24,31`；`50_h1/events_parsed.json`）。这就是本二进制的"官方设计"。
- 因此：**把 Linux bridge 的 switchdev VLAN 路径接进 switch.ko，是对齐"更新的文档/更新的 RouterOS 实现"，而不是对齐我们手上的官方二进制**。按冻结模块治理规则与"官方二进制行为为准"的总原则，它应登记为**豁免/超 parity 特性**，而不是 parity 缺口。

> 一句话：桥 VLAN **能力**（数据面）官方有，但**实现路径**是 userspace bridge2 + 私有 ioctl；内核 bridge switchdev 路径在本二进制里本就不存在。今天它"不通"是 parity，不是缺陷。

---

## §1 桥侧通知链（6.18 源码，逐行）

### 1.1 `vlan-filtering=yes` 发出什么

`net/bridge/br_vlan.c:946-976`：

```c
int br_vlan_filter_toggle(struct net_bridge *br, unsigned long val, ...)
{
    struct switchdev_attr attr = {
        .orig_dev = br->dev,
        .id = SWITCHDEV_ATTR_ID_BRIDGE_VLAN_FILTERING,   /* :951 */
        .flags = SWITCHDEV_F_SKIP_EOPNOTSUPP,            /* :952 */
        .u.vlan_filtering = val,                         /* :953 */
    };
    ...
    br_opt_toggle(br, BROPT_VLAN_ENABLED, !!val);        /* :960 */
    err = switchdev_port_attr_set(br->dev, &attr, extack);/* :962 */
    if (err && err != -EOPNOTSUPP) { ...回滚... }         /* :963-966 */
```

- 事件类型：`SWITCHDEV_PORT_ATTR_SET`（不是单独的 `SWITCHDEV_BRIDGE_VLAN_FILTERING` 事件；6.18 的 `enum switchdev_notifier_type` 里没有后者，见 `include/net/switchdev.h:212-233`）。
- attr id：`SWITCHDEV_ATTR_ID_BRIDGE_VLAN_FILTERING`（枚举第 7 项，`include/net/switchdev.h:27`）。
- payload：`attr.u.vlan_filtering`（bool，`include/net/switchdev.h:63`）。
- 发出点：**bridge master 设备** `br->dev`。

此外 **每个端口入桥**时也会发一次同样的 attr：`nbp_vlan_init()`（`net/bridge/br_vlan.c:1311-1324`），`orig_dev = p->br->dev`、`switchdev_port_attr_set(p->dev, &attr, ...)`。这一步很重要——它意味着**每次 `bridge port add` 都会给核心一次机会**接受 vlan_filtering 属性。

### 1.2 核心分发（6.18 源码）

`net/switchdev/switchdev.c`：

- `switchdev_port_attr_set()`（`:197-206`）：`SWITCHDEV_F_DEFER` 走延迟队列，否则 `switchdev_port_attr_set_now()`。
- `switchdev_port_attr_notify()`（`:131-156`）：
  ```c
  rc = call_switchdev_blocking_notifiers(nt, dev, &attr_info.info, extack);
  err = notifier_to_errno(rc);
  if (err) { WARN_ON(!attr_info.handled); return err; }
  if (!attr_info.handled) return -EOPNOTSUPP;   /* :153 */
  ```
  关键：**notifier 返回 NOTIFY_OK 但没把 `handled` 置 true，最终仍是 `-EOPNOTSUPP`**。
- `call_switchdev_blocking_notifiers()` 用 `raw_notifier_call_chain(&switchdev_blocking_notif_chain, ...)`。

### 1.3 `switchdev_handle_port_attr_set()` 的"吞 -EOPNOTSUPP"

`net/switchdev/switchdev.c:934-991`：
- `check_cb(dev)` 为真 → 调 `set_cb`；`err != -EOPNOTSUPP` 才置 `handled = true`。
- 否则遍历 lower devs 递归；bridge master 被 `if (netif_is_bridge_master(lower_dev)) continue;` 跳过。
- 外层 `switchdev_handle_port_attr_set()`（`:976-991`）最后 `if (err == -EOPNOTSUPP) err = 0;`。

所以冻结核心的 `switch_switchdev_blk_event` 看到的是 `err == 0` → 返回 `NOTIFY_OK`；但 `handled` 仍是 false → 上层得到 `-EOPNOTSUPP` → `br_vlan_filter_toggle` 用 `SWITCHDEV_F_SKIP_EOPNOTSUPP` 吞掉。**这就是板上"配置成功但硬件无动作"的精确机制。**

---

## §2 冻结核心的处理（源码 + REA 双证）

### 2.1 `switch_switchdev_blk_event`（`switch/switch_dev.c:600-643`）

按 6.18 事件号分发（`include/net/switchdev.h:212-233`：`PORT_OBJ_ADD=6`、`PORT_OBJ_DEL=7`、`PORT_ATTR_SET=8`）：

| 事件 | 调用 | 结果 |
|---|---|---|
| `SWITCHDEV_PORT_OBJ_ADD` (6) | `switchdev_handle_port_obj_add(info->info.dev, info, switch_netdevice_is_port, switch_port_obj_add)` (`:610-614`) | 见 §2.2 |
| `SWITCHDEV_PORT_OBJ_DEL` (7) | `switchdev_handle_port_obj_del(..., switch_netdevice_is_port, switch_port_obj_del)` (`:618-622`) | 见 §2.2 |
| `SWITCHDEV_PORT_ATTR_SET` (8) | `switchdev_handle_port_attr_set(..., switch_netdevice_dev_check, switch_switchdev_attr_set)` (`:626-630`) | 见 §2.3 |

其他事件 → `NOTIFY_DONE`（`:632-633`）。

REA 复核：vendor `switch_switchdev_blk_event` @ `0x101150`（语料 `.../net__switch/functions/0x101150.c`）伪代码为 `if (param_2 == 8) ... switchdev_handle_port_attr_set(...); else if (param_2 == 6) ... switchdev_handle_port_obj_add(...); else if (param_2 == 7) ... switchdev_handle_port_obj_del(...)`，与冻结源码一致（**REA-verified**；objdump 仅作交叉核对）。

### 2.2 `switch_port_obj_add/del`（`switch/switch_dev.c:384-424`）

```c
if (!obj || (obj->id != SWITCHDEV_OBJ_ID_PORT_MDB &&
             obj->id != SWITCHDEV_OBJ_ID_HOST_MDB))
        return -EOPNOTSUPP;                    /* :393-395 / :415-417 */
```

- 接受：`SWITCHDEV_OBJ_ID_PORT_MDB`(2)、`SWITCHDEV_OBJ_ID_HOST_MDB`(3)。
- 拒绝：`SWITCHDEV_OBJ_ID_PORT_VLAN`(1)、`MRP`(4..10)。
- 注释明说"Only PORT_MDB/HOST_MDB objects are accepted; everything else yields -EOPNOTSUPP"（`:377-383`）。

REA 复核：vendor `switch_port_obj_add` @ `0x1027a0`（语料 `0x1027a0.c`）伪代码 `if (1 < *(int *)(param_2 + 8) - 2U) return 0xffffffa1;`（id ∉ {2,3} → -95）；`switch_port_obj_del` @ `0x102748`（语料 `0x102748.c`）同式。**REA-verified**（objdump 交叉核对的反汇编为 `sub w3,w3,#2; cmp w3,#1; b.ls`）。

### 2.3 `switch_switchdev_attr_set`（`switch/switch_dev.c:343-380`）

```c
if (!attr || attr->id != SWITCHDEV_ATTR_ID_PORT_MROUTER)
        return -EOPNOTSUPP;    /* :354，注释标注 vendor 0xffffffa1 */
```
- 接受：**仅** `SWITCHDEV_ATTR_ID_PORT_MROUTER`。
- 拒绝：`BRIDGE_VLAN_FILTERING`、`BRIDGE_VLAN_PROTOCOL`、`BRIDGE_AGEING_TIME`、`PORT_STP_STATE`、`PORT_BRIDGE_FLAGS` 等全部。
- bridge master 分支：对每个已注册 mac 调 `switch_mdb_attr_update(mac, NULL, attr->u.mrouter)`（`:357-364`）；端口分支要求 `SWITCH_IFF_PORT`（`:366-369`）。

REA 复核：vendor `switch_switchdev_attr_set` @ `0x100ab0`（语料 `0x100ab0.c`）：`if ((*(int *)(param_3 + 8) - 4U & 0xfffffffb) != 0) return 0xffffffa1;` 即接受 attr id ∈ {4,5}（5.6.3 枚举里为 `PORT_MROUTER` 与 `BRIDGE_AGEING_TIME`）。**5.6.3 的 `BRIDGE_VLAN_FILTERING` 是 6，必然 -95。** 冻结源码把接受集收窄为仅 `PORT_MROUTER`（6.18 枚举值 5），语义上与 vendor 对 VLAN_FILTERING 的拒绝**一致**；差异只在 `BRIDGE_AGEING_TIME` 被顺带拒绝（与本审计无关，但如实记录）。**REA-verified**。

### 2.4 对象/属性校验回调

- `switch_netdevice_dev_check()`（`:579-583`）：`SWITCH_IFF_PORT` **或** `netif_is_bridge_master`。用于 attr 路径，使 bridge master 的 mrouter 事件能命中（注释 `:571-578`）。
- `switch_netdevice_is_port()`（`:586-589`）：**仅** `SWITCH_IFF_PORT`。用于 obj 路径。
- `SWITCH_IFF_PORT = 0x80000000`（`switch_dev.c:54`），由端口构造器设置（vendor 私有 netdev 标志位；冻结源码的端口构造器 `switch_port.c:2640` 只写 `IFF_NO_QUEUE | IFF_TX_SKB_NO_LINEAR`，0x80000000 由核心别处补——见 §8 U3）。

### 2.5 注册

`switch/switch_core.c:793-808`：`switch_pre_start()` 里同时注册 `register_switchdev_notifier(&mac->switchdev_nb)`（`switch_switchdev_event`）与 `register_switchdev_blocking_notifier(&mac->blk_nb)`（`switch_switchdev_blk_event`）。
REA 复核：vendor `switch_pre_start` @ `0x100f88`（语料 `0x100f88.c`）在 `alloc_workqueue("%s_ordered",...)` 后依次注册两个 notifier，逐行一致。**REA-verified**。

---

## §3 VLAN 对象路径（`bridge vlan add`）

### 3.1 桥侧构造对象

`net/bridge/br_switchdev.c:223-235`：
```c
int br_switchdev_port_vlan_add(struct net_device *dev, u16 vid, u16 flags,
                               bool changed, struct netlink_ext_ack *extack)
{
    struct switchdev_obj_port_vlan v = {
        .obj.orig_dev = dev,
        .obj.id = SWITCHDEV_OBJ_ID_PORT_VLAN,   /* :228 */
        .flags = flags,
        .vid = vid,
        .changed = changed,
    };
    return switchdev_port_obj_add(dev, &v.obj, extack);
}
```
删除：`:237-245`（`br_switchdev_port_vlan_del`，只带 `vid`）。

调用点（6.18）：
- 端口 VLAN 新增：`__vlan_vid_add()` `net/bridge/br_vlan.c:132`；
- 端口 VLAN 删除：`__vlan_vid_del()` `br_vlan.c:172`；
- 已有 VLAN 的 flags 变更：`nbp_vlan_add()` `br_vlan.c:343`；
- 桥 master 自身 VLAN：`br_vlan_add_existing()` `br_vlan.c:795`、`br_vlan_add()` 里 `br_switchdev_port_vlan_add(br->dev, ...)`、删除 `br_vlan.c:823`；
- 无 `vid` 的 802.1Q 添加回退：`__vlan_vid_add` `-EOPNOTSUPP` → `vlan_vid_add()`（`br_vlan.c:132-134`）。

### 3.2 下发与核心拒绝

`switchdev_port_obj_add()`（`net/switchdev/switchdev.c:372-382`）→ `switchdev_port_obj_notify()`（`:223-245`）→ `call_switchdev_blocking_notifiers(SWITCHDEV_PORT_OBJ_ADD, ...)` → 冻结核心 `switch_switchdev_blk_event` case 6 → `switchdev_handle_port_obj_add(..., switch_netdevice_is_port, switch_port_obj_add)`。

`__switchdev_handle_port_obj_add()`（`net/switchdev/switchdev.c:710-780`）：
- `check_cb(dev)`（这里等价于 `netif_is_switch_port`）为真 → `add_cb` = `switch_port_obj_add` → **`-EOPNOTSUPP`**（id=1）。
- `err != -EOPNOTSUPP` 才 `handled = true`；此处不置。
- 外层 `switchdev_handle_port_obj_add()` 把 `-EOPNOTSUPP` 吞成 0（`:795-798`）。
- `switchdev_port_obj_notify()` 见 `handled == false` → 返回 `-EOPNOTSUPP`。

→ **PORT_VLAN 对象从未到达任何 `switch_type` 槽位**。`+0xb8 port_add_vlan` / `+0xc0 port_del_vlan` / `+0xc8 port_set_vlan_opts`（`switch/switch.h:333-338`；偏移断言 `switch_abi_check.c:51-53`）在**桥 VLAN 路径上完全不可达**。

### 3.3 那些槽位实际从哪里被调用

唯一可达链是 **私有 ioctl `SIOCDEVPRIVATE 0x89FE sub 4/5/6`**（`switch/switch_port.c:1824-1863`，端口 netdev 路径；`:2127-2152` 是 master 路径，显式传 `NULL` port）：

```c
case 4:  for (vid = start; vid <= end; vid++)
             type->port_add_vlan(mac, port, vid, arg >> 24);   /* :1833-1841 */
case 5:  ... type->port_del_vlan(mac, port, vid);             /* :1843-1850 */
case 6:  port->opts = ...; type->port_set_vlan_opts(port, arg & 3); /* :1854-1863 */
```

REA 复核：vendor `switch_port_ioctl` @ `0x106800`（语料 `.../net__switch/functions/0x106800.c`）与 `switch_ioctl` @ `0x107240`（语料 `0x107240.c`）中 `type+0xb8/0xc0` 的循环调用形态与源码一致。**REA-verified**。

这条链的调用者已用 kprobe 归因为**官方用户态 bridge2**（Boot #12，见 §6.3）。

### 3.4 另一条被误认为"VLAN 对象路径"的通道

- `BRPORT_REPLAY` / `switchdev_bridge_port_offload` 的 VLAN 重放：`net/bridge/br_switchdev.c:493-530`（`br_switchdev_vlan_replay_group()` 也构造 `SWITCHDEV_OBJ_ID_PORT_VLAN`，`:476`），入口 `net/bridge/br.c:249-256`（`SWITCHDEV_BRPORT_REPLAY`），由 `net/switchdev/switchdev.c:1050-1061` 的 `switchdev_bridge_port_replay()` 触发。
- **但没有任何代码调用 `switchdev_bridge_port_offload()`**：6.18 全树只有 DSA（`net/dsa/port.c:518`）和 ti/cpsw、dpaa2、rocker、mlxsw 等驱动调用；`switch.ko` 既不调用也没有该 UND 符号（vendor switch.ko 的 UND 仅 `switchdev_handle_port_attr_set/obj_add/obj_del` 与 `register/unregister_switchdev[_blocking]_notifier`，REA 侧 `readelf` 交叉核对）。
- 结论：重放通道在本平台是**死路径**，不能补上 VLAN。

---

## §4 PVID / untagged / tagged 的实际语义

### 4.1 用户态到底发了什么

Boot #12 的 kprobe（`board12_wp12f/50_h1/events_parsed.json` + `event_counts.json`）记录到 bridge2 的实际调用序列（节选）：

| 事件 | vid | flags | 解读 |
|---|---|---|---|
| `h1_add` | `0x1` | `0x6` | VID 1，`PVID(0x2)|UNTAGGED(0x4)` |
| `h1_add` | `0x1` | `0x4` | VID 1，仅 UNTAGGED |
| `h1_add` | `0xfff` | `0xe` | VID 4095 哨兵，`PVID|UNTAGGED|FORCE` |
| `h1_add` | `0x64` | `0x0` | VID 100，tagged（无 PVID/UNTAGGED） |
| `h1_del` | `0x64`、`0x1` | — | 删除 |
| `h1_opts` | — | `0x0` | `port_set_vlan_opts(port, 0)` |
| `h1_setopts` | — | — | `port_set_opts()`（学习/flood 位） |

即：**`bridge vlan add vid=100 tagged dev=lan2` 到内核时是 `flags=0`（BRIDGE_VLAN_INFO 无 PVID/UNTAGGED 位）**，PVID/UNTAGGED 只出现在 VID 1（默认 PVID）上。这与桥源码 `br_vlan_flags()` 的语义一致（`BRIDGE_VLAN_INFO_PVID=1<<1`、`UNTAGGED=1<<2`，`include/uapi/linux/if_bridge.h:130-136`）。

### 4.2 当前后端怎么处理（`en7581_fp/en7581_gsw.c`）

`en7581_gsw_port_add_vlan()`（`:1612-1685`）：

| 输入 | 行为 |
|---|---|
| `vid == 1` | **直接 return 0**（不编程 VTU，注释引 alder `0x110a3c`、`wp12e_vtu_rea.md §6.2.1`）`:1629-1631` |
| `vid == 0` 且带 PVID | 清 `st->pvid`；`st->vlan_filtering` 为真才写 PPBV1；写 PVC ACC_FRM `:1640-1653` |
| `vid > 1`，非 PVID | 打印 UNTAGGED/FORCE 诊断后 **return 0**（不编程）`:1662-1672` |
| `vid > 1`，PVID | `gsw_vlan_update(vid, id, egress, add)`；`st->pvid = vid`；`vlan_filtering` 为真才写 PPBV1；写 PVC ACC_FRM `:1674-1683` |

`en7581_gsw_port_del_vlan()`（`:1687-1728`）：从成员掩码清端口位；若删除的正是 `st->pvid` 则复位 `pvid=0` 并（仅在 `vlan_filtering` 下）写 PVC/PPBV1。

`en7581_gsw_port_set_vlan_opts()`（`:1730-1745`）：**只 `pr_info("TODO: implement %s", __func__)` 然后 return 0**，不碰 PCR/PVC/PPBV1。

`gsw_vlan_update()`（`:600-643`）：读 VTU（VTCR/VAWD1/VAWD2），add 时 `members |= BIT(port)`、`v1 = IVL_MAC|VTAG_EN|PORT_MEM|FID(BRIDGED)|VALID`、按 untagged/tagged 写 `ETAG_CTRL_P`；del 时清位，最后一名成员删除则整条 invalidate。

### 4.3 与官方 alder/hk 对照

REA 反编译 `alder_eth.ko`（sha256 `9ce5de7a…`）：

- `ppe_ops_port_add_vlan` @ `0x110a3c`（语料 `lib__modules__5.6.3__drivers__net__alder_eth/functions/0x110a3c.c`）：`VID 1` 直接跳过；非 PVID 只打印 `SW_VLAN_UNTAGGED/FORCE/PVID, WHAT TO DO?`；只有 PVID 位（`flags & 2`）才写 VTU（寄存器偏移 `(idx+0x2100)*0x10` 与 `+0x6000` 区）。
- `ppe_ops_port_set_vlan_opts` @ `0x1106d0`（语料 `.../alder_eth/functions/0x1106d0.c`）：**整函数只有一句 `printk("ppe_ops_port_set_vlan_opts")` 就返回**。
- `hk_eth.ko` 的 `hk_ppe_port_set_vlan_opts` @ `0x9030`、`hk_ppe_port_add_vlan` @ `0x9550` 同构（REA 语料 `hk_eth/functions/` + objdump 交叉核对）。

**结论（REA-verified）**：官方 alder/hk 后端本来就**不实现** `set_vlan_opts`，也**不因 tagged VLAN 编程 VTU**；VLAN 过滤在官方设计里由用户态 bridge2 完成。我们当前后端与官方语义一致，**不是 bug**。真实差异只有一个：官方 alder 在 PVID add 时把 PVID 写进 VTU 以及端口寄存器（`0x2100` 区），而我们的 PVID 写 VTU 但 PPBV1 被 `st->vlan_filtering` 门控而**永远不写**——见 §5。

### 4.4 板级实测对照（重要历史辨析）

- **Boot #5（board9/board10，wp12d）**：VTU 出现 `VID 1 members=0x44`、`VID 100 members=0x44`、`VAWD2=0x2020`，`vlan-filtering=yes` 后 `PPBV1=0x00010001`。当时的后端起效（add_vlan 无条件写 VTU，且 `set_vlan_opts` 会调 `gsw_port_pvid_program`），kprobe 尚未做，因此曾被误判为"net 以内核路径下发"。Boot #12 归因后确认：这是**用户态 bridge2 走 0x89FE** 写的，与内核 bridge switchdev 无关（`board12_wp12f/wp12_board12_wp12f_report.md:31`）。
- **Boot #6（board11，wp12e）**：按 alder 语义改后，`vlan-filtering=yes` 只有 TODO 打印，VTU/PCR/PPBV1 不变；`bridge vlan add 100/200` 静默不编程（`board11_wp12e/50_vtu/result.json`、报告 `:31`）。
- **当前树（wp12q1 候选）**：`set_vlan_opts` 仍是桩，`add_vlan` 仍只对 PVID 编程，`vid==1` 跳过。即 Boot #6 的语义。

---

## §5 `vlan_filtering` 标志的真实归属

**它不在 `struct switch_mac`、不在 `struct switch_port`（核心 ABI 头 `switch/switch.h` 里没有这个成员），只在后端私有结构里**：

- `en7581_fp/en7581_gsw.h:195`：`bool vlan_filtering;`，属于 `struct en7581_gsw_port_state`（`:191-198`）。
- 使用时全在 `en7581_gsw.c`：`:1646`、`:1677`、`:1719`（以及 wp12q1 副本 `:1775/:1806/:1848`）。
- **全树没有任何一处给它赋值**（`grep -rn "vlan_filtering" en7581_fp/ switch/` 结果只有读与声明；唯一历史赋值在 2026-11-30 的旧版 `handoff/20261130_0214/kmod/en7581_fp/en7581_gsw.c:1502/1511`，2026-12-02 的 `wp12v` 返工把它连同真实现一起删成了桩）。

所以旧结论"**PPBV1 只在 `st->vlan_filtering` 为真时编程，而该标志永远不为真，因为官方 `set_vlan_opts` 是桩**"——**在当前树上是成立的事实**，但需要补两句限定：

1. `vlan_filtering` 是**我们后端私有的软件镜像位**，核心从不设置它，也从不读它；核心侧根本没有这个概念。
2. 即使有人把 `set_vlan_opts` 写实，**核心也不会调用它**（§2/§3 的拒绝链），除非先做 S-1。
3. 该标志为假**不是偏离官方**：官方 alder/hk 的 `set_vlan_opts` 同样是桩（§4.3 REA 证据），官方也不存在"vlan_filtering=true"的状态。

对 `PPBV1` 的实际影响（当前后端）：
- 启动/端口 up 时 `gsw_port_pvid_program()`（`:715-723`）用 `st->pvid`（初始 0）写 PPBV1 → `0x00010000`。
- `add_vlan` 的 PVID 分支因 `st->vlan_filtering == false` **不写 PPBV1**；`set_vlan_opts` 是桩也不写。
- 因此**当前后端在运行期从不更新 PPBV1**（Boot #6 G5 实测 "PPBV1 不变" 与此吻合）。
- 官方 alder 是否在 PVID add 时写 PPBV1：REA 伪代码中 `0x110a3c` 未见明显 PPBV1 写（它写的是 `(idx+0x2100)*0x10` 与 `+0x6000` 区），但两者地址空间不同（alder 是 PPE 寄存器窗口，不是 MT7530 GSW 窗口），**不能直接类比**。这一点列入 §8 U2。

---

## §6 官方二进制证据（REA 为主）

### 6.1 样本与哈希

| 文件 | sha256 | 用途 |
|---|---|---|
| `work/rootfs/lib/modules/5.6.3/drivers/net/switch.ko` | `f933371fb3167aefde9a4c4e0c5b2c35e548ac601c44d26b856f6cc0e45e7054` | 官方 5.6.3 switch 核心（= `work/switch_abi_20261126/sw/switch.ko`，逐字节相同） |
| `work/rootfs/lib/modules/5.6.3/net/bridge/bridge2.ko` | `e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7` | 官方内核 bridge2 |
| `work/rootfs/nova/bin/bridge2` | `38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0` | 官方用户态 VLAN 下发者 |
| `work/rootfs/lib/modules/5.6.3/drivers/net/alder_eth.ko` | `9ce5de7adfa389c36573a41657ff688e79152a596c0688e4ee85a579beaa36b8` | 官方 alder 后端（对照语义） |
| `work/rootfs/lib/modules/5.6.3/drivers/net/mtk_eth.ko` | `f33942d5feb9e203821fabe83184f5b33ca20909589c06a243e1e521d9912a98` | 官方 MTK 以太网客户端（switch.ko 的客户） |

REA 语料路径（均为 `rea decompile_all` 产物，Ghidra 12.2，profile digest `79602b89…`）：
`work/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/`、
`.../net__bridge__bridge2/functions/`、
`.../drivers__net__alder_eth/functions/`、
`.../drivers__net__mtk_eth/functions/`、
`work/pseudocode_user/nova__bin__bridge2/functions/`。

### 6.2 vendor switch.ko 对桥 VLAN 的态度（决定性）

| 函数 | vendor 地址 | REA 语料 | 行为 |
|---|---|---|---|
| `switch_switchdev_attr_set` | `0x100ab0` | `.../net__switch/functions/0x100ab0.c` | `(id-4) & ~4 != 0 → -95`；**只接受 id 4/5**（5.6.3：MROUTER/AGEING_TIME），`BRIDGE_VLAN_FILTERING(6)` **拒绝** |
| `switch_port_obj_add` | `0x1027a0` | `.../0x1027a0.c` | `(id-2) > 1 → -95`；**只接受 2/3**（PORT_MDB/HOST_MDB），`PORT_VLAN(1)` **拒绝** |
| `switch_port_obj_del` | `0x102748` | `.../0x102748.c` | 同上 |
| `switch_switchdev_event` | `0x104290` | `.../0x104290.c` | 只处理 `event ∈ {3,4}`（FDB_ADD/DEL_TO_DEVICE），add 需 `flags & 3` |
| `switch_switchdev_blk_event` | `0x101150` | `.../0x101150.c` | 只分发 6/7/8 三个事件 |
| `switch_pre_start` | `0x100f88` | `.../0x100f88.c` | 注册两个 switchdev notifier |

即：**vendor 5.6.3 switch.ko 与我们的冻结核心在"拒绝桥 VLAN"上完全一致**。文档所述"v7.1 起支持"显然对应更新的 switch.ko 实现，而非本二进制。

过渡通道（`0x89FE sub 4/5/6`）在 vendor 里**是实现的**：`switch_port_ioctl` @ `0x106800` / `switch_ioctl` @ `0x107240` 中 `type+0xb8/0xc0/0xc8` 的循环调用（REA 语料 `0x106800.c` 行 ~290-300、`0x107240.c` 行 ~221-227）。这正是官方用户态 bridge2 使用的通道。

### 6.3 官方用户态 bridge2 的证据

- kprobe（Boot #12，`board12_wp12f/50_h1/`）：所有 VTU 写者的 `comm = bridge2`（pid 1592/1712），栈 `en7581_gsw_port_* → switch_port_ioctl → switch_port_siocdevprivate → dev_ifsioc → dev_ioctl → sock_ioctl → compat_sock_ioctl → __arm64_compat_sys_ioctl → el0_svc_compat`（报告 `:24,31`）。
- REA（用户态 `bridge2`，sha256 `38870f2c…`）找到的 `0x89FE` 常量调用点（语料 `work/pseudocode_user/nova__bin__bridge2/functions/`）：
  - `FUN_00028694` @ `0x28694` → 包装器 `FUN_0002856c(..., 0x89fe, 8)`（sub 8 = set_opts）
  - `FUN_00028758` @ `0x28758` → `(..., 0x89fe, 3, ...)`（sub 3 = VLAN 范围 flush）
  - `FUN_00029078` @ `0x29078` → `FUN_0004a870(..., 0x89fe, 2, ...)`（sub 2 = bridge id）
  - `FUN_0002c1b4` @ `0x2c1b4` → `FUN_0004a870(..., 0x89fe, 10, ...)`（sub 10 = 隔离位图）
  - `FUN_00051388` @ `0x51388` → sub 2
  - 包装器 `FUN_0004a870` @ `0x4a870` 与 `FUN_0002856c` @ `0x2856c` 是通用 `ifreqDataIoctl` 封装。
- **诚实说明**：REA 语料中**没有**找到 `sub 4/5/6` 的常量调用点。kprobe 只证明 `comm=bridge2` 调用了 `port_add_vlan/del_vlan/set_vlan_opts`，**没有**记录 `sub` 值（探针打在 `en7581_gsw_*` 而非 ioctl 入口）。`sub` 值（4/5/6）是从"vid/flags 组合 + 核心唯一可达链"推断的。可能解释：VLAN 子命令号由查表/运行时值传入通用封装，常量不出现；或 Ghidra 函数发现遗漏了某个调用者。**这一条列入 §8 U1**，并给出静态关闭方法。

### 6.4 `mtk_eth.ko` 是 switch.ko 的客户端（与本题关系）

REA 侧 `readelf` 交叉核对：`mtk_eth.ko` 的 UND 含 `alloc_switchdev`、`switch_ioctl`、`switch_get_settings`、`switch_set_settings`、`switch_change_l2mtu`、`switch_change_mtu`、`switch_get_ethtool_stats`、`switch_select_queue`、`switch_get_pauseparam`、`switch_set_pauseparam`；`mtk_get_ethtool_stats` @ `0x105230`（REA 语料 `.../mtk_eth/functions/0x105230.c`）直接调 `switch_get_ethtool_stats`。这证实 `mtk_eth` 不是独立 DSA 驱动，不承担 VLAN 决策。对我们 EN7581 而言 `mtk_eth` 只是同族参考（compatible 表为 `mediatek,mt7621/7622/7623/7629/7981/7986/7987/7988-eth`，不含 EN7581）。

### 6.5 上游 DSA mt7530 的对照（源码，不作证据链）

`drivers/net/dsa/mt7530.c` 确实实现了完整的 `.port_vlan_filtering`（`:1880`，ops `:3398`）、`.port_vlan_add`（`:1984`，ops `:3399`）、`.port_vlan_del`（`:2038`，ops `:3400`），并在 `mt7530_port_vlan_filtering()` 里对端口与 CPU 口调 `mt7530_port_set_vlan_aware()`（`:1892-1893`）。`drivers/net/dsa/mt7530-mmio.c:15` 有 `"airoha,en7581-switch"` 兼容串。**但本板 DTS 的 switch 节点 compatible 是 `rb,switch-mt7531ae`（`work/fwdfast_kmod/kernel/dts/en7581-xg-040g-md-fp.dts` 注释 `:20-24`），mt7530-mmio 不绑定**；Boot #5 dmesg 无 mt7530/DSA probe。这正是 wp12aa 能力矩阵里那条"源码证实"的来源——**能力在源码里存在，但在本板不生效**。

---

## §7 精确缺失接线（编号清单）

> 目标：让 `bridge vlan add` / `vlan-filtering=yes` 真正落到 `en7581_fp`。按依赖顺序排列；标注 S-1 依赖。

1. **[S-1，冻结核心] `switch_switchdev_attr_set()` 接受 `SWITCHDEV_ATTR_ID_BRIDGE_VLAN_FILTERING`**
   位置：`switch/switch_dev.c:343-380`（vendor `0x100ab0`）。
   改法：在现有 `PORT_MROUTER` 分支之外增加 `BRIDGE_VLAN_FILTERING` 分支：bridge master 事件遍历 `switch_macs`，对每个 mac 的端口调 `type->port_set_vlan_opts(port, val ? ... : ...)`（或新增一个 `type` 槽，见第 5 条）。需要定义语义：`vlan_filtering` 是**桥级**状态，核心目前没有每-mac/每-port 存储位；最小实现是把它转成对该 mac 所有端口的 `port_set_vlan_opts` 调用 + 记录在 `mac` 的保留字段（无 ABI 破坏前提下可用 `mac->unknown_52bc` 之类，需 S-1 评审）。
   *注意*：这一步只让"属性被接受"，`handled=true` 才会让上层返回 0。

2. **[S-1，冻结核心] `switch_port_obj_add()/switch_port_obj_del()` 接受 `SWITCHDEV_OBJ_ID_PORT_VLAN`**
   位置：`switch/switch_dev.c:384-424`（vendor `0x1027a0/0x102748`）。
   改法：OBJ id 白名单加入 `PORT_VLAN`，并把 6.18 的 `struct switchdev_obj_port_vlan`（`flags/vid/changed`）翻译成 `type->port_add_vlan(mac, port, vid, flags)` / `port_del_vlan(mac, port, vid)`。注意 `changed` 语义：6.18 `switchdev_obj_port_vlan.changed` 表示"仅改 flags"（PVID/UNTAGGED），核心应据此只调 `port_set_vlan_opts` 而非重复 add。
   这是**桥 VLAN add 的主断点**。

3. **[S-1，冻结核心，可选] 接上 `BRPORT_REPLAY` 通道**
   位置：`switch/switch_dev.c` 的 `switch_switchdev_event`（`0x104290`）或 `switch_pre_start`（`0x100f88`）。
   改法：在端口入桥/离桥时调用 `switchdev_bridge_port_offload()/unoffload()`（`net/switchdev/switchdev.c:993-1018`）。这样 `nbp_switchdev_sync_objs()` 会把桥已有 VLAN 一次性 replay 给新端口（`br_switchdev.c:827-846`）。
   **对"先加 VLAN 再加入端口"的顺序是必需的**；对常规顺序（先入桥再加 VLAN）不是必需（attr/obj notifier 已覆盖）。
   注意：vendor 二进制不做这个（UND 无此符号），**做了就是超 parity**。

4. **[无需 S-1，后端] `en7581_gsw_port_set_vlan_opts()` 从桩改为真实编程**
   位置：`en7581_fp/en7581_gsw.c:1730-1745`。
   需要编程（参照上游 `mt7530_port_set_vlan_aware()` `drivers/net/dsa/mt7530.c:1696-1735`）：
   - `MT7530_PCR_P(id)` 的 `PCR_PORT_VLAN_MASK`：security mode vs fallback mode；
   - `MT7530_PVC_P(id)` 的 `VLAN_ATTR_MASK | PVC_EG_TAG_MASK` + `ACC_FRM_MASK`（frame_types）；
   - `MT7530_PPBV1_P(id)` 的 PVID；
   - 建立 `st->frame_types`（当前**从未赋值**，`gsw_acc_frm()` 永远走 default=ACCEPT_ALL）。
   同时把 `st->vlan_filtering` 的赋值补回（当前无写入点）。

5. **[无需 S-1，后端] `port_add_vlan` 的语义需要按"桥 VLAN"重新裁决**
   位置：`en7581_fp/en7581_gsw.c:1612-1685`。
   当前实现严格照抄 alder：`vid==1` 跳过、非 PVID 不编程 VTU。若目标是"桥 VLAN 硬件卸载"，`bridge vlan add vid=100 tagged` 必须编程 VTU（成员=端口+CPU，egress tagged），且 `vid==1` 的 PVID 必须进 VTU。这与 alder 语义**冲突**——需要在 §8 U4 用 REA 决定：是保持 alder 语义（parity），还是为桥 VLAN 卸载另开语义（超 parity）。
   另：`gsw_vlan_update()` 的 CPU 成员策略（当前 add 只加调用端口，不自动加 CPU 口）与上游 mt7530 的"CPU 总是 tagged 成员"不同（`mt7530_hw_vlan_add()` `drivers/net/dsa/mt7530.c:1902-1935`）。桥 VLAN 卸载需要 CPU 口作为 tagged 成员，否则 tagged 帧无法上送 CPU。

6. **[无需 S-1，后端] 端口 features 掩码需补 `NETIF_F_HW_VLAN_CTAG_FILTER`（若走 8021q ndo 通道）**
   端口 features 掩码 `0x18000151013`（`switch/switch_port.c:2631`）**不含** bit 9 = `NETIF_F_HW_VLAN_CTAG_FILTER`（`include/linux/netdev_features.h:24`；该掩码只含 bit {0,1,4,12,16,18,20,39,40}）。不补的话 `vlan_vid_add()` 的 `ndo_vlan_rx_add_vid` 路径不启用（`net/8021q/vlan_core.c:169-178`）。
   这一条只在"想用 8021q ndo 通道"时需要；走 switchdev obj 通道则不需要。

7. **[文档/决策] 若采纳第 1-3 条，必须登记为 S-1 豁免**
   依据《Generic layer frozen》2026-11-30 修正案：冲突按官方二进制对齐。官方二进制（5.6.3 switch.ko）**没有**这条路径，因此第 1-3 条属于**超 parity 扩展**，需要豁免条目 + 可回滚补丁；不应以"parity 缺口"名义直接改冻结模块。

---

## §8 未决项与关闭方法

| # | 未决项 | 现状/证据 | 静态关闭方法（优先） | 最小板级验证 |
|---|---|---|---|---|
| U1 | 用户态 bridge2 到底从哪里发出 `0x89FE sub 4/5/6` | kprobe 证明 `comm=bridge2`，但 REA 语料只找到常量 sub 2/3/8/10 的调用点；sub 4/5/6 的调用者未定位 | 用 REA 对 `nova__bin__bridge2` 做 `xrefs 0x4a870`/`0x2856c` 全量枚举 + 对 `0x2856c` 的 `param_3` 做数据流追踪；若仍缺失，用 `REA_GHIDRA_SEED_FILE` 把未分析区间作为种子重新分析（REA 已确认 `0x286f4` 属于 `FUN_00028694` 的尾调用 `b 0x2856c`，不是独立函数） | 在 `switch_port_ioctl_private` 入口加 kprobe 打印 `desc[0]`（sub），复现一次 `bridge vlan add`，直接读 sub 值 |
| U2 | 官方 alder 的 `add_vlan` 是否写 PPBV1 | REA 伪代码 `0x110a3c` 只见 `(idx+0x2100)*0x10` 与 `+0x6000` 区写，未见 MT7530 风格 PPBV1；但 alder 是 PPE 窗口，地址语义不同 | 用 REA 对 `0x110a3c` 做逐指令寄存器偏移解码，并与 alder 的 `ppe_read_regs/ppe_write_regs` 基址对照，确认 `+0x2100/+0x6000` 对应的真实寄存器 | 在 alder 硬件上不可行（无板）；改为以 MT7530 上游 DSA 语义为准（`mt7530_port_vlan_add()` `:1984-2035` 明确写 PPBV1） |
| U3 | 冻结核心是否真的把 `SWITCH_IFF_PORT`（0x80000000）设到端口 netdev | `switch_dev.c:54` 定义、`:579-589` 使用；`switch_port.c:2640` 只写 `IFF_NO_QUEUE|IFF_TX_SKB_NO_LINEAR`，未见 0x80000000 | 用 REA 反编译 vendor 端口构造器（`switch_init_of_port` `0x107dd0` 及其调用链），定位 `priv_flags |= 0x80000000` 的写入点；对照我们的 `switch_port.c` 是否漏了 | kprobe 在 `switch_netdevice_is_port` 打印 `dev->priv_flags`（该位不导出到 sysfs） |
| U4 | 桥 VLAN 卸载若实现，`vid==1` 是否应进 VTU、CPU 口是否自动成为 tagged 成员 | 当前后端跳过 vid 1（alder 语义）；上游 mt7530 会为 PVID 建 VTU 条目并让 CPU 恒为 tagged 成员 | REA 已确认 alder `0x110a3c` 的 `vid==1` 直接 return（伪代码 `if ((param_3 & 0xffff) != 1) {...}`）；因此若要桥 VLAN 卸载，必须偏离 alder | 板级：`bridge vlan add vid=1 pvid untagged dev=lan2` 后读 `en7581_gsw/vtu`，看 VID 1 是否存在、members 是否含 CPU |
| U5 | 文档所述 EN7523 支持能否外推到 EN7581 | 文档列 EN7523，本板 EN7581；vendor 二进制 variant 39（MT7531AE） | 无法静态关闭；需要 MikroTik 官方 EN7581 设备的 switch.ko 对比（若有） | 无（需另一台官方 EN7581 设备或官方固件） |

### 最小板级测试（若决定推进）

前置：**不碰当前正在运行的实例**；按既有 RAM-only 授权另起一次 boot。

1. 基线：`bridge vlan show`、`en7581_gsw/vtu`、PCR/PPBV1/PVC dump（现有 debugfs 接口）。
2. `bridge vlan add vid=100 tagged dev=lan2`；观察：
   - `dmesg` 是否出现 `switch_port_obj_add` 的 -EOPNOTSUPP 相关（当前无日志，需临时加 kprobe）；
   - VTU 是否出现 VID 100（**预期：不出现**，因核心拒绝）。
3. `vlan-filtering=yes`；观察 `TODO: implement en7581_gsw_port_set_vlan_opts` 打印。**注意**：当前核心拒绝 attr，不会因 CLI 触发该打印；Boot #12 的打印来自 bridge2 用户态 sub 6。
4. 判定：若第 2/3 步均无硬件变化，则与静态结论一致（核心拒绝），无需继续；若出现变化，说明存在我们未识别的旁路，回到 U1。

> 建议：在 S-1 决定之前**不做**"接线"改动；本审计结论是"当前不通是 parity"，除非产品明确要求超 parity 的桥 VLAN 卸载。

---

## 附录 A：关键文件与行号索引

| 事实 | 位置 |
|---|---|
| `vlan_filtering=yes` 发 attr | `net/bridge/br_vlan.c:946-976`（`:951,952,962`） |
| 端口入桥发 attr | `net/bridge/br_vlan.c:1311-1324` |
| VLAN add 构造 PORT_VLAN | `net/bridge/br_switchdev.c:223-235` |
| VLAN del | `net/bridge/br_switchdev.c:237-245` |
| obj notify 的 `handled` 语义 | `net/switchdev/switchdev.c:223-245` |
| attr notify 的 `handled` 语义 | `net/switchdev/switchdev.c:131-156` |
| handle_port_obj_add 吞 -EOPNOTSUPP | `net/switchdev/switchdev.c:785-800` |
| handle_port_attr_set 吞 -EOPNOTSUPP | `net/switchdev/switchdev.c:976-991` |
| `BRPORT_REPLAY` 入口 | `net/bridge/br.c:249-256` |
| VLAN replay | `net/bridge/br_switchdev.c:458-530, 827-846` |
| 冻结 attr 白名单 | `switch/switch_dev.c:343-380`（`:354`） |
| 冻结 obj 白名单 | `switch/switch_dev.c:384-424`（`:393-395,415-417`） |
| 冻结 blk 分发 | `switch/switch_dev.c:600-643` |
| 冻结 FDB 事件 | `switch/switch_dev.c:522-568` |
| 校验回调 | `switch/switch_dev.c:579-589` |
| notifier 注册 | `switch/switch_core.c:793-808` |
| type 槽位偏移 | `switch/switch.h:333-338`；`switch/switch_abi_check.c:51-53` |
| 0x89FE 端口路径 | `switch/switch_port.c:1824-1863` |
| 0x89FE master 路径 | `switch/switch_port.c:2127-2152` |
| 后端 add/del/opts | `en7581_fp/en7581_gsw.c:1612/1687/1730` |
| 后端 VTU 写 | `en7581_fp/en7581_gsw.c:600-643` |
| 后端私有标志 | `en7581_fp/en7581_gsw.h:191-198` |
| 端口 features 掩码 | `switch/switch_port.c:2631` |
| 上游 DSA vlan | `drivers/net/dsa/mt7530.c:1652,1696,1880,1902,1984,2038,3398-3400` |
| DSA EN7581 compatible | `drivers/net/dsa/mt7530-mmio.c:15` |
| 板 DTS compatible | `work/fwdfast_kmod/kernel/dts/en7581-xg-040g-md-fp.dts:20-24` |

## 附录 B：REA 证据清单（本次审计新产生）

| 用途 | 命令 | evidence_id |
|---|---|---|
| bridge2 `0x286f4`（确认属于 `FUN_00028694` 尾调用 `b 0x2856c`） | `rea decompile .../nova/bin/bridge2 0x286f4` | `ev_9d292aa0b62e9ad1cfbbdcaa5d0a14fddacb0282f0eb234f0fccd3b779fbf6de` |
| bridge2 `0x2856c` 的 xrefs（6 处：0x28634/0x28688/0x286f0/0x2874c/0x28780/0x2b678） | `rea xrefs .../bridge2 0x2856c` | `ev_39b1491d996092b22a36bda6fe0412621d2234b66586bd627624268b5d882440` |
| bridge2 `0x286f0` 所属函数（`FUN_00028694`，sub 8） | `rea function .../bridge2 0x286f0` | `ev_dbbff3cc6f5e71727a927edbe9c147bbf98ba8b54832fdb431f20b6e38dec3f5` |
| 既有语料（switch.ko 全部 switchdev 函数） | `rea decompile_all`（2026-11-24） | profile digest `79602b89f8253ac84d6848c27fc714a3c3601db30a96e32605d504127feed1a8` |
| 既有语料（bridge2.ko、alder_eth、mtk_eth、用户态 bridge2） | 同上 | 同上 |

> 说明：本次审计开始时 REA CLI 因系统 node v18 无法加载；改用项目自带 `tools/node` v26.13.1 + `GHIDRA_INSTALL_DIR` + `JAVA_HOME` 后恢复。上表 evidence_id 为恢复后新产生的 REA 证据。
