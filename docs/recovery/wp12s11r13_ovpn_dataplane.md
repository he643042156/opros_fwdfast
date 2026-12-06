# wp12s11r13 — ovpn.ko 真实密文数据通道缺陷：机制判定、修复与 QEMU 验证

- 文档 ID：`WP12S11R13-OVPN-DATAPLANE-20261206`
- 日期：2026-12-06（服务器 `ax3lab` 本地时间 CST）；波次 wp12s11r13（服务器侧单飞）
- 角色：实现代理；本报告即验收记录（S-3）。**零上板、零 flock、零板卡访问**（板卡按任务书处于 OFF）。
- 边界：REA 为二进制分析唯一依据。仓库提交：拆分波次完成后按协调者通知落入
  `opros_fwdfast` 新结构（`modules/ovpn/`），代码修复提交
  `a5ec5d8450ac8f1425e3bf2609ff368f25b8a3c7`；本报告随文档提交
  `46e657e2ca233da4d8281291214e77f9109f7a42` 入库并双远端推送。
- 路径别名：
  - `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
  - `$R = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
  - `$K = /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`（内核 #147）
  - `$D = $S/mom_impl/ovpn_dataplane`（本波交付根）
  - `$P = /home/free/xg-040g-md/fwdfast_rea/work/pseudocode/bndl__ppp__lib__modules__5.6.3__misc__ovpn/functions`
  - `$B = $S/board33_wp12c51`（Boot #51 板级证据）

---

## 0. 结论摘要

| 项 | 结论 | 关键证据 |
|---|---|---|
| 缺陷定位 | **两个独立数据通道缺陷**，均在 `ovpn_crypto.c` 的 6.18 移植实现中；厂商二进制与 OpenVPN 2.4.7 语义一致 | 第 2 节 |
| D-1（RX，两种 cipher） | `aead cryptlen` **少算一个 authsize**：authenc/gcm 在内层把 tag 位置提前一个 tag 长度，HMAC/标签校验必然失败 → 板侧每条 `-EBADMSG(-74)` | REA `0x1016ec`/`0x101e10`；6.18 `authenc.c:239-261`、`aead.h:493-510`；QEMU prefix 复现 |
| D-2（TX，仅 CBC） | CBC 加密把 **skb 内线上 IV 缓冲**当作 cipher IV 传给内核；6.18 `cbc.c` 把末块链值写回该缓冲，导致“线上 IV ≠ 加密 IV”，peer HMAC 通过但首 16 B 明文损坏（pid 乱码 + IP version 乱码） | REA `0x102770`（厂商传 per-CPU scratch 指针）；6.18 `cbc.c:17-47/71-88`、`skcipher.c:50-51/81-82`；QEMU prefix 复现 |
| 板级症状解释 | 板侧 EBADMSG = D-1；peer CBC `bad packet ID`/`unknown IP version` = D-2；peer GCM 轮无报错 = GCM TX 无 D-2（GCM nonce 用栈缓冲）；双向 ping 0/5 = D-1 使 peer→板永远解不开（回包全丢） | 第 2.4 节 |
| 修复 | 最小两处：CBC TX `dst`→`iv`；RX 三条路径 `cryptlen` 加回 authsize。其余 8 个源文件未改 | 第 3 节；`fix/ovpn_crypto.diff` |
| 新模块 | `ovpn.ko` = **`ea47284c0c77d74b0b71c4da5ac93868b5945a5505550b001db3286c5bbcde5f`** / **511,376 B**；vermagic `6.18.60 SMP mod_unload aarch64`；depends 空；GPL；108 个未定义符号全为内核导出 | 第 4 节 |
| QEMU 真实密文验证 | 修复前（e59b61cf）：null PASS、CBC TX 首块损坏、CBC/GCM RX 全 EBADMSG、GCM TX PASS、交付 selftest PASS（23 项真实密文失败）；修复后（ea47284c）：**8 轮 134 项检查全 PASS**，含 null-crypto selftest | 第 5 节；`logs/prefix_run.log`、`logs/fixed_run.log` |
| 生产 initrd QEMU 复核 | 以 Boot #51 initrd 仅替换两个 `ovpn.ko` 成员生成复测 initrd（`a1e80016…`），QEMU #147 启动成功；`insmod` rc=0；`/dev/ovpn` 10:251；`/ros/lib/ovpn_selftest` RESULT PASS | 第 5.4 节；`logs/prod_qemu_retest.txt` |
| 板级复测门 | 已备好 Boot #52 类复测 initrd + 成员规格 + FIT 重建配方 + 判据；板卡 OFF，复测随下一窗口 | 第 6 节；`stage/` |
| 仓库 | 已按拆分后新结构落库：修复提交 `a5ec5d84…`（`modules/ovpn/ovpn_crypto.c` + `tools/ovpn_realpeer.c`）；本报告随文档提交 `46e657e2…` 入库，双远端推送 | 第 8 节 |

