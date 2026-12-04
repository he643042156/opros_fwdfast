# wp12i — T2a 懒 netdev 注册官方对齐 + 内核 #140 + 模块/initrd/FIT 构建波次交付

- 日期：2026-12-02（服务器本地 CST）
- 角色：#140 build wave（B.2-lifecycle T2a 判别变量落地）
- 范围：**仅服务器端**；未上板、未 git、未写 `/srv/tftp`（唯一新增 `wp12i.itb`）；
  内核构建由本波独占。**未实现 T2b/T2c/T2d/T1**（按 REA 判定保持独立官方对齐项）。
- 权威：`$S/ppp/wp12i_lifecycle_rea.md`
  sha256 `c955bd0fcb0b47e42b4da77ea0f7b419308481c80193d6c99da60f3f1cd4bc9f`
  §6.2 item 1（T2a）与证据 `$S/ppp/rea_evidence_lifecycle/09_fix_decision_and_validation.txt`。
  本波严格按该 fix-decision 实施；T2a 是 Boot #19 的唯一内核变量。

## 0. 结论速览

| 任务 | 结果 | 关键身份 |
|---|---|---|
| A T2a 实现 | **完成** | `ppp_generic.c` 三处改动；patch `e381b1fd…`（正向/反向 apply 均逐字节一致） |
| B 内核 #140 | **PASS** | banner `#140 SMP Wed Dec  2 03:41:53 CST 2026`；`Image.gz 17,210,138 B / 14d27265…`；`Module.symvers 8d6da9db…` **与 #139 逐字节相同** |
| C 17 模块 | **PASS** | 17/17 build rc=0，verify `overall: PASS`，17/17 与波前**逐字节一致** |
| D initrd | **PASS** | `initrd-fp-p0-wp12i.cpio 110,077,900 B / e4a5b7ea…`；1,565 entries；仅 2 条 ppp_generic payload 变化（Δ=+544 B） |
| E ITS/FIT | **PASS** | `xg-md-fwdfast-p0-wp12i.itb 127,314,111 B / 73e9844e…`；6 对区间全不相交；FIT-end→fdt 余量 **2,709,313 B (2.58 MiB)**；tftp 503 个既有文件全部不变 |
| F 交付 | **完成** | 本文 + `SHA256SUMS.wp12i_build`（自校验）；`$W` 197 源文件 manifest `28112d85…` 不变，无需镜像同步 |

## 1. 纪律声明

- 全程服务器端；ssh 一律 `ssh -F C:/Users/hwb/.ssh/config ax3lab`（R-07）。
- 未上板、未接触串口/继电器/管理 CLI；未 git commit/push（R-09）。
- `/srv/tftp` 唯一写入：新增 `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12i.itb`；前后 503 个既有文件
  sha/size/mtime 逐文件核对（§7.4）。
- 官方用户态文件（`/nova/bin/ppp`、5.6.3 的 295 个模块 payload）零改动（PON R1/R4）。
- 范围纪律：本波只动 `drivers/net/ppp/ppp_generic.c`（T2a 三处）与构建产物；T2b/T2c/T2d/T1 未实施。
- R-10：本文所有哈希均为服务器端脚本在生成时重算；证据文件见 §11。

## 2. 预状态（#139）

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `$K/.version` | 4 | 内容 `139` |
| `$K/arch/arm64/boot/Image.gz` | 17,210,151 | `c1a255a483db11cccaefc6bfd278f271016e0e97fdcc23e1e88a1cd6dbe5a751` |
| `$K/Module.symvers` | 567,990 | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| `$K/.config` | 135,052 | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| `$K/drivers/net/ppp/ppp_generic.c` | 91,733 | `3fa02fb99ca4f9d2f89ef8897598934720b02ae29c2c648d7b6e119b849e457f`（pristine，已存 `/tmp/wp12i_work/ppp_generic.c.pristine` 并归档证据） |
| initrd 内 ppp_generic.ko（两份） | 555,888 | `f3d54a6b3fdff65a0e78ac0f387fa8129de47c360863ab4841a254aa31a90207` |
| wp12h initrd | 110,077,356 | `7aaec67485de07ae13954d43bfd5a8f18913037ef6001b23abc8fb7335390bfd`（1,565 entries） |

## 3. Task A — T2a 实现（懒注册 + release reg_state 守卫）

### 3.1 厂商证据链（REA 函数/地址）

