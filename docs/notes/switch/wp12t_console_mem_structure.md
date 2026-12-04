# WP12t — 官方 console `.mem` 数据结构分析、菜单挂载判据与无损工具

- 角色：M1（`.mem` 数据文件取证 + 工具）
- 日期：2026-12-02
- 对象：`work/rootfs/nova/lib/console/1073741824.mem`（sha256 `77810ccc…f7e2`，2,162,712 B）
- 解析器：`work/rootfs/nova/bin/parser`（ELF32 ARM，官方 7.26beta7）
- 约束：**全程只读分析；未修改任何 `.mem`；只在服务器执行；未上板**
- 授权口径：S-8（数据文件可改，但需 a/b/c/d/e 五条同时成立）。本任务只交付 (a) 与 (b)，
  并给出 (c) 的可执行补丁脚本草案。**未执行任何写入。**

---

## 1. 结论速览

| 问题 | 结论 |
|---|---|
| `.mem` 是什么 | 就是加载地址上的**内存镜像本身**：VA = 文件偏移 + base，loader 用 `MAP_FIXED` 直接映射 |
| 记录布局 | 公共前缀 `0x00..0x14`；**记录长度随 class 变化**，不是固定 0x78 |
| class/vtable | 文件里为全零，由 `parser` 在加载时从自身 `.rodata` 合成；129 个 tag 共 4063 槽 |
| 三套 `switch` 菜单 | S1/S2/S3 全部被加载，但**只有 S1 可达** |
| 挂载判据 | **数据驱动**：①父向量中**同名记录的顺序**（解析器取首个匹配）②`flags & 0x8000` 容器位 + `+0x70` 程序标记 |
| 是否代码门控 | **不是**平台剖面门控。全 `.text` 只有 3 处 `hasFeature`，均不读记录字段，且与交换机无关 |
| 能否用数据挂载 S2/S3 | **能**。两种纯数据改法，已在内存中模拟验证（第 6 节） |
| 无损工具 | `board2x_tools/memtool.py`；原文件 parse→rewrite **逐字节相同**（同 sha256） |

**必须与旧结论区分**：wp12e 曾判定这 40 项属于"平台不适用"。就**后端能力**而言该判断成立
（variant 39 → `MediatekSwitchOps`，这是 net 里的固定映射）；但就**console 菜单为何不出现**
而言，原因是数据顺序 + 程序标记，不是平台剖面。两者不矛盾，但结论表述必须分开。

---

## 2. 容器格式（任务 1）

### 2.1 整体布局

```
file offset 0                 descriptor / blob 区（记录、名字、子向量、描述符块）
file offset vtoff=0x200000    class/vtable 区，vtsize=0x10000 —— 文件中全零
file offset 0x210000          24 字节 "M3" 尾
```

尾（最后 24 字节）：

| 偏移 | 字段 | 本文件值 | 含义 |
|---|---|---|---|
| +0x00 | magic | `0x0000334d` (`"M3\0"`) | loader 校验 |
| +0x04 | total | `0x00210000` | 被 mmap 的载荷长度 |
| +0x08 | swapflag | `0` | `swap = (swapflag != 1)`；0 表示需要字节交换分支 |
| +0x0c | rsv | `0` | 未用 |
| +0x10 | vtoff | `0x00200000` | vtable 区文件偏移 |
| +0x14 | vtsize | `0x00010000` | vtable 区长度 |

### 2.2 加载契约（parser `main` @ `0x21e30`，逐指令核对）

```
0x21e74  hasFeature(18)                    —— 目录扫描之前，与记录无关
0x21e94  getAllDirs("/nova/lib/console")
0x22038  open(path, O_RDONLY)
0x220a4  fstat；size < 24 -> "not a mem file"
0x220ec  pread(fd, tr, 24, size-24)
0x22104  校验 'M' '3'
0x2211c  swap = (tr[8] != 1)
0x22148  r9 = vtoff       0x22164  sl = vtsize
0x22150  vtoff        <= total-24 ?
0x2216c  vtoff+vtsize <= total-24 ?
0x221ac  mmap(base, size-24, RW, MAP_PRIVATE|MAP_FIXED, fd, 0)
0x221f4..0x226d4  vtable 合成（见 2.4）
0x226e0  mprotect(base, size-24, PROT_READ)
0x22734  "loaded "
0x2275c  校验 *(u32*)base == base
0x22780  verify_vec(base+0x1c)
```