---

## 1. 输入与证据源

### 1.1 板级证据（Boot #51，只读引用）

- `$B/40_ovpn/board_dmesg_ovpn.txt`（81 行）：**39 条** `ovpn_process_rx: decrypt error -74 (EBADMSG)`，
  每条后随 `ovpn_read_rx_queue: rx skb is not ready, dropping`；无任何 `xmit_prep`/`encrypt error` 行。
- `$B/40_ovpn/peer_cbc_server_evidence.txt`：peer（OpenVPN 2.4.7）对板侧 CBC 帧报
  `Authenticate/Decrypt packet error: bad packet ID (may be a replay): [ #1423044224 ]`（pid 为
  巨大随机值，多条）与 `IP packet with unknown IP version=10/11/3 seen`。
- `$B/40_ovpn/peer_gcm_server_evidence.txt`：GCM 轮**无任何数据面报错**；连接 10 s 后因
  `SIGTERM[soft,remote-exit]`（板侧 ppp `ping-restart` 10 s 无收包）重连。
- `$B/wp12c51_board51_report.md` §6.2：控制面（TLS1.3/证书/PUSH_REPLY/monitor connected、
  CBC 与 GCM）PASS；数据面双向 ping 0/5、隧道 TCP fetch 超时；判定 E。

### 1.2 REA 语料（唯一二进制依据）

模块语料根 `$P`（target `e5d94acc…`，5.6.3 `ovpn.ko`，46,800 B）。本波重读并逐指令核对：

| 地址 | 作用 | 关键结论 |
|---|---|---|
| `0x1016ec` | `FUN_001016ec` process_rx（解密） | CBC：`param_3 = skb->len - hdr`，`assoclen = blocksize`；GCM：`param_3 = skb->len`，`assoclen = 4/8`。经 `crypto_transform` 换算后 **`cryptlen` 均含 auth tag** |
| `0x101e10` | `crypto_transform` | `assoclen = param_8`，`cryptlen = param_3 - param_8`，随后 `crypto_aead_encrypt/decrypt` |
| `0x102770` | `xmit_prep_cbc` | 先把 **per-CPU IV scratch** `memcpy` 到线上；transform 的 IV 参数传的是 **scratch 指针 `uVar13`**，不是线上副本 `__dest`；pid BE 写于 IV+blocksize；HMAC 前端区在 `pkt+prefix` |
| `0x102998` | `xmit_prep_gcm` | nonce 为**栈**缓冲 `local_20 = bswap32(pid) || salt8`（salt 取 `ci+0x5c`）；AAD = 4B V2 头 + pid（8B）或 pid（4B V1）；tag 在 pid 后、密文前 |
| `0x101a60` | 单方向 crypto_alloc/setkey | authenc key blob = `[rtattr len=8,type=1,enckeylen][authkey][enckey]`；GCM 用裸 key + half+0x40 的 8B salt；authsize 取 aead 初值（=digest 长度） |
| `0x101fb8` | 密钥上下文 | `key_dir==0`：RX half2(+0xb0)/TX half1(+0x30)；`key_dir!=0`：RX half1/TX half2——与恢复源码一致 |

### 1.3 OpenVPN 2.4.7 语义（线格式对照）

本波在服务器取 `https://github.com/OpenVPN/openvpn/archive/refs/tags/v2.4.7.tar.gz`（tag `v2.4.7`，
解压 `/tmp/ovpn247/`）。与真实 peer（OpenWrt 上的 OpenVPN 2.4.7）同版本。关键行：

- `src/openvpn/ssl.c:1993-1998`：`packet_id_long_form` 仅对 OFB/CFB 置位 → **数据通道 pid 为 4 B**（短格式）。
- `src/openvpn/forward.c:496-510`：P_DATA_V2 的 **4 B 头（opcode|keyid + 3B peer-id）在 `openvpn_encrypt()` 之前**
  写入 work 缓冲 → 进入 AEAD AAD。
