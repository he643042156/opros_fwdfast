# wp12s10 — IT-BR-02 `vlan-filtering` 桥地址限制：REA 定因报告

- 日期：2026-12-04
- 角色：服务端 REA 调研子 agent（S-10）；**未接触板卡**，未修改既有台账/记录
- 范围：只做定因与方案设计；不构建、不放板、不改 `/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/results.jsonl`
- 变量：`$R = /home/free/xg-040g-md/fwdfast_rea`；`$S = $R/work/fwdfast_kmod/realdevice_merge/staging/wp12`；`$K = $R/ros-kernel/linux-6.18.60-realdev`
- 官方二进制（与 REA corpus 的 target hash 完全一致）：
  - `$R/work/rootfs/nova/bin/net` — sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`
  - `$R/work/rootfs/nova/bin/bridge2` — sha256 `38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0`
- REA 证据：Ghidra 12.2 `decompile-all` corpus
  - `$R/work/pseudocode_user/nova__bin__net/`（8329 functions；index target hash 同上）
  - `$R/work/pseudocode_user/nova__bin__bridge2/`（1977 functions；index target hash 同上）

---

## 0. 结论速览

1. **失败序列（已由记录钉死）**：T1 时 `br-test` 有地址、CLI 有 `R`；执行一次**值发生变化**的 `/interface bridge set ... vlan-filtering=yes` 后，桥地址变成 `I`（INVALID），内核 `br0` 无 inet；此时内核链路仍是 `UP,LOWER_UP`、`vlan_filtering=1`、VLAN 表也已正确。E1“VLAN 先行再加地址”和 E2“地址 disable/enable”均无效；E3 再下发一次**同值**的 `vlan-filtering=yes`（no-op）后地址立即有效、inet 出现。
2. **确认的阻塞机制**：`vlan-filtering` 在官方 bridge2 中属于**必须重建桥**的字段。值变化时 bridge2 走 `bridgeDisable → bridgeEnable`：删除内核桥（ifindex 47→48，已由板级证据证实）并重建；重建路径中**第一次、也是最接近重建窗口的 device update 发生在 `IFF_UP|IFF_RUNNING` 之前**（`0x2bdb4:87` 先于 `0x2bdb4:112`）。net 在此时把 interface device 的 running 位（device+0x1c bit `0x400`）算成 0；随后 net 的地址有效性检查以此位为门，输出 `"interface down"`，地址标 `I` 且不下发 `RTM_NEWADDR`。桥被拉起后是否还有一次 update 尚未定（auto-MAC 分支 `0x1bc30` 可能在 UP 后发消息，见 §2.3d），但板级结果反证：**到地址判定之前没有一次重算能让 net 看到 running=1**，直到下一次 `set`（E3）在桥稳定状态下重算，running 才恢复为 1。
3. **官方 net 行为裁决**：官方 `net` **没有** `vlan-filtering` 的处理路径，也**没有**任何“地址先删后加/重排”逻辑；`vlan-filtering` 的切换完全由 `bridge2` 通过 legacy ioctl `BRCTL_SET_BRIDGE_STP_STATE`（cmd 14）bit4 完成。所谓“官方序列”在用户态就是本次板上实际跑到的序列；真正缺的是**桥重建完成（UP）之后让 net 重新计算 device running 的那一次状态重放**。这不是内核删地址、不是 VLAN 过滤本身、也不是 `br0->fp.stuff` 重注入路径的问题。
4. **尚待证**：E3 的“后置重算”确切入口（net 自己收到的 set/设备通知 vs bridge2 live-path 的某次 update），以及官方 5.6.3 内核上同样序列是否也需 no-op。两项都给了可判定的 QEMU/stock 基线实验（§6）。
5. **建议**：短期用 E3 no-op 作为**有记录的官方兼容绕过**完成 IT-BR-02 功能 PASS；要按“无额外 no-op 的官方序列”PASS，则需要补一次 post-up 状态重放（用户态 shim 或经 S-1 的 bridge2 内核改动），且必须先拿到 stock RouterOS 基线证明这是 compat 差异而非官方原生行为。

---

## 1. 记录中的失败序列（先证据、后归纳）

### 1.1 T1 基线：地址有效、桥有 R 标志

`$S/board10_gsw_matrix/10_t1_untagged/transcript.txt:19-30`：

```routeros
/interface bridge add name=br-test protocol-mode=none vlan-filtering=no
/interface bridge port add bridge=br-test interface=lan2
/interface bridge set [find name=br-test] vlan-filtering=no
/ip address add address=192.168.71.1/24 interface=br-test
```

内核侧 `$S/board10_gsw_matrix/10_t1_untagged/kernel_bridge_t1_join.txt:2-3`：

```text
47: br0: <BROADCAST,MULTICAST,UP,LOWER_UP> mtu 1500 ... state UP
    inet 192.168.71.1 peer 192.168.71.0/24 ... br0
```

即：T1 结束时 **br0 的 ifindex = 47，地址已进内核**；报告 §3 也给出 br0.rx/tx 的真实转发计数（`work/wp13d/wp12_board10_gsw_matrix_report.md:53-69`）。

### 1.2 T2：值变化的 `vlan-filtering=yes` 之后地址 INVALID、无 inet

T2 命令序列 `$S/board10_gsw_matrix/20_t2_vlan/transcript.txt:47-84`：

```routeros
/interface bridge set [find name=br-test] vlan-filtering=yes

/interface bridge vlan add bridge=br-test vlan-ids=100 tagged=lan2 untagged=br-test
/interface bridge vlan add bridge=br-test vlan-ids=1 untagged=br-test

/ip address add address=192.168.100.1/24 interface=br-test
```

结果 `$S/board10_gsw_matrix/20_t2_vlan/transcript.txt:86-92`：

```text
Flags: I - INVALID
0  I ;;; tc-wp13d
     address=192.168.100.1/24 ... interface=br-test
