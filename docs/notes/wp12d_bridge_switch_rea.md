# WP12-D §6-B.5 / §6-B.6 REA 与代码审计报告（只读）

- 角色：Subagent 6A（Read-Only REA & Code Audit）
- 日期：2026-11-30 / 2026-12-01（UTC 跨日）
- 目标板：Nokia XG-040G-MD（Airoha EN7581 / AN7581 GSW）
- 服务器：`ax3lab`（R-07：`ssh -F C:/Users/hwb/.ssh/config ax3lab`）
- 硬约束：未接触 `192.168.50.136`、串口、relay、`.lock`；未修改源码/Git/TFTP；仅只读分析。
- 交付物：本文件 `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/wp12d_bridge_switch_rea.md`

---

## 0. 结论速览

| # | 结论 | 置信度 | 关键证据 |
|---:|---|---|---|
| 1 | 前面板 `lan2/lan3/lan4` 就是 GSW 物理端口 `2/3/4`，CPU 口为 GSW `6`（经 GDM1/`eth0` 上送）；`ether2` 是 GDM1（switch CPU conduit），`ether3` 是 GDM4/lan1（EN8811H 2.5G），`pon1` 是 GDM2。 | 确定 | DTS `port@2/3/4/6`；`TC-INTERFACE-ETHERNET` 的 MAC 表；`en7581_gsw_regs.h:61-66` |
| 2 | RouterOS bridge 的端口成员关系经 `net` → `SIOCDEVPRIVATE 0x89FE` 子命令 `10` → `switch_port_set_isolation()` → `type->set_switched(set, clr)` 到达后端；`net` 只在这条路径上生成 128-bit 成员位图。 | 确定 | `switch_port.c:1875-1884`、`switch_core.c:357-410`、net `FUN_00066430` |
| 3 | **`en7581_fp` 后端的 `set_switched()` 与官方 alder 后端语义不一致**：官方消费第三个参数 `clr` 并把成员位图写入整组端口记录；当前实现消费 `set[0]` 且只编程调用端口自己的 `PCR_MATRIX`。结果是加入顺序不对称、离桥后矩阵残留、链路 up 后矩阵被重置为仅 CPU。 | 高（代码 + 厂商 REA 双重证据） | `en7581_gsw.c:1030-1052`、`en7581_gsw.c:1054-1100`、alder `0x111980`、vendor `0x105700` |
| 4 | **物理 `lan2 ↔ lan3` 短接时，把两口放进同一个 bridge 且 `protocol-mode=none` 必然形成 L2 环路/广播风暴**；软件 bridge 自身就会环（两口在同一广播域）。RSTP 是唯一在带内保护手段，但只有在 GSW `SSP_P` STP 状态正确编程、且 VLAN/矩阵不绕过 STP 时才安全。 | 确定（拓扑必然） | Linux bridge 转发语义 + `set isolation 0→1` 日志 + `br_stp` 状态 |
| 5 | **`vlan-filtering=yes` 的硬件卸载并未接通**：bridge2 走 switchdev 时，`switch.ko` 只接受 `PORT_MDB/HOST_MDB` 与 `PORT_MROUTER`，对 `PORT_VLAN` 返回 `-EOPNOTSUPP`，对 `SWITCHDEV_ATTR_ID_BRIDGE_VLAN_FILTERING` 也返回 `-EOPNOTSUPP`；在 7669 个已反编译 net 函数中，0x89FE 调用点只有子命令 `1`（STP）与 `10`（成员位图），没有 VLAN add/del/opts。因此 bridge VLAN 的 VTU/PVID/ACC_FRM 没有被 `hw=yes` 路径编程，VLAN 过滤实际是软件 bridge2 完成。 | 高（源码审计；未反编译函数中不排除遗漏） | `switch_dev.c:336-400`、net 0x89FE 的 4 个调用点、`switch_port_ioctl_private` 子命令 4/5/6 |
| 6 | `vlan-filtering=yes` 时 `br0` 无 inet **不是 bridge2 删除地址**：内核 `br_vlan_filter_toggle()` 不触碰 IPv4 地址；地址缺失发生在 RouterOS `net` 的地址下发/有效性状态机。最可能是“先加地址、后开过滤”导致地址被判 invalid 并从内核移除，后续加 VLAN 成员没有重新触发地址下发；“no-op set”在纯桥测试中本来就是让 bridge 进入 RUNNING/发布地址的必要步骤。 | 中高（有现象与源码排除；缺板级 netlink/地址抓包） | `br_vlan.c:946-975`、`br_input.c:45-103`、IT-BR-01 transcript、console `net/addrs`/kroute 日志 |
| 7 | `BR-03` 的 `fast_path_rx_slow` 双释放根因已定位并修复：旧 `custom_packet_hook_rx()` 在未 `skb_get()` 的情况下 `consume_skb()`，而 `br_handle_frame()` 的 default/STP 分支在调用后必然 `kfree_skb_reason()`；当前实现只做 `skb_to_fp_buf()` 拷贝、不碰 skb 引用，安全。 | 确定 | IT-BR-03 oops trace、`packet_hook/main.c:420-439`、`br_input.c:541-548`、WP10 验证 |
| 8 | `IT-BR-01` 的 peer→board 突发丢包仍是开放缺陷；它发生在 FDB 命中后的 bridge fast-path 本地投递路径（把帧重注入 `br0`），与 BR-03 同一 RX 快路径族。本轮给出三条可验证假设，未做板级定论。 | 待验证 | WP10 `verify-br01.json`、`fast_path.c` 快路径、`packet_hook` 分发 |

---

## 1. 证据、路径与哈希

### 1.1 代码/语料根

| 变量 | 路径 |
|---|---|
| `$R` | `/home/free/xg-040g-md/fwdfast_rea` |
| `$W` | `$R/work/fwdfast_kmod` |
| `$K` | `$R/ros-kernel/linux-6.18.60-realdev` |
| 7.26 用户态伪代码 | `$R/work/pseudocode_user/nova__bin__net/`、`.../nova__bin__bridge2/` |
| 5.6.3 厂商模块伪代码 | `$R/work/pseudocode/lib__modules__5.6.3__.../` |
| B4/B5 证据 | `$R/work/cli_test_726/`、`$W/realdevice_merge/staging/wp10/` |

### 1.2 本报告引用文件的 SHA-256

