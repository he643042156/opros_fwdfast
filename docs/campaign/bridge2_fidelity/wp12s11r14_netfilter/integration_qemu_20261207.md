# bridge2_netfilter 集成与 QEMU 全量验收（Wave 2-D3）

- 日期：2026-12-07
- 波次：W2-D3（canonical 集成 + QEMU 全矩阵；**无上板、无 git、无生产晋级**）
- 权威生产身份：**#147**（`Image.gz 1d9d8c86…`、`Module.symvers b2d2f7c8…`、`.config 3751ad06…`、`.version=147`）——本波未改动
- #149 状态：**scratch**（构建波已就绪；晋级由主 agent 另行裁定）
- 判定：**MATRIX-PARTIAL**

一句话结论：canonical `bridge2` 与 `bridge2_netfilter` 已按 #149 内核重建并登记；#149 全模块集 + 官方 7.26beta7 用户态在自有 QEMU 启动；`bridge2_netfilter` 的核心矩阵（sysctl/D-B、use-ip-firewall IPv4+IPv6、physdev 双向、netns、卸载/重载）全部 PASS。**ebtables 数据面 FAIL**：内核 ebtables `filter` 表 `nentries=0`，CLI 接受的规则从未进入内核，桥接帧不被过滤（属既有 ebtables 交付集/兼容层的规则编程缺口，不是本次模块构建缺陷）。**fake-rtable metrics 为 PARTIAL**：6.18 的 `br->metrics` 随桥 MTU 更新，实测可观测地不同于官方 5.6.3 固定 1500 的预期。

---

## 0. 结论速览

| 项 | 结果 | 关键哈希/证据 |
|---|---|---|
| canonical `bridge2.ko` 重建 | **PASS** | `adfb1157…` / 3,282,392 B；`Module.symvers 2362c43f…` 与 21 导出基线**逐字节相同** |
| canonical `bridge2_netfilter.ko` 重建 | **PASS** | `630e0878…` / 250,736 B；`depends: bridge2`；41/41 UND 可解析 |
| 交付集（W2-D1 manifest + 本波两件） | **就绪** | 全部哈希见 §2.4；bridge2 以本波重建件替换 W2-D1 快照 |
| ebtables canonical 构建政策 | **已裁定** | 源 = 内核树内 6.18 源（非模块树目录）；见 §2.3 |
| QEMU 本地 initrd | **已生成** | `e6f4d537…` / 116,594,256 B / 1,197 成员 |
| 矩阵 | **MATRIX-PARTIAL** | 表 15 行：13 PASS / 1 PARTIAL / 1 FAIL；`ebtables` FAIL、`fake-rtable-metrics` PARTIAL；明细 §5 |
| 回归 | **PASS** | L2 4/4、bridge CLI、mesh 装载/卸载 |
| 生产 #147 | **未动** | 四项哈希与构建前一致（§1） |
| 上板/relay/串口/TFTP/git | **零操作** | 仅自有 QEMU 实例与自有 scratch 端口/socket |

---

## 1. 基线与纪律

- 生产内核树 `$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev` 全程只读；收尾复核：
  - `arch/arm64/boot/Image.gz` = `1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5`（= #147）
  - `Module.symvers` = `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b`
  - `.config` = `3751ad06a53c52f20f7953f4f01ff6eab583a14e091d52a9a4b6ff4e4e5a76d1`
  - `.version` 内容 `147`，sha256 `5c862790…`
- #149 scratch 内核（W2-D1 产物，本波未重建内核）：
  - `Image.gz` `5402b2baef0a377be21e0d56fc92d52a3ca6ef359882dc9f3978b6ee91f651ea`
  - `Image` `86f50f84…`；`Module.symvers` `b2d2f7c8…`（与 #147 逐字节相同）
  - `.config` `0e24335f99e5b4e3c76962b1022ff535640b03cfb6aced24eb2f67d60090bc78`；相对 #147 仅两行：
    `+CONFIG_BRIDGE_NETFILTER=y`、`+CONFIG_NETFILTER_XT_MATCH_PHYSDEV=m`
  - Kconfig 放宽补丁 `2ac07b9b2aefb9a013b54508b19e6a0bbae5768fa1eba3d7291c10552d164485`（回滚 `patch -p1 -R`）
- 本波未触碰真板、relay、串口容器、`/srv/tftp`、板锁、他人 QEMU；无 git；官方 `work/rootfs/` 只读。
- 本波自有 scratch：`/home/free/xg-040g-md/fwdfast_rea/work/kernel149/w2d3/`（obj/、src/、buildlogs/、initrd/、qemu/、evidence/）。

---

## 2. Canonical 构建记录

