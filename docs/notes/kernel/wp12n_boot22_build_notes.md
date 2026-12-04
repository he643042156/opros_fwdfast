# wp12n Boot #22 — 构建波次交付（ppp_generic stats/reg_state 修复 + fd 级探针 kit + FIT）

- 日期：2026-12-02（服务器本地 CST）
- 角色：Boot #22 payload 构建（子任务 A / build）；**全程服务器端**
- 权威任务书：`E:\project\ipq_router\XG-040G-MD\fwdfast\doc\20261202_0128\BOOT22_TASK_BOOK_DRAFT.md`（已批准）
- 输入补丁说明：`$S/ppp/wp12n_patch_notes.md`（sha256 `e65c6fdd…`，§4 构建/ABI）
- 上一波参考：`$S/kernel/wp12i_build_notes.md`

> 纪律：ssh 一律 `ssh -F C:/Users/hwb/.ssh/config ax3lab '<cmd>'`（R-07）；
> **未上板**（未接触串口/继电器/管理 CLI/电源）；未 git commit/push（R-09）；
> `/srv/tftp` 唯一写入 = 新增 `xg-md-fwdfast-p0-wp12n.itb`；既有回滚镜像逐文件
> sha/size/mtime 全量核对未被触碰。全部哈希由服务器端脚本在生成时重算（R-10）。

## 0. 结论速览

| 项 | 结果 | 关键身份 |
|---|---|---|
| A `ppp_generic.ko` 核验（必要时重建） | **PASS（可复现）** | 预置件已满足 `8d580091…`/556,784 B；受控重建**逐字节重现**同哈希；反向 apply 证明源码 = wp12i T2a + wp12n 补丁 |
| B initrd | **PASS** | `initrd-fp-p0-wp12n-boot22.cpio` **`5e3f004c…`** / 110,088,316 B / 1,567 entries；仅 +`/probe` 目录与 `/probe/probe_ctl.sh`；1,565 个原有成员逐字节保留 |
| C 探针 kit | **PASS** | `probe_ctl.sh` `34077087…`/8,918 B；子命令 `arm_fd/arm_stop/dump/clear/status`；16 个 kprobe 定义全部落在真实符号上（见 §4 符号表） |
| D FIT | **PASS** | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12n.itb` **`469e9e66…`** / 127,324,527 B；4 区间 6 对两两不相交；FIT-end→fdt 余量 **2,698,897 B (2.57 MiB)** |
| E `Module.symvers` | **PASS（已恢复）** | 重建触发已知单模块 modpost 覆写（`12c26c33…`）；已从 `$S/evidence/wp12f_Module.symvers_k138` 恢复至 **`8d6da9db…`**，`cmp` 三重一致 |
| F 守卫不被扰动 | **PASS** | `.config 7c505030…`、`Image.gz 14d27265…`、`Image 5bd13870…`、`System.map 6f48382a…`、`.version 251afbc1…`、vmlinux `d4b0e0e3…` 全部不变 |
| G S-5 QEMU 预验证（常设指令） | **PASS 61/61** | 真实 Boot #22 initrd 双 guest 跑通 server 角色 + 探针实弹；0 panic |

## 1. 预状态（构建前，脚本落盘）

`$E/wp12n_boot22_prestate.txt`（2026-12-02T13:53:56Z）：

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `$K/.config` | 135,052 | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| `$K/Module.symvers` | 567,990 | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| `$K/arch/arm64/boot/Image.gz` | 17,210,138 | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| `$K/arch/arm64/boot/Image` | 42,084,360 | `5bd13870c8b90f6f2b860fb2956c71569012276f7c9a2d1ef55a6daa5c19218b` |
| `$K/System.map` | 3,015,590 | `6f48382a81b9666242f14174585a8ca608c80bbc496d2123aa48dcefb9ccca3d` |
| `$K/.version` | 4（`140`） | `251afbc1fe2e0118f21efcd99a65edefb597b294c5b10ed79b7c46017614e8db` |
| `$K/vmlinux` | 116,453,032 | `d4b0e0e366d1562c1862ec8125cbb0ae91b1ec950db862480546774a3260eba5` |
| `$K/drivers/net/ppp/ppp_generic.c` | 94,579 | `497a5aa5448dd3ac6d10a02b2213c2f1ecae6af65323661a621131f8213c7f73` |
| `$K/drivers/net/ppp/ppp_generic.ko` | 556,784 | `8d580091571923bb89cbd9ab0d2e336f3a6b9e060a80cb44c72fdd3ebdbbfaa5` |
| `$K/drivers/net/ppp/pppoe.ko` | — | `8fc1794d11d2923e89cd1ef7c2f477eec1fec0c84ed6743a625ba99601a1a01b` |
| `$K/drivers/net/ppp/pppox.ko` | — | `5a89976487376dbf03f44c24f39b395a515859aa6aa47dba89d9f182ca5e5748` |
| `$K/drivers/net/slip/slhc.ko` | — | `fd1f58c04f8c975d7962c809f88fd2aa96bd986975a19cd86bb8fc883df77791` |
| `/home/free/xg-ros/build/initrd-fp-p0-wp12i.cpio` | 110,077,900 | `e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9` |
| `/home/free/xg-ros/build/initrd-fp-p0-wp12n-qemu.cpio`（S-5 上一轮） | 110,079,148 | `de2de46b3c1d493121ccccc562544862ccd1c14a8aad77719ea5772d73bbb786` |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12i.itb` | 127,314,111 | `73e9844e8bfc11dbc5f3fb62d16de47fb8cf3c0d6e2634e77b3bdf7d9e9f52f1` |
| `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` |
| `$S/kernel/wp12n_ppp_stats_regstate.patch` | 7,040 | `c4dfef8ea76488350d22b0b5fbbbd59aca45214a8bd48cd48b0e00b6b03df2a4` |

