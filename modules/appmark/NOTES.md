# appmark.ko 恢复说明（W-G02）

## 1. 官方二进制与证据

- 官方模块：`misc/appmark.ko`，RouterOS 7.26beta7 rootfs
  （`/lib/modules/5.6.3/misc/appmark.ko`），
  sha256 `48d2c31266ed9e44577e5fcb34f08bfd04d350e0bd1d2ec2435de643580a8ae4`，
  vermagic `5.6.3 SMP mod_unload aarch64`，GPL，作者 Mikrotik。
- 官方内核同源证据：`Image726.elf`（7.26beta7，`Linux version 5.6.3`）。
  - ksymtab/符号表：`appmark_destroy_conntrack` 为内核导出的 BSS 函数指针
    （Image726.elf 0xbd0cf8，见 `official_kernel_symtab.txt`）。
  - 官方 `destroy_conntrack`（镜像地址 0x662e00）在入口依次调用
    connlimit / appmark / trafflow 三个导出钩子
    （`official_destroy_conntrack_xref.txt`，instruction-level cross-check；
    REA 反编译/指令视图因 Ghidra 未在该地址建函数，已用
    `REA_GHIDRA_SEED_FILE` 重新播种，见正式报告 §REA）。
  - 官方 GPL 内核补丁 `/home/free/ros-work/linux-5.6.3.patch`（只读引用）
    给出厂商 `nf_conn_counter` 布局与 connlimit 钩子的同构写法：
    `packets, bytes, fp_packets, fp_bytes, bytes_prev_second,
    bytes_this_second, second_end_jiffies`（0x30 字节/方向）。
- 用户态调用点（官方 32 位 ARM 二进制，REA 语料）：
  apptraffic `0x16c44`（stats）、`0x15c6c`（reset）、`0x15cbc`（rule count）、
  `0x17f08`（rule add）、`0x16764`（rule del）；resolver `0x26f64`
  （addr add）、`0x1f590`（addr del）；lcdstat `0x1fb20`（rule count）。

## 2. ABI（与 `appmark_uapi.h` 一致）

| cmd | 编码 | 参数 | 语义 |
|---|---|---|---|
| RESET | 0x7806 | 无 | 清零所有 app 计数节点 + 全局两个 u64 |
| RULE_COUNT | 0x80047801 | `u32 *` | proto/port 规则条数 |
| RULE_ADD | 0x400c7802 | 12B `{u32 id; u32 port; u32 proto}` | 加规则（port/proto 取低 16/8 位） |
| RULE_DEL | 0x400c7803 | 12B 同上 | 删规则 |
| ROW_COUNT | 0x80047804 | `u32 *` | 统计行数 = 1 + app id 节点数 |
| STATS | 0xc0087805 | 8B `{u32 ubuf; u32 size}` | 输出 size/20 行，每行 20B `{u32 id; u64 bytes[2]}` |
| ADDR_ADD | 0x40147807 | 20B `{u32 id; u8 addr[16]}` | 地址→app id；同址异 id 覆盖 |
| ADDR_DEL | 0x40147808 | 20B 同上 | 删除地址条目 |

- xt match：name `appmark`，revision 1，matchsize 12，
  `struct appmark_mtinfo { u32 id; u32 mask; u8 invert; }`，
  hooks=0/proto=0/family=NFPROTO_UNSPEC；id 与 `(ct->mark & mask)` 比较，
  掩码结果等于 `0x7fff0000` 时归一化为 0。
- 设备：miscdevice `appmark`，`MISC_DYNAMIC_MINOR`，
  `unlocked_ioctl = compat_ioctl = appmark_ioctl`。
- 应用 id 存于 nf_conntrack mark：bit31=源地址命中标志，bit30..16=app id
  （0x7fff=未知），bit15..0 原样保留。
- 规则优先级：源地址 > 目的地址 > (dst proto, dst port) > 未知。
- 统计：conntrack 销毁钩子把两方向 `bytes + fp_bytes` 累加到
  app id 节点（或未知时累加到全局）；STATS 再叠加当前活 conntrack 的计数。

## 3. 6.18.60 适配偏差（均已在正式报告登记）

- D1：6.18 `struct nf_conn_counter` 只有 `packets/bytes`；厂商 `fp_bytes`
  （快路径字节）无对应，按 0 处理。用户态 ABI 不变。
- D2：遍历 `nf_conntrack_hash` 按 6.18 规则加 `rcu_read_lock()`；
  地址表查询用 RCU 读侧（官方用 BH 关闭）。
- D3：STATS 缓冲用 `kzalloc`（官方 kmalloc 会泄露未写行）；`size < 20`
  返回 `-EINVAL`（官方会 `size/20 - 1` 下溢）。
- D4：mark 读写用 `READ_ONCE/WRITE_ONCE`；计数累加改用模块自旋锁
  （官方为 lockless atomic64）。
- D5：销毁钩子在 6.18 `nf_ct_destroy()` 中调用（官方在
  destroy_conntrack 入口）；tuple/扩展区此时仍有效。
- 复制失败返回 `-EINVAL`（官方为 -22，而非 -EFAULT），地址增删失败打印
  官方原文 `add_address_entry/remove_address_entry: can't copy address_info`。
- 模块元数据：内核 `CONFIG_MODULE_STRIPPED=y` 会剥离
  description/author（modpost 提示 missing MODULE_DESCRIPTION 属该配置
  的必然结果，不影响行为）。

## 4. 内核钩子

`appmark_kernel_hook.patch`（44 行）：
- `include/linux/ros_fastpath.h`：声明 `appmark_destroy_conntrack`。
- `net/netfilter/nf_conntrack_core.c`：定义并 `EXPORT_SYMBOL_GPL`，
  在 `nf_ct_destroy()` 中于 trafflow 钩子之前调用（官方次序
  connlimit→appmark→trafflow）。

## 5. 构建

- `KDIR=work/kernel149/build149`，`ARCH=arm64`，
  `CROSS_COMPILE=aarch64-openwrt-linux-musl-`。
- 未打补丁的 build149 上 modpost 会报
  `"appmark_destroy_conntrack" undefined!`（预期；W-INTEG 内核合入补丁后
  消失）；用 `KBUILD_MODPOST_WARN=1` 产出 .ko。
- 在打了补丁的 scratch 内核 `build149g02`（vmlinux.symvers）上构建
  rc=0、无 undefined，且 .ko 字节一致（sha256 相同）。
- Module.symvers 卫生：构建前备份、构建后恢复，build149 的
  `Module.symvers` sha256 保持 `b2d2f7c8…` 0-diff。

## 6. QEMU 冒烟（S-5，未见真机）

见 `…/gap_fix_20261210_work/G02/qemu/smoke_session_final.txt` 与
`console-g02.log`：模块 0 未知符号装载、`/dev/appmark` 出现、
`/proc/net/ip_tables_matches` 含 appmark、8 个 ioctl 全部往返、
dst 地址/端口规则/未知三条 match 路径得到 appid 7/9/0x7fff 且 match=1、
活连接与 GC 后（销毁钩子）统计均正确、卸载干净、无 oops。
板级与官方 userspace 联调留待 W-INTEG。