### 2.1 bridge2（canonical，post-extension Makefile）

- 源：`$R/bridge2`（`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`）→ 字节复制到 `w2d3/src/bridge2`，45 个源文件逐文件哈希与 canonical 一致；`Makefile` = `4d49966b3276e3c7f06fafd8eb1c96484b5e2205ba8abcb1668d3405fa25d9ed`。
- 独立 objtree：`w2d3/obj`，`.config` 从 `build149/.config` 复制（`0e24335f…`），`Module.symvers` 从 `build149` 复制（`b2d2f7c8…`）；`olddefconfig modules_prepare` RC=0。
- 构建：`make -C linux-6.18.60-149-src O=w2d3/obj M=w2d3/src/bridge2 ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules`，RC=0；`br_nf_core.o` 由 canonical 条件链接行 `bridge2-$(subst m,y,$(CONFIG_BRIDGE_NETFILTER)) += br_nf_core.o` 在 `=y` 下链入。
- 产物：`bridge2.ko` **`adfb1157956619a243652c6b86defcb1350df6f64752d671ea48454200c177ba`**，3,282,392 B；`vermagic=6.18.60 SMP mod_unload aarch64`。
- 导出面：`Module.symvers` = **`2362c43febd211de2d1219e773a50b9f1a756b1334e5f329d7ff52deab7a29b6`**，与扩展前 21 导出基线**逐字节相同**；集合 diff 为空（21/21）。
- `nm` 复核：`br_netfilter_rtable_init`、`br_nf_core_init`、`br_nf_core_fini`、`fake_dst_ops` 均在件；`strings` 含 `nf_call_iptables/ip6tables/arptables`（官方 ABI 面）。
- 构建前后 `w2d3/obj/Module.symvers` 均 `b2d2f7c8…`（未被 modpost 改写）。
- 说明：本件与 W2-D1 快照 `a1234cfa…`、W2-D2 件 `20becd84…` 的 **.ko 文件哈希不同**（构建目录/条件链接实现差异），但 21 导出集合与 `Module.symvers` 完全相同；本波以本件为准。

### 2.2 bridge2_netfilter

- 源：canonical `$R/bridge2_netfilter` 字节复制；`br_netfilter_hooks.c` `826e3e2b…`、`br_netfilter_ipv6.c` `b751975b…`、`Makefile` `bea57483…`（与 W2-D2 报告一致）。
- 构建（同一 #149 objtree，`KBUILD_EXTRA_SYMBOLS=$(src)/../bridge2/Module.symvers`）：RC=0。
- 产物：`bridge2_netfilter.ko` **`630e08786e50e69a639143a5b7b01309332c21ef0e8c80d0144119a808d9417e`**，250,736 B；`name=bridge2_netfilter`、`vermagic=6.18.60 SMP mod_unload aarch64`、**`depends: bridge2`**。
- UND 解析：41 项（官方 37 + 6.18 helper 4）全部在 #149 内核 `Module.symvers` 或 bridge2 `Module.symvers` 命中，缺失 0：
  - 官方 4 项 6.18 换名：`register_net_sysctl_sz`、`_printk`、`kmemdup_noprof`、`sk_skb_reason_drop`；
  - 6.18 新增 helper：`dev_get_by_index_rcu`、`dst_release`、`nf_ip6_check_hbh_len`、`jiffies`；
  - 4 个 bridge2 导入：`br_handle_frame_finish`、`br_forward_finish`、`br_dev_queue_push_xmit`、`nf_br_ops`。
- 源码行为标记：`Bridge firewalling registered`、`admin_enable/admin_disable br_netfilter`、六个 `bridge-nf-*` 串齐全；`nm` 中 `br_nf_local_in` 计数 0（D-2 已删）。

### 2.3 ebtables 三件：canonical 构建政策（裁定）

**裁定：canonical 源为内核树内 6.18 源（`net/bridge/netfilter/`），不是独立模块树目录；构建方式为“树内源 + 命令行 CONFIG 覆盖”。**

证据链：
1. 交付集来源（Boot #49/#52 initrd）三件哈希：
   - `ebtables.ko` `c4c9044e5c854ce930b548dd1437a48c5ea784dd71a81fcb9a38f039197b6750`（325,920 B）
   - `ebtable_filter.ko` `a50ca017…`（46,680 B）
   - `ebtable_nat.ko` `b38defba…`（46,584 B）
   经解析 Boot #52 initrd（`mom_impl/ovpn_dataplane/stage/initrd-boot52-k147-ovpnfix-r13.cpio`，1,179 成员）与 Boot #49 initrd（`bridge2_ko/qemu/initrd-fp-p0-wp12s11r7-br2.cpio`），三件在 `ros/`、`ros/lib/modules/6.18.60/{kernel/,}net/bridge/netfilter/` 均为上述哈希。