- **`ppp_ioctl FUN_00103650`（5.6.3，语料 `0x103650.c`）SNPMODE 成功分支**：
  `proto_to_npindex >= 0` 后写 `ppp->npmode[i] = mode`；随后
  `if (dev->reg_state == 0 /*NETREG_UNINITIALIZED*/) register_netdev(); else netif_tx_wake_queue();`
  （GPL 5.6.3 hunk，`$S/ppp/rea_evidence/13_vendor_ppp_generic_patch.txt` 第 90–91 行）。
- **`FUN_001017b0`（unit configure）**：只做 `idr_alloc` 单元号分配与 `pppN` 命名；
  **不调用 register_netdevice**（语料逐指令核对）。
- **`FUN_00101b24`（ppp_release 辅助）**：仅在 `dev->reg_state != 0` 时
  `dev_close()` + `unregister_netdevice_queue()`（本波按 REA §6.2 采用更严格的
  `reg_state == NETREG_REGISTERED` 守卫；T1 的延迟注销未实施）。
- REA 文档 §6.2 item 1 / 证据 09：移除 create 路径注册；SNPMODE 懒注册（increment
  `ppp_unit_count`、传播错误）；release 仅在 `NETREG_REGISTERED` 时 unregister。

### 3.2 代码改动（`drivers/net/ppp/ppp_generic.c`）

1. `ppp_unit_register()`：删除 `register_netdevice(ppp->dev)` 与
   `atomic_inc(&ppp_unit_count)` 及 `err_unit` 失败回收路径；保留 `unit_get/unit_set`
   编号分配与 `pppN` 命名，返回 0（与 `FUN_001017b0` 一致）。
2. `PPPIOCSNPMODE` 成功分支：`dev->reg_state == NETREG_UNINITIALIZED` 时
   `err = register_netdev(ppp->dev); if (err) break; atomic_inc(&ppp_unit_count);`，
   否则 `netif_wake_queue(ppp->dev)`（GNPMODE 分支不注册；与 `FUN_00103650` 分支结构一致）。
3. `ppp_release()`：`file == ppp->owner && ppp->dev->reg_state == NETREG_REGISTERED`
   才 `unregister_netdevice()`；从未注册的单元安全跳过（`FUN_00101b24` 的 reg_state 门）。
   `unregister_netdevice` 在 6.18 为内联（模块 U 符号为 `unregister_netdevice_queue`）。

修改后源码 92,770 B / `aedadbc914d28685937f5c14a0930a86b097ad1e7f7cdbf8c89ec926a8043be9`。

### 3.3 可回退 patch

- 路径：`$S/kernel/wp12i_t2a_lazy_register.patch`（94 行）
  sha256 `e381b1fd7b0b756744bbc8086e7a066111817eb560b9adf7ed5e3329f0249519`。
- 头部注释写明 REA 文档/证据路径、厂商地址（FUN_00103650/FUN_00101b24/FUN_001017b0）
  与 GPL hunk 行号；每个代码 hunk 内注释引用 `$S/ppp/wp12i_lifecycle_rea.md section 6.2 (T2a)`。
- 验证：在私有副本上 `patch -p1` 正向应用结果与修改件 **逐字节一致**；
  `patch -p1 -R` 反向应用结果与 pristine **逐字节一致**。
- 回退：`cd $K && patch -p1 -R < $S/kernel/wp12i_t2a_lazy_register.patch && 重建`。

### 3.4 已知残余（诚实登记）

- `ppp_unit_count` 现在只在懒注册成功时 +1；`ppp_destroy_interface()` 的 `atomic_dec`
  未改动。因此“创建后从未 SNPMODE 即释放”的单元会使计数下溢为 -1。该计数仅用于
  `ppp_exit()` 的模块卸载前检查；RouterOS 从不卸载 `ppp_generic`，官方 5.6.3 二进制
  本身不维护该计数（语料无 atomic 操作）。本波按 REA 规格不额外改 destroy 路径，登记为
  已知边角；Boot #19 / 后续窗口可按需加守卫（独立 patch）。

## 4. Task B — 内核 #140 构建与门禁

### 4.1 构建命令与 Kbuild 行为说明（可复现）

- 规定命令（原样执行）：
  `export PATH=$T/bin:$PATH STAGING_DIR=$T; cd $K && make ARCH=arm64 \
   CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- -j12 Image.gz modules`
- 第一次执行：`BUILD_RC=0`；编译并链接 `ppp_generic.ko`（T2a 生效），但 **Image.gz 未重建、
  `.version` 未递增**。原因：本波唯一源码改动是模块源码，built-in 聚合链被视为最新；
  Kbuild 的 `Image.gz` 目标经 `vmlinux_o` 子 make 时未回溯 `init/Makefile` 的
  `include/generated/utsversion.h`（其 `scripts/build-version` 是唯一递增点），因此 banner 仍为 #139。