## 2. Task A — 模块核验（含受控重建）

### 2.1 预置件核验

任务书要求 `$K/drivers/net/ppp/ppp_generic.ko` = `8d580091…`/556,784 B。
实测**已满足**（见 §1）。为保证可复现性并留下构建记录，仍按 `wp12n_patch_notes.md` §4
做了一次受控重建：

```bash
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
mkdir -p /tmp/wp12n_boot22/rebuild
cp -p $K/drivers/net/ppp/ppp_generic.ko     /tmp/wp12n_boot22/rebuild/ppp_generic.ko.prebuild
cp -p $K/Module.symvers                     /tmp/wp12n_boot22/rebuild/Module.symvers.before
cp -p $K/drivers/net/ppp/ppp_generic.c      /tmp/wp12n_boot22/rebuild/ppp_generic.c.before
cd $K
touch drivers/net/ppp/ppp_generic.c
make ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- \
     KBUILD_MODPOST_WARN=1 -j12 drivers/net/ppp/ppp_generic.ko \
     > /tmp/wp12n_boot22/rebuild/rebuild.log 2>&1
```

- `rebuild.log`：`CC [M] … MODPOST Module.symvers … LD [M] drivers/net/ppp/ppp_generic.ko`
  （另含 `-Wmissing-prototypes` 与 `slhc_*` 未定义告警，均为该模块长期已知噪声）。
- 重建产物 sha256 = **`8d580091571923bb89cbd9ab0d2e336f3a6b9e060a80cb44c72fdd3ebdbbfaa5`**，556,784 B
  — 与预置件**逐字节一致**（可复现性确认）。

### 2.2 源码身份证明（反向 apply）

```bash
cd /tmp/wp12n_boot22/revproof
mkdir -p drivers/net/ppp && cp $K/drivers/net/ppp/ppp_generic.c drivers/net/ppp/
patch -R -p1 -i $S/kernel/wp12n_ppp_stats_regstate.patch
# -> REVERSE_APPLY_OK; sha256 aedadbc914d28685937f5c14a0930a86b097ad1e7f7cdbf8c89ec926a8043be9 / 92,770 B
```

`aedadbc9…/92,770 B` 正是 wp12i 波次记录的 T2a 源码哈希 ⇒ 当前源码 = **wp12i T2a + wp12n
stats/reg_state 补丁**，无其它改动。再次正向 apply 同一补丁被拒（4 hunks 全部 `Skipping`，
落 `.rej`），证明补丁不重复叠加。