- `src/openvpn/ssl.c:3971-3982`：V2 头 = `htohl(((P_DATA_V2<<3)|key_id)<<24 | peer_id)`。
- `src/openvpn/crypto.c:66-160`（AEAD 加密）：显式 IV = 4 B pid + 8 B implicit IV；tag 预留于 pid 之后；
  `cipher_ctx_update_ad(BPTR(&work), BLEN(&work)-mac_len)` → AAD = opcode 头 + pid；密文写在 tag 之后。
- `src/openvpn/crypto.c:164-260`（CBC 加密）：先预留 HMAC 区，再写 IV，再把 pid **前插到明文**后加密
  （EVP 默认 PKCS#7 填充）；HMAC 覆盖 `IV||ciphertext`。
- `src/openvpn/crypto.c:518-688`（CBC 解密）：**先验 HMAC**（551 行），再解密，再读 pid（632 行），
  **最后**做 replay 检查（673 行）；`crypto_check_replay` 的报错文案即 `bad packet ID`（333-358 行）。
  → peer 报 `bad packet ID` 等价于 **HMAC 验证已通过、且解密/填充成功**。
- `src/openvpn/ssl.c:3376-3406`：V2 的 `ad_start` 指向 4 B 头（advance 4 之前）；V1 的 `ad_start` 在
  advance 1 之后 → **V1 AAD 仅 pid 4 B**。据此，恢复报告“待证 1（V1+GCM AAD 厂商 4B vs 2.4 的 5B）”**不成立**：
  厂商 V1 分支与 2.4.7 完全一致，无需修改（见 §7）。

### 1.4 内核 #147 源码（API 语义）

- `include/crypto/aead.h:493-510`：AEAD 解密输入 = `assoc || ciphertext || tag`，输出 = `assoc || plaintext`；
  **`cryptlen` 包含 auth tag**。加密输入 = `assoc || plaintext`，`cryptlen` 为明文长度。
- `crypto/authenc.c:239-261`：解密时 HMAC 覆盖 `assoclen + cryptlen - authsize`；收到的 tag 从
  `src + assoclen + cryptlen - authsize` 读取；随后解密 `cryptlen - authsize` 字节。
- `crypto/authenc.c:195-212`：加密支持 in-place（`src==dst`）；skcipher 以 `assoclen` 前跳；tag 写在
  `dst + assoclen + cryptlen`。
- `crypto/skcipher.c:50-51,81-82`：`walk->iv = req->iv; walk->oiv = req->iv;`（**IV 缓冲被别名，无内核副本**）。
- `crypto/cbc.c:17-47`（加密 in-place/segment）：`crypto_xor(iv, src, bsize); … memcpy(iv, dst, bsize);`
  与 `memcpy(oiv, iv, bsize)`——**末块链值写回调用者 IV 缓冲**；解密路径 71-88 行同样写回末密文块。

---

## 2. 机制判定

### 2.1 症状先验（为什么必然是“帧级/密钥级”而非单一 cipher 数学）

板侧 CBC 与 GCM **同型**失败（EBADMSG），且 peer 只在 CBC 轮出现乱码帧、GCM 轮数据面无报错；
peer 的 `bad packet ID` 在 OpenVPN 2.4.7 中只会在 HMAC 通过并成功解密后出现（§1.3）。
因此至少存在：
1. 一个**与 cipher 无关的 RX 侧缺陷**（板侧两种 cipher 均 EBADMSG）；
2. 一个**仅 CBC 的 TX 侧缺陷**（peer 收到的 CBC 帧 HMAC 对、明文首块错）。

### 2.2 D-1：RX `cryptlen` 少算 auth tag（两种 cipher）

恢复源码（修复前 `ovpn_crypto.c` `ovpn_decrypt_one`）：
- GCM V2：`ovpn_transform(d, sg, 8, len - 8 - authsize, iv, false)`；
- GCM V1：`ovpn_transform(d, sg, 4, len - 4 - authsize, iv, false)`；
- CBC：`ovpn_transform(d, sg, ivlen, len - hdr - authsize - ivlen, ct, false)`。

而 SG 流是 `[AAD][ciphertext][tag]`（tag 是 SG 的最后 authsize 字节）。按 §1.4，`cryptlen` 必须包含 tag：
authenc 会取 `cryptlen - authsize` 作为真正密文，并在 `assoclen + cryptlen - authsize` 处读 tag。
少算 authsize 后：
- HMAC 输入少一个 tag 长度（CBC）/ GCM 把密文尾部当 tag；
- tag 读取位置比真实 tag 提前 authsize 字节（落在密文内）；
→ `crypto_aead_decrypt` **必然返回 -EBADMSG**。与板侧 39 条 `decrypt error -74` 完全一致。

