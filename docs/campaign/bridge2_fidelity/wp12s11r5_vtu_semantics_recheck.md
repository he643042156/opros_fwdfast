# wp12s11r5 — B-02(b) VTU 语义复核（官方 VLAN 编程端到端 REA 裁定）

- 文档 ID：`WP12S11R5-VTU-20261205`
- 日期：2026-12-05（CST，服务器 `ax3lab`）
- 范围：**仅服务器侧**（REA + 只读引用既有板级证据）。未上板、未加锁、未 git commit/push、未写台账、未改 flash、未改任何构建树。
- 授权与规则：S-10（未知行为先 REA）、S-1（向官方二进制对齐需证据 + 豁免 + 可回退）、R-01（官方二进制为准）、R-07（服务器端 REA）、R-10（证据纪律）。
- 路径别名：`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；`$W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；`$R=/home/free/xg-040g-md/fwdfast_rea/work`；`$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`。
- 交付目录：`$S/acceptance_726/vtu_recheck/`（本文件 + `rea/` + `board12/` + `board47/` + `source/` + `SHA256SUMS`；`sha256sum -c` 自校验通过）。
- 复核对象：Boot #47 B-02 子用例 (b)（`$S/board29_wp12c47/wp12c47_board47_report.md` §3.4，文件哈希 `7209c052…`）。

---

## 0. 结论速览

| # | 问题 | 本波裁定 | 主证据 |
|---|---|---|---|
| 1 | 官方 bridge2 是否为“VLAN100 tagged、非 PVID”下发交换机 VLAN add？ | **是**：`0x89FE` 描述符 `{sub, arg}`，`sub=4`（add），`arg = vid \| vid2<<12 \| flags<<24`；该配置 `vid=100, flags=0`。 | REA `FUN_000286f4`（0x286f4，ev_a700f78e…）+ Boot #12 kprobe `h1_add vid=0x64 flags=0x0`（comm=bridge2） |
| 2 | vendor switch.ko 是否处理该请求？ | **是**：`switch_port_ioctl`（0x106800）读 8 字节描述符；`sub==4` 循环 `vid=start..end` 调 `type->port_add_vlan(mac, port, vid, arg>>24)`。 | REA 0x106800（ev_2261f9d6…）；语料 `$R/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/0x106800.c` |
| 3 | 官方平台后端是否对“非 PVID tagged VLAN”写 VLAN 表/VTU？ | **否**。官方可得后端 alder（0x110a3c）与 hk（0x1098a0）的判定均为：`vid==1` 早退；仅当 `flags & PVID(bit1)` 才写 VLAN 表项；非 PVID tagged（flags=0）直接返回，不写。 | REA 0x110a3c（ev_a2d6d006…）、0x1098a0（ev_1860bb24…） |
| 4 | 我方 F5 门控是什么？ | `en7581_gsw_port_add_vlan()`：`vid==1` 早退；`vid>1` 非 PVID 直接返回；仅 PVID 调 `gsw_vlan_update()` 写 VTU。与官方判定在 B-02(b) 相关单元格逐格一致。 | `$W/en7581_fp_work_lag/en7581_gsw.c:1745-1818`；F5 补丁 `87597ff3…` |
| 5 | B-02(b) 单元格（vid=100、flags=0）官方写 VTU 吗？ | **否**。官方不写；我方 F5 也不写。该单元格**不存在**“官方写、我方不写”的差异。 | 上述 1–4 条 |
| 6 | **判定** | **(a) 官方 parity**。B-02(b) 由“待修缺陷”改判为 **PASS-as-parity（判据修正）**；**不修改 F5 门控、不构建新模块/FIT**。 | 本文件 §4 |
| 7 | 重要限定（诚实登记） | 官方后端的 `port_set_vlan_opts`（alder 0x1106d0 / hk 0x109380）是**仅打印桩**，不在硬件执行 frame-types；我方 r4（S-1 条目 A）主动写 PVC `ACC_FRM` 是**超官方扩展**。B-02(b) 的“丢帧”是“该扩展 + ACC_FRM=1 要求 VTU 命中”的结果；**官方硬件是否同样丢帧：待证**（无官方 EN7581 后端/硬件可测）。 | §4.2、§5 |
| 8 | 相邻差异单元格（非 B-02(b)） | 决策表存在 3 个“官方写/我方不写”的**表内**单元格：`vid=0 & PVID`、`vid=4095 & PVID`、master 路径 `port=NULL & PVID`。其中 `vid=4095 flags=0xe` 已被 Boot #12 运行期观测为 bridge2 真实请求；其余可达性待证。**均不在 B-02(b) 配置路径**，本波不修，列入 §7。 | §3.3、§4.1 |

**一句话**：官方用户态 bridge2 确实为 VLAN100 tagged 下发 `0x89FE sub-4 flags=0`，但官方 switch.ko 只把它转给平台后端；官方可得后端对“非 PVID tagged add”**不写 VLAN 表 / VTU**。我方 F5 门控与该条件一致，B-02(b) 的 VID100 单元格不属于差异 → **官方 parity，改判 PASS-as-parity，不修 F5、不构建**。

---

## 1. 语料、工具与同一性

### 1.1 官方二进制（服务器实测 sha256）

| 对象 | 路径 | sha256 | 用途 |
|---|---|---|---|
| 用户态 `bridge2` | `$R/rootfs/nova/bin/bridge2` | `38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0` | VLAN add/del、VLAN opts 的**发起者**（ELF32 ARM） |
| 官方 `switch.ko` | `$R/rootfs/lib/modules/5.6.3/drivers/net/switch.ko` | `f933371fb3167aefde9a4c4e0c5b2c35e548ac601c44d26b856f6cc0e45e7054` | `0x89FE sub 4/5/6` 内核处理器（ELF64 arm64） |
| 官方 `alder_eth.ko` | `$R/rootfs/lib/modules/5.6.3/drivers/net/alder_eth.ko` | `9ce5de7adfa389c36573a41657ff688e79152a596c0688e4ee85a579beaa36b8` | 官方平台后端语义参照 #1 |
| 官方 `hk_eth.ko` | `$R/rootfs/lib/modules/5.6.3/drivers/net/hk_eth.ko` | `c33cb45828694f5dc02aac3c375a30f9366c4099da502806d89db6da6c830bea` | 官方平台后端语义参照 #2 |
| 官方内核 `bridge2.ko` | `$R/rootfs/lib/modules/5.6.3/net/bridge/bridge2.ko` | `e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7` | 软件路径让路语义（引用既有裁定，本波不重开） |