2. 来源表（`$S/kernel/wp12g_build_notes.md` 第 322-324/359-361 行）明确：这三件来自 `$K/net/bridge/netfilter/*.ko`，即**内核树内构建产物**；不存在独立的 ebtables 模块源码目录（`$R` 下无 ebtables 目录；`staging/wp1-modules/net/bridge/netfilter/` 只是历史树内构建快照）。
3. #149 重建（W2-D1 manifest）仍用树内 `linux-6.18.60-149-src/net/bridge/netfilter`，以命令行覆盖 `CONFIG_BRIDGE_NF_EBTABLES_LEGACY=m CONFIG_BRIDGE_EBT_T_FILTER=m CONFIG_BRIDGE_EBT_T_NAT=m CONFIG_NF_CONNTRACK_BRIDGE=n` + `KCFLAGS=-DCONFIG_BRIDGE=1 …`，**不改 `.config`**；产物：
   - `ebtables.ko` `332834e5cddbca9022fdee34c7bba35d7ecb40b160a25bf4ee1d38adaf1afa2a`（327,352 B）
   - `ebtable_filter.ko` `719b5f83…`（47,768 B）
   - `ebtable_nat.ko` `1da822e6…`（47,664 B）
4. 结论：交付集与 #149 重建同源（树内 6.18 源），政策一致；W2-D1 的“命令行覆盖构建”即 canonical 方式。**本波沿用 W2-D1 manifest 三件**（任务允许），未改源、未重编；三件在 QEMU 均成功装载（`ebtables` 2 users）。

### 2.4 #149 交付集（W2-D1 manifest + 本波两件）

外部模块（12 件；bridge2 为本波 canonical 重建，其余取 W2-D1 manifest）：

| 模块 | 大小 (B) | sha256 |
|---|---:|---|
| packet_hook.ko | 1,309,512 | `10d7909bd17cda1fcb313991a52434121c80fc67341ef7b96e1f8aa86d184fd7` |
| phy_helper.ko | 744,856 | `0a2ba9f9ca834a7282ad030a89c15ffb679fc2c23e54f918fcd8789e5cce4a21` |
| switch.ko（switch_work_c6） | 549,736 | `eb1b254aabbe280f2038ec618b2f78c1faacd682a1da6af2d0fc0c9c3c63be2d` |
| **bridge2.ko（本波）** | **3,282,392** | **`adfb1157956619a243652c6b86defcb1350df6f64752d671ea48454200c177ba`** |
| en7581_fp.ko（en7581_fp_work_lag） | 1,360,416 | `5718d9c4432f1ab9d2e3738d346962ea751f24326173ec2b5592de0d95a52091` |
| xt_misc.ko | 147,168 | `d19049e7d84176912608fad9d9fb7ca5b76f56681e6de15aee1419e01c5646ff` |
| cls_linear.ko | 132,688 | `36a69be9c70e4fc69c1fad305870589290834735724fbb36846398097b93b2e1` |
| cls_fw.ko | 117,696 | `1c089aba74e93b971966364a6d9ebb55196ec8d307c18da34000820e4aa1bba8` |
| imq.ko | 104,304 | `033a58c3d7b473f98373b46b9f50dd1b8daac68cd470099f258800e95d7a3b60` |
| mesh.ko | 321,248 | `10eb30b5501b28f4aa3dcc56909b4f141bfbef83b45235f128f58ebc0f49d80c` |
| ovpn.ko | 511,840 | `32b82f5f3e714bf08ec73218a8c00b0aa056609767b9d66f8c54abad24cecd9e` |
| portinfo（portinfo_eth5.ko，交付名 portinfo.ko） | 101,968 | `ed8b6625526a6894d33ea654ef0260ca6c918a76ddf4d2262a01e79390ed4e4f` |

内核内建 `=m`（11 件，取自 #149 构建）：