**关键推论**：文件名就是十进制加载地址（`1073741824` = `0x40000000`），
`base = strtoul(name,10)`，随后 `MAP_FIXED` 到该地址。因此**文件里所有指针都是绝对 VA**，
且 `VA = file_offset + base`。文件不是"序列化格式"，它就是内存镜像。

**没有任何一遍扫描**会检查 `+0x04` flags、`+0x18` parent、`+0x24` ordinal 或 `+0x70` mark
并丢弃记录。加载是**无条件**的。

### 2.3 记录布局

公共前缀（所有记录都有）：

| 偏移 | 类型 | 含义 |
|---|---|---|
| +0x00 | u32 VA | class 槽，落在 `[base+vtoff, base+vtoff+vtsize)` |
| +0x04 | u32 | flags 位掩码（本库 116 个不同取值） |
| +0x08 | u32 | 观察到的所有记录均为 0 |
| +0x0c | u32 VA | -> NUL 结尾的名字 |
| +0x10 | u32 VA | -> 子向量（u32 记录 VA 数组） |
| +0x14 | u32 | 子向量**字节长度**（必为 4 的倍数） |

`+0x18` 起为按 class 变化的描述符区。相邻记录间距直方图（5966 对）显示
`0x28/0x30/0x34/0x38/0x3c/0x44` 等多种长度，**记录长度不是常数**。
因此任何"固定 0x78"的假设都会在解析时错位。

`+0x70` 是程序标记：
- `0xffff<handler><program>`：`handler` 是 net 的 handler 号，`program` 是程序号（`0x14` = net）
- 或一个镜像内 VA（指向 `+0x1c`…`+0x24` 那类子块）
- 或 0 / 小整数（容器节点，无 handler 绑定）

### 2.4 class/vtable 合成（已用全部 5967 条记录验证，0 违例）

- tag 表在 parser VA `0xc8fa8`，129 字节，`sum = 4063` 槽 = 16252 字节
- 跳表在 `0xc500c`，128 个 u16
- 合成循环 `0x221f4..0x226d4`：
  - `r8 = 1..129`，`tag = tags[r8-1]`，跳表下标 `r8-2`
  - `add pc,pc,r2,lsl#2`（pc = `0x22264`）后，每个 case 用 `ldr r1,[pc,#imm]` 取**源表 VA**
  - 内层累加 `r0 += tags[i]`（累加的是**槽数**）
  - `dst = base + vtoff + 4*r0`，`size = 4*tags[r8-1]`，`memcpy`
- 因此：**目标是连续的**（`base+vtoff+4*sum(tags[0..t-1])`），**源不是连续的**
  （编译器做了去重与重排）

本次修正：tag 45 的源表是 **`0xc62b4`**（33 项），tag 56 是 **`0xc67f8`**（34 项）。
上一轮记录的 `0xc6294`/`0xc67ec` 是错的（差 `0x20`）。用修正后的模型遍历
5967 条记录、逐条校验每个表项要么为 0 要么落在 parser `.text` `[0x1bc98,0xc0f7c)`，
**5967/5967 通过**。

tag 45 与 tag 56 的差异槽位：
`+0x00 +0x04 +0x0c +0x1c +0x20 +0x38 +0x3c +0x54 +0x58 +0x5c +0x60 +0x64 +0x6c +0x70 +0x7c +0x80`
**`+0x4c` 在两者中都是 `0x88568`** —— 上一轮"slot 19 桩函数 vs 真匹配器"的对比不存在。

---

## 3. 三套 `switch` 菜单（任务 1 的最小覆盖）

`/interface/ethernet` @ `0x40021040`，class `0x40200cec`，25 个子项，
子向量 @ `0x40030da8`（文件 `0x030da8`），字节长度 `0x64`。

| 槽 | 记录 VA | class | flags | 子项数 | +0x70 |
|---|---|---|---|---|---|
| 21 | `0x400227b0` | `0x40200cec` (tag 45) | `0xa000c288` | 19 | `0xffff3314` |
| 22 | `0x40022840` | `0x40201244` (tag 56) | `0x0040c238` | 31 | `0x00001770` |
| 23 | `0x400228b4` | `0x40200cec` (tag 45) | `0xa000c288` | 31 | `0xffff3314` |