> 说明：官方 7.26beta7 rootfs 中**没有** EN7581 交换机后端；本板后端是移植件 `en7581_fp.ko`。因此“官方语义”按项目既有口径取官方 5.6.3 `switch.ko` + 官方可得后端 alder/hk 的语义；这一口径与 F5（`wp12e_vtu_rea.md`）一致，本波在同一口径内做端到端补证。

### 1.2 REA 环境与语料

- REA CLI 6.10.1，Ghidra 12.2。用户态 profile digest `67e3bc83b458364f47c21914d4f0910455aae88f169cf3764eab6198aa637fe5`；内核模块 profile digest `79602b89f8253ac84d6848c27fc714a3c3601db30a96e32605d504127feed1a8`。
- 语料根：`$R/pseudocode_user/nova__bin__bridge2/functions/`、`$R/pseudocode_user/lib__libumsg.so/functions/`、`$R/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/`、`.../alder_eth/functions/`、`.../hk_eth/functions/`。
- **函数发现盲区闭合**：`FUN_000286f4`（sub-4/5 发送器）与 `FUN_00028640`（sub-6 发送器）在既有 `decompile_all` 语料中**不存在**（Ghidra 未发现：它们不是直接 `bl` 调用的普通函数，而是经函数指针表/消息分发进入）。本波以 `REA_GHIDRA_SEED_FILE` 播种函数：第一次 `0x2860c`+`0x2870c`，第二次 `0x28640`+`0x286f4`；两次 REA 均报告 `2 functions created, 0 failed`。`0x28640`/`0x286f4` 成功反编译（`0x2870c` 是函数中部地址、仅用于边界探索，不用于结论）。这正是 wp12at §8 U1（“sub 4/5/6 调用者未定位”）的关闭证据。
- 伪代码不是原始源码；结构体偏移按官方 5.6.3 GPL 源与二进制访问宽度交叉解释。未由二进制证实者一律标“待证”。

### 1.3 本波新增 REA 证据（全部服务器实测）

| 对象 | 函数 | 地址 | evidence_id | 伪代码 sha256 |
|---|---|---|---|---|
| bridge2 | VLAN add/del 发送器（sub=4/5） | 0x286f4 | `ev_a700f78eeb2b7012c7d74208583784bbf528f684cec8e27578ea3e13a2b86d35` | `6218c437e7b0375542097e1c92030b5463d65360efc48f8ec05e04365b6b7d48` |
| bridge2 | 同上，指令级 | 0x286f4 | `ev_26f720c359a5af64d28d37915aefe3368658fb8cfe795c431739cdedcaac0bf0` | —（body `0x286f4-0x28757`） |
| bridge2 | VLAN opts 发送器（sub=6） | 0x28640 | `ev_65f93f1520b83ab0ec783d1e12ca052755af2beb8619e9df9383423cdf2d5421` | `cafba0390dad70a3914a57d6186f7fac470e7dafb07893c57184a118d2b06cb4` |
| bridge2 | 同上，指令级 | 0x28640 | `ev_b7b55486c754892f490b168ab30259b0da687c0e32a7b6a8c08d120059cd686e` | —（body `0x28640-0x28693`） |
| bridge2 | 控制组（sub=1，播种布局印证） | 0x2860c | `ev_8c4c5fbb93232a2a9a8455803b15f6766e37b7a3f566cb5715f06822981eb4ef` | — |
| bridge2 | 发送器函数表基址 `0x54720`（+0x60=0x286f4） | 0x54720 | `ev_f444fa20ce22edb60c6554bc7f45a8b7df52eda4c46f8e9d4ed1e3eeaf7354c7` | —（read-bytes） |
| bridge2 | opts 函数表基址 `0x54aa0`（+0x60=0x28640） | 0x54aa0 | `ev_e42e785a8e31d1821b499a4dd796f0d10293b4372ef7540225901ba951aa25c6` | —（read-bytes） |
| bridge2 | xrefs→0x286f4 | — | `ev_7b6feeed419e5d7dce3215053fb2064d9598be331d028d04cdcf036121eb981c` | 返回 `0x54780` |
| bridge2 | xrefs→0x28640 | — | `ev_d91df6cba75eee16795bbac5b9e1ad0a53169c2087a457f0256fe428c8850ab4` | 返回 `0x54b00` |
| switch.ko | `switch_port_ioctl`（端口 sub-4/5/6） | 0x106800 | `ev_2261f9d6bb5970c8d644db8d11f3529be597d6da624b25e83bb38ab940bd4aff` | `ecdc5bb63150a56b763e29abb57f9867d69b4e60a596734bd33a8928d4885ae7` |
| switch.ko | `switch_ioctl`（master sub-4/5，port=NULL） | 0x107240 | `ev_7b36bec1be2fc0c0e4807b0871a27f558870a4f2f64e8c0410f69137e6c0ac99` | `ae7f41e4c0e0c9f6fdb622946db5908bc16c8d81199a0f581b905f943f8ed4c4` |
| alder_eth | `ppe_ops_port_add_vlan` | 0x110a3c | `ev_a2d6d006fc4ea743c467e26a1ea795ad2f42813aa541a00fa6a5d85aae2a9a9c` | `c99336569ad98adfb3b4952743d09a1c20cb6c62712d7fe430fa3a88ea283b62` |
| alder_eth | `ppe_ops_port_set_vlan_opts` | 0x1106d0 | `ev_4519e09311886c6504e87712ab736af3c2f3541da63469ace871f7ad9c314089` | `749e68a520dff499bd6a2cef667ae7df8a8e32649006f1d7a0add5da1e36bd22` |
| hk_eth | `hk_ppe_port_add_vlan` | 0x1098a0 | `ev_1860bb245967323a631ab389ae3f41d2ff74844cf7094b5a1628ee329e052c42` | `e0a5702f0b9f6bd41f4ccbedf421e262631143cf9a1b191598a400c7d44ab504` |
| hk_eth | `hk_ppe_port_set_vlan_opts` | 0x109380 | `ev_31ce43cc0e4561203b2323755b6f09eb249d22120cbfcd5a69de2b45d84902e7` | `d17fcb0d529163d25502d7ec44731dc6adfc315b591470d2ac9ecc19c4ff8a72` |