| 文件 | SHA-256 |
|---|---|
| `$W/en7581_fp/en7581_gsw.c` | `2c1d1ce5abc78cb3892c92f497cc277a1104f13a24240b85cd3d791916777812` |
| `$W/en7581_fp/en7581_gsw_regs.h` | `200a3e8bf7de7db93a6f476f96cf8251fadb5012373db7128e05e873acf32827` |
| `$W/switch/switch_core.c` | `5feffe8bd8ed20685618d633364e8b6e48bfb2e6f77799ff50e12dfd21c40bc2` |
| `$W/switch/switch_port.c` | `cc6e43019db5e0a948d1912e4395032ae41e4fe80b691bbfa8c9ca8e72cf15fa` |
| `$W/switch/switch_dev.c` | （审计引用，见 §5） |
| `$W/packet_hook/main.c` | `cbdfa41a23808028d4132c161a583c9279df2dc8c0b3faeca88dcacf1b1b69db` |
| `$W/packet_hook/fastpath.c` | `3c38fb678d16dd3a0d57e25f153042994d90187f9ea13155e8e83aa2750e4887` |
| `$W/packet_hook/skb_bin.c` | `39bf5cfd02817965b938f885893ccaed42ce395449d5938a22a4da6a10e2917c` |
| `$K/net/bridge/br_vlan.c` | `08a2c239c1a81375acd0762fb19929f0ab5da146ac2fdae977e4ef0e290d253c` |
| `$K/net/bridge/br_input.c` | `1ee1d0403fcaf41d0d50f64b68c2acafd1deeefe7afac04ce59077c97f3c881b` |
| `$K/net/bridge/fast_path.c` | `39ef1a4f60bbbc048c905ccd86f381a3fca27d26bd41600035728774ee3652f6` |
| `$K/net/bridge/br_ioctl.c` | `8ae881630c9a2d4639e34b6469e735c4bb6e945ee63024cd6fb8fd9a5561983f` |
| `$K/net/bridge/br_netlink.c` | `6ddb7ac2455592984bd3a2f7cdf036199de717acb09ead74499a797a964100bd` |
| `$K/arch/arm64/boot/dts/airoha/en7581-xg-040g-md-fp.dts` | `7dca67131553cbe85d762f0d691eb5067465b84efd91f326c950d059bddeda3b` |
| 厂商 `switch.ko` `FUN_00105700`（`0x105700`） | `405b5be7f1b60282150ef2dec2c9b586a715f8d7bd538d9e6c146a1c241ae777` |
| 厂商 `switch.ko` `switch_port_ioctl`（`0x106800`） | `735e145b799df9dcd64ae566896ea2e2487d5142eabf172518129a5a3c4d8bfd` |
| 厂商 `alder_eth.ko` `ppe_ops_set_switched`（`0x111980`） | `292983965c92337cc27d2a3551eb51303a6368adc0e6963c9b8fb6780bb9fc62` |
| `$W/alder_eth/alder_switch_ops.c` | `6edb4d9c20064ba66982ae6ad824b0fb538e758da22b6c9d562eec9f53fd326f` |
| `$W/bridge2/br_vlan.c` | `51861aa13d5f11e3ecfe1f069b7b119481df0a8ad03d47a1f556a4507f65adce` |
| `$W/bridge2/br_ioctl.c` | `e1d0c58326951b0206e1d0dfcbcfedad1c0a219cedf5c447850c1b0833184b28` |
| `$W/bridge2/br_input.c` | `b0587924e7b4d60de85552013e9620e3bd314200e58e57fa5124c0d491d9bf6d` |
| `evidence/IT-BR-01/transcript.txt` | `592b26c11d8826c75d82ea57f9993a072b224c1900dff9bd6eeafc1ff7864766` |
| `evidence/IT-BR-03/serial-oops.txt` | `b2a2558c6c9499f40a3d7e094f3a60dcb5558d0d922d2da0a9b4c6100b40502e` |
| `staging/wp10/wp10-verify.log` | `d7fade64a844c2c44bb2943fa0cfcdf0a74f3c7cafbf880405e8124cd165daaa` |
| `staging/wp10/packet_hook_ownership.wp10.diff` | `ea392c0fb4a1332314c633c847d90f17d3cee8f31621c5bfaecc10351a106df6` |

### 1.3 当前物理接线（用户 2026-11-30 确认）

| 板端接口 | 内核 netdev | RouterOS 名 | 物理含义 | 当前连接 |
|---|---|---|---|---|
| GSW port 2 | `eth2` | `lan2` | 1G 前面板 | 与 `lan3` 用网线短接 |
| GSW port 3 | `eth3` | `lan3` | 1G 前面板 | 与 `lan2` 短接 |
| GSW port 4 | `eth4` | `lan4` | 1G 前面板 | 管理 `192.168.50.136` |
| GSW port 6 | （隐藏） | `switch1-cpu` | CPU 口 → GDM1 | — |
| GDM1 | `eth0` | `ether2` | switch CPU conduit | 内部 |
| GDM4 / EN8811H | `eth1` | `ether3` | 2.5G 前面板（DTS `lan1`） | OpenWrt peer `192.168.70.2` |
| GDM2 | `eth5` | `pon1` | PON 数据面 | 无光纤 |

此表由 DTS、`TC-INTERFACE-ETHERNET` transcript 与 B4 报告共同确认：

- `TC-INTERFACE-ETHERNET/transcript.txt`：`ether2 02:DD:57:D4:B6:F6`（default-name `ether1`），`ether3 02:DD:57:D4:B6:F8`（default-name `ether2`），`lan2 A2 / lan3 A3 / lan4 A4`，`pon1 F7`。
- `B4_REPORT.md`：管理 `192.168.50.136 (lan4/eth4)`；peer 侧 `eth4 -> board lan3`（B4 执行期）；当前用户接线把 peer 改到 `ether3`（GDM4）。

---

## 2. 前面板端口 → GSW 端口 → PCR/MFC

### 2.1 DTS 事实

`$K/arch/arm64/boot/dts/airoha/en7581-xg-040g-md-fp.dts`：

- `switch@1fb58000`，`compatible = "rb,switch-mt7531ae"`，`reg = <0 0x1fb58000 0 0x8000>`（GSW 窗口）。
- `port@2`：`reg=<2>`，`phy=<&gsw_phy2>`，`default-name="ether4"`，`label="lan2"`，`ros-name="lan2"`（行 1633-1643）。
- `port@3`：`reg=<3>`，`label="lan3"`（行 1645-1655）。
- `port@4`：`reg=<4>`，`label="lan4"`（行 1657-1669）。
- `port@6`：`reg=<6>`，`ethernet=<&gdm1>`，`hidden`，`fixed-link { speed=<10000>; full-duplex; pause; }`（行 1673-1684）。

`switch_init_of_port()`（`switch/switch_port.c:2682-2740`）从 DT `reg` 读端口号；`switch_port_create()`（`switch_port.c:2458+`）把该号写入 `port->id`（`+0x70a`）。类型 id 51（0x33）不触发 `type->id 4..8/0x16` 的 `id++` 规则，所以：

- `lan2` → `switch_port->id = 2`
- `lan3` → `switch_port->id = 3`
- `lan4` → `switch_port->id = 4`
- 隐藏 CPU → `id = 6`

**注意（审计发现）**：`en7581_main.c:486` 的注释写“front-panel ids on this board are 5..7”。这与 DTS `reg=2/3/4` 和 `br0` 端口日志 `port 1(eth2)`、`port 2(eth3)` 不一致；`5/6/7` 是 RouterOS `net` 的 store 键（`net/switch-ports:5/6/7`），不是 `switch_port->id`。当前后端用 `port->id & 0x7`，若真有代码把 5..7 当作 `port->id` 传入，会写到 GSW port5/CPU6/port7（不存在/CPU），属于**隐性风险**。建议后续修正注释并在后端加 `id ∈ USER_PMAP` 的 `WARN_ON`。

### 2.2 寄存器与位图

`$W/en7581_fp/en7581_gsw_regs.h`：

- `EN7581_GSW_NUM_PORTS 7`（行 61）
- `EN7581_GSW_CPU_PORT 6`（行 65）
- `EN7581_GSW_USER_PMAP (BIT(2)|BIT(3)|BIT(4))`（行 66，即 `0x1C`）
- `MT7530_PCR_P(x) (0x2004 + x*0x100)`（行 285）
- `PCR_MATRIX(x) ((x & 0xff) << 16)`、`PCR_MATRIX_MASK PCR_MATRIX(0xff)`（行 296-299）

`$W/en7581_fp/en7581_gsw.c`：

- `gsw_port_matrix()`（行 608-616）写 `MT7530_PCR_P(id)` 的 bit16..23，并**全局**写 `MT753X_MFC` 的 `BC_FFP/UNM_FFP/UNU_FFP`，`ffp = members & (USER_PMAP|BIT(CPU))`。
- `gsw_dsa_common_half()`（行 707-757）把每个用户口 PCR 清 0，CPU 口 PCR=`USER_PMAP`，PVID 默认。
- `gsw_ffsw_half()`（行 765-826）把用户口初始化为 **CPU-only**：`PCR_MATRIX(BIT(CPU_PORT))`；CPU 口强制 10G/full，`PCR_MATRIX(USER_PMAP)`。
- `en7581_gsw_cpu_port_config()`（行 665-703）：CPU 口 `PVC_PORT_SPEC_TAG`、`MT7531_CFC CPU_PMAP`、`CPORT_SPTAG_CFG` 双向 special-tag、`AGC LOCAL_EN`。