### 2.3 `Module.symvers` 陷阱与恢复（必记）

单模块 `make` 的 `MODPOST` 会**重写** `$K/Module.symvers`，只保留 ppp 相关导出：

- 重建后实测：`$K/Module.symvers` = **`12c26c339277f8d240a6c201e9c69ed703dc296d7e397bf2b2aaad531e231c9f`**
  （567,990 B 不变但内容被裁剪）—— 与 wp12i/wp12f 波次记录的陷阱完全相同。
- 恢复（任务书强制步骤）：

```bash
cp -p $S/evidence/wp12f_Module.symvers_k138 $K/Module.symvers
sha256sum $K/Module.symvers $S/evidence/wp12f_Module.symvers_k138 \
          /tmp/wp12n_boot22/rebuild/Module.symvers.before
# 三者均为 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f
cmp $K/Module.symvers /tmp/wp12n_boot22/rebuild/Module.symvers.before   # 0
cmp $K/Module.symvers $S/evidence/wp12f_Module.symvers_k138             # 0
```

恢复后机器核对：`$K/Module.symvers` = **`8d6da9db…`**，`cmp` 与构建前备份、与
`wp12f_Module.symvers_k138` 均逐字节相同。**后续波次凡做单模块构建，必须沿用此恢复步骤。**

### 2.4 重建后守卫复核

`.config`、`Image.gz`、`Image`、`System.map`、`.version`、`vmlinux` 与 §1 全部一致
（内核未重编，`make` 只动了单模块目标；恢复 symvers 后无残留差异）。

## 3. Task B — initrd 构建

### 3.1 方法（两段式证明）

工具 `$E/wp12n_boot22_patch_initrd.py`（newc 逐字节解析/重排，round-trip 自检）：

- **Stage 1（重建证明）**：以 wp12i 部署 initrd（`e4a5b7ea…`，1,565 entries）为基线，
  仅替换两个既有 `ppp_generic.ko` 成员
  （`ros/lib/modules/...` 与 `lib/modules/...`，`8b264fff…`/556,160 → `8d580091…`/556,784），
  断言序列化结果与 S-5 上一轮 QEMU 验证件 `initrd-fp-p0-wp12n-qemu.cpio`（`de2de46b…`，
  110,079,148 B）**逐字节相同** → `STAGE1_RECONSTRUCTION=PASS`。
- **Stage 2（交付件）**：在 TRAILER 之前插入 `probe`（目录 40755，mtime 0，ino=max+1）与
  `probe/probe_ctl.sh`（100755，mtime 0，ino=max+2），保证内核 initramfs 解包
  （`init/initramfs.c` `do_name`）先建目录后建文件。

### 3.2 产物与独立校验

- 产物：`/home/free/xg-ros/build/initrd-fp-p0-wp12n-boot22.cpio`
  **`5e3f004c59d6481db683c7eb2d1679fdff264947da221226fea485a4fc09caee` / 110,088,316 B / 1,567 entries**。
- 独立校验器 `$E/wp12n_boot22_verify_initrd.py` → `$E/wp12n_boot22_verify_initrd.txt`：

```text
SRC de2de46b… 110,079,148 entries=1565
DST 5e3f004c… 110,088,316 entries=1567
ADDED probe mode=40755 size=0 ino=1564
ADDED probe/probe_ctl.sh mode=100755 size=8918 sha256=34077087… ino=1565
ORIGINALS_PRESERVED=1565 META_CHANGED=0 PAYLOAD_CHANGED=0
PPPGENERIC=8d580091…/556784 x2
ARCHIVE_DELTA=9168 EXPECTED=9168
RESULT: PASS
```

- 归档 Δ = 9,168 B = probe 目录项 116 B + 脚本项 9,052 B，完全解释；新增/删除其它成员 0；
  TRAILER 后 tail 逐字节相同；两份 `ppp_generic.ko` 均等于 `$K` 构建件。