- 诊断 dry-run（`make --debug=b -n Image.gz`）在 make 解析阶段展开 `$(shell scripts/build-version)`，
  作为副作用把 `.version` 139→140（未构建任何文件）。
- 受控修正：复位 `.version=139`；仅删除聚合/镜像产物（`built-in.a`、`vmlinux.a`、`vmlinux.o`、
  `vmlinux`、`vmlinux.unstripped`、`.vmlinux.export.o`、`init/built-in.a`、
  `init/version-timestamp.o`、`include/generated/utsversion.h`、`arch/arm64/boot/Image`、
  `arch/arm64/boot/Image.gz` 及其 `.cmd`）；再次原样执行规定命令。
- 第二次执行：`BUILD_RC=0`；日志含 `UPD include/generated/utsversion.h`、
  `CC init/version-timestamp.o` → `LD vmlinux*` → `OBJCOPY Image` → `GZIP Image.gz`；
  `.version=140`。**未修改任何额外源码**；deployment identity 见 §8。
- 说明：T2a 只存在于模块 `ppp_generic.ko`；#140 的 `Image.gz` 与 #139 的差异仅为
  UTS_VERSION 串（#140/时间戳）与构建 ID，内建数据面代码无变化。

### 4.2 门禁 B1–B5

| 门 | 结果 | 证据 |
|---|---|---|
| B1 banner #140 | **PASS** | `.version=140`；`include/generated/utsversion.h` = `#140 SMP Wed Dec  2 03:41:53 CST 2026`；`linux_banner` 符号解码（vaddr `0xffffffc080ad6940` file_off `0xae6940` len 186）：`Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils 2.46.1) #140 SMP Wed Dec  2 03:41:53 CST 2026`；`$E/wp12i_banner.txt` |
| B2 `mark_tg_reg` 回归 | **PASS** | 4 项，与 #139 相同：MARK rev2/rev3 × IPv4/IPv6（fn `mark_tg`/`mark_tg3`，size 8/12）；`$E/wp12i_xt_regs_decode.txt` |
| B3 ppp_generic.ko | **PASS** | 新件 556,160 B / `8b264ffff51068bab860aa44db11b9ce97a87733e978c3aca54c070ec9f2ecf4`；`$E/wp12i_b3_decode.txt`：`ppp_dev_configure`（含内联 unit_register）**0 个** `register_netdev` 重定位，仍含 `idr_alloc/idr_find/idr_remove/netdev_name_in_use`；`ppp_ioctl` 恰 1 个 `register_netdev`（reloc `R_AARCH64_CALL26`），前置 `ldrb [dev,#0x540]`（reg_state）`cbnz` 分支，返回错误传播（`cbnz w0`），随后 `ppp_unit_count` 原子加；`ppp_release` 中 `ldrb [dev,#0x540]; cmp #0x1; b.ne` 守卫后调用 `unregister_netdevice_queue`（NETREG_REGISTERED == 1） |
| B4 Module.symvers | **PASS** | 567,990 B / `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`，与 #139 **逐字节相同** |
| B5 同族模块不变 | **PASS** | pppoe.ko `8fc1794d…`、pppox.ko `5a899764…`、slhc.ko `fd1f58c0…`、wireguard.ko `34adb17a…`、libchacha20poly1305.ko `c7427d82…`、libcurve25519.ko `957db39b…` 全部与 #139 集合相同；全量 6.18.60 stock 扫描 103 个可比模块 101 个相同，差异仅 2 个 ppp_generic 副本（预期，Task D 替换）；`$E/wp12i_b5_stock_identity.txt` |

- 构建日志：`$E/wp12i_build1_module.log`（首次模块构建）、`$E/wp12i_build2_builtin_relink.log`
  （受控重链，#140）；`BUILD_RC=0`。唯一编译告警为既有
  `ppp_start_xmit` no-previous-prototype 与各 stock 模块 MODULE_DESCRIPTION 缺失，均为基线既有。

## 5. Task C — 17 模块重建与校验

- 命令：`KDIR=$K WORK=$W TOOLCHAIN=$T $W/build_all.sh && KDIR=$K WORK=$W TOOLCHAIN=$T $W/verify.sh`。
- 结果：17/17 `build rc=0`；`verify.sh` 输出 `overall: PASS`（`$E/wp12i_verify.txt`）。
- 字节一致性：重建后 17 个 `.ko` 与波前快照（`$E/wp12i_modules_prewave.txt`）
  **17/17 逐字节一致**（`diff` 为空）。因 `Module.symvers` 未变、源码零改，符合预期。