即默认状态：**用户口之间不互通，只到 CPU**。这与 B4 “front-panel port-to-port default matrix CPU-only”完全一致。

### 2.3 TX special tag

`en7581_gsw_latch_tx_tag()` / `en7581_gsw_tx_tag_value()`（`en7581_gsw.c:1186-1208`）：

```
SP_TAG = (tpid << 8) | (1 << port)      // port = 2/3/4
```

`EN7581_SP_TAG(_tpid,_pmap) (((_tpid & 0xff) << 8) | (_pmap & 0xff))`（`en7581_gsw_regs.h:628`）。

这与 Linux DSA `net/dsa/tag_mtk.c` 的 MT7530 4 字节 tag 前两字节完全一致：`mtk_tag[0]=xmit_tpid`、`mtk_tag[1]=(1<<dp->index) & 0x3f`。因此端口号 2/3/4 的编码本身正确（但见 §7 的 ATU 污染假设）。

---

## 3. Bridge 成员关系如何到达硬件（控制面链路）

### 3.1 用户态 `net`：`0x89FE` 子命令 10

`$R/work/pseudocode_user/nova__bin__net/functions/0x66430.c`（`FUN_00066430`）：

1. `FUN_000611a4(param_2,0)` 取当前 port 的 netdev 对象（名字在 `+0xc`）。
2. 遍历 bridge 的 port 列表，`FUN_00060d88(*(param_2+0x104), *puVar3)` 把每个成员 port 映射为 `u32` id；若 `<0x80`，置位 128-bit 位图 `auStack_30[id>>5] |= 1 << (id&31)`。
3. 通过 `FUN_00029d90(name, 0x89FE, 10, bitmap_ptr)` 发出 8 字节描述符 `{sub=10, arg=bitmap_ptr}`。

`switch_port_ioctl_private()`（`$W/switch/switch_port.c:1777+`）的 `0x89FE` 子命令 10（行 1875-1884）：

```c
u8 bitmap[16];
copy_from_user(bitmap, (void __user *)arg, sizeof(bitmap));
memcpy(port->iso_bitmap, bitmap, sizeof(bitmap));
switch_port_set_isolation(port, port->iso_prev);
```

`switch_port_set_isolation()`（`$W/switch/switch_core.c:357-410`）：

```c
memcpy(snap, mac->iso_bitmap + 0x10, sizeof(snap));   // group 1 快照
if (old)  clear_bit(port->id, mac->iso_bitmap + old*16);
port->iso_prev = iso;
if (iso)  set_bit(port->id, mac->iso_bitmap + iso*16);

memcpy(clr, snap, sizeof(clr));
if (iso) set_bit(port->id, clr); else clear_bit(port->id, clr);
bitmap_or(set, snap, clr, 128);                       // set = snap | clr
type->set_switched(port, set, clr);
```

厂商 `switch.ko` 的同一函数在 `0x105700`（`FUN_00105700`）逐行对应：

- 快照：`local_20/uStack_18 = *(u64*)(mac+0x4d88)`（`mac->iso_bitmap + 0x10`，group 1）。
- `port->iso_prev` 在 `port+0x728`，`port->isolation` 在 `port+0x720`，`port->iso_bitmap` 在 `port+0x730`。
- `set_switched` 槽在 `switch_type+0x50`，`set_isolation` 槽在 `+0x58`。
- `set = snap | clr`，`clr` 是把本端口 bit 按 `iso` 置/清后的 group 1 位图。

控制台日志已经验证这条链路真实发生：

```
[ 1675.063749] eth2: set isolation from 0 to 1
[ 1675.068287] eth3: set isolation from 0 to 1
bridge-vlans:2 wr 94
bridge-vlans:3 wr 94
```

（`/home/free/real/wp9b/wp9d-b4-console.log:15908` 附近；`set isolation` 来自 `switch_core.c:370-373` 的 `printk`。）

### 3.2 官方 alder 后端的 `set_switched` 语义（关键 REA）

`$R/work/pseudocode/lib__modules__5.6.3__drivers__net__alder_eth/functions/0x111980.c`（`ppe_ops_set_switched`，源码整理见 `$W/alder_eth/alder_switch_ops.c:630-662`）：

```c
static int ppe_ops_set_switched(struct switch_port *port,
                                unsigned long *set, unsigned long *clr)
{
        u8 *e = alder_ppe_opts;
        u32 mask;
        u32 i = 0;

        (void)port;
        (void)set;                 // <-- 官方忽略 set
        if (!clr) return 0;
        mask = (u32)*clr;          // <-- 使用 clr（新的成员位图）

        do {
                u32 v = mask;
                for (;;) {
                        i++;
                        e[0] = (u8)v;
                        if (i == 7) { ppe_apply_port_opts(); return 0; }
                        e += 0x14;
                        if ((mask >> (i & 0x1f)) & 1) break;
                        if (e[0]) FUN_001110e4(i);
                        v = 0;
                }
        } while (1);
}
```

要点：

1. **官方消费第三个参数 `clr`，不是第二个 `set`。**
2. 官方在一次调用里遍历 port 记录 1..6（记录 stride 0x14），即**按新的成员位图整体更新所有端口**，不是只更新调用端口。
3. `clr` 在 switch.ko 中的含义就是“本次操作后的 group 成员位图”：
   - 加入（iso 非 0）：`clr = snap | BIT(port)`，即包含新成员的全组。
   - 离开（iso = 0）：`clr = snap & ~BIT(port)`，即不含离开端口的新组。
4. `set = snap | clr` 在加入时等于 `clr`，在离开时仍包含旧端口（`snap`），所以**离开场景用 `set` 是错的**。

PONWRT 的 Project A `ffsw_rebuild_matrices()`（`/home/free/xg-040g-md/src/ponwrt/build_dir/.../drivers/net/ffsw/ffsw_mt7530.c:575-650`）也是“每次成员变化，从 bridge 成员关系重建每个端口的完整矩阵”，与本结论一致。

### 3.3 当前 `en7581_fp` 实现的偏差

`$W/en7581_fp/en7581_gsw.c:1030-1052`：

```c
int en7581_gsw_port_set_switched(struct switch_port *port,
                                 unsigned long *set, unsigned long *clear)
{
        struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
        unsigned long flags;
        u32 members = BIT(EN7581_GSW_CPU_PORT);

        (void)clear;                                     // <-- 忽略官方使用的 clr

        if (!fp) return -ENODEV;
        if (gsw_port_is_cpu(port)) return 0;

        if (set)
                members |= (u32)set[0] & EN7581_GSW_USER_PMAP;  // <-- 使用 set

        spin_lock_irqsave(&fp->gsw_lock, flags);
        gsw_port_matrix(fp, port->id & 0x7, members);     // <-- 只写调用端口
        spin_unlock_irqrestore(&fp->gsw_lock, flags);
        return 0;
}
```

偏差与后果：

| 场景 | 官方行为（alder） | 当前 en7581 行为 | 后果 |
|---|---|---|---|
| lan2 先加入 bridge | `clr={2}`，更新整组记录；lan2 矩阵=CPU\|2 | `set={2}`，只写 PCR2=CPU\|2 | 一致 |
| lan3 随后加入 | `clr={2,3}`，更新整组；PCR2/PCR3 都=CPU\|2\|3 | `set={2,3}`，只写 PCR3=CPU\|2\|3；PCR2 仍=CPU\|2 | **不对称**：lan3→lan2 可硬件直转，lan2→lan3 不能 |
| lan3 离开 bridge | `clr={2}`，PCR3 清为 CPU-only | `set={2,3}`（snap 含旧成员），PCR3 保持 CPU\|2\|3 | **离桥残留**：lan3 仍可把帧硬件送进旧 bridge |
| 端口 link up | 由 bridge/成员事件重放 | `en7581_gsw_port_set_enabled()` 在 `state!=0` 时把 PCR 重置为 **CPU-only**（`en7581_gsw.c:1077-1081`） | 链路 flap 后成员矩阵丢失，直到 net 再次下发 sub10 |
| MFC 泛洪位图 | 整组更新 | 每次 `gsw_port_matrix()` 用当前端口的 `members` 覆盖全局 `MT753X_MFC` | 最后一次调用决定泛洪位图；若部分成员位图不一致，BUM 泛洪不对称 |