> 全部 JSON 证据见 `rea/`。伪代码哈希对 `.normalized_result` 字符串计算（`jq -r .normalized_result | sha256sum`）。

---

## 2. 官方 VLAN 编程路径端到端（REA）

### 2.1 用户态 bridge2：谁发起 `0x89FE sub 4/5/6`

#### 2.1.1 发送器函数与函数表注册

- `FUN_000286f4`（`0x286f4-0x28757`）是 **VLAN add/del 发送器**。其函数表注册证据：
  - `read-bytes 0x54720`（ev_f444…）显示 4 字节指针表，`0x54720 + 0x60 = 0x54780` 处为 `f4 86 02 00` = **`0x000286f4`**。
  - REA `xrefs 0x286f4`（ev_7b6f…）返回 **`0x54780`**（数据引用）。
  - 同类对象构造器 `FUN_00027cec` 将对象首字置为 `&PTR_FUN_00054720`；`FUN_0002ad0c` 构造 VLAN 请求消息对象时同样置 `&PTR_FUN_00054720`（语料 `$R/pseudocode_user/nova__bin__bridge2/functions/0x27cec.c`、`0x2ad0c.c`）。
- `FUN_00028640`（`0x28640-0x28693`）是 **VLAN opts（frame-types/ingress/tag-stacking）发送器**：
  - `read-bytes 0x54aa0`（ev_e42e…）显示 `0x54aa0 + 0x60 = 0x54b00` 处为 `40 86 02 00` = **`0x00028640`**；`xrefs 0x28640`（ev_d91d…）返回 `0x54b00`。

#### 2.1.2 add/del 发送器伪代码（REA 0x286f4）

```c
void bridge2_switch_vlan_adddel_ioctl(int param_1,uint param_2,int param_3)
{
  uVar4 = *(undefined4 *)(param_1 + 0x10);          /* ioctl 句柄 */
  iVar3 = **(int **)(param_1 + 4);                  /* flags（VLAN 标志） */
  iVar1 = (**(code **)**(undefined4 **)(param_1 + 8))();  /* 端口对象虚调用 */
  if (iVar1 == 0) uVar2 = *(undefined4 *)(param_1 + 8); else uVar2 = 0;
  FUN_0002856c(uVar4, uVar2, 0x89fe,
               5 - (uint)**(byte **)(param_1 + 0xc),      /* sub=4(add)/5(del) */
               param_2 | param_3 << 0xc | iVar3 << 0x18,  /* arg: vid|vid2<<12|flags<<24 */
               0);
  return;
}
```

指令级（REA `instructions 0x286f4`，ev_26f7…）关键行：

```
0x28710: orr r4, r1, r3, lsl #0x18        ; arg = (vid|vid2<<12) | flags<<24
0x28730: ldrb r3, [r3,#0x0]
0x2873c: rsb r3, r3, #0x5                 ; sub = 5 - mode
0x28748: movw r2, 0x89fe
0x2874c: bl 0x0002856c                    ; -> FUN_0002856c
```

- **这就是 wp12at §8 U1 的答案**：sub 4/5 不以字面常量出现，而是 `5 - [obj+0xc]` 动态计算；函数本身位于函数指针表，Ghidra 默认分析未发现。调用者链（REA 语料）：`FUN_0002ae40`（VLAN 变更工作函数）→ `FUN_0002ad0c`（构造 0x14 字节请求对象，vtable `&PTR_FUN_00054720`）→ 消息分发 `FUN_00041570` → 函数表槽位 → `FUN_000286f4`。分发函数的间接调用点在已分析语料中未逐指令呈现（消息经函数表），但“槽位注册 + 发送器 + 运行期 kprobe”三者闭合；纯静态的最后一跳列 §7 待证。

#### 2.1.3 sub-6 发送器伪代码（REA 0x28640）

```c
void bridge2_switch_vlan_opts_ioctl(undefined4 param_1,int param_2,int param_3)
{
  if (param_2 == 0) return;
  if (*(int *)(*(int *)(param_2 + 4) + 4) == 0x42) return;   /* 特定端口类型跳过 */
  FUN_0002856c(param_1, param_2, 0x89fe, 6,
               (uint)*(byte *)(param_3 + 0x10) << 2 |        /* ingress_filtering */
               (uint)*(byte *)(param_3 + 0x12) << 3 |        /* tag_stacking */
               *(uint *)(param_3 + 4), 0, param_3);          /* frame_types bits[1:0] */
}
```

指令级（REA `instructions 0x28640`，ev_b7b5…）确认 `movw r2, 0x89fe; mov r3, #0x6; bl 0x2856c`，参数打包与 `ABRCTL_SET_VLAN_OPTS`（0x70/112）逐位同构。

#### 2.1.4 通用封装到内核

- `FUN_0002856c(param_1, param_2, 0x89fe, sub, arg, ...)` → `FUN_0004a870(fd, 0x89fe, sub, arg)` → `nv::ifreqDataIoctl`（libumsg 0x5e7c4，语料 `$R/pseudocode_user/lib__libumsg.so/functions/0x5e7c4.c`）：把 `{sub,arg}` 两字放在 `ifr_data` 指向的 8 字节缓冲，执行 `ioctl(fd, 0x89fe, &ifr)`。
- 内核侧 vendor `switch_port_ioctl` 以 `__arch_copy_from_user(..., 8)` 读入 `local_18`（sub）与 `local_14`（arg），见 §2.2。

#### 2.1.5 运行期证据（官方 bridge2 实际参数）

Boot #12 `board12_wp12f/50_h1/events_parsed.json`（sha256 `740ef5c4…`）kprobe：全部事件的 `comm=bridge2`（`caller_comms.json = ["bridge2"]`），调用栈 `en7581_gsw_port_* → switch_port_ioctl → switch_port_siocdevprivate → dev_ioctl → sock_ioctl → compat_sock_ioctl → el0_svc_compat`：