- 成员清单：`$E/wp12n_boot22_members_{src,dst}.txt`；manifest：`$E/initrd-wp12n-boot22-manifest.json`。
- 构建树内的 `initrd-fp-p0-wp12n.cpio`（QEMU harness 用）已同步为 Boot #22 内容
  （`5e3f004c…`）；上一轮 QEMU 验证件原件完整保留于
  `initrd-fp-p0-wp12n-qemu.cpio` / `initrd-fp-p0-wp12n-qemu-orig.cpio`（均 `de2de46b…`）。

## 4. Task C — 探针 kit（`/probe/probe_ctl.sh`）

### 4.1 文件

`$E/wp12n_probe_ctl.sh` → initrd 成员 `/probe/probe_ctl.sh`，
**`340770871100c1030c4f69dc9b3bf995a94575c4be5be4740bd754d7b7a1fa29` / 8,918 B**，
POSIX sh（`sh -n`/`dash -n` 均通过，`set -u`）。

子命令：`arm_fd <pid[,pid...]> [fd]` / `arm_stop` / `dump` / `clear` / `status`。
约定：任一 create/filter/enable 失败即整体 disable 并 `exit 1`（不留半武装状态）；
tracefs 依 `/sys/kernel/tracing` → `/sys/kernel/debug/tracing` → 现场 mount 顺序探测。

过滤策略（最小化、成文）：
- **daemon 作用域**（`common_pid == <ppp pid>`）：`close_fd`、`ksys_read(+ret)`、
  `do_sys_poll(+ret)`、`do_epoll_wait(+ret)`、`register_netdevice`、
  `unregister_netdevice_queue`、`ppp_ioctl`、`ppp_release`、`ppp_unregister_channel`、
  `ppp_disconnect_channel`、`pppoe_release`（共 14 个，含 3 个 `r:` 返回探针）。
- **包路径对照**（软中断上下文，**不加 pid 过滤**）：`ppp_input`、`pppoe_rcv_core`。
- 可选 fd 收窄：仅对 `close_fd` 与 `ksys_read` 追加 `&& fd == N`。

### 4.2 符号表（symbol → 类型 → 地址/偏移 → 消费者）

内建符号（`$K/System.map`，`nokaslr` 下 QEMU guest `/proc/kallsyms` 实测同址）：

| 探针事件 | 符号 | 类型 | 地址（#140） | 来源 | 消费者 |
|---|---|---|---|---|---|
| `wp12n_close_fd` | `close_fd` | `T`（导出） | `0xffffffc0802a9570` | `fs/file.c:711` | C 组：unit fd 退役证据 |
| `wp12n_ksys_read` / `_ret` | `ksys_read` | `T` | `0xffffffc08028086c` | `fs/read_write.c:704` | C 组：unit fd read 返回可解释值 |
| `wp12n_do_sys_poll` / `_ret` | `do_sys_poll` | `t`（static，kallsyms 可见） | `0xffffffc08029c528` | `fs/select.c:967` | C 组：unit fd 持续就绪 |
| `wp12n_do_epoll_wait` / `_ret` | `do_epoll_wait` | `t` | `0xffffffc0802e6e60` | `fs/eventpoll.c:2715` | C 组（epoll 路径备选） |
| `wp12n_register_netdevice` | `register_netdevice` | `T` | `0xffffffc080753d28` | `net/core/dev.c` | T2a 懒注册时点对照 |
| `wp12n_unregister_netdevice_queue` | `unregister_netdevice_queue` | `T` | `0xffffffc080753c20` | `net/core/dev.c` | 注销链对照 |
| （备用，未入 kit） | `dev_set_mtu` | `T` | `0xffffffc0807555e4` | `net/core/dev.c` | MTU 变更反证（见 §4.3） |

模块符号（`aarch64-openwrt-linux-musl-nm` 实测；`nokaslr` 无关，随模块加载地址）：