```

同一时刻的内核状态（`$S/board10_gsw_matrix/20_t2_vlan/supp/workaround_states.json`，key `e1.kernel`）：

```text
48: br0: <BROADCAST,MULTICAST,UP,LOWER_UP> ... state UP
    bridge ... vlan_filtering 1 ...
---VF---
1
---OPER---
up
---VLAN---
eth2  1 PVID Egress Untagged / 100
br0   1 PVID Egress Untagged / 100 Egress Untagged
```

并且 `e1.addr_flags = "I"`、`e1.inet = false`。

**关键差异：T1 的 br0 是 `47`，T2 的 br0 是 `48`。** 两次快照之间没有任何用户显式 `/interface bridge remove/add`（T2 脚本 `$S/board10_gsw_matrix/tools/p20_t2.py:55-84` 只做删地址、删 VLAN、set vlan-filtering、加 VLAN、加地址）。ifindex 变化与 §2.3 的官方 bridge2 代码路径一致：**`vlan-filtering` 值变化触发 bridge2 内部删桥+重建**（§2.3 给出代码证据）；该推断的高置信度来自“记录内无显式删建 + 代码分支必然重建 + ifindex 实际变化”三者吻合。

### 1.3 E1/E2 失败、E3 成功

`$S/board10_gsw_matrix/20_t2_vlan/supp/workaround_states.json`：

- `e1`：VLAN 条目与内核 `vlan_filtering=1` 均在，地址仍 `addr_flags="I"`、`inet=false`。→ “VLAN 先行再加地址”单独不成立。
- `e2`：地址 disable→enable 后仍 `addr_flags="I"`、`inet=false`。
- `e3_noop`：仅执行一次同值 `/interface bridge set vlan-filtering=yes`，结果为：

```text
Flags: R - RUNNING            <-- CLI 桥恢复 R
48: br0: ... state UP
    inet 192.168.100.1 peer 192.168.100.0/24 ... br0   <-- inet 出现