**全库只有这一组同名兄弟**（5967 条记录里唯一一处），所以这是唯一需要消歧的地方。

S1 的 19 个子项、S2/S3 的 31 个子项（含 VA/class/mark）逐条列在证据 04。
要点：
- S2 独有 19 项，S3 独有 19 项，S1 独有 6 项（host/l3hw-settings/prbs/qos/rule/unset）
- 三者共有 12 项
- **18 个 Music 子项的 class 全是 `0x40200cec`（tag 45）**，与运行期可见的 S1 子项同类
- 异常：S2 的 `stats` 指向 `0x4002287c`，落在 S2 记录体内（S2+0x3c），不是独立记录

---

## 4. 挂载判据（任务 2）—— 数据驱动，两层

### 4.1 第一层（决定性）：解析器取**首个同名匹配**

parser 的子向量名字解析器入口 `0x75128`（扫描循环 `0x75130`）：

```
0x75130  ldr r4,[r0,#0x10]     ; 子向量基址
0x75134  ldr r6,[r0,#0x14]     ; 字节长度
0x75150  ldr r0,[r4]           ; 候选记录
0x75158  ldr r3,[r3,#0x4c]     ; class +0x4c 过滤
0x75174  bl  0x20370           ; 名字比较
0x7517c  bne 0x75148           ; ---- 命中即返回
0x75180  add r4,r4,#4          ; 否则下一个
```

`0x75148` 是唯一返回点，命中立刻返回。三个独立包装函数印证同一语义：
`0x75128`、`0x75240`、`0x75188`；调用点包括 `0x79558`、`0x9f2d0`、`0xa92e8`、`0xbdffc`。

**推论**：三个同名 `switch` 中只有**第一个**可达。S1 在槽 21，所以 S1 是挂载的那一套。
另外两个被完整解析但永远不可达。

机器验证（memtool，首个匹配模型）解析出的集合，与板上实测可用的集合完全一致：

```
/interface/ethernet/switch                 -> 0x400227b0  (S1)
/interface/ethernet/switch/host            -> 0x400232b8
/interface/ethernet/switch/port            -> 0x4002308c
/interface/ethernet/switch/port-isolation  -> 0x40023118
/interface/ethernet/switch/rule            -> 0x400233d8
/interface/ethernet/switch/vlan            -> 0x40023344
/interface/ethernet/switch/reset-counters  -> 0x40093ee8
/interface/ethernet/switch/acl             -> 无法解析（只在 S2/S3）
/interface/ethernet/switch/shaper          -> 无法解析（只在 S2/S3）
```

### 4.2 第二层：容器位 + 程序标记决定子项是否成立

S1 有 19 个子项，但板上只应答 6 个。分辨依据是**两个字段同时成立**：

```
子项可进入  <=>  (flags & 0x8000) != 0   且   (mark >> 16) == 0xffff
```

- `flags & 0x8000` = **容器位**：置位表示该记录拥有/使用子向量（是菜单）；
  清零表示它是**命令/叶子条目**（如 `reset-counters`、`reset-counters-all`），
  命令条目不受此门控，直接可执行。
- `mark >> 16 == 0xffff`：表示 net 已有 handler `(mark>>8)&0xff` 绑定。

| 子项 | flags | 容器位 | +0x70 | handler | 板上 |
|---|---|---|---|---|---|
| host | `2000c288` | 1 | `ffff3414` | `0x34` | 可用 |
| port | `a0008288` | 1 | `ffff3714` | `0x37` | 可用 |
| port-isolation | `20008200` | 1 | `ffff3714` | `0x37` | 可用 |
| rule | `a0008288` | 1 | `ffff3614` | `0x36` | 可用 |
| vlan | `2010c288` | 1 | `ffff3514` | `0x35` | 可用 |
| reset-counters | `00000200` | 0 | `4011e810` | — | 可用（命令，不受门控） |
| **prbs** | `20004288` | **0** | `ffff3714` | `0x37` | **预测不可用（未实测）** |
| qos | `0000c220` | 1 | `00000000` | 无 | 不可用 |
| l3hw-settings | `0040c238` | 1 | `00001770` | 无 | 不可用 |