厂商语义（§1.2）：`crypto_transform` 的 `cryptlen = param_3 - assoclen`，而 `param_3` 在 CBC 为
`skb->len-hdr`、在 GCM 为 `skb->len`——两者都 **包含 tag**。恢复实现属移植偏差。

### 2.3 D-2：CBC TX IV 别名（仅 CBC）

恢复源码（修复前）`ovpn_xmit_prep_cbc`：
```
dst = pkt + prefix + authlen;          /* 线上 IV 位置 */
memcpy(dst, iv, ivlen);                /* 把 per-CPU scratch 拷到线上 */
...
ret = ovpn_transform(d, sg, ivlen, plain + 4, dst, true);   /* ← 传 dst */
```
`dst` 是 skb 内的 IV 字节区，同时被当作 `aead_request_set_crypt()` 的 IV 参数。内核 6.18：
`skcipher_walk` 直接把 `req->iv` 当作工作 IV（`skcipher.c:50-51,81-82`），CBC 加密把**末块链值写回该缓冲**
（`cbc.c:22-24/47`）。因此加密完成后：
- 线上 IV 区 = 链值（被覆盖），不再是加密时使用的随机 IV；
- authenc 的 HMAC 在 skcipher 之后生成、覆盖 `req->dst`（`authenc.c:183/218`），所以 **HMAC 覆盖的是被覆盖后的 IV**；
- peer 用 wire IV 解密：CBC 性质决定仅**首 16 B 明文块**被破坏（`P1' = P1 xor IV_wire xor IV_used`），
  其余块与填充全部正确。

peer 看到的首块 = `pid(4B) || IP 头前 12B`，故 `pid` 为随机值（`bad packet ID`），第 5 字节为随机
IP version（`unknown IP version=10/11/3`），与板级 peer 日志逐字吻合。

厂商实现（§1.2 `0x102770`）把 **per-CPU scratch 指针**作为 IV 参数（`uVar13`），线上副本在加密前已
`memcpy` 固定；scratch 被内核写回链值正是恢复报告“待证 9（每 CPU IV 复用）”的**真正机制**——这是厂商
行为，不是缺陷；我们的修复必须复现它（见 §3、§7）。

### 2.4 板级症状的完整映射

| 板级观察 | 机制 |
|---|---|
| 板 dmesg 39×`decrypt error -74 (EBADMSG)`（CBC+GCM） | D-1：peer→板所有帧解密失败 |
| peer CBC `bad packet ID` + `unknown IP version` | D-2：板→peer 的 CBC 帧首块（pid+IP 头前半）损坏 |
| peer GCM 轮数据面无报错 | GCM TX 的 nonce 是栈缓冲（`0x102998`），无 D-2；帧本身可被 peer 正确解密 |
| 双向 ping 0/5、`nothing received for a while` 每 10 s 重连 | D-1 使 peer 的回包/keepalive 全部解不开；CBC 轮板侧请求也因 D-2 被 peer 丢弃 |
| 控制面全 PASS | 控制通道走 ppp 用户态 + 内核 `/dev/ovpn` 事件，不经过这两个缺陷路径 |

补充：peer 的 CBC HMAC 能通过，独立证明**官方 ppp 传入的密钥半区/key_dir 正确、内核 authenc 密钥安装正确**；
缺陷仅在 IV 传递方式与 RX 长度计算。

---

## 3. 修复（最小、可回退、逐条可追溯）

### 3.1 修改点（`$R/ovpn/ovpn_crypto.c`，其余文件零改动）

| # | 位置 | 修复前 | 修复后 | 依据 |
|---|---|---|---|---|
| F-1 | `ovpn_xmit_prep_cbc` | `ovpn_transform(d, sg, ivlen, plain + 4, dst, true)` | `…, iv, true)`（per-CPU scratch 指针） | REA `0x102770`（uVar13）；6.18 `cbc.c:22-24/47`、`skcipher.c:50-51/81-82` |
| F-2 | `ovpn_decrypt_one` GCM V2 | `cryptlen = len - 8 - authsize` | `len - 8` | REA `0x1016ec` GCM 分支；`aead.h:493-510`；`authenc.c:239-261` |
| F-3 | `ovpn_decrypt_one` GCM V1 | `cryptlen = len - 4 - authsize` | `len - 4` | 同上 |
| F-4 | `ovpn_decrypt_one` CBC | `cryptlen = len - hdr - authsize - ivlen` | `len - hdr - ivlen` | REA `0x1016ec` CBC 分支；同上 |