- `$W` 规范源 manifest：197 文件，`28112d85ba5c9535908031a2d80557c7b39d3e1b332b94253832576675ccde97`，
  `sha256sum -c` 197/197 OK（构建前后各一次）。

| 模块 | 大小 (B) | SHA-256 |
|---|---:|---|
| packet_hook | 1,293,808 | `85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804` |
| mpls_fp | 78,768 | `6d13aeeda6213b2c6d55ca9394b16a87d58444ade197dafa5890fe7845ff7dba` |
| cls_linear | 132,592 | `e56ba72facc8c026c4adafe8e0e78056b00516b59f0a1697795b5b73e489d3aa` |
| cls_fw | 117,600 | `1e752ba2859abda7bc7a610b429ca1a0184b353ed64ee94be9629a4fa62e52fd` |
| pppoefp | 84,416 | `a0c4493ac583ec4999a1da695a27479f13e41b14bc0c07d180c877e00289a06e` |
| xt_misc | 147,064 | `1b8bcb5cfd5fae24eeef977f0308fb91e18e725824ec3774eddf30c40984064d` |
| l2tp | 376,784 | `46302af1598b827f18b7086636b118c0ae8fb4b8a2a75a030fc08d5ef714b8db` |
| vxlan2 | 626,648 | `b4e4865d02ef2be49f3099f702d51b1e5f0d93119f84a6c9738adf559f5c0751` |
| unicl | 553,600 | `73c24d98fa9afa44f0621eb8232a80ebd2e9acf421fb41e1162883c578abb4b2` |
| phy_helper | 744,336 | `7b366130fba6bbc2eab141bce8242bee58f994619d298c753dd7aa47f9e4f524` |
| switch | 549,176 | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` |
| traffic_gen | 217,256 | `27acc32f17c1e8f74e7f175fd05d99fb6fc8a52f753fcf5a09d670f4c9208a51` |
| dot1x | 95,352 | `aacc2d441055d4d92e05ef7d31c0f49358169820f11686931537863abb471013` |
| romon | 73,856 | `3e3bac03ac0121550b90d967ed24f82dcaa4671053e61895f7e220f8d2e35dc1` |
| alder_eth | 1,389,360 | `10be9d31abbd95a9850b3ef59529c1d903fddf4a87635c19952bf4f961c1d28f` |
| en7581_fp | 1,195,120 | `09cd90f999d620dabb777f15274d44c10ce13aa3e257216e39923cd346e8050c` |
| imq | 104,208 | `909cec3b8a5ac47cc35910915a4b99a5e36428baf18c082634212b02dd0d4a0f` |

## 6. Task D — initrd 重打包

- 源：`/home/free/xg-ros/build/initrd-fp-p0-wp12h.cpio`
  `7aaec674…`/110,077,356 B/1,565 entries。
- 产物：`/home/free/xg-ros/build/initrd-fp-p0-wp12i.cpio`
  **`e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9` / 110,077,900 B / 1,565 entries**。
- 替换：恰好两个既有成员（ros 树副本 + 标准树副本）
  `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko`（mode 100664）
  与 `lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko`（mode 100644），
  payload `f3d54a6b…/555,888` → `8b264fff…/556,160`（= `$K` #140 构建）。
- 归档 Δ = **+544 B = 2×(556,160−555,888)**，完全解释；新增/删除成员 0；元数据变化 0
  （ino/mode/uid/gid/nlink/mtime/maj/min 全部保留）；TRAILER 后 tail 逐字节相同。
- 逐条 member-manifest diff 证明（`$E/wp12i_member_diff.txt`）：`CHANGED_COUNT=2`，
  `OTHER_PAYLOAD_DIFFS=0`，`VENDOR_563_KO_IDENTICAL=295`，`TC_COPIES_IDENTICAL=2`，
  `RESULT: PASS`。
- 工具：`$E/wp12i_patch_initrd.py`（newc 往返字节一致自检）、
  `$E/wp12i_verify_initrd.py`（独立校验，输出 `$E/wp12i_verify_initrd.txt`）、
  manifest `$E/initrd-wp12i-manifest.json`、成员清单 `$E/wp12i_members_{src,dst}.txt`。

## 7. Task E — ITS / FIT / 布局 / tftp 保护

### 7.1 ITS

- `/home/free/xg-ros/build/xg-md-fwdfast-p0-wp12i.its`，1,186 B，
  sha256 `e06559097afa1a804b9753f8b199e969d47e8100b16133528e1ba8da2dbb2ab9`。
- 相对 wp12h ITS 恰 2 行变化（`$E/wp12i_its.diff`）：description 与 ramdisk data 路径；
  kernel data 路径不变（`$K/arch/arm64/boot/Image.gz`，load=entry=`0x82000000`）；
  fdt 仍 `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb`，load=`0x8FC00000`；ramdisk load=`0x90000000`。

### 7.2 ITB 与成员

- `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12i.itb`：**127,314,111 B /
  `73e9844e8bfc11dbc5f3fb62d16de47fb8cf3c0d6e2634e77b3bdf7d9e9f52f1`**。
- `mkimage -l` 与 `dumpimage -l` 均正常（`$E/wp12i_mkimage_l.txt`、`$E/wp12i_dumpimage_l.txt`）。

| 成员 | 大小 (B) | SHA-256 | load / entry | 与 wp12h |
|---|---:|---|---|---|
| kernel | 17,210,138 | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` | 0x82000000 / 0x82000000，gzip | DIFF（#140） |
| fdt | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 0x8FC00000 | **MATCH**（DTB 未动） |
| ramdisk | 110,077,900 | `e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9` | 0x90000000 | DIFF（wp12i initrd） |