| 事件 | vid | flags | 解释（8 位 VLAN 标志：bit1=PVID, bit2=UNTAGGED, bit3=FORCE） |
|---|---|---|---|
| `h1_add` | `0x1` | `0x6` | VID1，PVID + UNTAGGED |
| `h1_add` | `0x1` | `0x4` | VID1，UNTAGGED |
| `h1_add` | `0xfff` | `0xe` | VID4095 哨兵，PVID+UNTAGGED+FORCE |
| **`h1_add`** | **`0x64`** | **`0x0`** | **VID100，tagged（非 PVID）** |
| `h1_del` | `0x64`、`0x1` | — | 删除 |
| `h1_opts` | — | `0x0` | `port_set_vlan_opts(frame_types=0)` |

> 这张表是“官方用户态在本配置下到底发什么”的**运行期铁证**：VID100 tagged 的请求就是 `sub=4, flags=0`。产生该事件的上层命令在 `$S/board12_wp12f/tools/p50_h1.py:103-104`：`/interface bridge vlan add bridge=br-h1 vlan-ids=100 tagged=lan2`；frame-types 由独立的 sub-6 请求下发，不改变 sub-4 的 VLAN 标志。

### 2.2 vendor switch.ko：`0x89FE` 处理器（REA 0x106800）

`switch_port_ioctl`（0x106800，REA ev_2261…）关键伪代码：

```c
__n = __arch_copy_from_user(&local_18, uVar11, 8);   /* {sub, arg} */
if (param_3 == 0x89fe) {
  ...
  if (local_18 == 6) {                               /* VLAN opts */
    if (type->port_set_vlan_opts != NULL) {
      port->opts = (port->opts & 0xfe00) | (port->opts & 0x1f) |
                   (local_14 & 3) << 5 | ((local_14>>2)&1) << 7 | ((local_14>>3)&1) << 8;
      type->port_set_vlan_opts(port, local_14 & 3);  /* 只传 frame_types */
    }
  } else if (local_18 < 4) { ... sub 1/2/3 ... }
  else {                                             /* sub 4/5 */
    if (type->port_add_vlan != NULL) {
      uVar9  = local_14 & 0xfff;                     /* start vid */
      uVar15 = local_14 >> 0xc & 0xfff;              /* end vid */
      if (uVar9 <= uVar15) {
        if (local_18 == 4)
          for (; (*type->port_add_vlan)(mac, port, uVar9, local_14 >> 0x18), ...; )
            ;
        else
          for (; (*type->port_del_vlan)(mac, port, uVar9), ...; )
            ;
      }
    }
  }
}
```

- **sub-4 的 flags = `arg >> 24`（描述符 arg 的最高 8 位）**，与用户态 `flags<<24` 对应。
- master 路径 `switch_ioctl`（0x107240，REA ev_7b36…）同样实现 sub-4/5，但显式传 `port=NULL`：
  ```c
  type->port_add_vlan(mac, NULL, (u16)vid, arg >> 24);
  ```
- switch.ko **本身不写任何 VTU**；它只做参数翻译与后端分派。VTU/表项写入完全取决于 `switch_type` 后端。

### 2.3 官方平台后端：VTU/ VLAN 表写入判定（REA 0x110a3c / 0x1098a0）

#### 2.3.1 alder `ppe_ops_port_add_vlan`（0x110a3c，REA ev_a2d6…）

```c
void ppe_ops_port_add_vlan(undefined8 param_1,long param_2,uint param_3,uint param_4)
{
  uVar2 = (param_2 == 0) ? 0 : *(ushort *)(param_2 + 0x70a);   /* 端口号 */
  if ((param_3 & 0xffff) != 1) {                               /* vid != 1 */
    if (param_4 >> 2 & 1) printk("SW_VLAN_UNTAGGED, WHAT TO DO?");
    if (param_4 >> 3 & 1) printk("SW_VLAN_FORCE, WHAT TO DO?");
    if (param_4 >> 1 & 1) {                                    /* PVID bit */
      printk("SW_VLAN_PVID, WHAT TO DO?");
      iVar1 = FUN_00110978(param_3 & 0xffff, 1);               /* 查/建 VLAN 表项 */
      if (iVar1 < 0) { printk("ppe_ops_port_add_vlan"); return; }
      iVar1 = (iVar1 + 0x2100) * 0x10;
      ppe_read_regs(iVar1, local_10, 0xc);
      local_10[0] = (param_3 & 0xfff) << 0x11 | 0x8000 | local_10[0] & 0xe0007fff;  /* VID 写入表项 */
      ppe_write_regs(iVar1, local_10, 0xc);
      ppe_read_regs(iVar1 + 0x6000, local_20, 8);
      local_20[0] = ... | 0x380000e0001 | ...;                 /* 端口成员位 |= BIT(port) */
      ppe_write_regs(iVar1 + 0x6000, local_20, 8);
    }
  }
  return;
}
```

- **判定严格为：`vid != 1` 且 `flags & PVID(bit1)` 才写 VLAN 表项**；非 PVID tagged（flags=0）不写；UNTAGGED/FORCE 仅打印“WHAT TO DO?”。
- 全 alder 语料中，`(vid & 0xfff) << 0x11 | 0x8000` 的 VLAN 表写入点**只有 0x110a3c 一处**（grep 证实；`0x11085c` 是队列 flush、`0x110118` 是统计、`0x10f0a4` 是流控）。

#### 2.3.2 hk `hk_ppe_port_add_vlan`（0x1098a0，REA ev_1860…）

与 alder 逐行同构：`vid != 1`、`flags&4`/`flags&8` 仅打印、`flags&2` 才查表并写 hk 的 VLAN 表（`0x2d000`/`0x20200` 区）；非 PVID tagged 返回。

#### 2.3.3 `set_vlan_opts`（frame-types）官方行为