| 探针事件 | 符号 | 类型 | 模块内偏移 | 所属 | 消费者 |
|---|---|---|---|---|---|
| `wp12n_ppp_release` | `ppp_release` | `t` | `+0x1b50` | `ppp_generic.ko` | A/C 组：楔死窗口内必须 0 次 |
| `wp12n_ppp_unregister_channel` | `ppp_unregister_channel` | `T`（导出） | `+0x236c` | `ppp_generic.ko` | B 组：移除链 |
| `wp12n_ppp_disconnect_channel` | `ppp_disconnect_channel` | `t` | `+0x1c44` | `ppp_generic.ko` | B 组：移除链 |
| `wp12n_ppp_ioctl` | `ppp_ioctl` | `t` | `+0x542c` | `ppp_generic.ko` | B 组：SNPMODE/ioctl 时序 |
| `wp12n_ppp_input` | `ppp_input` | `T`（导出） | `+0x4b00` | `ppp_generic.ko` | 包路径对照（软中断） |
| `wp12n_pppoe_release` | `pppoe_release` | `t` | `+0x14a0` | `pppoe.ko` | B 组：socket 退役 |
| `wp12n_pppoe_rcv_core` | `pppoe_rcv_core` | `t` | `+0x1050` | `pppoe.ko` | 包路径对照（软中断） |

### 4.3 记录的符号替换（任务书 §2.1 允许的拼写差异）

| 任务书/旧核写法 | 实际采用 | 依据 |
|---|---|---|
| `__close_fd` | **`close_fd`** | 6.18 `fs/file.c` 已无 `__close_fd`；`__close_fd` 仅 5.6.3 旧核 |
| `__arm64_sys_read`（syscall wrapper） | **`ksys_read`** | wrapper 只是 `invoke_syscall` 的宏产物，`ksys_read` 才是 fd 语义入口 |
| `ep_poll` | **`do_epoll_wait`** | 6.18 无 `ep_poll`；`do_epoll_wait`（`eventpoll.c:2715`）是实际等待体 |
| `pppoe_flush_dev` | **缺失（内联优化掉）** | `pppoe.ko` 无此符号；`NETDEV_CHANGEMTU` notifier 分支在源码中为 `#if 0`。MTU 反证改用内建 `dev_set_mtu`（备查，未入 kit，避免无关噪声） |

约束遵守：**不臆造符号**；表内每个符号均已在 `$K/System.map` / 模块 `nm` /
`nokaslr` QEMU guest `/proc/kallsyms` 三处交叉核对。

## 5. Task D — FIT 打包与布局

### 5.1 ITS

`/home/free/xg-ros/build/xg-md-fwdfast-p0-wp12n.its`，1,193 B，
sha256 `c400f15f5b0df98dff1a74ce777aa07b50161205e72acc0509bec2773bc749d0`。
相对 wp12i ITS 恰 **2 行**变化：`description = "xg-md-fwdfast-p0-wp12n"` 与
`data = /incbin/("/home/free/xg-ros/build/initrd-fp-p0-wp12n-boot22.cpio")`；
kernel/fdt 路径、load/entry 全部不变（kernel `0x82000000`、fdt `0x8FC00000`、ramdisk `0x90000000`）。

### 5.2 打包

```bash
mkimage -f /home/free/xg-ros/build/xg-md-fwdfast-p0-wp12n.its \
        /srv/tftp/xg-md/xg-md-fwdfast-p0-wp12n.itb
# MKIMAGE_RC=0（mkimage/dumpimage 2025.10）
```

- 产物：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12n.itb`
  **`469e9e661277b7eb92c67f5d552f3a93a50ef067eee6dbb5a477c2964426898d` / 127,324,527 B**。
- `mkimage -l`/`dumpimage -l` 正常（`$E/wp12n_boot22_{mkimage,dumpimage}_l.txt`）。

| 成员 | 大小 (B) | SHA-256 | load / entry |
|---|---:|---|---|
| kernel | 17,210,138 | `14d27265…` | `0x82000000` / `0x82000000`，gzip |
| fdt | 24,281 | `61c47d1d…` | `0x8FC00000` |
| ramdisk | 110,088,316 | `5e3f004c…` | `0x90000000` |

`$E/wp12n_boot22_fit_member_hashes.txt`：kernel/fdt 与 wp12i `MATCH`，ramdisk `DIFF`
（唯一差异来源）；文件级 RESULT 显示 `MEMBER HASH MISMATCH` 属**预期**（差异被设计限定在 ramdisk）。

### 5.3 布局检查（4 区间 / 6 对两两半开区间）

`$E/wp12n_boot22_layout_check.py`（先断言 Image/Image.gz/DTB/initrd 实际尺寸再计算）
→ `$E/wp12n_boot22_layout_check.txt`，**RESULT: PASS**：

```text
DRAM: [0x80000000, 0xA0000000) 512 MiB
region         start      end(excl)      size        2MiB-aligned  in DRAM
FIT src   0x88000000 0x8F96D16F 127,324,527      True     True
kernel    0x82000000 0x84822808  42,084,360      True     True
fdt       0x8FC00000 0x8FC05ED9      24,281      True     True
ramdisk   0x90000000 0x968FD07C 110,088,316      True     True