### 7.3 布局（4 区间 / 6 对两两检查）

完整输出：`$E/wp12i_layout_check.txt`（`RESULT: PASS`；脚本 `$E/wp12i_layout_check.py`，
先对 Image/Image.gz/DTB/initrd 实际尺寸断言再计算）。

```text
DRAM: [0x80000000, 0xA0000000) 512 MiB
region         start      end(excl)  size            2MiB-aligned  in DRAM
FIT src   0x88000000 0x8F96A8BF 127,314,111      True     True
kernel    0x82000000 0x84822808  42,084,360      True     True
fdt       0x8FC00000 0x8FC05ED9      24,281      True     True
ramdisk   0x90000000 0x968FA7CC 110,077,900      True     True
6 对两两检查：全部 OK（不相交）
FIT 源末端 -> fdt load      : 2,709,313 B (0x00295741)   [> 1.5 MiB，安全]
fdt 末端   -> ramdisk load  : 4,170,023 B (0x003FA127)
ramdisk 末端 -> DRAM top    : 158,357,556 B (0x09705834)
kernel 末端 -> FIT 源起点   : 58,578,936 B (0x037DD7F8)
补充：gzip 内核成员落点 0x83069B1A < FIT base 0x88000000（余量 0x04F964E6）
```

> 余量门：FIT-end→fdt = **2,709,313 B (2.58 MiB)**，高于本波 1.5 MiB 停止阈值；
> 相比 wp12h（2,709,845 B）仅减少 532 B（kernel −13 B、initrd +544 B、FIT 元数据 +1 B）。

### 7.4 `/srv/tftp` 保护

- 前后快照：`$E/wp12i_tftp_before_raw.txt`（503 文件）/`$E/wp12i_tftp_after_raw.txt`（504 文件）；
  快照器 `$E/wp12i_tftp_snapshot.sh`；比较器 `$E/wp12i_tftp_protect_check.py`，
  输出 `$E/wp12i_tftp_protection.txt`（`RESULT: PASS`）。