- alder `ppe_ops_port_set_vlan_opts`（0x1106d0，ev_4519…）：**整函数只有 `printk("ppe_ops_port_set_vlan_opts")` 后返回**。
- hk `hk_ppe_port_set_vlan_opts`（0x109380，ev_31ce…）：打印 `port/frame_types/in_filtering/tag_stacking` 后返回。
- **官方后端不因 frame-types 改任何 ACCEPT/PVC/VTU 状态**；frame-types 的硬件执行在官方后端上不存在（至少在 alder/hk 语义下）。

### 2.4 官方 VTU / VLAN 表写入决策表

> 列说明：`flags` 为 `0x89FE sub-4 arg>>24` 的 8 位；bit1=PVID(2)、bit2=UNTAGGED(4)、bit3=FORCE(8)。alder 与 hk 判定相同（hk 仅寄存器不同）。

| # | vid | flags | 官方后端判定（alder 0x110a3c / hk 0x1098a0） | 表项写入 |
|---|---|---|---|---|
| 1 | `1` | 任意（含 PVID/UNTAGGED） | `(vid & 0xffff) != 1` 为假 → 早退 | **否** |
| 2 | `2..4094` | PVID=1 | 进入写分支；查/建表项，写 VID + 端口成员位 | **是**（tagged 缺省；egress 由后端实现） |
| 3 | `2..4094` | PVID=1 + UNTAGGED/FORCE | 进入写分支（并打印 “SW_VLAN_UNTAGGED/FORCE, WHAT TO DO?”）；untagged/force 语义未实现 | **是**（写判定同 #2） |
| 4 | `2..4094` | PVID=0（**含 VID100 tagged**、非 PVID UNTAGGED/FORCE） | 不进入 `flags&2` 分支；UNTAGGED/FORCE 仅打印 | **否** |
| 5 | `0` | PVID=1 | 官方条件只排除 `vid==1` → 字面上进入写分支（运行期未观测到该请求；可达性待证） | 字面**是**（可达性待证） |
| 6 | `4095` | PVID=1（运行期见到 `0xe`） | 官方条件只排除 `vid==1` → 字面上进入写分支（表项查找成功前提下） | 字面**是**（运行期请求已证） |
| 7 | 任意 | 仅 UNTAGGED/FORCE、无 PVID | 仅打印；不写 | **否** |
| 8 | 任意 | sub-6（frame-types/ingress/tag-stacking） | 仅 printk；不写 VLAN 表、不改 ACCEPT | **否** |

**逐行依据**：#1–#4、#7 由 alder 0x110a3c / hk 0x1098a0 的 `(vid & 0xffff) != 1` 与 `flags & 2` 条件分支直接给出（REA ev_a2d6… / ev_1860…）；#5/#6 由同一 `vid != 1` 条件 + `ppe_vlan_entry_find`/表项写路径给出（alder `FUN_00110978`，hk `FUN_001097e0`）；#8 由 alder 0x1106d0 / hk 0x109380 的 print-only 函数体给出（REA ev_4519… / ev_31ce…）。

**对本问题的回答**：B-02(b) 配置对应 #4 —— `vid=100, flags=0` → **官方不写 VID100**。

---

## 3. 我方 F5 门控与逐格差异

### 3.1 我方实现位置

- F5 补丁：`$S/en7581_fp/wp12e_f5_vtu_align.patch`，sha256 `87597ff32736904f3a97109204cade52a8989abb404240532de32ac185ed4a0a`。
- 当前交付源码（kernel #142 模块 `9b87d899…`）：`$W/en7581_fp_work_lag/en7581_gsw.c`，sha256 `0b19e2cffa6aad4441da1bc0deb06d062ffd33ff8ac73ff2e2680e6a66ed1705`。
- 关键行：
  - `:1745` `en7581_gsw_port_add_vlan()`
  - `:1764` `if (vid == 1) return 0;`
  - `:1775` `if (!vid) { ... }`（vid 0 特殊分支：仅 PVID 时复位 pvid/ACC_FRM，不写 VTU）
  - `:1799` `if (!(flags & EN7581_GSW_VLAN_PVID)) return 0;`
  - `:1808` `gsw_vlan_update(fp, vid, id, egress, true);`（唯一 VTU 写点）
  - `:1863-1885` `en7581_gsw_port_set_vlan_opts()`：`st->frame_types = flags & 3;` + PVC `ACC_FRM` 写（r4 补丁 A，S-1 条目 A）

### 3.2 我方决策表

| # | 条件 | 我方 F5 + r4 行为 | VTU 写 |
|---|---|---|---|
| 1 | `vid==1` | 早退 | 否 |
| 2 | `vid>1 & PVID` | `gsw_vlan_update()` + `st->pvid` + ACC_FRM | **是** |
| 3 | `vid>1 & !PVID`（含 VID100 tagged） | 打印 UNTAGGED/FORCE（如有）后返回 | **否** |
| 4 | `vid==0 & PVID` | 复位 `st->pvid`；按 `vlan_filtering` 写 PPBV1；写 ACC_FRM；**不写 VTU** | 否 |
| 5 | `vid==4095` | `vid > 4094` → 返回 `-EINVAL`（无打印、无写） | 否 |
| 6 | `port==NULL`（master 路径） | 返回 0 | 否 |
| 7 | sub-6 | 保存 `frame_types`；写 PVC ACC_FRM | （非 VTU；超官方） |

**逐行依据**：#1 对应 `en7581_gsw.c:1764-1765`；#2 对应 `:1808`；#3 对应 `:1799-1800`；#4 对应 `:1775-1787`；#5 对应 `:1754-1755`（`vid > 4094`）；#6 对应 `:1757-1758`（`!port` 早退）；#7 对应 `:1863-1885`。所有行号以交付源码 `0b19e2cf…` 为准。

### 3.3 差异表（官方 vs 我方）