| 模块 | 大小 (B) | sha256 |
|---|---:|---|
| air_en8811h.ko | 110,720 | `40d6485cf9ab3770391307e538d9865bb9147731cdf87f0793aceb7526145ca7` |
| ipip.ko | 119,296 | `3467c6a54b6e47557ce1463aeab05a259871787cd6ef1939425ac86ea20cc0bf` |
| sit.ko | 268,096 | `c251425e1f92cf5aa112447dc9075186984c48dfdadfd4a3184ac4248bb12a3c` |
| ip6_tunnel.ko | 360,600 | `ab4590b78b2de6598412b43c12f5fdcc8539ba140287b7666172ee13394a1814` |
| ip6_gre.ko | 312,504 | `09f3de3c78b16131c8e876b2dd389ee01d2903792eadb7dbbe0c78301d5457eb` |
| sch_htb.ko | 244,120 | `90b9bd423fd28dca8e81750227ceee4f9b94a1de72472c13bc49ed69ba313f78` |
| macsec.ko | 455,920 | `dac722de03f66112e4feee7ba7d3930fd00319541a105bbde1a27d7cc80ea822` |
| ppp_generic.ko | 558,360 | `912134929a6c73fed4e577dca6b76e984c8896b30109a61d193c7ccc78195bf1` |
| bonding.ko | 1,282,456 | `f063fdd3609403f8dfec722fce2abb61cd216f173ba89b0c858a5689cb27d950` |
| tun.ko（QEMU 脚手架，非交付） | 563,488 | `8f7d2815dea695201f2120999a2076924882dbe3993a6fc7c2959b58929e0564` |
| xt_physdev.ko | 52,128 | `ca0ae9f88773e99d072ecea037aa8a2906c67cc0b9f59740dfa146d1d8f02573` |

ebtables 三件：#149 构建（政策见 §2.3）：
`ebtables 332834e5…` 327,352 B；`ebtable_filter 719b5f83…` 47,768 B；`ebtable_nat 1da822e6…` 47,664 B。

新增/替代：
- `bridge2_netfilter.ko` **`630e0878…`** 250,736 B（新增交付件）。
- `bridge2.ko` 以本波 **`adfb1157…`** 替代 W2-D1 manifest 的 `a1234cfa…`。

---

## 3. QEMU 环境与 initrd

- 内核：#149 `Image.gz 5402b2ba…`；QEMU `-M virt -cpu cortex-a53 -m 2048 -smp 2`，DTB `virt-qemu-2g2c.dtb`，官方 7.26beta7 用户态 initrd 变体。
- 隔离：自有目录 `w2d3/qemu`、自有端口（SSH 22984、dbgsh 22922、WinBox 22981、HTTP 22980、telnet 22983、测试 socket 22990/22991）、自有 console/monitor socket；未触碰永久 AX3 QEMU（PID 1382）与任何他人实例。
- initrd 构造（`mkinitrd_w2d3.py`，newc 外科式替换/追加，保留设备节点/属主/时间戳）：
  - 基座：Boot #52 initrd `initrd-boot52-k147-ovpnfix-r13.cpio` = `a1e80016…` / 109,750,764 B；另有 W2-D1 `initrd-k149.cpio`（`06f4bb05…`）作为中间基座。
  - 替换：bridge2（全部同名成员→本波件）、ebtables 三件（钉到 manifest 哈希）。
  - 追加：`bridge2_netfilter.ko`、`xt_physdev.ko`（`ros/` 与 `ros/lib/modules/6.18.60/{net,kernel/net}/…`）、短名 `bnf.ko/xpd.ko/nft.ko/ae.ko/ebt.ko/ebtf.ko/ebtn.ko`、调试件 `iptdump`。
  - 产物：`w2d3/initrd/initrd-w2d3-k149-bnf.cpio` = **`e6f4d5377b26c97d15f502757da5a63ea036aacc57d1f78845ad9c0810671fad`** / 116,594,256 B / 1,197 成员。
- 启动 `ros.insmod`（246 B，小于 compat 加载器 255 B 缓冲上限）：
  `packet_hook → phy_helper → switch → bridge2 → bridge2_netfilter → xt_physdev → nf_tables → air_en8811h → en7581_fp → xt_misc → cls_linear → cls_fw → ebtables → ebtable_filter → ebtable_nat → portinfo → ipip → sit → ip6_tunnel → ip6_gre → sch_htb → imq`
  （21 个交付/配套模块 + `nf_tables` 前置；`bridge2_netfilter` 在 `bridge2` 之后，满足 depends。）
- 启动期关键发现（均已实测）：
  1. compat `ros.insmod` 值缓冲上限 **255 B**；第 1 次 21+2 模块列表在 `/ip` 处被截断（`console.log` 可证）。本波最终列表 246 B。
  2. `xt_physdev` 必须用**canonical 文件名** `/xt_physdev.ko` 进启动列表；短名 `/xpd.ko` 启动时“行打印成功但模块未加载”（`/proc/modules` 无、`ip_tables_matches` 无 physdev），运行时手工 `insmod` 同文件正常。原因待证（compat 加载器按名字解析），本波以 canonical 名规避。
  3. `nf_tables` 必须在 RouterOS 用户态启动前装载；否则 `/ip/firewall/filter` 规则显示 `INVALID` 且内核无规则。最终启动列表加入 `/nft.ko`（短名指向 `nf_tables.ko`）后，legacy iptables 规则正常下发（内核 `ipt_do_table` 命中）。