- 唯一新增：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12i.itb`（`73e9844e…`）；无删除；
  503 个既有文件 sha/size/mtime **全部不变**。
- 受保护件核对（全部 MATCH）：`m22.itb`、wp11d/wp12b/wp12c/wp12d/wp12e/wp12f/wp12g/wp12h ITB、
  `xg-md-fp-p0-wp9dbg.dtb`（`61c47d1d…`）。

## 8. wp12i 部署身份表

| 对象 | 路径 | 大小 (B) | SHA-256 | 说明 |
|---|---|---:|---|---|
| kernel #140 Image.gz | `$K/arch/arm64/boot/Image.gz` | 17,210,138 | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` | FIT kernel 成员 |
| kernel #140 Image | `$K/arch/arm64/boot/Image` | 42,084,360 | `5bd13870c8b90f6f2b860fb2956c71569012276f7c9a2d1ef55a6daa5c19218b` | 解压后大小不变，内容含 #140 banner |
| System.map | `$K/System.map` | 3,015,590 | `6f48382a81b9666242f14174585a8ca608c80bbc496d2123aa48dcefb9ccca3d` | 符号表（banner/探针核对） |
| Module.symvers | `$K/Module.symvers` | 567,990 | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` | 与 #139 相同 |
| .config | `$K/.config` | 135,052 | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` | 不变 |
| .version | `$K/.version` | 4 | 内容 `140` | 构建计数器 |
| ppp_generic.ko | `$K/drivers/net/ppp/ppp_generic.ko` | 556,160 | `8b264ffff51068bab860aa44db11b9ce97a87733e978c3aca54c070ec9f2ecf4` | T2a 实现；initrd 两份均为该件 |
| initrd | `/home/free/xg-ros/build/initrd-fp-p0-wp12i.cpio` | 110,077,900 | `e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9` | 1,565 entries |
| ITS | `/home/free/xg-ros/build/xg-md-fwdfast-p0-wp12i.its` | 1,186 | `e06559097afa1a804b9753f8b199e969d47e8100b16133528e1ba8da2dbb2ab9` | kernel/fdt/ramdisk |
| ITB | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12i.itb` | 127,314,111 | `73e9844e8bfc11dbc5f3fb62d16de47fb8cf3c0d6e2634e77b3bdf7d9e9f52f1` | 唯一新增 tftp 文件 |
| DTB | `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 不变 |
| T2a patch | `$S/kernel/wp12i_t2a_lazy_register.patch` | 94 行 | `e381b1fd7b0b756744bbc8086e7a066111817eb560b9adf7ed5e3329f0249519` | 独立可回退 |

板上身份核对（Boot #19 执行者）：
- 串口 banner 必须含 `#140 SMP Wed Dec  2 03:41:53 CST 2026`；
- `/ros/lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` 与
  `/lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` 均须为 `8b264fff…/556,160`；
- `/lib/modules/6.18.60/modules.dep` 须为 `48cfe402dd891873cd4e205ea9d15a372afbb094fe847a054d160f2a990a7fff`（wp12h 起未变）。

## 9. Boot #19 预检（下一板上波次执行单）

> 本波不上板；以下为按 REA §6.2/证据 09 的验证方案，供 Boot #19 执行。
> 唯一内核变量 = T2a（#140）；T2b/T2c/T2d/T1 均未变。

### (a) B.2-lifecycle 判别序列

1. **镜像与身份**：确认启动的是 wp12i ITB（`73e9844e…`）；串口 banner `#140`；板端两个
   ppp_generic.ko 均为 `8b264fff…`（见 §8）。
2. **peer 内核态 pppoe-server（凭据仅环境变量）**：检查实例 PID 与 options 哈希
   （历史参考：PID 15643、options `b317eec4dd83e4e77a2dc3243e99911f6a47e6ad2afad93bf272c582192a2060`，
   仅作对照，执行时须现场重取）。若实例不在，按文档化流程重启：记录旧 options 哈希 →
   `kill $(cat /tmp/wp12e/pppoe-server.pid)` → 确认旧 `-k -I eth4` 进程消失（历史
   `MyRouter -I eth2` 实例不要动）→
   `/usr/sbin/pppoe-server -k -I eth4 -C XG-LAB-AC -S xg-lab -L 10.70.0.1 -R 10.70.0.100 -N 4 \
      -O /tmp/wp12e/pppoe-server-options -X /tmp/wp12e/pppoe-server.pid`
   → 记录新 PID、`ps w`、options 哈希、`/proc/net/packet | grep 8863`、`logread | tail -3`。
   CLI 中只用 `$PPP_USER/$PPP_PASS` 变量，日志/回显不得出现明文；收尾做一次用户名/口令子串计数 = 0。
3. **探针预布（FAIL-LOUD，尽早 arm）**：`#139/#140` 无 `FTRACE_SYSCALLS/UPROBES`，
   fd 级观测使用**函数 kprobe**（System.map 中 `ksys_read T`、`close_fd T`、`do_sys_poll t`）：