handler `0x34–0x37` 正是 net `FUN_00024cbc` 为
`/nova/store/net/switch-macs`、`switch-vlans`、`switch-acl-entries`、`switch-ports`
注册的 handler —— 来自另一个二进制的独立印证。

**机器核对：0305 战役实测的 27 条 `/interface/ethernet/switch/*` 深度 4 路径，
上述两层模型 27/27 全对，零反例。** 明细见证据 14。

**重要更正（原"prbs 残余"已撤销）**：先前把 `prbs` 当作"mark 为 `ffff3714` 却不可用"
的离群点，据此怀疑还有第三个未知条件。**该数据点不存在**——
`grep -w prbs work/cli_test_726/` 在所有基线文件中命中 **0** 次，
`prbs` 从未被探测过。按正确规则，`prbs` 的容器位为 0，**预测为不可用**，
只是这个预测尚未实测。撤销该数据点后**不存在残余**。

**适用范围（已实测界定）**：该二元判据对 `/interface/ethernet/switch` 成员精确成立；
但**不是**整棵 console 树的通用规则——套用到基线中全部 368 条导航型记录只有 52.7% 吻合，
因为其他菜单族使用不同的 flag 组合（`/routing/route` flags `a0000688` mark `ffff152c`、
`/ip/dns` flags `00409a38` mark 0、`/tool/sniffer` flags `00408a38` mark 0）。
**不得外推到 switch 家族之外。**

### 4.3 为什么不是 class 门控，也不是平台门控

- **class 门控被实测否定**：18 个 Music 子项全部是 tag 45，与可见的 S1 子项同 tag。
  以 class 为键的规则无法把"可见"与"不可见"分开。
- **平台门控被否定**：全 `.text` 只有 3 处 `hasFeature`：
  `0x21e78`（feature 18，加载初始化）、`0xbd424`（feature 11，注册 `iot/lora`）、
  `0xbd4cc`（feature 18，注册 `system/shell`）。**没有一处读记录字段**。
- **后端选择确实在代码里，但不在 console 层**：net `0x927ec` 的 Ops 工厂，
  `FUN_00067f7c` 对 `{0x22,0xe,0x2d,0x27}` 返回真 → `MediatekSwitchOps`；
  `variant ∈ {9,0xb,0xc}` → `MusicSwitchOps`。板上 `variant=39=0x27`，所以后端是 Mediatek。
  **这决定的是后端能不能干活，不是菜单存不存在。**

### 4.4 判定

**数据驱动**。两个输入都是普通 `.mem` 字节，都可在 S-8 下编辑：
- 三个同名记录谁生效 → **父向量顺序**
- 生效记录里哪些子项成立 → **容器位 `flags & 0x8000` + `+0x70` 标记**

**不存在需要绕过的平台剖面分支。**

补充：18 条 Music-only 记录**全部**满足该判据（flags 均为 `0x20008200`，
mark 均为 `0xffff4x14`），所以第 6 节的 Lever B 只需把它们挂进 S1 向量，
无需改动它们本身。

---

## 5. 无损工具 `memtool.py`（任务 3）

路径：`board2x_tools/memtool.py`（python3，stdlib，`-I` 安全）
sha256：`00d2918af9bca9ed7124849f5191f4db31fff30c2caf9c57ce777b333315c090`

### 5.1 子命令

| 子命令 | 模式 | 作用 |
|---|---|---|
| `info` | 只读 | 文件元数据 + 树摘要 |
| `dump <path>` | 只读 | 逐字段打印一条记录 |
| `find <substr>` | 只读 | 按路径子串检索 |
| `diff <a> <b>` | 只读 | 字节级差异 |
| `export-json` | 只读 | 全树 JSON |
| `verify` | 只读 | **证明无损往返**（比 sha256） |
| `patch <script>` | **写** | 应用编辑脚本，**必须** `--i-have-s8-approval` |

只读子命令不需要任何标志；写模式缺标志直接 `rc=3` 且**不产生任何文件**。

### 5.2 往返证明（S-8 b）

```
$ python3 -I memtool.py verify 1073741824.mem
source   77810cccfd0b19d0a9d3e808de12cf4d2096296185898d178613968bd542f7e2  2162712 bytes
rebuilt  77810cccfd0b19d0a9d3e808de12cf4d2096296185898d178613968bd542f7e2  2162712 bytes
round-trip: BYTE-IDENTICAL
rc=0
```