`en7581_gsw_port_set_enabled()` 的 `state==0` 分支还会把 PCR 清 0（`en7581_gsw.c:1074-1076`），这与“端口 down 后仍属 bridge”的正常语义冲突；官方后端通常保留成员关系，等端口 up 后重放。

### 3.4 建议的后端修正（设计，不在本报告实施）

```c
int en7581_gsw_port_set_switched(struct switch_port *port,
                                 unsigned long *set, unsigned long *clear)
{
        struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
        unsigned long flags;
        u32 members, ffp;
        int i;

        if (!fp) return -ENODEV;
        if (gsw_port_is_cpu(port)) return 0;

        /* 官方 alder 语义：第三个参数 clr 才是操作后的成员位图。 */
        members = (u32)((clear ? clear[0] : set[0]) & EN7581_GSW_USER_PMAP);

        spin_lock_irqsave(&fp->gsw_lock, flags);
        for (i = 0; i < EN7581_GSW_NUM_PORTS; i++) {
                u32 m;
                if (!(EN7581_GSW_USER_PMAP & BIT(i)))
                        continue;
                m = (members & BIT(i)) ? (members | BIT(EN7581_GSW_CPU_PORT))
                                       : BIT(EN7581_GSW_CPU_PORT);
                gsw_rmw(fp, MT7530_PCR_P(i), PCR_MATRIX_MASK, PCR_MATRIX(m));
        }
        ffp = members | BIT(EN7581_GSW_CPU_PORT);
        gsw_rmw(fp, MT753X_MFC,
                BC_FFP_MASK | UNM_FFP_MASK | UNU_FFP_MASK,
                BC_FFP(ffp) | UNM_FFP(ffp) | UNU_FFP(ffp));
        spin_unlock_irqrestore(&fp->gsw_lock, flags);
        return 0;
}
```

并建议：

1. `en7581_gsw_port_set_enabled()` 的 up 分支从 `port->mac->iso_bitmap + 0x10` 重放当前 group 成员矩阵，而不是写 CPU-only。
2. down 分支保留成员矩阵（只关 PMCR/PSC），不要清 PCR。
3. `gsw_port_matrix()` 要么只做单端口写、由调用者负责 MFC；要么把 MFC 写成**全组并集**，避免最后写入者覆盖。
4. 增加只读调试出口（例如 `debugfs/en7581_gsw/matrix`）导出每个用户口的 `PCR/PMCR/PSC/PPBV1/PVC/SSP`，下一 boot 用于验证，不改验收路径。
5. 修正 `en7581_main.c:486` 的 5..7 注释，并加 `port->id ∈ USER_PMAP` 的启动断言。

---

## 4. 物理 `lan2 ↔ lan3` 短接的环路分析（用户重点）

### 4.1 同一 bridge、`protocol-mode=none`

结论：**必然环路/广播风暴，禁止执行。**

原因分两层：

1. **Linux 软件 bridge 层**：`br0` 同时拥有 `eth2(lan2)` 与 `eth3(lan3)`，而两口被外部网线短接。任何广播/未知单播/组播帧进入任一口，bridge 会从另一个口泛洪；帧经网线回到第一口，再次进入 bridge，形成无限循环。这个循环与 GSW 矩阵无关——即使 PCR 全是 CPU-only，所有帧都上 CPU，软件 bridge 仍会环。
2. **GSW 硬件层**：如果 `set_switched` 把两口矩阵编成互相包含，硬件也会直接 L2 转发，形成第二条环路，并可能把 CPU 从环路中“旁路”掉，使 storm 更难被软件 STP 抑制。

后果：广播风暴、CPU 软中断饱和、管理面 SSH 可能被拖死；`allow-fast-path=no` 不能阻止 L2 泛洪；只能靠 RSTP/不桥接/物理断开。

### 4.2 同一 bridge、RSTP（默认）

RSTP 会在 `lan2/lan3` 之间选一个 designated、另一个 alternate/backup，并把非转发口的 Linux `p->state` 置为 blocking。是否真正无环，还取决于 GSW：

- `net` 通过 `0x89FE` 子命令 `1` 下发端口 STP：
  `switch_port_ioctl_private()` case 1（`switch_port.c:1814-1822`）：
  ```c
  if (arg & BIT(7)) port->flags2 |= 1;
  switch_port_sync_stp(port, (arg >> 2) & 0x1f, arg & 3, !((arg >> 7) & 1));
  ```
  `switch_port_sync_stp()`（`switch_core.c:252-300`）在 `port->flags2 & 1` 时调用 `type->set_stp(port,0,state)`；`en7581_gsw_set_stp()`（`en7581_gsw.c:1240-1256`）写 `MT7530_SSP_P(id)` 的 `FID_PST(FID_BRIDGED, state&3)`。
- MT7530 硬件 STP 枚举（PONWRT `mt7530.h:275-280`）：`DISABLED=0, BLOCKING/LISTENING=1, LEARNING=2, FORWARDING=3`。
- 只有在 `SSP_P` 对 blocked 端口生效、且 PCR 矩阵不绕过 SSP 时，硬件才不会把 blocked 口的帧转发到 forwarding 口。**本轮无法从寄存器证明这一点**（switch 子菜单缺失、无寄存器 dump）；B4/WP10 的 RSTP 测试只证明了“不崩、能收敛”，没有证明“硬件无环”。

`BR-03` 就是 RSTP 场景下 blocked 端口收到 IPv4 帧触发的旧双释放缺陷（见 §6），现已修复；但这不代表 RSTP + 短接线可以安全跑吞吐。

### 4.3 同一 bridge、VLAN 分离（例如 lan2 pvid=100，lan3 pvid=200）

用户提出的“不同 VLAN/PVID 避免 L2 环”思路在**软件 bridge** 层成立：没有共同 VLAN，就不会在两口之间泛洪。但当前实现的硬件层有两个风险：

1. **bridge VLAN 没有硬件卸载**：`switch.ko` 的 switchdev 只接受 MDB/MROUTER，`PORT_VLAN` 返回 `-EOPNOTSUPP`；`net` 的 0x89FE 调用点没有 VLAN add/del/opts（只有 1 和 10）。因此 MT7531 的 VTU/PVID/ACC_FRM **没有被 bridge 路径编程**（见 §5）。
2. **PCR 矩阵是 VLAN 无关的**：如果 `set_switched` 把 lan2/lan3 编进同一矩阵，硬件可能在任何 VLAN 过滤之前就把帧从 lan2 直转到 lan3，绕过软件 VLAN 隔离，重新形成环路。

因此：**VLAN 分离不能作为当前实现的“无环保证”**；在 VTU/ACC_FRM 未验证前，禁止把短接的 lan2/lan3 同时放进一个 bridge（即使 VLAN 不同）。若要做，必须先用串口兜底并抓 `SSP/VTU/PCR` 寄存器，确认硬件在 ingress 就丢弃跨 VLAN 帧。

### 4.4 安全拓扑（推荐）

| 拓扑 | 配置 | 是否有环 | 能验证什么 | 风险 |
|---|---|---|---|---|
| **T1（推荐，功能/VLAN）** | `br0` 只含 `lan2`；`lan3` 保持独立（可建 `/interface vlan` 子接口） | 无 | 真实线缆 `lan3 → lan2 → CPU → br0`；untagged/tagged 入桥；VLAN filtering；地址下发 | 低（不碰 lan4） |
| **T2（RSTP 回归）** | `br0` 含 `lan2+lan3`，`protocol-mode=rstp` | 由 RSTP + SSP 决定 | STP 角色/状态、BR-03 崩溃回归、收敛 | 中（硬件 STP 未证明；串口兜底） |
| **T3（硬件直转，需改接线）** | 两口分别接**两个可控主机**（如 lan2 与 lan4），无外部短接 | 无 | PCR 矩阵直转吞吐、CPU 口计数是否持平 | 中高（lan4 管理地址会失效；需改接线/带外管理） |
| **T4（不建议）** | `br0` 含 `lan2+lan3`，`protocol-mode=none` | **有** | 无（只会风暴） | 高 |
| **T5（不建议）** | `br0` 含 `lan2+lan3`，VLAN 分离 | 软件无、硬件未证 | 不能作为无环保证 | 高 |