完整 diff：`$D/fix/ovpn_crypto.diff`（`43fe0566…`）。修复源码：`$D/fix/ovpn_crypto.c.fixed`
（`289ea7fb91419d62b3f02534ac44afa48c72acb04391aaeb99e0aace45dfaa73`）；修复前源码：
`$D/fix/ovpn_crypto.c.prefix`（`dc00f8cc…`，与恢复报告及 Boot #50/#51 构建源码一致）。

### 3.2 为什么 F-1 不改变厂商线格式

- 线上 IV 仍是“per-CPU scratch 当前内容”（修复前后都在加密前 `memcpy` 到线上），唯一区别是**传给 cipher
  的缓冲**不再与线上副本别名；
- 内核把链值写回 scratch 后，下一包的线上 IV 即上一包末块链值（厂商待证 9 的真实行为）；QEMU 中连续两包
  （pid 1、2）均被 OpenVPN 2.4.7 语义正确解密，证明该复用行为可互通；
- GCM/CBC V1 路径、null-crypto 路径、控制面、MSS/统计/EAGAIN drain 均未触碰。

### 3.3 既有修复保持

- 集成波次 D-6（`ovpn_socket_drain_rx` 在 EAGAIN/NOT-ACTIVE 早退前调用）仍在
  `$R/ovpn/ovpn_socket.c:770/778/838/981`，本波未改该文件；
- `ovpn_netdev.c`/`ovpn_socket.c`/`ovpn.h` 哈希与 Boot #51 构建一致。

---

## 4. 构建（内核 #147，symvers 纪律）

- 工具链：`/home/free/openwrt-ppe-nss/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`
  （OpenWrt GCC 14.4.0；与构建内核的 toolchain 实例 build-id 不同，构建时出现一次
  “compiler differs” 警告——同版本 GCC，模块加载/运行正常，见 §7 待证 4）。
- 命令：
  ```
  make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- M=$R/ovpn modules -j8
  ```
- `Module.symvers` 纪律：构建前备份（`b2d2f7c8…` / 565,219 B），构建后**立即恢复**并复核：
  `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b`（恢复后实测一致）。
- 产物：
  - `$R/ovpn/ovpn.ko` = **`ea47284c0c77d74b0b71c4da5ac93868b5945a5505550b001db3286c5bbcde5f`** / **511,376 B**
  - `modinfo`：`license=GPL`、`depends=`、`name=ovpn`、`vermagic=6.18.60 SMP mod_unload aarch64`
  - `nm -u`：108 个未定义符号，全部为内核导出；**0** 个 `packet_hook/switch/phy_helper/en7581_fp/bridge2/imq`
    等冻结模块符号。
  - 对照：修复前 `e59b61cf…` / 511,408 B（`$D/artifacts/ovpn.ko.e59b61cf.prefix`，即 Boot #51 板上模块）。

---

## 5. QEMU 真实密文复现与验证（S-5）

### 5.1 Harness 设计

- 最小 initramfs（非生产 110 MB rootfs）：`/init` + `/ovpn.ko` + `/ovpn_selftest`；内核 #147
  `Image.gz`（`1d9d8c86…`）+ `virt-qemu-2g2c.dtb`；QEMU 8.2.2 `-M virt -cpu cortex-a53 -m 2048 -smp 2`。
- `/init` 源码 `$D/src/ovpn_realpeer.c`（`3c922c56…`），以 OpenWrt aarch64 musl 静态链接
  OpenSSL 3 `libcrypto.a`，实现 **OpenVPN 2.4.7 数据通道语义**（§1.3）：
  - 受控 256 B 密钥材料；每条 128 B 半区 `[cipher key 0x00..][auth key/salt 0x40..]`；
  - P_DATA_V2（4 B 头）+ 4 B 短 pid；CBC = `[hdr][HMAC32][IV16][AES-256-CBC(pid||pt||PKCS#7)]`；
    GCM = `[hdr][pid][tag16][ct]`，nonce=`pid||salt8`，AAD=`hdr||pid`；
  - TX：AF_PACKET 注入 IPv4/UDP 帧 → 模块 `ndo_start_xmit` → 从 peer UDP socket 收密文 → 按 2.4.7 语义解密；
  - RX：按 2.4.7 语义构造密文帧 → 发给内核 socket → 模块解密并交付 → `0x89f0` rx 计数校验；
  - 覆盖 `key_dir=1`（client/inverse）与 `key_dir=0`（server/normal）、ADD 直填 vs `CHANGEIVPROTO`、
    负载 84/100/128 B（CBC 填充分支）；另跑交付的 null-crypto `ovpn_selftest`。