| 单元格 | 官方 | 我方 | 判定 |
|---|---|---|---|
| `vid=1`（任意） | 不写 | 不写 | **一致** |
| `2..4094 & PVID`（tagged/untagged） | 写 | 写 | **写判定一致**（egress 细节官方未实现/未建模） |
| **`vid=100, flags=0`（B-02(b)）** | **不写** | **不写** | **一致（本问题的 parity 单元格）** |
| `2..4094 & !PVID`（UNTAGGED/FORCE 打印） | 不写 | 不写 | **一致** |
| `vid=0 & PVID` | 字面进入写分支 | 特殊分支不写 | **差异**（运行期未观测到该请求；可达性待证） |
| `vid=4095 & PVID`（运行期 flags=0xe） | 字面进入写分支 | `vid>4094` 拒绝 | **差异**（运行期请求已证；不在 B-02(b) 路径；影响待证） |
| master `port=NULL & PVID` | 字面写端口位 0 | 返回 0 | **差异**（运行期未证 master 路径 VLAN add；可达性待证） |
| sub-6 frame-types | 仅打印（alder 0x1106d0 / hk 0x109380） | 写 PVC ACC_FRM（r4，S-1 A） | **超官方扩展**（B-02 核心修复所需，已豁免/可回退） |

**精确回答任务问题“官方写、我方不写的配置单元格”**：
- 在 **B-02(b) 配置单元格（VID100、非 PVID tagged、flags=0）**：**不存在**；双方都不写。
- 决策表内确有三处字面差异：`vid=0 & PVID`、`vid=4095 & PVID`、master `port=NULL & PVID`。其中 `vid=4095` 是 Boot #12 运行期已观测的官方 bridge2 请求（`h1_add vid=0xfff flags=0xe`），但它是**哨兵/缺省 VLAN**，不属于 B-02(b) 的 VID100 路径；本波按“只修确认的 B-02(b) 差异”纪律**不修**，列入 §7 待证/后续。

---

## 4. 判定

### 4.1 B-02(b)：官方 parity（判据修正）

- 官方链路：bridge2 `FUN_000286f4` → `0x89FE sub-4`，`arg = 100 | 100<<12 | 0<<24` → vendor switch.ko `0x106800` → `type->port_add_vlan(mac, port, 100, 0)` → alder/hk `vid!=1 && !(flags&PVID)` → **return，不写**。
- 我方链路：bridge2 同一下发 → switch.ko 同一分派 → `en7581_gsw_port_add_vlan(100, 0)` → `!(flags & PVID)` → **return，不写 VTU**。
- 因此 B-02(b) 的“VTU 无 VID100”**不是** F5 条件过窄，而是官方语义本身。按任务判定口径：**(a) official-parity**，B-02(b) 由“待修缺陷”改判为 **PASS-as-parity（判据修正，非模块缺陷）**。
- **不修改 F5 门控、不构建新模块/FIT、不 stage Boot #48**。

### 4.2 为什么“丢帧”仍会发生（诚实说明）

- Boot #47 的 B-02(b) 在 `frame-types=admit-only-vlan-tagged` 下 tagged 帧 `br0 +0`、线缆 MIB `+10`，PVC `ACC_FRM=1`（`0x810001c1`，`31_diag/diag_pvc_matrix.json` `09d1b7c9…`）。MT7531 兼容 GSW 在 `ACC_FRM=1`（仅接受 tagged）时要求帧 VLAN 命中 VTU；VTU 只有 VID0 → 入口丢弃。
- 该 `ACC_FRM` 编程来自 **r4 的 S-1 超官方扩展**（官方 alder/hk `set_vlan_opts` 仅打印，不编程硬件）。所以“丢帧”是“我方执行了官方未执行的 frame-types 硬件门 + 官方 VTU 不写非 PVID”的组合结果，**不是** VTU 语义偏离官方。
- **官方硬件是否同样丢帧：待证**。官方 7.26beta7 无 EN7581 后端；alder/hk 硬件不可得。不能把“我方丢帧”直接断言为“官方也丢帧”。

### 4.3 对任务书“补救建议”的更正（重要）

任务书建议“把 VLAN 设为 PVID 或走 switch-vlan 路径来准入 tagged 帧”。本波证据表明该建议在本栈上**未成立/未证**：

1. **`bridge port set pvid=100` 不会写硬件 VTU**：Boot #47 `31_diag/transcript.txt:44` 执行 `pvid=100 frame-types=admit-only-vlan-tagged` 后，`debugfs_diag_pvid100.txt`（`e49c38a6…`）显示 port2 `PPBV1=0x00010000`（PVID 仍为 1）、VTU 仅 VID0（`diag_pvid100_vtu.json` `b5d3351b…`），且整份 Boot #47 串口 0 条 `SW_VLAN_PVID` 打印 → **bridge2 未向后端下发 vid=100 的 PVID add**。PVID 是 bridge2 软件桥概念，至少在本配置/顺序下不映射为 `0x89FE sub-4 PVID`。
2. **`/interface ethernet switch vlan add vlan-id=100 ports=lan2` 不可用**：Boot #47 实测返回 `failure: not supported for this switch`（`33_diag3/vtu_mechanism.txt` `66f734b2…`、`switch_vlan_add.txt` `0cdfbc74…`）。
3. 因此，若产品确实需要在 `admit-only-vlan-tagged` 下准入非 PVID tagged VLAN，只能另立**超 parity**方案（例如为 tagged 非 PVID 写 VTU，或实现硬件 PVID 编程），需 S-1 证据 + 豁免 + 可回退补丁 + 板级 A/B；不属于本波“官方 parity”修复。

---

## 5. 与 r4 / F5 的关系

- **F5（`87597ff3…`）**：把 `port_add_vlan` 对齐为官方 alder/hk 语义（vid==1 早退、非 PVID 不写、PVID 才写 VTU；`set_vlan_opts` 变 TODO 桩）。本波 REA **逐格复核成立**，无需返工。
- **r4 模块补丁 A（`9b87d899…`）**：把官方用户态已经下发的 `frame_types` 落到入口 PVC `ACC_FRM`（S-1 条目 A，B-02 核心修复）。这是**有意的超官方扩展**（官方后端仅打印），本波不改变其结论；但它使“VTU 无 VID100”在 `admit-only-vlan-tagged` 下成为可观测丢帧。该扩展已按 S-1 记录、可回退（回退到 `5b900d15…`），不属于 F5 VTU 语义问题。
- **r4 内核补丁 B（16 位 `switch_group` 哨兵）**：与本问题无关；Boot #47 已验证。

---

## 6. 判定修正 / 台账行文本（可直接粘贴，尚未写台账）