### 4.5 对 `IT-DP-01` 的重新定义建议

原用例目标：`lan2↔lan4` 硬件直转 ≥600 Mbps（历史 604.9–701.5 Mbps），CPU 通道计数基本不增长。

在当前接线（lan2 与 lan3 短接、lan4 管理、ether3 peer）下：

- **无法安全测量硬件直转吞吐**：把 lan2/lan3 放同一 bridge 必环；把 lan4 拉进 bridge 会切断管理。
- 因此 `IT-DP-01` 应继续记为 **E（环境/拓扑不满足）**，或改成两个子用例：
  1. **DP-01a（功能，T1）**：`br0` 只含 lan2；`lan3` 独立/VLAN；从 lan3 侧注入 untagged/tagged 帧，验证 `lan3→线缆→lan2→CPU→br0` 的真实收包、VLAN 过滤、地址可达。通过标准是功能与计数，不是 ≥600 Mbps。
  2. **DP-01b（吞吐，T3）**：只有增加第二个可控主机、且移除 lan2↔lan3 短接线后才执行；bridge 含 lan2+lan4 或两个非管理口；60 s 双向；记录端口 MIB、CPU 口计数、丢包/时延；目标 ≥600 Mbps 且 CPU 计数基本不增长。
- 在不改接线的条件下，任何“lan2↔lan3 直转吞吐”的数字都不可信（必然包含环路/CPU 重注入），不应写入验收。

### 4.6 `IT-DP-02`（2.5G↔lan2）现状

`ether3` = GDM4/EN8811H 2.5G，但 peer 是 1G OpenWrt；`ether2` = GDM1（switch CPU conduit），不是外部 2.5G 口。原用例要求 2.5G 源/宿经 lan2→lan3 转发，当前无 2.5G 对端，仍为 **E**。若后续用 2.5G USB 网卡接 `ether3`，也只能验证 GDM4↔CPU，不是 GSW 前面板直转。

---

## 5. `vlan-filtering=yes` 地址缺口与 VLAN 卸载现状（IT-BR-01/02）

### 5.1 现场现象（B4 / WP10）

`evidence/IT-BR-01/transcript.txt`：

- 纯桥（`vlan-filtering=no`）：
  - `br-test` 含 `lan2/lan3`，`/ip address add 192.168.70.1/24 interface=br-test`；
  - board→peer `3/3`；peer warm-up `1/1`；peer 3-ping burst `0/3`（RX 突发缺陷）；
  - `compat: kroute 192.168.70.0 dev br0`（console log 行 3100 附近），说明地址确实进入内核。
- `vlan-filtering=yes` 后：
  - `/interface bridge print detail` 的 flags 从 `0 R` 变成 `0`（**丢失 R/RUNNING**）；
  - `/ping 192.168.70.2` 返回 `22 (Inval...)`；peer ping `192.168.70.1` 100% 丢；
  - tagged VLAN100：peer 从 `eth4.100` ping `192.168.100.1` 100% 丢；
  - `/proc/net/dev` 中 `br0` RX 为 0，只有切换前的 TX 计数（746 B / 7 包）；
  - 在多次 console 记录中，VLAN 测试的 `net/addrs:N wr 65` 之后**没有** `compat: kroute 192.168.100.0 ...` 日志；而纯桥地址后有 kroute 日志。这支持“内核没有装上网关地址”。

注：`kroute_worker()` 只对尚未 `added` 的前缀记录日志（`/home/free/xg-ros/scripts/compat_init.c:926+`），因此缺少日志不是绝对证明，但结合 `br0` 无 R、ping EINVAL，证据方向一致。

### 5.2 内核侧排除项：bridge2 不会删除地址

`$K/net/bridge/br_vlan.c:946-975` 的 `br_vlan_filter_toggle()`：

- 只做 `br_opt_toggle(BROPT_VLAN_ENABLED)`、`switchdev_port_attr_set()`、`br_manage_promisc()`、`recalculate_group_addr()`、`br_recalculate_fwd_mask()`；
- **没有任何 `inet`/地址/路由操作**。

`br_ioctl.c:290-323` 的 legacy `BRCTL_SET_BRIDGE_STP_STATE`（bit4 = VLAN filtering）也只调 `br_vlan_filter_toggle()`，不删地址。

`br_netlink.c:1326-1336` 的 `IFLA_BR_VLAN_FILTERING` 同样只调 `br_vlan_filter_toggle()`。

因此：**内核 bridge2 不是“br0 无 inet”的直接原因**。地址要么从未被 `net` 下发，要么被 `net` 主动删除/标记 invalid。

另外，`$W/bridge2/` 与厂商 GPL `bridge2` 源码逐文件一致（WP12-C 快勘已 cmp）；本报告再次确认 `br_vlan.c`/`br_ioctl.c`/`br_input.c` 的厂商逻辑与 6.18 端口一致（仅 6.18 API/扩展差异）。所以**不是 bridge2 移植漂移**。

### 5.3 地址缺口的可能原因（按置信度排序）

#### H1（高）：`net` 的地址有效性/顺序状态机

事实链：

1. 纯桥测试中，创建 bridge + 加 port 后，必须先执行一次 `/interface bridge set ... vlan-filtering=no`（no-op）才会让 RouterOS 把 bridge 发布为 RUNNING 并下发地址。WP10 脚本注释明确写了这一点：
   `staging/wp10/wp10_verify.py:278-280`：
   > “B4 ran this explicit no-op set before the address; it forces the RouterOS net re-apply that publishes the bridge as RUNNING.”
2. IT-BR-01 的顺序是：先加地址（过滤关闭）→ 再 `vlan-filtering=yes` → 再加 VLAN 成员 → 再建 vlan100/加地址。
3. 开启过滤后 bridge 的 R 标志消失，地址 ping 返回 EINVAL，说明 `net` 认为地址不再有效；而内核不会因过滤开关删地址。

推断：`net` 在 `vlan-filtering=yes` 时要求 bridge 自身先成为某个 VLAN 的成员（或者要求 bridge 处于可运行状态）才认为 L3 地址有效；先加的地址在开关时被移除/标记 invalid，后续 `bridge vlan add ... untagged=br-test` 没有触发地址重新下发。官方 RouterOS 上，地址在 VLAN 成员补齐后通常会重新生效；本 compat 可能缺少一次状态重放。

验证实验（下一 boot，见 §5.5 E1/E2/E3）：
- 先 `vlan-filtering=yes` + VLAN 1 untagged=br-test，再 `add address`；若 inet 出现，H1 成立。
- 或先加地址、开过滤后再 `disable/enable` 地址或再做一次 no-op set；若 inet 恢复，H1 成立。

#### H2（中高）：`net` 认为 bridge 不 RUNNING（缺少 VLAN offload 能力/通知）

- `br0` 的 R 标志来自 `net` 的设备状态机，可能依赖：
  - 内核 `IFF_RUNNING`/`IFLA_OPERSTATE`；
  - 或 switch 的硬件卸载能力（`hw=yes` + `vlan-filtering`）。