- 证据：`$D/qemu/init`（`1ddeb510…`）、`initrd-prefix.cpio`（`9f2dc5f2…`）、`initrd-fixed.cpio`
  （`038c3f4a…`）、`run_one.sh`。

### 5.2 修复前（板同版模块 `e59b61cf`）——精确复现板级症状

日志 `$D/logs/prefix_run.log`：

| 轮 | 结果 |
|---|---|
| nullv2（cipher none / auth none） | **PASS**（harness 自检 + 模块 null 路径） |
| cbc-cli（84B，key_dir=1） | TX：peer HMAC 通过、解密成功，但 **首 16 B 与注入不符、其余 96 B 完全一致**（DIAG “CBC first-block corruption”，pid=2650498437 / 3564642425）；RX：**EBADMSG**（`rx_packets 0→0`） |
| gcm-cli（84B） | TX：**PASS**（pid 1/2、tag 校验通过）；RX：**EBADMSG** |
| cbc-len100/len128 | TX 首块损坏；RX EBADMSG |
| gcm-len128 | TX PASS；RX EBADMSG |
| cbc-srv（key_dir=0） | TX 首块损坏；RX EBADMSG |
| gcm-srv（key_dir=0） | TX PASS；RX EBADMSG |
| 交付 null selftest | **PASS**（与真实密文路径独立） |

汇总：**111 PASS / 23 FAIL**；失败全部为真实密文：5×CBC TX 首块损坏、9×RX（每条 2 项断言，CBC 5 + GCM 4 条 EBADMSG）。
板侧 dmesg 的 `decrypt error -74` 在此由模块原样打印（日志内可见）。

### 5.3 修复后（`ea47284c`）——全绿

日志 `$D/logs/fixed_run.log`（同一 harness、同一密钥矩阵）：

```
nullv2 PASS | cbc-cli PASS | gcm-cli PASS | cbc-len100 PASS | cbc-len128 PASS
gcm-len128 PASS | cbc-srv PASS | gcm-srv PASS
PASS: delivered ovpn_selftest (null crypto) exit=0
RESULT PASS: 134 pass, 0 failure(s)
```

即：CBC 与 GCM 双方向真实密文（TX 加密→2.4.7 语义解密；2.4.7 语义加密→模块解密交付）、两种
`key_dir`、三种长度、以及 null-crypto 回归全部通过；无 WARN/BUG/EBADMSG。

### 5.4 生产 initrd 级 QEMU 复核

- 以 Boot #51 initrd（`b6c836f2…`，1178 成员）为基座，仅替换
  `lib/modules/6.18.60/misc/ovpn.ko` 与 `ros/lib/modules/6.18.60/misc/ovpn.ko` 两个成员：
  - 输出 `initrd-boot52-k147-ovpnfix-r13.cpio` = **`a1e80016912f03b0e9bb8a080f1d5bf80939a91935428e9589b02ecbf61a0921`**
    / **109,750,764 B**（比重建前小 64 B）；
  - 工具 `$D/stage/mkinitrd_replace_ovpn.py`；证明 JSON 断言：非目标成员逐字节相同、目标载荷=新 ko、
    `/init` 仍为 `a61e2478…`、1178 成员、解析到 TRAILER。
- QEMU #147 启动该 initrd（生产 RouterOS 用户态 + 12 模块）：`uname -a` = `6.18.60 #147`；
  `insmod /ros/lib/modules/6.18.60/misc/ovpn.ko` rc=0；`/dev/ovpn` 为 `10:251`；
  `/ros/lib/ovpn_selftest` **RESULT PASS: 0 failure(s)**。证据 `$D/logs/prod_qemu_retest.txt`。

---

## 6. 板级复测门（Boot #52 类，随下一窗口执行）

> 本波**未上板**；板卡 OFF。以下为可直接执行的复测门。

### 6.1 镜像

- 复测 initrd：`$D/stage/initrd-boot52-k147-ovpnfix-r13.cpio`
  （`a1e80016…` / 109,750,764 B）。
- 成员规格（相对 Boot #51 仅两处变化）：