- 串口 CLI 限制：QEMU 下 6.18 `amba-pl011` 运行时 PM 在串口控制台活动时卡死（`serial_port_runtime_resume`，RCU stall + roscompat watchdog 重启；证据 `evidence/serial_pm_stall_excerpt.txt`）。因此**矩阵 CLI 改用单条持久 SSH 会话**（`:put __W2D3_END__` 哨兵分帧），串口仅短时人工查看。该问题在 `bridge2/bridge2_netfilter` 之外，真机串口路径不同，但晋级前应复核。

---

## 4. 矩阵方法

- 控制面：官方 RouterOS CLI（单条持久 SSH；每行 transcript 落盘）；内核可见面：compat debug shell（TCP 2222）；帧注入：QEMU 两个 socket netdev（`test1/test2`）→ 内核 `eth2/eth1` → RouterOS `ether3/ether1`，管理口 `eth0/ether2` 不参与桥。
- 桥由官方 CLI 创建：`/interface/bridge/add name=br0 protocol-mode=none`，端口 `ether1/ether3`，`fast-forward=no`、`/interface/bridge/settings allow-fast-path=no`。
- 帧级观测：host 侧 `frame_peer.py`（QEMU socket netdev 4B 长度前缀协议）；匹配器按明文 payload marker，忽略 RouterOS 背景 IPv6 RS/MLD。
- 流表/规则内核真值：自研静态 `iptdump`（`ro`：`IPT_SO_GET_INFO/ENTRIES`、`IP6T_SO_*`、`EBT_SO_GET_INFO`），用于区分“CLI 计数器”与“内核规则是否真的存在”。

---

## 5. 全矩阵结果

判定口径：PASS = 断言成立且有 transcript/内核证据；FAIL = 断言不成立；PARTIAL = 功能成立但存在已证官方行为漂移/范围受限。

| # | 行 | 断言/动作 | 判定 | 证据（`w2d3/evidence/`） |
|---|---|---|---|---|
| R0 | Boot health | 21 个交付/配套模块 + nf_tables 按序装载；bridge2 在 switch 后、bridge2_netfilter 在 bridge2 后；ebtables 三件装载；0 Oops/WARN；`Bridge firewalling registered` | **PASS** | `boothealth_modules.txt`（22 项，LIFO 顺序复核）、`boothealth_errscan.txt`（0 命中） |
| R1 | sysctl 合同 | `/proc/sys/net/bridge/` 六文件、`0644`；用户态启动后可见值 1/0/0/0/0/0（arptables=1，iptables/ip6tables=0，三个 filter/vlan=0） | **PASS** | `sysctl_ls.txt`、`results.json` |
| R2 | D-B 默认/读写 | 模块 intrinsic 默认 1/1/1/0/0/0；**读** `bridge-nf-call-iptables` 触发 `admin_enable`；写 0 → `admin_disable`；写 1 → `admin_enable` | **PASS** | `reload_insmod.txt`、`reload_rmmod.txt`、`row_reload.txt` |
| R3 | use-ip-firewall IPv4 | 关：桥接 ICMP 不被 iptables 看见、转发、计数 0；开：`admin_enable`，同一规则 drop，计数增长 | **PASS** | `row_ip4.txt` |
| R4 | use-ip-firewall IPv6 | 开：ip6tables drop 命中；写 `bridge-nf-call-ip6tables=0` 后转发且计数不变；恢复 1 再 drop | **PASS** | `row_ip6.txt` |
| R5 | ARP | ARP 请求正常桥转发；`bridge-nf-call-arptables` 读写不触发 D-B 懒注册（`admin` 计数不变） | **PASS（范围受限）** | `row_arp.txt`；ARP 过滤 N/A：`CONFIG_IP_NF_ARPFILTER` 未开 |
| R6 | `xt_physdev` 匹配 | `in-bridge-port=ether3` drop：内核 `physdev in='eth2'` 已安装，3/3 丢；负例 `in-bridge-port=ether1` 3/3 转发、计数 0；`out-bridge-port=ether1` 内核 `out='eth1'`，3/3 丢 | **PASS** | `row_physdev.txt`（`kernel_installed=True/True/True`）；见 §6.2 模块保留 caveat |
| R7 | ebtables 数据面 | `/interface/bridge/filter` drop 规则应过滤 L2/IPv4 帧 | **FAIL** | `row_ebt.txt`、`row_ebt_iptdump.txt`：内核 `ebtables table=filter nentries=0`，CLI 计数 0，帧全部转发 |
| R8 | 非 init netns | `ip netns add` + 在 netns 内建 bridge → `nf_register_net_hooks`；删 netns → `nf_unregister_net_hooks`；pernet sysctl 可见；无 Oops | **PASS** | `netns_create.txt`、`netns_delete.txt`、`netns_register_trace.txt`、`netns_unregister_trace.txt` |
| R9 | 卸载/重载 | `rmmod bridge2_netfilter`：sysctl 目录消失、hook 注销；重载：`Bridge firewalling registered`、默认/intrinsic 与 D-B 行为恢复；bridge2 引用计数正确 | **PASS** | `reload_rmmod.txt`、`reload_insmod.txt`、`row_reload.txt` |
| R10 | sysfs 边界解析 | `/sys/class/net/br0/bridge/nf_call_iptables`：`1junk` 被 `kstrtoul` 拒绝（rc=1，值不变）；合法 1/0、ip6/arp 位可切 | **PASS（已知上游漂移）** | `sysfs_edge.txt`；官方 5.6.3 `simple_strtoul` 会接受尾随字符，属 6.18 上游演进 |
| R11 | fake-rtable metrics / 分片 | 端口 MTU 576：1400B IP → 3 片（586/586/338）；br0 MTU 1200/端口 1500、1600B IP → 2 片（IP total 1196/452） | **PARTIAL** | `row_frag.txt`、`row_frag_robust.txt`；6.18 用 `br->metrics`（随 br0 MTU），官方 5.6.3 固定默认 metrics 1500 → 可观测漂移 |
| R12 | VLAN/PPPoE 与 ipv6_payload_len | `filter-vlan-tagged` 0→1：VLAN IPv6 由转发变 ip6tables drop；PPPoE 同理；带 10B 尾垫帧被按声明长度裁剪（VLAN 84→74、PPPoE 88→78），marker 保留 | **PASS** | `row_vlanpppoe.txt`；`ipv6_payload_len()` 对非 GSO 返回头内 `payload_len`，与官方一致 |
| R13 | skb_valid_dst | MTU 576 分片路径正常，无 metadata/template dst 误拒；6.18 加固保留 | **PASS（无可观察差异）** | 同 R11；代码路径 `skb_valid_dst` 检查在 fake rtable 上通过 |
| R14 | 回归 | L2 转发 4/4；`/interface/bridge`/`filter`/`nat` CLI 正常；mesh.ko 装载/卸载 | **PASS** | `regress_l2.txt`（`K149BR RESULT 4/4`）、`regress_bridge_cli.txt`、`regress_mesh.txt` |