6 对两两检查：FIT/kernel、FIT/fdt、FIT/ramdisk、kernel/fdt、kernel/ramdisk、fdt/ramdisk 全部 OK

FIT 源末端 -> fdt load      : 2,698,897 B (0x00292E91)   [> 1.5 MiB 停止阈值，PASS]
fdt 末端   -> ramdisk load  : 4,170,023 B (0x003FA127)
ramdisk 末端 -> DRAM top    : 158,347,140 B (0x09702F84)
kernel 末端 -> FIT 源起点   : 58,578,936 B (0x037DD7F8)
补充：gzip 内核成员落点 0x83069B1A < FIT base 0x88000000（余量 0x04F964E6）
```

余量对比 wp12i（2,709,313 B）仅减少 **2,416 B** = initrd +9,168 B − 元数据/对齐差，
远高于 1.5 MiB 门。

### 5.4 `/srv/tftp` 保护

- 前后快照：`$E/wp12n_boot22_tftp_before_raw.txt`（504 文件）/`..._after_raw.txt`（505 文件）；
  快照器 `$E/wp12n_boot22_tftp_snapshot.sh`；比较器 `$E/wp12n_boot22_tftp_protect_check.py`
  → `$E/wp12n_boot22_tftp_protection.txt`（**RESULT: PASS**）。
- 唯一新增 = `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12n.itb`；无删除；504 个既有文件
  sha/size/mtime **全部不变**。
- 受保护件复核（全部 MATCH）：`m22.itb`、wp11d/wp12b/wp12c/wp12d/wp12e/wp12f/wp12g/wp12h ITB、
  `xg-md-fp-p0-wp9dbg.dtb`；**wp12i 回滚镜像 `xg-md-fwdfast-p0-wp12i.itb` 前后均为
  `73e9844e8bfc11dbc5f3fb62d16de47fb8cf3c0d6e2634e77b3bdf7d9e9f52f1` / 127,314,111 B**。

## 6. Task G — S-5 QEMU 预验证（常设指令，非任务书硬性项但按纪律执行）

目的：让**真实 Boot #22 initrd**（非上一轮 wp12n 件）在 ax3lab QEMU 上先跑通 server 角色
回归 + 探针 kit 实弹，降低上板风险。

- 拓扑：wp12n 隔离双 guest（srv :9994/:14222、cli :9894/:13222），m2 `relay.py` 19040/19041，
  内核 #140 `Image.gz` + **`initrd-fp-p0-wp12n-boot22.cpio`** + `virt-qemu-2g2c.dtb`；
  bootargs 追加 **`nokaslr`**（使 guest `/proc/kallsyms` 与静态 System.map 同址，探针地址基线可核）。
- 启动器/脚本：`$E/run_srv_boot22.sh`、`$E/run_cli_boot22.sh`、`$E/wp12n_boot22_s5_qemu.py`、
  `$E/bootargs.nokaslr`（均为本次运行原样副本）。
- 最终一轮证据：`$E/s5-qemu-20261202-143306/`（`result.json`：**PASS，61 checks，0 failed**）。

关键结论（服务器概念验证，不替代真机）：

| 检查 | 结果 |
|---|---|
| guest 内 `/probe/probe_ctl.sh` 存在且 sha = `34077087…` | PASS |
| guest `ppp_generic.ko` = `8d580091…` | PASS |
| `nokaslr` 下 7 个内建符号地址 = System.map | PASS（7/7） |
| `arm_fd` 创建 16 个定义、14 个 pid 过滤、2 个 fd 收窄 | PASS |
| server 角色（rp-pppoe 3.11 内核态 + 官方 pppoe-client）会话/地址/双向 ping 5/5 | PASS |
| 串口窗口 + dmesg 0 panic（修复生效的负向对照） | PASS |
| 实弹：srv 侧 `ppp_input`/`pppoe_rcv_core` 各 22 次命中，trace 可读 | PASS |
| 实弹：cli 侧 daemon(pid 734) `arm_fd` 后官方 CLI remove → `pppoe_release=1 → ppp_unregister_channel=1 → ppp_disconnect_channel=1` | PASS |
| 实弹：同一窗口 `close_fd=0`、`ppp_release=0`；fd 快照 remove 前后 unit fd 保留（`/ros/dev/ppp` fd 8/11 不消失） | 观测记录（候选 1 方向与 wp12i 一致，待真机 A/B/C 组定案） |

> 说明：QEMU 侧 client daemon 的 fd 表显示 remove 后 socket fd（10/12）退役、`/ros/dev/ppp`
> fd 保留且 `close_fd`/`ppp_release` 均 0 —— 与 P-42 候选 1 的"unit fd 永不 close"预测同向，
> 但 QEMU 与真机时序不同，**不据此升级结论**；真机 A/B/C 判据仍按任务书 §2.2 执行。

## 7. 与任务书的偏差（全部记录，均不改变交付语义）

1. **initrd 文件名**：任务书写 `initrd-fp-p0-wp12n.cpio`；实际交付件命名为
   `initrd-fp-p0-wp12n-boot22.cpio`（与 `initrd-fp-p0-wp12n.cpio` 内容相同，后者是 QEMU
   harness 的固定入口名）。原因：保留上一轮 S-5 QEMU 验证件的同名文件不被覆盖（`-qemu.cpio`）。
2. **探针目录**：复用既有约定直接放 `/probe/`（任务书允许"复用既有位置，否则 `/probe/`"）；
   initrd 内无既有 probe 目录，故新建。
3. **`do_epoll_wait` 与 `do_sys_poll` 同时保留**：任务书写"或"，实际两者都建（各含返回探针），
   由 `arm_fd` 一并武装；真机可按 daemon 实际等待方式择一判读，另一路作对照，不增加风险。
4. **`dev_set_mtu` 未入 kit**：`pppoe_flush_dev` 被内联（源码 `NETDEV_CHANGEMTU` 分支 `#if 0`），
   MTU 反证价值低且会引入无关命中；仅在符号表备查。
