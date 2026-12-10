# S-1 豁免条目 — 6.18.60 恢复 5.6.3 按 tuple 自动 conntrack helper 分配（R-HLP）

- 波次：R-HLP（2026-12-10）
- 依据：S-1（冻结模块冲突向官方二进制对齐；内核修订须证据 + 豁免条目 + 可回退 patch）；R-01（REA-first / 官方二进制为准）；R-10（证据纪律）
- 补丁：`RHLP/src/rhlp_auto_helper_assign.patch`（sha256 `2c4f39167b38d2dfb38ab716e6b4bf9ddd188aba548f4a835bb962466f052b01`，git-diff 格式，5 文件 +152/−21）

## 1. 豁免理由

1. **官方行为**：官方 RouterOS 7.26beta7 内核（recovered vmlinux `Image726.elf`，sha256 `2c79f464…`）保留了 5.6.3 的按 tuple 自动 helper 分配，并且将内建参数 `nf_conntrack_helper` 的初值置为 **1（开启）**：
   - `nf_conntrack_helper_pernet_init`（REA `0x669e64`）指令级：`adrp x1,0xa0e000; strb wzr,[x0,#0xcb1]; ldrb w1,[x1,#0xbfc]; str w1,[x0,#0xccc]`；
   - REA read-bytes `0xa0ebfc = 0x01`；inspect 为 1-byte data（READ 引用 `0x669e6c`）；
   - `__nf_ct_try_assign_helper`（`0x669780`）、tuple 查找 `FUN_00669664`（`0x669664`）、`nf_conntrack_alter_reply`（`0x662264`）、`init_conntrack` 无条件调用（`FUN_00665464`/`0x665464`）均在官方镜像中。
2. **6.18 缺口**：6.18.60 已删除 `nf_ct_lookup_helper`，`__nf_ct_try_assign_helper` 仅从模板/expect 显式路径附着；官方 `net` 的 `service-port` 只 insmod helper 模块并依赖自动附着（`nova/bin/net` 无 `nf_conntrack_helper` 字符串；REA string 搜索），不恢复则 G15 helper 家族与经典 service-port 语义在真实流量上全部失效。
3. **与 GPL 源的关系**：GPL 7.25.1（`linux-5.6.3` + `linux-5.6.3.patch`）中该机制存在但默认值为 false；供应商 patch 未修改该文件/标识符（0 命中）。7.26beta7 二进制与 7.25.1 GPL 发布存在差异 → 按 R-01 以官方二进制为准。

## 2. 影响面

- **代码范围**：仅 `nf_conntrack`（`nf_conntrack_helper.c`、`nf_conntrack_core.c`、`nf_conntrack_standalone.c`、`nf_conntrack.h`、`nf_conntrack_helper.h`）。模板（nft ct helper / iptables CT）与 expect 显式附着路径不变，仍优先；`IPS_HELPER_BIT` 语义不变。
- **默认值**：`nf_conntrack_helper` 内建参数默认 **1**（官方）。影响所有已注册 helper：新连接（无期望）按 reply tuple 自动附着；NAT 改写 reply tuple 后在未确认前重查。
- **关闭方式**：运行期 `echo 0 > /proc/sys/net/netfilter/nf_conntrack_helper`（每 netns），或引导参数 `nf_conntrack.nf_conntrack_helper=0`；关闭时保留官方“一次性告警”行为。
- **ABI**：每 netns 新字段追加在 `struct nf_conntrack_net` 末尾，`struct net` / `struct netns_ct` 布局不变；`CONFIG_MODVERSIONS` 关闭（CRC=0）。build149 头文件构建的既有 OOT 模块可继续加载（QEMU 实载 packet_hook/phy_helper/switch/en7581_fp/imq 等）。
- **无板、无用户态改动、无官方二进制改动**；不影响 packet_hook/switch/bridge2 等冻结模块源码。

## 3. 验证

1. **证据**：GPL 5.6.3 源 excerpt（`RHLP/gpl/`，helper.c `53b301b0…` 等）；REA 地址/反编译/指令/字节/字符串（`RHLP/rea/`）；供应商 patch 未改检查（`RHLP/gpl/vendor_patch_no_auto_assign_change.txt`）。
2. **构建**：`build150pre` 独立构建，`.config` 与 build149 逐字节相同（`160bf0e5…`，0 delta）；`Image.gz` `96e4ebd4…`；build149 `Module.symvers` 前后 `b2d2f7c8…` 0-diff。
3. **QEMU**（S-5）：
   - 默认 sysctl=1；正例 TCP/21 自动 `helper=ftp`，FTP `PORT` 命令产生期望（`/proc/net/nf_conntrack_expect` 行尾 `ftp`）；
   - 反例 sysctl=0 → 不附着 + 官方一次性告警；
   - `nf_conntrack_alter_reply` 重查 → `helper=ftp`；
   - 真实内核 TCP 连接（host 监听 2121）→ 已确认 conntrack `helper=ftp-2121`；
   - 基线差分（unpatched #149）：同一探针 `NO_HELPER`；补丁内核 `HELPER_ATTACHED name=ftp`；
   - 全程 0 oops/WARN，tainted 4096（仅 OOT）。
4. **回滚**：`git apply -R` 逐字节回 pristine（5 文件 `cmp` 全部一致）。

## 4. 回退

```
cd <kernel-src-root>
git apply -R /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/pon_campaign/gap_fix_20261210_work/RHLP/src/rhlp_auto_helper_assign.patch
# 或 patch -p1 -R < ...
```
回退后重编内核即可回到 6.18 原行为（自动附着失效，显式模板路径仍可用）。