汇总：矩阵表共 15 行，13 PASS / 1 PARTIAL（R11）/ 1 FAIL（R7）。`results.json` 为驱动直接产出的 13 行（11 PASS / 1 PARTIAL / 1 FAIL）；R2 的 D-B 结论由 `row_reload.txt` 复核，R13 的 skb_valid_dst 结论由 R11 分片路径复核，故未单列 JSON 行。

---

## 6. 关键发现与根因

### 6.1 ebtables 数据面 FAIL（新增红线项）

- 现象：官方 CLI 接受 `/interface/bridge/filter add chain=forward action=drop`；`print stats` 显示规则存在但计数恒 0；L2 0x88b5 与 IPv4 帧均照常转发。
- 内核真值：`ebtdump`（`iptdump` 内置）`EBT_SO_GET_INFO name=filter` 成功且 `nentries=0`；即 ebtables **filter 表存在但规则从未写入**。`/proc/modules` 中 `ebtables`（2 users：filter/nat 表模板）与 `ebtable_filter` 均装载；`/proc/net/ip_tables_matches` 正常。
- 定性：不是 ebtables 三件的编译/装载缺陷（核心与表模板均可用），而是 **RouterOS 用户态 `net/ebt-filter` 规则消息到 6.18 内核 ebtables legacy ABI 的翻译/下发缺口**（compat 层）。IP 路径（`net/ipt-filter`）下发正常，ebt 路径不下发。
- 结论：按任务规则**该行 STOP**，不做即兴修复；作为独立待证项交下一波（需对 `libumsg`/compat 的 ebt 规则 blob 做 REA 与 6.18 `ebt_replace` ABI 对照）。

### 6.2 模块保留（xt_physdev / xt_misc / ebtable_filter）

- 实测：RouterOS 在引用计数归零后会卸载 `xt_physdev`（以及 `xt_misc`、`ebtable_filter` 等）；随后再下 `in/out-bridge-port` 规则时，net 守护进程**不会**重新装载模块，规则被静默跳过（CLI 计数仍自增，内核表无 physdev match）。
- 本波规避：physdev 行在**每次**加规则前 `insmod /ros/xt_physdev.ko`，并用 `iptdump` 轮询确认内核已安装；规避后三组规则均正确。
- 晋级含义：正式 initrd 必须提供 `modules.dep`/alias（`ipt_physdev`）或由启动脚本预置/钉住模块，否则用户态按需 physdev 规则会随机失效；上板必须专门回归。