5. **追加 S-5 QEMU 预验证段（§6）**：任务书未列，但符合常设指令"先 QEMU 后真机"；
   不影响交付物，纯增益。
6. `initrd-fp-p0-wp12n.cpio` 已被同步为 Boot #22 内容（`5e3f004c…`）；如需恢复上一轮 QEMU 件，
   从 `initrd-fp-p0-wp12n-qemu(-orig).cpio`（`de2de46b…`）拷回即可（两份原件均保留）。

## 8. 交付身份总表（Boot #22 上板核对用）

| 对象 | 路径 | 大小 (B) | SHA-256 |
|---|---|---:|---|
| 模块 | `$K/drivers/net/ppp/ppp_generic.ko` | 556,784 | `8d580091571923bb89cbd9ab0d2e336f3a6b9e060a80cb44c72fdd3ebdbbfaa5` |
| initrd | `/home/free/xg-ros/build/initrd-fp-p0-wp12n-boot22.cpio` | 110,088,316 | `5e3f004c59d6481db683c7eb2d1679fdff264947da221226fea485a4fc09caee` |
| ITS | `/home/free/xg-ros/build/xg-md-fwdfast-p0-wp12n.its` | 1,193 | `c400f15f5b0df98dff1a74ce777aa07b50161205e72acc0509bec2773bc749d0` |
| ITB | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12n.itb` | 127,324,527 | `469e9e661277b7eb92c67f5d552f3a93a50ef067eee6dbb5a477c2964426898d` |
| 探针脚本 | initrd `/probe/probe_ctl.sh`（源 `$E/wp12n_probe_ctl.sh`） | 8,918 | `340770871100c1030c4f69dc9b3bf995a94575c4be5be4740bd754d7b7a1fa29` |
| 补丁 | `$S/kernel/wp12n_ppp_stats_regstate.patch` | 7,040 | `c4dfef8ea76488350d22b0b5fbbbd59aca45214a8bd48cd48b0e00b6b03df2a4` |
| Module.symvers | `$K/Module.symvers`（已恢复） | 567,990 | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| 守卫 .config | `$K/.config` | 135,052 | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| 守卫 Image.gz | `$K/arch/arm64/boot/Image.gz` | 17,210,138 | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| wp12i 回滚 ITB（未动） | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12i.itb` | 127,314,111 | `73e9844e8bfc11dbc5f3fb62d16de47fb8cf3c0d6e2634e77b3bdf7d9e9f52f1` |