| 成员 | 规格 | sha256 |
|---|---|---|
| `init` | 847,120 B / 0755 | `a61e2478c6b48bb354b24723f0bb065161e6437ba7da453c04f70261e53eef20`（不变） |
| `lib/modules/6.18.60/misc/ovpn.ko` | **511,376 B / 0644** | **`ea47284c0c77d74b0b71c4da5ac93868b5945a5505550b001db3286c5bbcde5f`** |
| `ros/lib/modules/6.18.60/misc/ovpn.ko` | 同上 | 同上 |
| `ros/lib/ovpn_selftest` | 308,728 B / 0755 | `e5fc4a6e…`（不变） |
| 其余 1174 成员 | 原始字节 | 不变（证明 JSON `stage/initrd_boot52_proof.json`） |

- FIT 重建（下一窗口）：复制 Boot #51 ITS
  `$S/mom_impl/fit_rebuild/build/xg-md-fwdfast-p0-wp12s11r12-boot51.its`，仅把
  `ramdisk { data = /incbin/("initrd-boot51-k147-ovpnfix-trim563.cpio") }` 指向新 initrd（或把 ITS 中文件名
  替换），以同一 `mkimage` 生成新 ITB；kernel 成员仍为 `Image.gz-k147`（`1d9d8c86…`），fdt 仍为
  `dtb-k146-br2.dtb`（`83ba0217…`）。装载地址沿用 **0x87000000**（0x86000000 与 0x88000000 禁用）；
  新 initrd 比 Boot #51 小 64 B（FIT 随成员尺寸相应缩小，实际以 mkimage 产物为准），
  `fit_layout_check_boot51.py` 的余量判据只会更宽松。

### 6.2 门禁（与 Boot #51 Gate 2 同构）

- peer：OpenWrt `192.168.70.2`，OpenVPN 2.4.7 服务端（UDP 1194，tun `192.168.98.1/24`，`auth SHA256`），
  两轮：CBC `AES-256-CBC` → GCM `AES-256-GCM`；PKI/防火墙放行同 Boot #51 §6.1。
- 板卡（RAM-only）：
  ```
  /tool fetch url="http://192.168.70.2:8080/ca.crt" ...
  /certificate import ...
  /interface ovpn-client add name=b52oc connect-to=192.168.70.2 port=1194 mode=ip \
      user=... password=... certificate=client.crt_0 auth=sha256 verify-server-certificate=no
  /ip address add address=192.168.98.2/24 interface=b52oc
  /ping 192.168.98.1 count=5
  /interface ovpn-client monitor [find name=b52oc] once
  ```
- **PASS 判据**（两轮分别判定）：
  1. `add` 亚秒返回；对象建立；`ovpn.ko` refcount=1；`/ros/dev/ovpn` 在位；monitor `connected`；
  2. **双向 ICMP 各 5/5**；
  3. 板 dmesg **0 条** `ovpn_process_rx: decrypt error`、0 条 `rx skb is not ready, dropping`（由该错误引发者）；
  4. peer 日志 **0 条** `bad packet ID` / `unknown IP version`；
  5. 隧道内 TCP fetch 内容正确；`0x89f0` 四计数双向增长；
  6. 附加回归：板上 `/ros/lib/ovpn_selftest` `RESULT PASS: 0 failure(s)`；
  7. 清理后 netdev/地址/会话消失，peer 记录断开；无 crash/BUG。
- 回退：恢复 Boot #51 FIT（`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12s11r12-boot51.itb`，`e9b97f20…`）。

---

## 7. 待证（Explicit Unknowns）

| # | 项 | 现状 | 下一步 |
|---:|---|---|---|
| 1 | **板级最终判定** | 本波零上板；QEMU 已全绿 | Boot #52 类复测（§6） |
| 2 | V1（P_DATA_V1）CBC/GCM 与 TCP 模式 | 本波只门 V2/UDP（板级 ppp 协商 IV_PROTO=2）；V1+GCM AAD 已据 2.4.7 源码确认厂商 4B 正确（修正恢复报告待证 1） | 如未来需 V1/TCP 互通，按同 harness 扩展 |
| 3 | 每 CPU IV 复用（恢复报告待证 9） | 机制已在 §2.3 证实为“内核把 CBC 链值写回 scratch”，修复后线格式=厂商行为；QEMU 连续包互通 | 若需逐字节对照官方板级 pcap，可在板级复测时抓取（非阻断） |
| 4 | 构建工具链 build-id | 内核由 `toolchain-0336f60730` 构建，本模块由同版本 GCC 14.4.0 的 `toolchain-15f71509c9` 构建（build 警告一次）；模块加载/运行/QEMU 全通过 | 若集成波次用规范工具链实例重编，模块哈希会变化，需重跑 §5 门禁并更新 §6.1 |
| 5 | 官方 ppp 的 ADD 原始字节（key_dir/密钥半区） | 未在板上抓取 ioctl；但 peer CBC HMAC 通过已反证密钥半区/key_dir 正确，D-2 为 IV 传参问题 | 如需完全闭环，可在板级复测时以 ftrace/kprobe 记录一次 ADD（非阻断） |
| 6 | 0x89f0 统计低 32 位回绕等旧待证 | 本波未触碰 | 维持恢复报告待证 7 |