- 当前 `switch.ko` 对 `SWITCHDEV_ATTR_ID_BRIDGE_VLAN_FILTERING` 和 `PORT_VLAN` 都返回 `-EOPNOTSUPP`（`switch_dev.c:354-355, 393-395`），`net` 可能因此把 bridge 判为“未运行/未就绪”，从而不下发地址。
- 也可能是 legacy ioctl 路径没有发出 `RTM_NEWLINK`/bridge info 通知，`net` 没收到状态变化；`br_ioctl.c` 的 `BRCTL_SET_BRIDGE_STP_STATE` 确实没有 `br_ifinfo_notify()`（厂商同样没有）。

验证实验（E4）：在 debug shell 读 `/sys/class/net/br0/{flags,operstate,carrier,uevent}`、`ip -d link show br0`、`bridge vlan show`，确认内核 br0 是否真的 UP/RUNNING、VLAN 表是否存在；同时抓 `net` 的 `RTM_NEWADDR` 是否发出（可用 `ip monitor address` 或临时内核 trace，但不是验收改动）。

#### H3（中）：bridge master 的 VLAN 条目没有进入内核

- `net` 的 `bridge-vlans:2/3 wr 94` 只覆盖 port 2/3；bridge 自身的 VLAN 成员可能在 `net/devices:18 wr 172` 里，未单独打日志。
- 如果 `net` 只对 port 下发 `ABRCTL_ADD_VLAN`，而 bridge master（portidx=0）的 VLAN 条目没有下发，则 `br_pass_frame_up()` 的 `br_allowed_egress(vg, skb)` 会用空的 bridge vlan group 丢弃 tagged 帧（`br_input.c:65-69`），vlan15 不可能收到包；这与“tagged 帧到达 vlan15”的现象矛盾，所以 H3 置信度低于 H1。
- 但仍应验证 `bridge vlan show`：如果 bridge master 没有 VLAN 100，H3 成立。

#### H4（低）：本地 FDB/switchdev 插入失败

- `br_vlan_add()` 对 bridge brentry 会 `br_fdb_add_local()`（`br_vlan.c:334-340`），失败会打印 `failed insert local address into bridge forwarding table` 并回滚 VLAN。
- `switch.ko` 的 switchdev 只处理 MDB，不处理 VLAN；本地 FDB 是软件 FDB，通常不会失败。
- 检查 dmesg 是否有该错误即可排除。

#### 明确排除

- **不是 bridge2 删除地址**（§5.2）。
- **不是 VLAN filtering 开关本身导致 inet 消失**（内核不触碰地址）。
- **不是 `br_vlan_filter_toggle()` 的 switchdev 错误导致**：`SWITCHDEV_F_SKIP_EOPNOTSUPP` + `err == -EOPNOTSUPP` 被忽略（`br_vlan.c:962-966`），过滤仍会打开。

### 5.4 硬件 VLAN 卸载缺口（独立结论）

源码事实：

1. `$W/switch/switch_dev.c:354-355`：
   ```c
   if (!attr || attr->id != SWITCHDEV_ATTR_ID_PORT_MROUTER)
           return -EOPNOTSUPP;
   ```
2. `$W/switch/switch_dev.c:393-395` / `415-417`：
   ```c
   if (!obj || (obj->id != SWITCHDEV_OBJ_ID_PORT_MDB &&
                obj->id != SWITCHDEV_OBJ_ID_HOST_MDB))
           return -EOPNOTSUPP;
   ```
3. `net` 的 `0x89FE` 调用点（在 7669 个已反编译函数中 grep；未反编译函数不排除遗漏）只有：
   - `0x6fd8c.c`：子命令 `1`（STP，`arg=0x83`）
   - `0x67714.c`：子命令 `1`（STP，`arg=0x83`）
   - `0x66430.c`：子命令 `10`（成员位图）
   - `0x6a430.c`：`nv::ifreqDataIoctl(...,0x89FE)` 的通用 switch 状态轮询（0x89F9/0x89F8 路径，非 VLAN）
   没有子命令 `4/5`（VLAN add/del range）或 `6`（VLAN opts）。
4. `switch_port_ioctl_private()` 的子命令 4/5/6（`switch_port.c:1834-1873`）因此**在 bridge 配置路径上不会被调用**；只有缺失的 `/interface ethernet switch vlan` 子菜单或手工 ioctl 才会用。

结论：

- `vlan-filtering=yes` 的 VLAN 过滤由 **bridge2 软件**完成；
- MT7531 的 VTU/PVID/ACC_FRM **没有**按 bridge VLAN 表编程；
- `hw=yes` 的端口 H 标志只代表成员矩阵/端口硬件路径，不代表 VLAN 硬件卸载；
- IT-BR-01/02 目标中的“VTU/PVID/ACC_FRM 与 CLI 一致”在当前实现下**不成立**，应记为 DIFF/未实现，而不是 PARTIAL 数据面问题。

这也意味着：**不能用“硬件已按 VLAN 过滤”来假设短接 lan2/lan3 的 VLAN 分离是安全的**（§4.3）。

### 5.5 下一 boot 的判定实验（只设计，未执行；需 6C 释放板卡）

> 所有实验保持 `lan4` 不加入任何 bridge；串口在线；不 `saveenv`；结束清理到 export 0/0。

#### E1：过滤/VLAN 先行，再加地址

```routeros
/interface bridge add name=br-v protocol-mode=none vlan-filtering=yes
/interface bridge port add bridge=br-v interface=lan2 pvid=100
/interface bridge vlan add bridge=br-v vlan-ids=100 untagged=lan2,br-v
/interface bridge vlan add bridge=br-v vlan-ids=1 untagged=br-v
/ip address add address=192.168.70.1/24 interface=br-v
```
检查：
- `/ip address print detail where interface=br-v`（flags 是否 I）
- debug shell：`ip -4 addr show br-v`（内核名可能 br0）、`ip route`、`bridge vlan show`
- `cat /proc/net/dev` 的 br0 RX/TX 是否增长

**预期判定**：若 inet 出现且 ping 通，H1 成立（顺序问题）；若仍无 inet，继续 E2/E4。

#### E2：先加地址、后开过滤、再重加地址

```routeros
/interface bridge add name=br-v protocol-mode=none
/interface bridge port add bridge=br-v interface=lan2
/ip address add address=192.168.70.1/24 interface=br-v
/interface bridge set [find name=br-v] vlan-filtering=yes
/interface bridge vlan add bridge=br-v vlan-ids=100 untagged=lan2,br-v
/ip address remove [find comment=e2]
/ip address add address=192.168.70.1/24 interface=br-v comment=e2
```
若重加后 inet 出现，说明“过滤开关导致地址失效、需要重下发”。

#### E3：no-op set / disable-enable 地址

在 E1/E2 失败后：
```routeros
/interface bridge set [find name=br-v] vlan-filtering=yes
/ip address disable [find comment=e2]
/ip address enable [find comment=e2]
```
观察 inet 是否恢复；这是最可能的工作绕过。

#### E4：tagged VLAN100 与内核状态

```routeros
/interface vlan add name=v100 interface=br-v vlan-id=100
/ip address add address=192.168.100.1/24 interface=v100
```
检查：
- `ip -4 addr show`（vlan15 是否有 inet）
- `bridge vlan show`（br0 是否有 vid 100 的 self 条目）
- `bridge fdb show br0 | grep <br0-mac>`（vid 100 local 条目）
- `dmesg | grep -i 'failed insert local\|bridge'`

#### E5：数据面 tagged/untagged（T1 安全拓扑）

用 `lan3` 独立接口/VLAN 作为线缆对端：
- untagged：`/ip address add 192.168.70.2/24 interface=lan3`（与 br0 的 192.168.70.1 同网段但不同接口会路由冲突；建议改用 192.168.71.0/24 或 VLAN）。
- tagged：`/interface vlan add name=v100-l3 interface=lan3 vlan-id=100`，地址 `192.168.100.2/24`。
- 从 lan3 侧 ping br0/vlan100 地址；抓 `br0`、`vlan15`、`eth2/eth3` 计数。

### 5.6 验收判定