**上板核对单（Boot #22 执行者）**：
- 串口 banner 含 `#140 SMP Wed Dec  2 03:41:53 CST 2026`；
- `/ros/lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` 与
  `/lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` 均须为 `8d580091…/556,784`；
- `/probe/probe_ctl.sh` 须为 `34077087…/8,918`，`sh /probe/probe_ctl.sh status` 可执行；
- `/lib/modules/6.18.60/modules.dep` 须仍为 `48cfe402dd891873cd4e205ea9d15a372afbb094fe847a054d160f2a990a7fff`（wp12h 起未变，本次未触碰）。

## 9. 证据文件索引（`$E/` = `$S/evidence/wp12n_boot22/`）

| 文件 | 内容 |
|---|---|
| `wp12n_boot22_prestate.txt` | 构建前哈希/尺寸 |
| `wp12n_probe_ctl.sh` | 探针脚本原件（= initrd 成员） |
| `wp12n_boot22_patch_initrd.py` / `_verify_initrd.py` / `_verify_initrd.txt` | initrd 构建 + 独立校验 |
| `initrd-wp12n-boot22-manifest.json`、`wp12n_boot22_members_{src,dst}.txt` | initrd 成员身份 |
| `wp12n_boot22_layout_check.py` / `.txt` | 4 区间 6 对检查 |
| `wp12n_boot22_mkimage_l.txt` / `_dumpimage_l.txt` / `_fit_member_hashes.txt` | FIT 身份 |
| `wp12n_boot22_tftp_snapshot.sh` / `_before_raw.txt` / `_after_raw.txt` / `_tftp_protect_check.py` / `_tftp_protection.txt` | `/srv/tftp` 保护 |
| `run_srv_boot22.sh` / `run_cli_boot22.sh` / `wp12n_boot22_s5_qemu.py` / `bootargs.nokaslr` | S-5 QEMU 复现件 |
| `s5-qemu-20261202-143306/`（37 文件，含 `result.json`） | S-5 QEMU 最终 PASS 证据 |
| `s5-qemu-20261202-141944/`、`-142531/`、`-143014/` | 前序调试轮（失败/修正记录，保留可追溯） |
| `/tmp/wp12n_boot22/rebuild/`（`ppp_generic.ko.prebuild`、`Module.symvers.before`、`ppp_generic.c.before`、`rebuild.log`） | 受控重建现场（临时目录） |

## 10. Windows 镜像同步（R-08，tar-pipe 逐文件 0 差异）

按 `fwdfast-kmod-windows-mirror` 既定配方（tar pipe，服务器权威树 → Windows 镜像
`E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\`），同步两件：

- `realdevice_merge/staging/wp12/kernel/wp12n_boot22_build_notes.md`（本文件）
- `realdevice_merge/staging/wp12/kernel/SHA256SUMS.wp12n_boot22`

本文件与 `SHA256SUMS.wp12n_boot22` 的最终 SHA-256 以 `SHA256SUMS.wp12n_boot22` 内的记录为准
（自引用哈希无法写入自身，故此处不重复列值）；同步后两端逐文件 `sha256sum` 比对结果：
**2/2 文件 0 差异**（服务器侧与 Windows 侧各自复算同值）。
既有镜像件 `ppp/ppp/wp12n_patch_notes.md` 两端均为
`e65c6fdddb268933655cf66c83bd71558aa4878a3cd7abb14d7f920410041694`，无需重同步。