```sh
T=/sys/kernel/tracing; [ -d "$T" ] || T=/sys/kernel/debug/tracing
P=$(pidof ppp); echo "PPP_PID=$P"
for f in ppp_ioctl pppoe_release ppp_unregister_channel ppp_disconnect_channel \
         ppp_release register_netdevice unregister_netdevice_queue; do
  echo "p:wp12i_$f $f" >> $T/kprobe_events || echo "FAIL-ARM $f"
done
echo "p:wp12i_ksys_read ksys_read fd=%x0" >> $T/kprobe_events
echo "p:wp12i_close_fd close_fd fd=%x0" >> $T/kprobe_events
echo "p:wp12i_do_sys_poll do_sys_poll nfds=%x1" >> $T/kprobe_events
echo "p:wp12i_dev_set_mtu dev_set_mtu" >> $T/kprobe_events
echo "p:wp12i_pppoe_flush_dev pppoe_flush_dev" >> $T/kprobe_events
# 每条必须出现在 $T/kprobe_events 且 events/kprobes/<name>/enable 存在；
# 任一 arm 失败 => 立即停止（loud fail），不得进入用例。
# fd 级探针仅在 remove 窗口 filter common_pid == $P 并 enable，采样后立即 disable：
for e in wp12i_ksys_read wp12i_close_fd wp12i_do_sys_poll; do
  echo "common_pid == $P" > $T/events/kprobes/$e/filter
  echo 1 > $T/events/kprobes/$e/enable
done
```

4. **/proc fd 快照**：在每阶段“移除前 / +0.3 s / +1 s / +3 s”执行
   `ls -l /proc/$P/fd` 与逐项 `readlink`，归档到板级证据目录；用于分离 unit/channel fd
   与 AF_PPPOX socket，证明 close 与退役顺序。
5. **MTU flush 反证**：`dev_set_mtu`/`pppoe_flush_dev` 探针在会话建立/移除窗口应无
   CHANGEMTU 驱动的 flush 事件（P0-1 已在 #139 对齐）。
6. **peer 侧**：`logread -f > /tmp/boot19_peer.log &`，保存带时间戳的 pppd debug 日志。
7. **trace 缓冲**：`cat $T/trace_pipe > /tmp/boot19_trace.txt &`（按窗口开启；防满缓冲，
   采样后关闭探针）。

### (b) 两个阶段

**Phase 1 — T3 负向对照（错误口令）**：
完整建立至 PAP AuthReq → 对端 `PAP AuthNak "Login incorrect"` → 本方 LCP TermReq
`failed to authenticate ourselves to peer`。捕获：provider CLI 是否持续响应（`/export`/
`/print` 在超时内完成）、上述 trace、fd 快照、`/proc/net/pppoe`、`/sys/class/net` 中 pppN、
daemon utime/stime 前后值；特别记录 **是否出现 ppp_release 与 unit/channel fd 退役**。

**Phase 2 — 已建立 client 移除**：
正确口令建立至 10.70.0.x，双向 5/5 通；经官方 CLI 移除客户端。执行同一组捕获
（trace、fd 快照、`/proc/net/pppoe` 应为空、无残留 ppp netdev）。关注
`register_netdevice`（建立时懒注册，仅在首个 SNPMODE）与
`unregister_netdevice_queue`（移除时）的先后，以及是否有 T1 未实现的同步 DELLINK 与
cmdDevRemove 重入（预期存在，属已知 T1 未实施项）。

### (c) 判定规则（来自 REA §6.2/证据 09）

- **若两个阶段均满足**：`ppp_release` 运行 + unit/channel fd 退役（close_fd 事件 +
  /proc fd 表移除）+ daemon 不 R 自旋 + provider CLI 正常响应 ⇒ **T2a 即官方对齐修复**，
  B.2-lifecycle **CLOSED**；记录 S-1 证据与 Boot #19 证据；T2b/T2c/T2d/T1 仍作为独立
  官方对齐工作项保留。
- **否则**（典型：unit fd 从不 close、无 ppp_release、R 自旋复现）⇒ 维持 parity boundary；
  以捕获证据登记已知偏差 **XG040G-PPP-LIFECYCLE-001**（模板见 REA §6.3），B.2 以
  “session/data-plane PASS + lifecycle documented-divergence” 收口；**不得**伪造 DELLINK/
  stop 或改官方守护进程（R-01/R-03、PON R1/R4）。

### (d) 抽查回归与卫生门

- **MARK rev3 `ro_nl_dump`**：安装/查询 MARK target rev3 规则，netlink dump 返回 4 个
  xt 注册项（MARK rev2/rev3 × IPv4/IPv6），mark 值与计数正确（B2 的内核侧证据已在 §4.2）。
- **IT-QOS-01 抽查**：Simple Queue + Queue Tree A1–A7 流程抽查（创建/挂接/计数/删除），
  保持 #135 基线 PASS 语义。