将既有 `WP12S11R4-B-02-B` 行的 note 按下列文本修订（或新增 `WP12S11R5-B-02-B-VTU` 行；`status` 仍为 `PASS`，`failures=[]`，`ops=0`）：

```json
{
  "id": "WP12S11R5-B-02-B-VTU",
  "path": "interface/bridge/vlan (admit-only-vlan-tagged, VTU semantics)",
  "action": "B-02(b) VTU 语义复核：官方 VLAN 编程端到端 REA（S-10）",
  "applicability": "Y",
  "status": "PASS",
  "note": "判定=官方 parity（判据修正，非模块缺陷）。官方 bridge2（38870f2c…）VLAN add/del 发送器 FUN_000286f4（0x286f4，REA ev_a700f78e…/ev_26f720c3…）以 0x89FE sub=4/5、arg=vid|vid2<<12|flags<<24 下发；B-02(b) 的 VLAN100 tagged 运行期参数为 vid=0x64 flags=0x0（Boot #12 kprobe，comm=bridge2，events_parsed.json 740ef5c4…）。vendor switch.ko switch_port_ioctl（0x106800，REA ev_2261f9d6…）sub=4 调 type->port_add_vlan(mac,port,vid,arg>>24)。官方可得后端 alder ppe_ops_port_add_vlan（0x110a3c，REA ev_a2d6d006…）与 hk hk_ppe_port_add_vlan（0x1098a0，REA ev_1860bb24…）判定相同：vid==1 早退；仅 flags&PVID(bit1=2) 写 VLAN 表项；非 PVID tagged（flags=0）不写。我方 F5 en7581_gsw_port_add_vlan（en7581_gsw.c:1745-1818，F5 87597ff3…）为 vid==1 早退、非 PVID 返回、仅 PVID 写 VTU，与该单元格一致。故 B-02(b) 的 VTU 无 VID100 属官方语义；不修 F5、不构建。限定：官方 set_vlan_opts（alder 0x1106d0 / hk 0x109380）仅打印，我方 r4 写 PVC ACC_FRM 为 S-1 超官方扩展（9b87d899…）；B-02(b) 丢帧由该扩展+PVC ACC_FRM=1 需 VTU 命中导致，官方硬件是否同样丢帧待证。补充负结果：Boot #47 pvid=100 后 PPBV1 仍 0x00010000、VTU 仅 VID0、串口无 SW_VLAN_PVID（bridge2 未下发硬件 PVID add）；/interface ethernet switch vlan add 返回 'failure: not supported for this switch'，故 pvid/switch-vlan 补救在本栈未证。证据=$S/acceptance_726/vtu_recheck（本文件+rea/+board47/+board12/）",
  "failures": [],
  "ops": 0,
  "campaign": "726",
  "batch": "WP12S11R5",
  "evidence_dir": "$S/acceptance_726/vtu_recheck"
}
```

---

## 7. 待证清单

| # | 项 | 现状/证据 | 关闭方法 |
|---|---|---|---|
| 1 | 官方硬件在 `admit-only-vlan-tagged + VLAN100 tagged + pvid=1` 下是否同样丢帧 | 官方 VTU 判定不写已证；官方 frame-types 硬件编程为空（alder 0x1106d0 / hk 0x109380 仅打印）；无官方 EN7581/alder 硬件 | 官方 EN7581 后端二进制/硬件对比；或产品接受“VTU 语义 parity”即可 |
| 2 | `vid=4095 & PVID` 哨兵 VLAN 的官方写入与本板拒绝（`vid>4094`）的差异影响 | 运行期请求已证（Boot #12 `vid=0xfff flags=0xe`）；alder 字面进入写分支；我方 `-EINVAL` | 板级/模型验证 4095 表项是否参与转发；如需要，另立 S-1 评估（不在 B-02(b)） |
| 3 | `vid=0 & PVID` 单元格 | 官方字面写；我方特殊分支不写；运行期未观测到 vid0 PVID 请求 | 抓取 bridge2 是否可能下发 vid=0 PVID；若不可达则记录为不可达差异 |
| 4 | master `switch_ioctl` sub-4/5（port=NULL）的可达性 | 官方字面写端口位 0；我方 return 0；运行期未证 master 路径 VLAN add | 对 `switch_ioctl` 入口 kprobe（sub/arg）复现一次 `/interface ethernet switch` 配置 |
| 5 | `FUN_0002ae40 → FUN_0002ad0c → FUN_00041570 → 0x286f4` 的最后一跳间接调用指令 | 函数表槽位注册（0x54780/0x54b00）+ 发送器 + 运行期 kprobe 已闭合；消息分发为函数表间接调用，未逐指令呈现 | 在 `FUN_00041570`/函数表槽位处做 REA 指令级追踪，或运行期命中发送器 kprobe |
| 6 | `bridge port set pvid=100` 是否在任何官方路径下映射为硬件 PVID/VTU | Boot #47 负结果（PPBV1 不变、VTU 不变、无 SW_VLAN_PVID 打印）；`switch vlan` CLI 不支持 | 官方 alder/hk 硬件或官方 EN7581 上的 pvid 实验；或确认 RouterOS 设计上 pvid 纯软件 |
| 7 | 官方 `SW_VLAN_UNTAGGED/FORCE/PVID, WHAT TO DO?` 的 untagged/force egress 语义 | 官方代码仅打印，未实现；我方按 untagged/tagged 设置 VTU egress | 官方硬件寄存器/数据面对照（非 B-02(b) 阻断项） |

---

## 8. 可选板级复核门（确认性，不新增模块）

若需板级复现本判定（**本波未上板**），使用现有 #142 FIT（`xg-md-fwdfast-p0-wp12s11r4-b02.itb`，`6a61f872…`；en7581_fp `9b87d899…`）执行：

1. 桥 `b47v`：`vlan-filtering=yes`；VLAN100 `tagged=lan2 untagged=桥`；VLAN1 `untagged=桥`；lan2 端口 `frame-types=admit-only-vlan-tagged`、`pvid=1`；lan2↔lan3 短接。
2. 期望（与 Boot #47 相同）：
   - debugfs VTU 仅 `VID 0 members=0xff`，**无 VID100**；
   - PVC `0x2210 = 0x810001c1`（ACC_FRM=1）；
   - 对端 tagged VID100 广播 ×10 → `br0.rx` **+0**、lan2 MIB `rx packet` **+10**；
   - 改 `frame-types=admit-all` 同注入 → `br0.rx` **+10**（数据面保持）。