### 6.3 nf_tables 必须早于用户态

- 若 `nf_tables.ko` 未在用户态前装载，`/ip/firewall/filter` 规则会被标记 `INVALID`，内核 legacy iptables 中无规则（IP firewall 全面失效）。
- 本波最终启动列表加入 `/nft.ko`（短名→`nf_tables.ko`），随后 legacy `filter` 表规则下发/命中正常。晋级 initrd 需保留此顺序或把 nf_tables 内建。

### 6.4 compat 启动器限制

- `ros.insmod` 值缓冲 **255 B**（截断实测）；21 交付模块 + 2 配套的列表必须压缩（本波 246 B，使用短名）。
- 短名只可“文件存在”，但 `xt_physdev` 用 `/xpd.ko` 启动时静默未加载；canonical 名 `/xt_physdev.ko` 正常。晋级脚本应对每个模块核对 `/proc/modules`，不能只看 `compat: insmod` 行。

### 6.5 串口 PM 卡死（QEMU 环境）

- 证据见 §3；`serial_port_runtime_resume` 为 PL011 驱动 runtime PM，非本模块代码。矩阵改 SSH 后全流程无 stall；真机串口路径不同，但晋级串口回归需观察。

### 6.6 已知上游漂移（不阻塞 bridge2_netfilter 核心）

- fake rtable metrics：6.18 用 `br->metrics`（随 br0 MTU），官方 5.6.3 固定 1500；实测分片长度可区分。是否对齐官方需主 agent 裁定（可回退小补丁：`br_nf_core.c` 改用固定 default metrics）。
- sysfs store 解析：`kstrtoul` vs `simple_strtoul`（R10）。
- `skb_valid_dst` 加固/`ipv6_payload_len` 非 GSO 分支：本矩阵无可观察差异。

### 6.7 ARP 过滤范围

- `bridge-nf-call-arptables` 合同（读写、懒注册不触发 D-B）PASS；但 #149 配置 `# CONFIG_IP_NF_ARPFILTER is not set`，无 arptables 表，ARP 过滤数据面无法验证（N/A）。若官方 RouterOS 存在 arptables 过滤路径，需要在后续配置/构建波补 `CONFIG_IP_NF_ARPTABLES/ARPFILTER` 后重验。

---

## 7. 回归结果

- L2 转发 4/4 PASS（`k149bridge`：广播 flood、未知单播 flood、FDB 学习后单播、入口不反射；`BRIDGE_TEST_RC=0`）。
- `/interface/bridge/print`、`port/print`、`filter/print`、`nat/print` 正常；临时 bridge 增删正常。
- mesh.ko（`depends: packet_hook`）装载/卸载正常；无 Oops。
- 全流程 dmesg 错误扫描 0 命中（除 §6.5 串口 PM 实验外的测试基础设施记录）。

---

## 8. 待证 / 移交清单

1. **ebtables 规则下发缺口**（P0，独立于本模块）：对 `libumsg`/compat 的 `net/ebt-filter` 消息与 6.18 ebtables `ebt_replace` ABI 做 REA 对照，定位为何 `nentries=0`；在此之前 ebtables 数据面不得宣称通过。
2. **fake-rtable metrics 对齐裁定**：是否按官方 5.6.3 固定默认 metrics（1500/read_only）修改 `br_nf_core.c`；若保留 6.18 行为，需 S-1 证据豁免与上板差异说明。
3. **模块保留/自动加载**：`xt_physdev`（及 `xt_misc`、`ebtable_filter`）被 RouterOS 卸载后的重载路径；initrd 需 `modules.dep`/别名或启动期钉住；上板回归。
4. **nf_tables 前置**：正式镜像的内建/预载方式与顺序。
5. **compat 启动器**：255 B 列表限制的正式规避（短名或分批）；短名装载可靠性逐模块核验。
6. **ARP 过滤**：`CONFIG_IP_NF_ARPFILTER` 是否需开启并与官方 arptables 行为对照。
7. **串口 PM 卡死**：真机串口回归观察；QEMU 侧不再用串口跑长矩阵。
8. macsec/ppp_generic/bonding 等 manifest 模块未在本矩阵重新做数据面（本矩阵只验证其未破坏启动/桥/回归）；晋级上板需按各自既有验收项补测。

---

## 9. 晋级就绪评估（给后续晋级波）