### 5.3 写模式的三道护栏（均已实测）

1. 缺 `--i-have-s8-approval` → `rc=3`，无输出文件
2. 编辑落在载荷之外（如 `0x210000` 尾区）→ `rc=2`，无输出文件
3. 尾 24 字节若会变化 → 硬报错，永不写盘

### 5.4 manifest（S-8 c）

每次 patch 自动写 `<out>.manifest.json`，逐字段记录
`file_offset / va / record / field / old / new / old_hex / new_hex / reason / evidence`，
外加 `source_sha256`、`output_sha256`、`s8_authorization: true`。

### 5.5 最小性实测（S-8 c 的强形式）

对原文件做一次真实编辑（下面第 6 节的 Lever A）后：

```
$ memtool.py diff <orig> <patched>
1 differing run(s)
  file 00030dfc..00030dfe  (VA 40030dfc..40030dfe)  len=2
     a: b027
     b: 4028
$ cmp -l <orig> <patched> | wc -l
2
```

2,162,712 字节里只动了 2 个字节，正是被改写的那一个 u32 的低半部分。
**补丁不会碰到 manifest 没点名的任何东西。**

### 5.6 使用注意

`diff` 从**文件名**推断加载地址（RouterOS 约定：文件以十进制加载地址命名）。
比对临时副本时要把副本命名成 `1073741824.mem`，或用 `--base`。

---

## 6. 挂载方案草案（任务 4，**未执行**）

完整脚本见证据 06。要点：

### Lever A —— 最小、可逆（8 字节）

交换父向量槽 21 与 22：

```
0x030dfc  0x400227b0 -> 0x40022840
0x030e00  0x40022840 -> 0x400227b0
```

内存模拟结果：`/interface/ethernet/switch` 解析到 S2，31 个子项，
S1 没有的 19 项全部可达。**代价**：S1 的 host/rule 等 6 项丢失。

### Lever B —— 增量、推荐（新增 148 字节 + 改 8 字节）

S1 保持第一，把 S3 的 18 个 Music 子项追加到 S1 的子向量：

| 编辑 | 偏移 | 值 |
|---|---|---|
| 新向量体 | `0x1f9000` | 37 个 u32（S1 原 19 + 18 个 Music） |
| S1 `+0x10` | `0x0227c0` | `0x401f9000` |
| S1 `+0x14` | `0x0227c4` | `0x00000094`（37×4） |

依据（均已核验）：
- 空闲区：最后一个非零字节 `0x1f80b3`，`vtoff = 0x200000` → **32,588 字节空闲**，
  5967 条记录**没有一条**落在其中
- `0x401f9000` 在原文件中**零引用**
- 旧向量 `0x4003a158` 全文件**只有一处引用**，就是 `0x227c0`（本方案要改的字段）
- `+0x14` 确认是**字节长度**（除以 4 恰好等于子项数，S1=19、S2=31 均整除）
- vtable 区 `0x200000..0x210000` 保持全零，合成不受影响

内存模拟：S1 变为 37 个子项，`acl/shaper/trunk/unicast-fdb/qos-group` 等全部可解析，
同时 `host/port/vlan/rule/reset-counters` 仍可解析。**只增不减。**

刻意排除 S2 的 `stats`：它指向 `0x4002287c`（S2 记录体内），不是真记录。

### 风险

1. **中心未知**：18 个 Music 子项的 mark 是 `0xffff4x14`，对应 net 的
   handler `0x40..0x54`，但那些 handler 只在 `FUN_00084c80` 里注册，而该函数只在
   MusicSwitchOps 下被调用。variant 39 是 Mediatek 后端，所以这些 handler **不会注册**。
   未绑定的 handler 究竟表现为"菜单存在但无数据"、"空子菜单"还是仍报
   `bad command name`，**尚未实测**——这是本方案最大的未知。无论哪种，
   能观测到的收益都是"菜单出现"，数据面仍是 Mediatek。
2. 不要把本方案与"让 Music 数据面工作"混为一谈。后者需要改 net 的 variant→Ops 映射，
   超出 console 数据层，也超出 S-8 的授权范围。