- **IT-FW-01 抽查**：filter/NAT 规则插入、命中与计数抽查。
- **卫生**：`write-sect=0/0`（RAM-only）；`/export` 与新鲜基线 diff `0/0`；`dmesg` 0 条新
  Oops；daemon 路径 slhc 告警 0（`dmesg | grep -c "this_module section size"` = 0、
  `dmesg | grep -c "module slhc"` = 0）；诊断材料（探针清单、trace、fd 快照、dmesg、串口日志）
  全部保留归档。
- R-06：单飞锁、行为级身份验证、断电 ≥30 s、不在管理口 `lan4` 做破坏性测试、逐次台账与串口证据。

## 10. 回退

- T2a：`cd $K && patch -p1 -R < $S/kernel/wp12i_t2a_lazy_register.patch`，重建内核与
  ppp_generic.ko，恢复 #139 initrd/FIT（wp12h 件仍在 tftp，`f6783e57…`）。
- 服务器侧未改 `/srv/tftp` 其他文件；`$W` 源码零改动；`$K` 唯一源码改动即 T2a。

## 11. 证据清单（`$E = $S/evidence`）

| 文件 | 内容 |
|---|---|
| `wp12i_banner.py` / `wp12i_banner.txt` | `linux_banner` 解码（#140） |
| `wp12i_xt_regs_decode.txt` | B2 mark_tg_reg 4 项 |
| `wp12i_b3_decode.txt` | B3 指令级解码（create/SNPMODE/release） |
| `wp12i_b5_stock_identity.txt` | B5 stock 模块逐字节对照 |
| `wp12i_build1_module.log` / `wp12i_build2_builtin_relink.log` | 构建日志（模块 / 受控重链） |
| `wp12i_build_all.log` / `wp12i_verify.txt` | 17 模块构建与 verify |
| `wp12i_modules_prewave.txt` / `wp12i_modules_wp140.txt` | 17 模块波前/波后哈希（相同） |
| `wp12i_ppp_generic.c.pristine` / `.modified` / `wp12i_t2a_body.diff` | 源码前后件与 diff |
| `wp12i_patch_initrd.py` / `.txt`；`wp12i_verify_initrd.py` / `.txt` | initrd 编辑与校验 |
| `initrd-wp12i-manifest.json`；`wp12i_members_{src,dst}.txt`；`wp12i_member_diff.txt` | manifest 与逐条 diff |
| `wp12i_its.diff`；`wp12i_mkimage_l.txt`；`wp12i_dumpimage_l.txt` | ITS/FIT 身份 |
| `wp12i_fit_member_hashes.txt`；`wp12i_fit_compare_wp12h.txt` | FIT 成员哈希与 wp12h 对比 |
| `wp12i_layout_check.py` / `.txt` | 布局与余量 |
| `wp12i_tftp_snapshot.sh`；`wp12i_tftp_{before,after}_raw.txt`；`wp12i_tftp_protect_check.py`；`wp12i_tftp_protection.txt` | tftp 保护 |
| `wp12i_w_manifest_check.txt`；`wp12h_source_manifest_server.txt` | `$W` 197 源文件 manifest |

## 12. Windows 镜像（R-08）

- `$W` 规范源 manifest：197 文件，
  `28112d85ba5c9535908031a2d80557c7b39d3e1b332b94253832576675ccde97`；
  构建前后各执行一次 `sha256sum -c`，均 197/197 OK（0 missing / 0 mismatch）。
- 本波 `$W` 源代码零改动（只消费内核树与模块构建产物），**无需镜像同步**；
  Windows 镜像保持 wp12h 同步状态即与服务器一致。

## 13. 自检（self-check）

- [x] 未上板；无板卡 CLI/串口/继电器/网络操作。
- [x] 未 git commit/push（R-09）；未写 `/srv/tftp` 除新增 `wp12i.itb`；503 既有文件逐文件不变。
- [x] T2a 严格按 REA §6.2/证据 09；T2b/T2c/T2d/T1 未实施。
- [x] 内核构建独占；`BUILD_RC=0`；B1–B5 全 PASS；`Module.symvers` 逐字节不变。
- [x] 17 模块 17/17 逐字节一致；`$W` 源码零改动。
- [x] initrd 恰 2 条 payload 变化、1,565 entries、元数据保留、295 vendor + 2 tc 不变。
- [x] FIT 6 对区间无重叠；FIT-end→fdt 余量 2,709,313 B > 1.5 MiB；DTB 未动。
- [x] 所有哈希由服务器端脚本重算；`SHA256SUMS.wp12i_build` 生成后 `sha256sum -c` 自校验。
- [x] Boot #19 执行单（§9）含 FAIL-LOUD 探针、双阶段、判定规则与抽检/卫生门。