**结论：MATRIX-PARTIAL。`bridge2_netfilter` 核心面已 GREEN；ebtables 数据面未 GREEN，metrics 漂移待裁定。不建议在未处理 §8.1/§8.2/§8.3 的情况下直接晋级；若主 agent 明确接受 ebtables 例外与 metrics 现状，可按下列输入推进。**

### 9.1 晋级所需精确输入

1. 内核：#149 `Image.gz 5402b2ba…`、`Image 86f50f84…`、`Module.symvers b2d2f7c8…`、`.config 0e24335f…`；Kconfig 补丁 `2ac07b9b…`（回滚 `patch -p1 -R`）。生产 #147 仍为 `1d9d8c86…`，切换/回滚窗口由主 agent 决定。
2. 模块集：§2.4 全部哈希；`bridge2` 用 `adfb1157…`，`bridge2_netfilter` 用 `630e0878…`，`xt_physdev` 用 `ca0ae9f8…`，ebtables 三件用 manifest `332834e5/719b5f83/1da822e6`（如 §8.1 修复则重新定版）。
3. initrd 配方：基座 Boot #52 `a1e80016…` + `mkinitrd_w2d3.py` 外科式替换/追加；最终 QEMU initrd `e6f4d537…`（非生产）；正式 initrd 需另行生成并登记哈希。
4. 启动列表（246 B）与顺序：packet_hook, phy_helper, switch, bridge2, bridge2_netfilter, xt_physdev, nf_tables, air_en8811h, en7581_fp, xt_misc, cls_linear, cls_fw, ebtables×3, portinfo, ipip, sit, ip6_tunnel, ip6_gre, sch_htb, imq。`xt_physdev` 必须 canonical 名。
5. QEMU 复现件：`w2d3_run_final.sh`、`frame_peer.py`、`w2d3_frames.py`、`w2d3_sshcli.py`、`w2d3_matrix.py`（哈希见 §10）；端口 229xx/socket 均在自有目录。

### 9.2 上板回归最低集合（建议）

- 真实 lan1/lan2 桥接：use-ip-firewall 开/关的 IPv4/IPv6 drop 与计数；
- `in-bridge-port`/`out-bridge-port` 命中与负例；**注意 xt_physdev 保留问题**；
- `/proc/sys/net/bridge` 六项默认/读写/D-B 懒注册；
- ebtables `/interface/bridge/filter|nat` 数据面（当前 QEMU FAIL，上板需重点确认）；
- VLAN/PPPoE tagged 开关与裁剪；ARP 转发；netns 创建/删除；rmmod/insmod；
- L2 4/4、mesh spot、`/interface/bridge` 全表、switch/fastpath 与 netfilter 共存（allow-fast-path=no 与 default 两种）。

---

## 10. 证据与哈希索引

- 结果汇总：`w2d3/evidence/results.json` `32ba2096c75651e5db3f64efbb71815c5714ede060b156424ef904a1a8dadd15`
- 模块构建/log：`w2d3/buildlogs/build_bridge2.log` `2c046e1b…`、`build_bnf.log` `ca3029e8…`、`symvers_before/after` 均 `24a121b7…`
- 关键证据：
  - `boothealth_modules.txt` `3b32ddf0…`；`boothealth_errscan.txt` `a4996262…`
  - `row_ebt.txt` `5fa85bad…`；`row_ebt_iptdump.txt` `840556a6…`
  - `row_physdev.txt` `8e8d0c6c…`；`row_vlanpppoe.txt` `4b331e3d…`
  - `row_frag.txt` `0535be21…`；`row_frag_robust.txt` `3c14c949…`
  - `row_reload.txt` `09f79df3…`；`sysfs_edge.txt` `51ab03c3…`
  - `netns_register_trace.txt` `9dd81274…`；`netns_unregister_trace.txt` `ec3574a0…`
  - `regress_l2.txt` `d9549c09…`；`regress_mesh.txt` `2074c364…`
  - `serial_pm_stall_excerpt.txt` `2c69655a…`
- QEMU 工具：`iptdump` `030acc34…`、`w2d3_frames.py` `7c40ca71…`、`w2d3_sshcli.py` `699f9b1f…`、`w2d3_matrix.py` `90383039…`、`frame_peer.py` `7f0d5659…`、`w2d3_run_final.sh` `c703abe0…`
- 报告输入：`kernel149_module_manifest_20261207.txt` `14db6a06…`；`recon_20261207.md` `4959d99f…`；`kernel149_build_20261207.md` `79935bbf…`；`module_recovery_20261207.md` `250dc0e1…`
- 生产 #147 收尾复核：`Image.gz 1d9d8c86…`、`Module.symvers b2d2f7c8…`、`.config 3751ad06…`、`.version`（内容 147，`5c862790…`）。

---

（完）