addr_flags = ""               <-- I 标志消失
```

注意 E3 快照的 br0 仍是 `48`：**E3 没有再次重建桥**。这证明 E3 治愈的是 net 侧的状态/重算，而不是内核 ioctl 或 VLAN 过滤本身。

### 1.4 台账与手递原文

- 台账：`$R/work/cli_test_726/results.jsonl:1119`（IT-BR-02，PARTIAL）：

  > “frame-types/ingress-filtering accepted but their data path needs vlan-filtering, which is blocked by the compat bridge-address limitation (same as IT-BR-01)”

- 2026-12-01 手递：`E:/project/ipq_router/XG-040G-MD/fwdfast/doc/20261201_0107/HANDOFF.md:911-913`：

  > “IT-BR-02：vlan-filtering=yes + tagged VLAN 100 数据面；按‘先 VLAN 后地址’顺序（报告 §5.5 E1）或核查 br0->fp.stuff 本地重注入路径，解决地址缺口。”

- board10 报告 §4/§9：`work/wp13d/wp12_board10_gsw_matrix_report.md:71-88,153-159`，明确记录 E1/E2 FAIL、E3 PASS，并把方向指向 `net` 的地址状态机。

### 1.5 失败序列归纳

用户动作（最小复现）：

1. 已有桥（`protocol-mode=none`，可带地址；带不带 VLAN 条目均可）；
2. 把 `vlan-filtering` 从 `no` 改成 `yes`（或反向改变该值）；
3. 给桥加 IP 地址（或在改值之前已有地址）。

具体断裂：

- CLI 地址对象被标 `I`（INVALID），内核桥 netdev **没有** inet；
- 桥内核链路本身正常（UP/LOWER_UP，`vlan_filtering=1`，VLAN 表正确）；
- 数据面因没有 L3 地址而无法终结 tagged/untagged 的桥自地址流量（T2 的 tagged 转发计数是在 E3 生效后取得的，`work/wp13d/wp12_board10_gsw_matrix_report.md:83-84`）；
- 再下发一次同值 `vlan-filtering=yes` 即恢复。

---

## 2. 官方行为 REA：net 与 bridge2 的职责与时序

### 2.1 官方 net 没有 `vlan-filtering` 处理，也没有地址重排

- REA 对 net 的字符串全量搜索（pattern `vlan`）**未出现** `vlan-filtering` / `vlan_filtering`；`vlan-filtering is disabled` 只存在于 **bridge2**（`$R/work/pseudocode_user/nova__bin__bridge2/functions/0x3f34c.c:94`，字符串 VA `0x53649`）。
- net 的 `/nova/store/bridgecfg` 只对应 bridge-nf 相关配置；net 的桥相关代码集中在成员位图/防火墙匹配，不含 VLAN filtering 状态机。
- CLI 页面 `$R/work/rootfs/nova/lib/console/1073741824.mem` 含 `vlan-filtering` 属性定义，其 provider 与 bridge2 的对象语义一致；桥属性（`protocol-mode`/`vlan-filtering`/`pvid` 等）由 bridge2 执行。
- **结论**：net 不存在“在 vlan-filtering 切换时先删地址、后重加地址”的官方逻辑；把问题归因为“net 没有按顺序重排地址”不成立。

### 2.2 net 的地址有效性门（确认链）

**(a) 地址对象把“interface down”作为 INVALID 的理由**

`net FUN_000510fc @0x510fc`，`$R/work/pseudocode_user/nova__bin__net/functions/0x510fc.c:63-70`：

```c
if ((*(int *)(param_1 + 0x38) != 0) &&
   (uVar3 = *(uint *)(*(int *)(param_1 + 0x38) + 0x1c) & 0x400, uVar3 == 0)) {
  string::string((string *)&uStack_1c,"interface down");
  ...
  nv::message::insert<nv::string_array_id>(&local_18,0xfe001c,&local_18);
}
```

- `param_1 + 0x38` = 该地址所属的 interface device；
- `device + 0x1c` 是 net 的 interface 标志字；
- **bit `0x400` = running**。bit 为 0 时理由数组（属性 `0xfe001c`）写入 `"interface down"`，CLI 即显示 `I - INVALID`。

**(b) running 位由 device 绑定的 Iface 计算**

`net FUN_0002c458 @0x2c458`，`$R/work/pseudocode_user/nova__bin__net/functions/0x2c458.c:25-41`：

```c
iVar3 = *(int *)(param_1 + 0x18);        /* bound Iface */
...
if ((*(uint *)(iVar3 + 0x2c) & 1) == 0) goto LAB_0002c4cc;
uVar4 = uVar4 | 0x400;                    /* running */
...
LAB_0002c4cc:
uVar4 = uVar4 & 0xfffffbff;               /* clear 0x400 */
```

- `device + 0x18` = 绑定的 Iface 指针；Iface `+0x2c` bit0 = 该 Iface 的 link/up 状态；
- 无 Iface 或 Iface bit0=0 → running `0x400` 被清 0。

**(c) 当前已定位的重算触发点：RouterOS device-update 消息**

`net FUN_0003ab20 @0x3ab20`，`$R/work/pseudocode_user/nova__bin__net/functions/0x3ab20.c:45-61,120`：

```c
bVar1 = nv::message::has<nv::u32_id>(param_3,0x10003);   /* STAT_LINK */
if (bVar1) {
  uVar3 = nv::message::get<nv::u32_id>(param_3,0x10003);
  ...
  nv::message::get<nv::string_id>(&local_50,param_3,0x10005); /* iface name */
  ...
  "handle update has STAT_LINK, but cannot find Iface "
  ...
}
FUN_0002c458(param_2,iVar17);                              /* recalc flags */
```

- `0x10003` 是 STAT_LINK 状态字，`0x10005` 是接口名；
- 若按名找不到 Iface，net 会调用 `nv::kernelGetIfindex()` 并**手工新建** Iface（`0x3ab20.c:75-76`；构造函数 `0x2b0e4.c:13-28` 把 `+0x2c` 初始化为 0），随后绑定并重算；
- 这条消息由 **bridge2** 产生：`bridge2 FUN_00036ee0 @0x36ee0` 组装 `0x10003/0x10005`（`$R/work/pseudocode_user/nova__bin__bridge2/functions/0x36ee0.c:54-66`），经 `FUN_00039558 @0x39558` 的 `nv::Handler::sendCmd` 发出（`0x39558.c:26-28`）。

**(d) 地址 add 不会触发 running 重算**

net 的地址对象/有效性检查读取的是当时的 device 标志；REA 未发现地址 add 路径调用 `FUN_0002c458`。因此一旦 `0x400` 在重建窗口被清 0，后续 `ip address add` 只会得到 `I`，不会自愈。

### 2.3 bridge2：`vlan-filtering` 变化 = 强制重建桥（确认链）

**(a) `vlan-filtering` 属于“必须重建”的字段集合**

`bridge2 FUN_000339b8 @0x339b8`（配置 apply），`$R/work/pseudocode_user/nova__bin__bridge2/functions/0x339b8.c:183-196,374-377`：

```c
if ((((*(int *)(param_2 + 0xc) == local_110) && (param_2[0x15] == local_108._1_1_)) &&
    (param_2[0x16] == local_106)) &&
   (((param_2[0x4c] == local_d0 && (*(int *)(param_2 + 100) == local_b8)) &&
    (param_2[0x68] == local_b4)))) {
      /* 可原地 apply（live path） */
      ...
      goto LAB_00033c00;
}
FUN_0001e4d0(param_1);          /* bridgeDisable：删桥 */
FUN_0001e858(param_1 + 0x1c,param_2);
FUN_0001bc30(param_1,0,1);
FUN_0001e150(param_1);          /* bridgeEnable：重建桥 */
FUN_0001c328(param_1);
```

- `local_d0 = *(byte *)(param_1 + 0x68)`（`0x339b8.c:120`）；新配置的 `param_2[0x4c]` 与之对应（配置结构相对对象结构偏移 0x1c；同一组里 0x15↔0x31、0x16↔0x32、0x68↔0x84 均差 0x1c）。
- 该字节就是 `vlan-filtering`：`bridge2 FUN_0002bdb4 @0x2bdb4` 把它作为 ioctl 14 的 **bit4**：`bVar3 = *(byte *)(iVar7 + 0x68); ... (uint)bVar3 << 4`（`0x2bdb4.c:93,103`）。
- 内核侧 `br_ioctl.c` 的 `BRCTL_SET_BRIDGE_STP_STATE` 明确把 bit4 解释为 VLAN filtering（厂商 `$R/work/fwdfast_kmod/bridge2/br_ioctl.c:219-230`；我方 `$K/net/bridge/br_ioctl.c:290-325`，其中 `br_vlan_filter_toggle(br, !!(args[1] & 0x10), NULL)` 在 315 行）。
- 所以：`vlan-filtering` 值一旦变化，live-path 条件必然为 false，**必然走 bridgeDisable + bridgeEnable 的全重建**。这与板级 ifindex 47→48 完全对上。

**(b) bridgeDisable：删桥并给 net 送“无 link”更新**

- `bridge2 FUN_0001e4d0 @0x1e4d0`（`0x1e4d0.c:30,127`）打印 `bridgeDisable`，末尾调用 `FUN_0002b3c4`。
- `FUN_0002b3c4 @0x2b3c4`（`0x2b3c4.c:22-34`）：
  ```c
  uVar1 = nv::kernelGetFlags(...);
  nv::kernelSetFlags(..., uVar1 & 0xffffffbe);   /* 清 IFF_UP|IFF_RUNNING */
  ...
  FUN_0004a780(acStack_18,0x89a1);               /* SIOCBRDELBR / 删除内核桥 */
  ...
  FUN_00039558(DAT_0005b5c8, ...);               /* 给 net 发 device update */
  ```
  此时桥 netdev 已删除，更新里的 link 状态为空/失效。

**(c) bridgeEnable：先发 update，后把桥 UP**

- `FUN_0001e150 @0x1e150`（`0x1e150.c:62-64`）打印 `bridgeEnable`，首先调用 `FUN_0002bdb4`。
- `FUN_0002bdb4 @0x2bdb4` 的顺序（`0x2bdb4.c:37,87,93,103,112`）：
  1. `FUN_0004a780(...,0x89a0)` —— 新建内核桥（**新 ifindex**，此时 netdev 仍是 DOWN）；
  2. 设置 MAC、max-learned 等；
  3. **`FUN_00039558(...)` —— 向 net 发 device update（在桥 UP 之前！）**；
  4. `FUN_0004a7a0(..., 0xe, ...)` —— ioctl 14，写入 STP/VLAN filtering 位（bit4 即 vlan-filtering）；
  5. `FUN_0002b688(...)` —— `nv::kernelSetFlags(..., flags | 0x41)`，置 `IFF_UP|IFF_RUNNING`（`0x2b688.c:34`）。

**(d) 重建后的重算时序：pre-up update 确认，post-up 重算是否有效未定**

- `FUN_0002bdb4` 内的 update（`0x2bdb4.c:87`）**确定在 UP 之前**（UP 在 `0x2bdb4.c:112` → `0x2b688.c:34`）。
- `FUN_0001e150 @0x1e150` 在 `FUN_0002bdb4` 返回后还会调用 `FUN_0001bc30(param_1,0,1)`（`0x1e150.c` 尾部）。`FUN_0001bc30 @0x1bc30` 的 auto-MAC 分支在 MAC 比较相等的路径上会调用 `FUN_00039558`（`0x1bc30.c:192`；另一条 `0x1bc30.c:75` 在 `+0x1c==0` 且 `+0x40!=0` 时发），因此**可能存在一次 UP 之后的 update**。
- 但板级结果反证：无论这次 post-up update 是否发生，net 在地址 add/判定时 running 仍为 0（地址 `I`、无 inet）。可能是该 update 未走到、或它先于内核 `RTM_NEWLINK` 被 net 处理（Iface link 位尚未更新）。
- `FUN_000339b8` 末尾的 `FUN_0003195c(param_1,param_3)`（`0x339b8.c:387`）另有一条 update 通道；bridge2 消息分派器 `0x3ddb0` 的三处 apply 调用传 0（`0x3ddb0.c:292,356,390`），启动/store 全量重取路径 `0x4d4b4` 传 1（`0x4d4b4.c:451`）。CLI 走哪条、以及 post-up 的 `0x1bc30` 是否实际发消息，均待 D2 动态确认。
- 结论：**“重建后没有 post-up update”不能作为确认结论**；可确认的是“重建窗口内的 pre-up update 会把 running 置 0，而到地址判定之前没有一次有效的 post-up 重算把 running 置回 1”。

### 2.4 “官方序列”裁决

- **net 侧**：没有 `vlan-filtering` 处理器、没有地址重排、没有“切换后自动重加地址”。net 只做一件事：在收到 device update 时按 `device+0x1c & 0x400` 决定地址是否有效；bit 为 0 就写 `"interface down"`，不把地址下发内核。
- **bridge2 侧**：官方序列 = 配置 diff → 全重建桥（删+建）→ **先给 net 发 update，再把桥 UP**；UP 之后 `0x1bc30` 的 auto-MAC 分支可能再发一次 update，但板级结果证明到地址判定之前没有一次有效的 post-up 重算（§2.3d）。
- 因此“官方序列”并不是一个能让地址在重建后自动恢复的序列；官方二进制在当前 compat 内核上暴露的是**重建时序与 net 状态重放之间的缺口**。compat 要复现的“官方行为”，准确说是：**在 bridge2 重建并把桥拉起之后，必须让 net 再算一次 device running（或让它在重建窗口内就看到 running）**。
- 官方 RouterOS 原生机上是否同样需要 E3 no-op，静态证据无法判定（官方 5.6.3 内核的 netlink/设备状态可见时序不同）；这正是 §6 的 stock 基线实验要回答的问题。

---

## 3. 我方源码对照：阻塞点到底在哪

### 3.1 内核 bridge2 的 VLAN 切换不碰地址（排除项）

- `$K/net/bridge/br_vlan.c:946-977` `br_vlan_filter_toggle()`：只做 `br_opt_toggle(BROPT_VLAN_ENABLED)`、`switchdev_port_attr_set()`、`br_manage_promisc()`、`recalculate_group_addr()`、`br_recalculate_fwd_mask()`（以及关闭时的 mcast snooping 清理）；**没有任何 inet/地址/路由操作**。
- `$K/net/bridge/br_ioctl.c:290-325` 的 legacy `BRCTL_SET_BRIDGE_STP_STATE` 也只调 `br_stp_set_enabled()` / `br_multicast_toggle()` / `br_vlan_filter_toggle()` / `br_vlan_set_proto()`，不删地址。
- 厂商 GPL `$R/work/fwdfast_kmod/bridge2/br_vlan.c:843-877` 的 `__br_vlan_filter_toggle()` 逻辑与 6.18 端口一致（厂商版本连 `br_opt_toggle` 的顺序都相同），**不是 bridge2 移植漂移**。
- 结论：内核不会因为 `vlan-filtering=yes` 删除或拒绝桥地址；地址缺口的直接原因在 net 的 userspace 有效性判定（§2.2）。

### 3.2 我方的内核侧差异（候选，不是已确认主因）

对照厂商 GPL 5.6.3 bridge2 与 6.18 端口，发现一处直接相关的行为差异：

- 厂商 `$R/work/fwdfast_kmod/bridge2/br_device.c:169-180`：`br_dev_open()` 里 `br_stp_enable_bridge(br);` 被**注释掉**；`br_dev_stop()` 里 `br_stp_disable_bridge(br);` 也被注释掉（`br_device.c:203-212`）。
- 我方 `$K/net/bridge/br_device.c:175-190`：`br_dev_open()` **启用了** `br_stp_enable_bridge(br);`；`br_dev_stop()` 同样启用了 disable（`br_device.c:224-235`）。

厂商设计是：STP/carrier/端口状态由用户态 bridge2 通过 ioctl 管理，ndo_open 不碰 STP；我方沿用了上游 6.18 的调用。它可能影响：
- 桥 netdev 的 carrier/IFF_RUNNING 产生时机；
- `br_ifinfo_notify(RTM_NEWLINK)` 的额外/更早事件（我方 `br_stp_if.c:95,115`）；
- net 在重建窗口对 Iface link 位的缓存。

但该差异**尚未被证明**是本次地址缺口的直接原因：板级 E3 快照显示内核链路始终 UP/LOWER_UP，且 net 的 running 位只由 RouterOS device update 触发重算（§2.2c）。因此列为 H-C（低置信）候选，需 D1/D3 实验判定；若最终要改，属于冻结层，需走 S-1。

### 3.3 `br0->fp.stuff` 本地重注入路径（排除项）

- `packet_hook` 的 `dev->fp.stuff` 是每设备 fast-path handler 列表（`$R/work/fwdfast_kmod/packet_hook/packet_hook.h:39-71`；`fastpath.c:383-413` `fast_path_rx_noinvalidate_nostats()` 按优先级分发）。
- 该路径只负责把已收到的 skb 交给 handler/重注入，不生成也不校验 IP 地址；地址缺口发生在**内核根本没有 br0 inet** 之前，任何本地重注入都没有可用的本地地址语义。
- 因此手递 §6 B.5 的第二条（“核查 br0->fp.stuff 本地重注入路径”）**可以关闭**：它不是本次地址缺口的因。fast path 只需在 E3 地址恢复后按既有 handler 语义工作（T2 的 tagged 转发计数已证明）。

### 3.4 分差点归纳

| 层 | 官方序列 | 我方现状 | 是否分差点 |
|---|---|---|---|
| net 地址有效性 | device running `0x400` 门；无 vlan-filtering 逻辑 | 同一官方二进制，行为相同 | 否（不是 net 代码差异） |
| bridge2 配置 apply | vlan-filtering 变化 → 删桥+重建；第一条 update 在 UP 前；post-up 重算是否有效未定 | 同一官方二进制，行为相同 | 否（二进制相同） |
| 内核 bridge2 | 厂商 5.6.3：ndo_open 不调 `br_stp_enable_bridge`；legacy ioctl 直接赋值 `stp_enabled` | 6.18 端口：ndo_open 调 `br_stp_enable_bridge`；legacy ioctl 调 `br_stp_set_enabled` | **候选（H-C）** |
| 设备状态可见时序 | 官方内核 5.6.3 的 netlink/设备状态语义 | 6.18 上游 netlink 语义 | **候选（H-B）** |
| 地址删除 | 无 | 无 | 否 |
| fp.stuff 重注入 | 与地址无关 | 与地址无关 | 否 |

---

## 4. 机制判定

### 4.1 已确认（CONFIRMED）

- **C1**：`vlan-filtering=yes`（值变化）后 CLI 地址 `I` 且内核 br0 无 inet；内核链路、`vlan_filtering=1`、VLAN 表均正常。证据：`$S/board10_gsw_matrix/20_t2_vlan/supp/workaround_states.json`（e1/e2）；`work/wp13d/wp12_board10_gsw_matrix_report.md:71-88,153-159`。
- **C2**：net 的地址 INVALID 由 device 标志 `0x1c` bit `0x400`（running）为 0 触发，理由字符串为 `"interface down"`。证据：`net FUN_000510fc @0x510fc`，`$R/work/pseudocode_user/nova__bin__net/functions/0x510fc.c:63-70`。
- **C3**：`0x400` 由 device 绑定的 Iface 的 `+0x2c` bit0 决定；无绑定/bit0=0 则清 0。证据：`net FUN_0002c458 @0x2c458`，`0x2c458.c:25-41`。
- **C4**：当前已定位的重算触发点是 net 处理 RouterOS device-update（`0x10003/0x10005`）时调用 `FUN_0002c458`；消息由 bridge2 `FUN_00036ee0` 组装、`FUN_00039558` 发送。netlink 回调是否也会重算另见 D5。证据：`0x3ab20.c:45-61,120`；`0x36ee0.c:54-66`；`0x39558.c:26-28`。
- **C5**：`vlan-filtering` 在 bridge2 配置结构字节 `+0x68`，是 ioctl 14 的 bit4；该字段参与“可 live apply”的条件比较，值变化必然走 `bridgeDisable`（删桥，ioctl 0x89a1）→ `bridgeEnable`（建桥，ioctl 0x89a0）的全重建。证据：`0x339b8.c:120,183-196,374-377`；`0x2bdb4.c:93,103`；`0x1e4d0.c:127`；`0x2b3c4.c:22-34`；`$K/net/bridge/br_ioctl.c:290-325`。
- **C6**：重建路径中第一次（且最接近重建窗口的）device update 在 `IFF_UP|IFF_RUNNING` 之前（`0x2bdb4.c:87` 先于 `0x2bdb4.c:112`/`0x2b688.c:34`）。`FUN_0001e150` 尾部可能再走一次 `FUN_0001bc30` 的 update（`0x1bc30.c:192`），但其是否发生、是否先于 net 的 netlink 状态可见未定；板级结果证明它（若发生）不是一次有效重算。证据：`0x2bdb4.c:87,112`；`0x2b688.c:34`；`0x1bc30.c:75,192`；`0x1e150.c` 尾部；`0x3ddb0.c:292,356,390`；`0x339b8.c:387`；`0x3195c.c`（param=0 时直接 return）。
- **C7**：板级 ifindex 47→48，与“bridge2 在 `vlan-filtering` 值变化时重建桥”的代码路径一致，证明确实发生了内核桥重建；同时排除“地址被内核删掉”或“VLAN 过滤挡住地址”（重建后内核链路/VLAN 表正常）。证据：T1 `kernel_bridge_t1_join.txt:2-3`；T2 e1 `workaround_states.json`。

### 4.2 机制陈述（可写入台账/交接的版本）

> `vlan-filtering` 值变化被 bridge2 判为需重建桥的字段，触发 bridgeDisable/bridgeEnable：删除内核桥并以新 ifindex 重建。重建过程中第一次（最接近窗口的）device update 发生在 `IFF_UP|IFF_RUNNING` 之前；net 据此把 bridge interface 的 running 位（device+0x1c bit 0x400）算成 0。此后 net 的地址有效性检查以该位为门，输出 `"interface down"`，地址标 `I` 且不下发 `RTM_NEWADDR`；桥拉起后即使 auto-MAC 分支可能再发 update，到地址判定之前也没有发生一次能让 net 看到 running=1 的有效重算，直到下一次 `set`（E3，同值 no-op）在桥稳定时重算，running 才恢复，地址随之下发。阻塞点不是内核删地址、不是 VLAN 过滤、也不是 `br0->fp.stuff` 重注入。

### 4.3 证据排序（对“为什么桥 UP 后仍未恢复”）

- **H-A（高，与 H-B 并列，需 D1 区分）**：post-up 重算**缺失或无效**（`0x1bc30` 的 auto-MAC update 分支未走到，或 `0x3195c` 的 update 因 `param_3=0` 未发）；net 的最后一次相关重算发生在桥仍 DOWN/未绑定 Iface 的窗口（C6）。
- **H-B（高，与 H-A 并列，需 D1 区分）**：post-up update 确实发出，但 net 先于内核 `RTM_NEWLINK` 处理该消息，读到旧的 Iface link 位（用户态消息通道与 netlink 通道的竞态）。
- **H-C（低）**：我方 `ndo_open` 调 `br_stp_enable_bridge`（厂商注释掉）改变了 carrier/netlink 时序，放大了 H-B 的窗口。
- **H-D（已排除）**：内核 bridge2 删地址 / VLAN 过滤拒绝地址 / bridge2 移植漂移 / fp.stuff 重注入。
- **共同点（已确认）**：无论 H-A 还是 H-B，失效都发生在“重建窗口内 net 把 running 算成 0、而地址判定前没有一次在 netlink 状态可见之后的重算”这一框架内；E3 在桥稳定后重算即恢复，二者都符合。

### 4.4 待证（不能写成结论）

- **D1**：E3 的“后置重算”确切入口是 net 自身对 set 的通用重算，还是 bridge2 在 live-path 中发出的某个通知。→ QEMU 动态实验（§6 Q0/Q1）。
- **D2**：CLI `set vlan-filtering=yes` 在 bridge2 内走 `0x3ddb0`（update=0）还是 `0x4d4b4`（update=1）。→ QEMU 断点/日志或对 bridge2 消息 ID 的进一步 REA。
- **D3**：官方 5.6.3 kernel 上同样序列是否也需要 no-op（即本限制是否官方原生行为）。→ stock RouterOS 基线（§6 Q2，需板卡波次；本报告不碰板）。
- **D4**：我方 `ndo_open` 的 STP 调用差异是否改变 net 的 Iface link 可见性。→ QEMU kprobe/ftrace（br_dev_open、br_ifinfo_notify）+ 地址状态对照。
- **D5**：net 处理 `RTM_NEWLINK` 后是否只更新 Iface `+0x2c`、而不重算 device `0x400`。→ 对 net 的 netlink 回调做 REA/动态定位（corpus 中未定位到明确写入点，需继续 REA，不排除在 libumsg）。

---

## 5. 修复/绕过设计选项（以已确认机制为前提）

> 红线提醒：官方 `net`/`bridge2` 二进制不可改（用户既有红线）。可动的是我方内核/模块与新增用户态组件；冻结层改动需 S-1。

### 选项 A：E3 作为“官方兼容绕过”正式化（零代码，短期）

- 内容：验收脚本在 `vlan-filtering` 值变化后，固定追加一次同值 `set vlan-filtering=yes`（no-op），再检查地址/数据面。
- 效果：板级已验证地址恢复、inet 出现、tagged 双向计数 PASS（`work/wp13d/wp12_board10_gsw_matrix_report.md:82-84`）。
- 代价/风险：这不是“官方序列无额外步骤”的 PASS；必须在台账 note 中写明该兼容步骤，不能宣称官方行为完全一致。
- S-1：不涉及。
- 适用：先让 IT-BR-02 的功能数据面闭环（tagged/untagged、frame-types/ingress-filtering），同时保留“序列差异”待证项。

### 选项 B：补一次 post-up 状态重放（推荐的真修方向，工程量中）

- 内容：新增一个很小的用户态 compat 组件（或扩展现有 compat 服务），监听内核 netlink 的桥 netdev UP 事件；在检测到“桥重建后 UP”时，按 bridge2 `FUN_00036ee0`/`FUN_00039558` 的官方消息格式（`0x10003` STAT_LINK + `0x10005` iface name + `0x10001=0xc`）向 net 发送一次 device update，触发 `FUN_0003ab20 → FUN_0002c458` 重算。
- 依据：C4（net 只听 RouterOS device update）、C6（重建后缺一次在 netlink 状态可见之后的有效重算）。
- 优点：不动官方二进制；不碰内核冻结层；与官方协议一致。
- 风险/待证：需要确认消息总线接入方式（`nv::Handler::sendCmd` 的 sender id/注册路径）、net 是否接受来自非 bridge2 进程的该消息、以及消息时序（须在 UP 的 RTM_NEWLINK 之后）。→ QEMU Q0/Q1 先做可行性验证。
- S-1：若只新增用户态组件，不需要；若需要在 packet_hook/switch 中增加 netlink 通知出口，需评估是否触碰冻结层。

### 选项 C：内核 bridge2 S-1 调整（仅在 D3 证明官方内核不同后启用）

- 候选改动：
  1. 让重建后的桥在 bridge2 的 pre-up update 之前就对 net 呈现 running（例如在 `br_add_bridge`/register 之后、update 之前设置 carrier/operstate，或在 legacy ioctl 14 路径延迟/重放状态）；
  2. 或在 `br_dev_open` 完成后触发一次可被 net 感知的状态通知。
- 注意：net 的重算入口是 RouterOS 消息而非 netlink（C4），纯内核 netlink 事件**不能**保证触发重算；选项 C 单独很可能无效，除非 D5 证明 net 的 netlink 回调会重算。
- S-1 要求：证据（本报告 + D3/D4/QEMU 复现）、S-1 豁免条目、可回滚 patch、对照官方二进制行为的说明；bridge2 在冻结的 generic layer，需按既有豁免流程。

### 选项 D：改官方 bridge2 二进制 / 改官方 net（排除）

- 触碰二进制红线，不做；仅作为“若官方确有 bug 且必须修”的最后手段记录，不进入本轮方案。

### 选项 E：调整配置顺序（“VLAN 先于 filtering / 地址最后”）

- 现状证据：E1 已经是“filtering 先、VLAN 后、地址最后”，仍失败；T2 的失败发生在值变化重建，而不是地址先后。
- 因此单纯的用户配置顺序（VLAN 先/地址先）不能绕过重建窗口；唯一已验证的绕过是 E3 的**同值重下发**。
- 可测试但预期收益低：VLAN 条目在 filtering=no 时先配好，再 set yes，再 no-op，再加地址（见 Q1 V3）。

### 推荐路线

1. **立即**：选项 A，让 IT-BR-02 的 tagged/untagged 功能验收先闭环，台账 note 明确“E3 no-op 兼容步骤”。
2. **QEMU 波次**：做 Q0/Q1（含选项 B 的消息格式可行性），同时拿到 D1/D2/D4/D5 的答案。
3. **板卡波次（另一波）**：做 Q2 stock 基线（D3），判定“官方原生是否也需要 no-op”。
4. 若 D3 证明官方不需要：按 D1/D5 结果选 B（优先）或 C（需 S-1）；若 D3 证明官方也需要：把 E3 写入官方序列说明，IT-BR-02 可按“官方序列 + 官方必要步骤”升级 PASS，不再要求代码修复。

---

## 6. QEMU/板级测试计划（升级 IT-BR-02 到 PASS）

> 遵循常设 S-5：硬件无关层先在 ax3lab QEMU 验证，再上板；板卡由另一波次执行，本报告不碰板。R-06 单飞；所有实验保持 lan4 不入桥，串口在线，不 saveenv。

### Q0：动态取证（QEMU，复现 T2 序列）

目标：判定 D1/D2/D4/D5。

- 环境：现有 6.18.60 compat QEMU（m2/wp12 框架），加载 packet_hook/switch/en7581_fp；使用官方 rootfs 的 net/bridge2。
- 观测点：
  1. 内核 kprobe/ftrace：`br_add_bridge`、`br_del_bridge`、`br_dev_open`、`br_dev_stop`、`dev_change_flags`、`br_ifinfo_notify` —— 记录 ifindex 与 UP 时序。
  2. net 侧：`net` 的 stdout/日志（console 或 `/log print`）抓 `"handle update has STAT_LINK, but cannot find Iface"`、`"added iface manually"`、`"stealing Iface"` 是否在重建窗口出现。
  3. 若 QEMU 内核支持 kprobe，可在 `FUN_0002c458`（net 二进制地址 0x2c458，需按加载基址换算）下 uprobe/断点；#140 若无 uprobes，改用 net 日志 + 时序推断（记录为限制）。
- 记录：每个事件的时间戳、ifindex、Iface 绑定状态、device `0x400` 值（可通过 CLI/地址 flags 间接观测）。

### Q1：序列矩阵（QEMU）

| 编号 | 序列 | 目的 |
|---|---|---|
| V1 | 建桥（filtering=no）→ 加地址 → set filtering=yes → 加 VLAN → 不加地址 | 复现 IT-BR-01 原序列；确认地址失效与重建 |
| V2 | 建桥（filtering=no）→ 加 VLAN（filtering 仍 no）→ set filtering=yes → **不再 set** → 加地址 | 测“VLAN 先于 filtering”的标准顺序，判定是否免 no-op |
| V3 | V2 + 一次同值 set filtering=yes | 验证 E3 绕过在标准顺序下同样有效 |
| V4 | 建桥时直接 `vlan-filtering=yes`（`add` 带该参数）→ 加端口/VLAN → 加地址 | 测“创建即过滤”是否避开值变化重建 |
| V5 | V2 后等待 60 s 再读地址；随后 debug shell `ip link set br0 down/up`；再读地址 | 判定是否有异步重算；判定 netlink link flap 是否能触发重算（D5） |

每项记录：CLI address flags、`ip -4 addr show br0`、CLI bridge R flag、`ip -d link show br0`（ifindex）、`bridge vlan show`、`dmesg`、tagged/untagged ping。

### Q2：stock RouterOS 基线（板卡波次，D3 的关键）

- 在 XG-040G-MD 上启动官方 RouterOS（stock，非 compat），执行与 V1/V2 完全相同的 CLI 序列；
- 记录 `/ip address print detail`（I 标志）、`/interface bridge print detail`（R）、以及是否必须再 set 一次；
- 判定：
  - stock 也需 no-op → 本限制为官方原生行为；IT-BR-02 的“官方序列”应包含该步骤，compat 不需代码修复；
  - stock 不需 no-op → 确认 compat 差异；进入选项 B/C。
- 该实验属于板卡波次，需单飞锁与串口兜底；本报告只给计划。

### Q3：IT-BR-02 PASS 判据（建议）

- **功能 PASS（带兼容绕过）**：V3/V4 任一序列下，`br0` 有 inet、地址无 `I`、tagged VLAN100 双向真实线缆 ping/计数 PASS、frame-types/ingress-filtering 语义 PASS；台账 note 明确记录“值变化后需同值重下发（E3）”的兼容步骤。
- **官方序列 PASS（无额外步骤）**：V2 或 V4 在不加 no-op 的情况下地址有效且 tagged 数据面 PASS；或选项 B/C 落地后 V2 通过。
- 台账升级动作不在本报告执行；建议由主 agent 在拿到 Q1/Q2 结果后更新 IT-BR-02 的 status/note，并保留“E3 步骤”或“修复提交”的可追溯引用。

### Q4：板级复核（另一波）

- 在 Q1/Q2 结论上，按既有 RAM-only 授权上板；拓扑保持单口桥（lan2），lan3 独立/VLAN 对端，lan4 管理不入桥；
- 复核项：VTU VID100 members、PCR/MFC、br0 inet、tagged 双向计数、无 Oops/WARN；
- 若采用选项 B 的用户态 shim，需在板级验证 shim 与官方 net 的消息兼容性和启动时序。

---

## 7. 待证清单（明确不可当结论）

| ID | 待证问题 | 现状 | 下一步 |
|---|---|---|---|
| D1 | E3 的后置重算入口（net 通用 set 重算 vs bridge2 live-path 通知） | 未定；E3 现象明确 | Q0/Q1 动态取证 |
| D2 | CLI set 走 `0x3ddb0`(update=0) 还是 `0x4d4b4`(update=1)；post-up 的 `0x1bc30` auto-MAC update 是否实际发生 | 强推断 0x3ddb0；`0x1bc30` 有条件分支，是否走到未证 | Q0；必要时补 bridge2 消息 ID REA |
| D3 | 官方 5.6.3/stock 上同序列是否也需 no-op | 未知；无 stock 记录 | Q2 板卡基线 |
| D4 | `ndo_open` 的 `br_stp_enable_bridge` 差异是否影响 net 的 Iface link 可见性 | 代码差异已确认，因果未证 | Q0 kprobe/ftrace；必要时 S-1 评估 |
| D5 | net 是否在 `RTM_NEWLINK` 回调中重算 device `0x400` | corpus 未定位到明确写入点；可能在 libumsg | 继续 REA net/libumsg + Q1 V5 |
| D6 | 选项 B 的消息总线接入可行性与 sender id 约束 | 未验 | Q0 原型；REA `nv::Handler` 发送路径 |
| D7 | E3 no-op 在“创建即 vlan-filtering=yes”序列下是否仍必要 | 未测 | Q1 V4 |

---

## 8. 引用索引

### 8.1 板级/记录

- `$S/board10_gsw_matrix/wp12_board10_gsw_matrix_report.md`（= 本地 `work/wp13d/wp12_board10_gsw_matrix_report.md`）§3/§4/§9。
- `$S/board10_gsw_matrix/10_t1_untagged/kernel_bridge_t1_join.txt:2-6`（br0 ifindex 47 + inet）。
- `$S/board10_gsw_matrix/10_t1_untagged/result.json:132`（47 + inet）。
- `$S/board10_gsw_matrix/20_t2_vlan/transcript.txt:47-92`（set yes / VLAN add / address add / I）。
- `$S/board10_gsw_matrix/20_t2_vlan/supp/workaround_states.json`（e1/e2/e3；48、I、inet）。
- `$R/work/cli_test_726/results.jsonl:1119`（IT-BR-02 PARTIAL note）。
- `E:/project/ipq_router/XG-040G-MD/fwdfast/doc/20261201_0107/HANDOFF.md:911-913`（B.5 原始框定）。

### 8.2 官方 net（REA corpus）

- `$R/work/pseudocode_user/nova__bin__net/functions/0x510fc.c:63-70`（`"interface down"` / `0x400`）。
- `.../0x2c458.c:25-41`（running `0x400` ← Iface `0x2c` bit0）。
- `.../0x3ab20.c:45-61,75-76,120`（STAT_LINK 消息、Iface 绑定、重算）。
- `.../0x2b0e4.c:13-28`（Iface 构造，`+0x2c=0`）。
- `.../0x3baf8.c:26-42`（按名查找/手工建 Iface）。
- REA 字符串搜索（net，pattern `vlan`）：无 `vlan-filtering`/`vlan_filtering`。

### 8.3 官方 bridge2（REA corpus）

- `$R/work/pseudocode_user/nova__bin__bridge2/functions/0x339b8.c:120,183-196,374-377,387`（vlan-filtering 字段、live/reinit 分支、尾 update）。
- `.../0x1e4d0.c:30,127`（bridgeDisable → FUN_0002b3c4）。
- `.../0x1e150.c:62-64`（bridgeEnable → FUN_0002bdb4）。
- `.../0x2bdb4.c:37,87,93,103,112`（add bridge → update → ioctl 14 bit4 → up）。
- `.../0x2b688.c:34`（`kernelSetFlags(flags | 0x41)`）。
- `.../0x2b3c4.c:22-34`（清 UP/RUNNING → ioctl 0x89a1 → update）。
- `.../0x39558.c:26-28`（`nv::Handler::sendCmd`）。
- `.../0x36ee0.c:54-66`（`0x10005` / `0x10003` 状态组装）。
- `.../0x3ddb0.c:292,356,390`（apply 调用传 0）；`.../0x4d4b4.c:451`（传 1）。
- `.../0x3f34c.c:94`（`vlan-filtering is disabled`，bridge2 字符串）。

### 8.4 我方源码

- `$K/net/bridge/br_vlan.c:946-977`（toggle 不碰地址）。
- `$K/net/bridge/br_ioctl.c:290-325`（legacy ioctl；315 行 bit4 toggle）。
- `$K/net/bridge/br_device.c:175-190`（我方 ndo_open 调 `br_stp_enable_bridge`）。
- `$R/work/fwdfast_kmod/bridge2/br_device.c:169-180`（厂商注释掉 stp enable）。
- `$R/work/fwdfast_kmod/bridge2/br_ioctl.c:219-230`（厂商直接赋值 stp_enabled + bit4 vlan toggle）。
- `$R/work/fwdfast_kmod/bridge2/br_vlan.c:843-877`（厂商 toggle 实现）。
- `$R/work/fwdfast_kmod/packet_hook/packet_hook.h:39-71`；`.../fastpath.c:383-413`（fp.stuff 分发；与地址缺口无关）。

（报告结束）