- **IT-BR-01 地址缺口**：
  - 通过：E1/E2 任一使 `br0`（或 vlan15）inet 出现，且 tagged/untagged 真实线缆 ping 通。
  - 未通过：inet 仍缺失；此时应记录 `net` 侧缺陷，而不是 bridge2。
- **IT-BR-02 frame-types/ingress/learn/horizon**：
  - 软件过滤可通过 T1 验证；
  - VTU/PVID/ACC_FRM 硬件一致性当前**不可验收**（无卸载路径），应改为“软件语义 PASS / 硬件卸载 N”。
- **安全门**：任何 `lan2+lan3` 同桥测试必须在 RSTP 或串口兜底；禁止 `protocol-mode=none`。

---

## 6. `BR-03` 崩溃根因与现状

### 6.1 Oops 事实

`evidence/IT-BR-03/serial-oops.txt`：

```
Kernel BUG at kmem_cache_free+0x284/0x2a0
kfree_skbmem+0x8c/0xa0
sk_skb_reason_drop+0x48/0x90
br_handle_frame+0x124/0x4d4
__netif_receive_skb_core.constprop.0+0x310/0x1000
...
netif_receive_skb+0x20/0x8c
fast_path_rx_slow+0x68/0xc0 [packet_hook]
fp_rx_slow_handler+0xc/0x20 [packet_hook]
fast_path_rx_noinvalidate_nostats+0xb0/0x100 [packet_hook]
switch_rx_fast+0xd0/0x110 [switch]
en7581_qdma_rx_process+0x1c8/0x424 [en7581_fp]
```

触发：RSTP bridge `lan2+lan3`，peer carrier down/up，blocked 端口收到 IPv4 帧，`br_handle_frame()` default/STP 分支调用 `br2_custom_packet_hook_rx()` 后 `kfree_skb_reason()`。

### 6.2 旧代码为什么双释放

旧 `custom_packet_hook_rx()` 在把 skb 拷成 fp_buf 后调用了 `consume_skb(skb)`，但没有 `skb_get()`。`br_handle_frame()` 的 default 分支在 hook 返回后**必然** `kfree_skb_reason(skb, reason)`（`$K/net/bridge/br_input.c:541-548`），于是同一个 skb 被释放两次 → SLUB `BUG_ON(object == fp)`。

### 6.3 当前代码与安全性

`$W/packet_hook/main.c:414-439`：

```c
void custom_packet_hook_rx(struct sk_buff *skb)
{
        struct fp_buf fpb;
        struct net_device *dev = skb->dev;

        if (!dev || skb->len < 0x1c) return;
        if (skb_to_fp_buf(skb, &fpb) < 0) return;
        fast_path_rx_noinvalidate_nostats(dev, &fpb);
}
```

`skb_to_fp_buf()`（`packet_hook/skb_bin.c`）只做 `skb_copy_bits()` 到新分配的 bin，不改变 skb 引用；`fast_path_rx_slow()`（`packet_hook/fastpath.c:353-371`）再 `fp_buf_to_skb()` 创建**新 skb** 并 `netif_receive_skb()`。调用者 `br_handle_frame()` 随后释放自己的 skb，引用平衡。

WP10 验证（`staging/wp10/wp10-verify.log`、`verify-br03b.json`）：
- RSTP 切 carrier 后板卡不崩、无 oops；
- 首次 ping 收敛前 31.1 s、后 26.7 s；
- 端口 role/state 变化正常；
- IT-BR-01 基线不变（peer burst 仍丢）。

### 6.4 残余风险

1. **重注入语义**：`fast_path_rx_slow()` 把 blocked 端口上收到的 IPv4 帧重新 `netif_receive_skb()` 到同一端口 dev，会再次进入 `br_handle_frame()` default 分支，再次调用 `custom_packet_hook_rx()`。当前没有递归深度限制；`per_cpu_port` 只用于同 MAC 判断。若某帧始终不被 fast-path handler 消费，理论上可反复重注入。建议增加 per-CPU 重入计数/深度上限，超过即丢弃并计数。
2. **`skb_to_fp_buf()` 失败时**直接 return，原 skb 由 bridge 释放，正常；但 fpb 未分配，安全。
3. **自定义 hook 只处理 IPv4**（`br_input.c:541`），ARP 走 `packet_hook_send(BR2_PACKET_HOOK_ARP)`；IPv6 不进入该 hook。若后续需要 IPv6 DHCP/ND 的 STP 前分类，需要扩展，否则不要假设。
4. **`fast_path_rx_noinvalidate_nostats()` 在 `dev->fp.stuff == NULL` 时直接返回**（`packet_hook/fastpath.c:389-401`），既不分发也不释放 fpb → 静默丢包 + 缓冲泄漏。正常 netdev 注册时 `fp_dev_create()` 会设置 `stuff`（`main.c:282-297`），但如果某个 netdev 在 `packet_hook.ko` 注册 notifier 之前创建（或 `fp_dev_create` 失败），就会出现该状态。建议把 `!stuff` 路径改成 `fp_buf_to_skb(dev,fpb)` + `netif_receive_skb()` 的慢路径兜底，至少不丢帧/不泄漏。

---

## 7. `IT-BR-01` peer→board 突发丢包（开放缺陷）分析

### 7.1 现象

WP10 `verify-br01.json`：

- board→peer：`3/3`；
- peer warm-up：`1/1`；
- peer 3-ping burst：`0/3`（100% 丢）；
- B4 同样：peer→board `1/1` 后 bursts 丢，board→peer `3/3`。

### 7.2 路径

1. peer 帧从 `lan3`（GSW port3）进入，经 `en7581_qdma_rx_process()` → `switch_rx_fast()` → `fast_path_rx_noinvalidate_nostats(eth3, fpb)`。
2. 命中 bridge fast-path handler（`$K/net/bridge/fast_path.c:469-560`，prio 14）：
   - 源 FDB 查找；若 FDB miss → 返回 0 → slow handler → `fast_path_rx_slow()` → `netif_receive_skb()` → `br_handle_frame()` 学习 + 上送。**这解释 warm-up 1/1 成功。**
   - 若 FDB 命中且目的 MAC 是 bridge 自身 MAC（`BR_FDB_LOCAL`）→ `rx:` 分支把帧**重注入 `br0`**：
     ```c
     if (likely(!*this_cpu_ptr(&per_cpu_port)))
             *this_cpu_ptr(&per_cpu_port) = src;
     br2_fast_path_rx_noinvalidate(br->dev, fpb);
     *this_cpu_ptr(&per_cpu_port) = NULL;
     return BR2_FAST_PATH_CONSUMED;
     ```
3. `br0` 上的分发：bridge fast_path handler 对 `br0` 返回 0（不是 bridge port）；fast_forward 返回 0；slow handler → `fast_path_rx_slow(br0, fpb)` → 新 skb → `netif_receive_skb()` 到 IP 栈。

FDB 命中后的 burst 全部走第 2 条的 `rx:` 分支，因此问题几乎可以锁定在该“重注入 br0”路径或其后续 slow handler。

### 7.3 可验证假设

| # | 假设 | 支持证据 | 验证方法 |
|---:|---|---|---|
| H1 | `br0->fp.stuff == NULL`，`fast_path_rx_noinvalidate_nostats(br0)` 直接返回，fpb 泄漏、帧静默丢弃 | 代码在 `!stuff` 时无兜底；`br0` 是后创建的 bridge dev | 加一次性计数/`pr_info` 或在 debug build 检查 `br0->fp.stuff`；修复为慢路径兜底后复测 burst |
| H2 | CPU 发出的 br0 源 MAC 被 GSW ATU 错误学习到 `lan3`，后续 peer→br0 单播被交换机按“目的=入口端口”丢弃 | 首包 FDB miss 走软件路径成功；随后 ATU 学到 br0 MAC；board→peer 仍正常 | 在 `en7581_gsw` 增加 ATU dump（`gsw_fdb_read`）或在 switch 子菜单可用时看 `unicast-fdb`；检查 br0 MAC 的 port_mask 是否应含 CPU 6 而不是 3 |
| H3 | `per_cpu_port` 嵌套/清理导致后续帧被当作 `PACKET_OUTGOING` 或重注入路径不投递 | `fast_path_handler()` 无条件清 `per_cpu_port`，嵌套时会破坏外层 latch | 在 rx 分支加 per-CPU 深度计数与 trace；burst 时观察计数 |