---

## 8. 交付清单与自校验

交付根 `$D = $S/mom_impl/ovpn_dataplane`：

```
artifacts/ovpn.ko.e59b61cf.prefix    511,408 B  修复前（Boot #51 板上模块）
artifacts/ovpn.ko.ea47284c.fixed     511,376 B  修复后（本波构建）
fix/ovpn_crypto.c.prefix             dc00f8cc…  修复前源码
fix/ovpn_crypto.c.fixed              289ea7fb…  修复后源码
fix/ovpn_crypto.diff                 43fe0566…  最小 diff
src/ovpn_realpeer.c                  3c922c56…  QEMU 真实密文 harness 源码
src/ovpn_crypto.c.fixed              289ea7fb…  （同 fix/）
qemu/init                            1ddeb510…  aarch64 静态 harness 二进制
qemu/initrd-prefix.cpio              9f2dc5f2…  修复前模块版 initramfs
qemu/initrd-fixed.cpio               038c3f4a…  修复后模块版 initramfs
qemu/run_one.sh                                  QEMU 启动脚本
logs/prefix_run.log                             修复前差分证据（111 PASS/23 FAIL）
logs/fixed_run.log                              修复后 134 PASS/0 FAIL（含 selftest）
logs/qemu_fixed_8rounds.log                     修复后第二轮重复（133 PASS，无 selftest）
logs/prod_qemu_retest.txt                       生产 initrd QEMU 复核
stage/initrd-boot52-k147-ovpnfix-r13.cpio       a1e80016…  板级复测 initrd
stage/initrd_boot52_proof.json                  成员替换证明
stage/mkinitrd_replace_ovpn.py                  字节保真 cpio 替换工具
stage/run_retest/console.log                    生产 initrd QEMU 串口日志
wp12s11r13_ovpn_dataplane.md                    本报告
SHA256SUMS                                      全目录清单（自校验）
```

- 源码树 `$R/ovpn/`：仅 `ovpn_crypto.c` 变化（`dc00f8cc…` → `289ea7fb…`），其余 8 个文件与 Boot #51
  构建源码逐字节一致；`ovpn.ko` 已更新为 `ea47284c…`。
- 仓库（拆分后 `opros_fwdfast` 新结构）：
  - 代码修复提交 **`a5ec5d8450ac8f1425e3bf2609ff368f25b8a3c7`**：修改
    `modules/ovpn/ovpn_crypto.c`（`dc00f8cc…`→`289ea7fb…`）、新增
    `modules/ovpn/tools/ovpn_realpeer.c`（`3c922c56…`），并同步
    `modules/README.md`、`modules/SHA256SUMS.modules`、根 `SHA256SUMS`；
  - 本报告入库路径 `docs/recovery/wp12s11r13_ovpn_dataplane.md`（文档提交
    `46e657e2ca233da4d8281291214e77f9109f7a42`）；
  - 双远端（origin GitLab + github）推送，并以 `git ls-remote` 复核。

### 验收声明

- 本报告全部内核/厂商行为结论均可追溯到官方 `ovpn.ko` 的 REA 函数地址与语料文件（`$P/0x…c`）；
  API/线格式结论追溯到 6.18.60 源码行号与 OpenVPN 2.4.7（tag v2.4.7）源码行号。
- 缺陷机制由 REA 推断 + QEMU 受控密钥实验双向确认；修复前后的差分证据（同 harness、同密钥）见
  `logs/prefix_run.log` 与 `logs/fixed_run.log`。
- 本波未上板、未 flock、未修改官方二进制；对内核只做 `M=` 单模块构建并已恢复
  `Module.symvers` 基线；仓库提交与双远端推送见 §8（拆分后新结构）。
- 未证实项一律列入第 7 节，未以猜测填充。