3. 附加观测（负结果确认）：`bridge port set pvid=100` 后读 PPBV1 应仍 `0x00010000`、VTU 仍无 VID100；串口无 `SW_VLAN_PVID` 打印；`/interface ethernet switch vlan add ...` 应返回不支持。
4. 回归：B-02 核心（admit-only-untagged tagged +0）、B-01、IF-07、SW-11、IT-BR-02 V 序列；0 crash；`write-sect 0/0`；断电 ≥32 s。
5. 判据：上述 2 全部成立即确认“官方 parity 判定”的板级可复现性；任一不符则回报，重新开 REA。

---

## 9. 证据索引

### 9.1 本目录文件

| 路径 | 内容 |
|---|---|
| `rea/seed_0x286f4_sub45.json` | bridge2 add/del 发送器 REA（ev_a700…） |
| `rea/instructions_0x286f4.json` | 同函数指令（ev_26f7…，body 0x286f4-0x28757） |
| `rea/seed_0x28640_sub6.json` | bridge2 opts 发送器 REA（ev_65f9…） |
| `rea/instructions_0x28640.json` | 同函数指令（ev_b7b5…，body 0x28640-0x28693） |
| `rea/seed_0x2860c_sub1.json` | 控制组（sub=1，播种布局印证；ev_8c4c…） |
| `rea/readbytes_vtab_0x54720.json` | 函数表 0x54720；+0x60=0x286f4（ev_f444…） |
| `rea/readbytes_vtab_0x54aa0.json` | 函数表 0x54aa0；+0x60=0x28640（ev_e42e…） |
| `rea/xrefs_0x286f4.json` / `rea/xrefs_0x28640.json` | 数据引用 0x54780 / 0x54b00（ev_7b6f… / ev_d91d…） |
| `rea/official_switch_0x106800.json` | vendor switch_port_ioctl（ev_2261…） |
| `rea/official_switch_0x107240.json` | vendor switch_ioctl master 路径（ev_7b36…） |
| `rea/official_alder_0x110a3c.json` | alder add_vlan（ev_a2d6…） |
| `rea/official_alder_0x1106d0.json` | alder set_vlan_opts 打印桩（ev_4519…） |
| `rea/official_hk_0x1098a0.json` | hk add_vlan（ev_1860…） |
| `rea/official_hk_0x109380.json` | hk set_vlan_opts 打印桩（ev_31ce…） |
| `board12/h1_events_bridge2.json` | Boot #12 bridge2 ioctl 事件（运行期 flags） |
| `board12/h1_events_with_stack.json` | 同上含调用栈 |
| `board12/caller_comms.json` | `["bridge2"]` |
| `board12/wp12_board12_wp12f_report.md` | Boot #12 报告（sha256 `b5273892…`） |
| `board47/diag_pvc_matrix.json` | PVC ACC_FRM 三值（sha256 `09d1b7c9…`） |
| `board47/debugfs_diag_pvid100.txt` | pvid=100 后 PPBV1/VTU（sha256 `e49c38a6…`） |
| `board47/diag_pvid100_vtu.json` | pvid=100 后 VTU 仅 VID0（sha256 `b5d3351b…`） |
| `board47/vtu_mechanism.txt` | VTU 机制与 switch-vlan 负结果（sha256 `66f734b2…`） |
| `board47/diag3_result.json` | diag3 判定（sha256 `10721e2c…`） |
| `board47/switch_vlan_add.txt` | `failure: not supported for this switch`（sha256 `0cdfbc74…`） |
| `board47/b02_result.json` | B-02 板级矩阵（sha256 `c35a781d…`） |
| `board47/wp12c47_board47_report.md` | Boot #47 报告（sha256 `7209c052…`） |
| `source/wp12e_f5_vtu_align.patch` | F5 补丁（sha256 `87597ff3…`） |
| `source/en7581_gsw_vlan_excerpt.txt` | 我方 VLAN 门控源码（1745-1890 行） |
| `source/switch_port_ioctl_private_excerpt.txt` | 我方 switch.ko sub 4/5/6 源码（1818-1870 行） |
| `source/en7581_switch_ops_vlan_excerpt.txt` | 后端 ops 表映射 |
| `source/source_hashes.txt` | 源码/模块/补丁哈希 |
| `source/wp12s11r3_bridge2_frametypes_fix.md` | 既有 R3 REA 裁定（引用） |

### 9.2 外部引用（未复制）

| 对象 | 路径/哈希 |
|---|---|
| F5 语义前序 REA | `$S/gsw/wp12e_vtu_rea.md`（`74378a3f…`） |
| wp12at 桥 VLAN 全链路审计 | `$S/switch/wp12at_bridge_vlan_offload_audit.md` |
| Boot #47 报告 | `$S/board29_wp12c47/wp12c47_board47_report.md`（`7209c052…`） |
| Boot #12 报告 | `$S/board12_wp12f/wp12_board12_wp12f_report.md`（`b5273892…`） |
| kernel #142 镜像 | `$W/.../xg-md-fwdfast-p0-wp12s11r4-b02.itb`（`6a61f872…`），en7581_fp `9b87d899…` |

---

## 10. 自校验

1. 本文件所有函数地址、伪代码行、evidence_id、sha256 均由服务器实测；REA 证据 JSON 保存在 `rea/`，可用 `jq -r .normalized_result | sha256sum` 复算伪代码哈希。
2. `SHA256SUMS` 覆盖本目录全部文件（生成后 `sha256sum -c` 全 OK）。
3. 本波未上板、未加锁、未 git commit/push、未写台账/ledger、未改 flash；未修改 `$K`、`$W`、`$S` 任何源码或构建产物；REA 仅在只读语料/二进制上运行。
4. 与任务硬规则一致：仅服务器侧；官方二进制为准；未证实项全部列入 §7；判定仅针对 B-02(b) 的 VTU 语义，不外推到其他单元格或数据面行为。

（报告结束）