3. `0x1f80b4..0x1f9000` 这段空闲只够本方案用一次；后续编辑若也要用会静默重叠。
4. **禁止上板首跑**。按 S-5，第一次执行必须是证据 07 的 QEMU/chroot 探针，ram-only。

---

## 7. 证据与自检

### 7.1 证据文件（`switch/mem_evidence/`）

| 编号 | 内容 |
|---|---|
| 01 | 容器/尾部/字节普查 + 加载契约 |
| 02 | 记录布局字段表（含"长度随 class 变化"的直方图） |
| 03 | vtable 合成机制（**已修正**源表地址 + 5967 条全量校验 + 与挂载判据的边界说明） |
| 04 | `/interface/ethernet` 子树与三套 schema（**已重生成**，含每子项 mark） |
| 05 | 挂载判据（**已重写**：容器位+mark 二元判据、27/27、对旧结论的正式撤回） |
| 06 | 补丁脚本草案（Lever A / Lever B，未执行；含 18 条 Music 记录的判据核验） |
| 07 | QEMU/chroot 探针配方（**未驱动到命令**，如实记录） |
| 08 | 全树 5975 行 |
| 09 | `/interface/ethernet` 逐字段 |
| 10 | 三套 switch 逐字段 |
| 11 | 往返证明与写模式护栏（**已更新**） |
| 12 | class→tag 映射（59 个 class，0 未匹配） |
| 13 | 三套 schema 清单（含一层子项） |
| 14 | 挂载判据与 0305 实测基线的机器化核对：27/27 全对（**已重写**，撤销 prbs 假数据点） |

### 7.2 S-3 自检

- 原 `.mem` sha256 全程为 `77810cccfd0b19d0a9d3e808de12cf4d2096296185898d178613968bd542f7e2`，
  修改时间仍为 `2026-11-19 18:19:20` —— **未被修改**
- 往返逐字节一致，机器可复核（`memtool.py verify`）
- 本轮改动的证据 03/04/05/06/09/10/11 均为**本人本次会话新建的交付物**在交付前修正，
  不属于"修改既有文件"；`05` 内保留了完整的撤回说明，`03` 内保留了修正说明
- 未创建任何 `.md` 报告以外的临时产物在仓库内

### 7.3 未完成 / 已知限制

1. **QEMU 探针未驱动到命令**。parser 会关闭 fd 0/1/2 并在 `/ram/history.console`
   上重开 stdio，普通管道拿不到输出。**没有伪造探针结果**；第 4 节的结论全部来自
   静态反汇编 + 0305 实测基线的机器化核对（证据 14，27/27），不依赖探针。
2. **`prbs` 从未实测**（第 4.2 节）：它在基线中零命中，规则预测其不可用，但预测未验证。
   原"prbs 残余"的说法已撤销——那是一个不存在的数据点。
3. Music handler 未注册时菜单究竟是"空"还是"不存在"，未实测（第 6 节风险 1）。
4. 判据的适用范围经实测限定为 `/interface/ethernet/switch` 家族；全树通用规则未找到（52.7%）。
5. 未做全局指针普查以外的别名分析；`0x4003a158` 的单引用结论是全文件字面量扫描所得。

---

## 8. 对既有结论的影响

| 既有结论 | 现状 |
|---|---|
| wp12e：40 项属于"平台不适用" | **后端能力层面成立**（Mediatek vs Music 是 net 的固定映射），但"菜单为何不出现"的归因应改为数据顺序 + 程序标记 |
| 上一轮 `03` 的 `0xc6294`/`0xc67ec` | **错误，已修正为 `0xc62b4`/`0xc67f8`** |
| 上一轮 `05` 的"slot 19 桩函数 vs 真匹配器" | **错误，已撤回**：两者 `+0x4c` 都是 `0x88568` |
| 上一轮 `04` 的 S3 子项列表 | **错误（漏 find、多 stats），已重生成** |
| 上一轮 `06` 的"给 S3 换 class"方案 | **撤回**：S3 在槽 23，永远不可达，改了也是空操作 |
| 上一轮 `05`/`14` 的"prbs 离群点、8/9" | **错误，已撤回**：prbs 在基线中零命中，从未实测；正判据为容器位+mark，027 条实测 27/27 |