### 7.4 建议的代码硬化（先做低风险项）

1. `fast_path_rx_noinvalidate_nostats()` 的 `!stuff` 分支：
   ```c
   if (!stuff) {
           struct sk_buff *skb = fp_buf_to_skb(dev, fpb);
           if (skb) {
                   skb->protocol = eth_type_trans(skb, dev);
                   netif_receive_skb(skb);
           }
           rcu_read_unlock();
           return;
   }
   ```
   这样即使 `br0` 没有 fp 状态也不会静默丢包/泄漏。
2. `fast_path_handler()` 的 `rx:` 分支增加 per-CPU 重入深度（例如 `fp_rx_depth`），超过 2 层直接走 slow handler 或丢弃并计数，避免自递归。
3. 在 `en7581_txrx.c` 的 SP_TAG 构造处评估设置 `MTK_HDR_XMIT_SA_DIS`（bit6）对 CPU 源帧的影响；若 H2 成立，可防止 br0 MAC 被错误学习到用户口。**该项需先用 ATU dump 验证，不能盲改。**
4. 为 `en7581_fp` 增加只读 ATU/PCR 调试出口（debugfs），下一 boot 直接验证 H1/H2。

---

## 8. 对 §6-B.5 / §6-B.6 的实施建议（按优先级）

### 8.1 代码/驱动

| 优先级 | 项 | 文件/函数 | 说明 |
|---:|---|---|---|
| P0 | 修正 `set_switched` 语义 | `en7581_gsw.c:1030-1052` | 消费 `clear`、整组更新 PCR、MFC 并集；对齐 alder `0x111980` |
| P0 | 端口 up/down 保留成员矩阵 | `en7581_gsw.c:1054-1100` | up 时从 `mac->iso_bitmap+0x10` 重放；down 不清 PCR |
| P1 | 只读调试出口 | `en7581_fp` 新 debugfs | 导出 PCR/PMFC/PSC/PPBV1/PVC/SSP/VTU/ATU，供 E1-E5 与 DP 验证 |
| P1 | RX 静默丢包兜底 | `packet_hook/fastpath.c:389-401` | `!stuff` 时慢路径投递 |
| P1 | RX 重注入深度限制 | `bridge2/fast_path.c` + `packet_hook` | 防止 blocked 口 IPv4 重注入递归 |
| P2 | VLAN 卸载决策 | `switch_dev.c` / bridge2 | 要么实现 `PORT_VLAN` + `BRIDGE_VLAN_FILTERING` 到 VTU/PVID/ACC_FRM，要么在验收中明确“软件过滤、硬件未卸载” |
| P2 | 注释/断言 | `en7581_main.c:486` | 5..7 改为 2/3/4（store 键另述），加 `id ∈ USER_PMAP` 断言 |

### 8.2 测试顺序（建议下一 board window）

1. **只读/构建**：先上 P0 后端修正 + debugfs dump（不改 bridge2/验收路径），一次 boot 验证 PCR 矩阵与 ATU。
2. **T1 安全拓扑**：`br0` 只含 lan2，lan3 独立/VLAN；先 untagged、后 tagged；验证 E1/E2/E3/E4。
3. **RSTP 回归**：`br0` 含 lan2+lan3，`protocol-mode=rstp`；只做 carrier toggle/角色/收敛/无 oops，不做吞吐；串口兜底。
4. **DP 吞吐（条件）**：只有改接线/第二主机可用时才做 T3；否则 IT-DP-01 维持 E。
5. **清理**：所有测试对象删除，export 0/0，`write-sect=0`，lan4 不进 bridge。

### 8.3 Boot 预算

| 阶段 | boot 数 | 内容 |
|---|---:|---|
| 后端矩阵修正 + debugfs | 1 | 只读 dump + 基本 ping |
| T1 VLAN/地址实验 | 1–2 | E1/E2/E3/E4，untagged/tagged |
| RSTP/BR-03 回归 | 1 | carrier toggle、burst、无 oops |
| DP 吞吐（若改接线） | 1–2 | 60 s 双向 |
| 合计 | 4–6 | 不含失败重试；按 R-06 RAM-only 纪律 |

---

## 9. 关键源代码/伪代码索引（可复算）

### 9.1 端口/矩阵

- `$W/en7581_fp/en7581_gsw_regs.h:61-66,285-300,628`
- `$W/en7581_fp/en7581_gsw.c:608-616,665-703,707-757,765-826,1030-1052,1054-1100,1186-1208,1240-1256,1383-1443,1484-1521`
- `$W/switch/switch_port.c:1777-1890,2434-2660,2682-2740`
- `$W/switch/switch_core.c:252-300,346-412`
- `$W/switch/switch_dev.c:336-422`
- alder `0x111980`：`$R/work/pseudocode/lib__modules__5.6.3__drivers__net__alder_eth/functions/0x111980.c`
- vendor `switch.ko` `0x105700`、`0x106800`：`$R/work/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/`

### 9.2 bridge2 / VLAN / RX

- `$K/net/bridge/br_ioctl.c:290-323,476-535`
- `$K/net/bridge/br_vlan.c:278-370,555-698,946-975`
- `$K/net/bridge/br_input.c:45-103,520-550`
- `$K/net/bridge/br_netlink.c:698-718,1326-1336`
- `$K/net/bridge/fast_path.c:286-303,383-410,469-560`
- `$W/packet_hook/main.c:414-477`
- `$W/packet_hook/fastpath.c:335-371,378-415`
- `$W/packet_hook/skb_bin.c`（`skb_to_fp_buf`/`fp_buf_to_skb`）
- `$W/bridge2/`（厂商 GPL 源，逐文件一致）

### 9.3 证据

- `$R/work/cli_test_726/evidence/IT-BR-01/transcript.txt`
- `$R/work/cli_test_726/evidence/IT-BR-02/transcript.txt`
- `$R/work/cli_test_726/evidence/IT-BR-03/serial-oops.txt`
- `$R/work/cli_test_726/evidence/TC-INTERFACE-ETHERNET/transcript.txt`
- `$W/realdevice_merge/staging/wp10/wp10-verify.log`
- `$W/realdevice_merge/staging/wp10/verify-br01.json`
- `$W/realdevice_merge/staging/wp10/verify-br03b.json`
- `/home/free/real/wp9b/wp9d-b4-console.log`（`set isolation`/`net/addrs`/`bridge-vlans` 时间线）

---

## 10. 最终判定

1. **IT-DP-01**：当前接线无法安全测量前面板硬件直转吞吐；原用例应维持 **E** 或拆成 T1 功能用例 + T3 条件吞吐用例。把 lan2/lan3 同桥 `protocol-mode=none` 是确定的风暴拓扑；RSTP 只能在硬件 STP 状态正确时提供保护。
2. **IT-BR-01/02**：`vlan-filtering=yes` 无 inet 的主因在 RouterOS `net` 的地址有效性/顺序，不在 bridge2；bridge2 源码与厂商一致。下一 boot 用 E1/E2/E3 判定并给出工作绕过。VLAN 硬件卸载（VTU/PVID/ACC_FRM）当前未接通，应明确记为软件过滤/硬件未卸载。
3. **BR-03**：根因是旧 `custom_packet_hook_rx()` 的无配对 `consume_skb()`；当前实现安全，WP10 已回归通过。残余风险是 blocked 口 IPv4 重注入语义与 `!stuff` 静默丢包。
4. **IT-BR-01 RX burst**：开放缺陷，集中在 bridge fast-path 对 br0 的本地重注入；建议先做 `!stuff` 兜底、重入深度与 ATU 可观测性，再复测。

---

（报告结束）
