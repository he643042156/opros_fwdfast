# WP12S11R4 · canonical en7581_fp 树合并记录（Boot #47 预步骤）

- 日期：2026-12-05（CST，ax3lab）
- 目的：把 B-02 模块补丁从隔离的 `en7581_fp_work_b02` 合并回 canonical
  `en7581_fp_work_lag`，并用字节身份证明 canonical 树可重建交付模块。
- 补丁：`$S/acceptance_726/bridge2_fidelity/patch_proposal/0001-en7581-fp-frame-types-pvc-acc-frm.patch`
  = `71673605cde11113e9a0968f5295effd60217d6b402f0f29a4e8add9ca91569d`。

## 1. 合并动作与源码身份

| 对象 | 合并前 | 合并后 |
|---|---|---|
| `en7581_fp_work_lag/en7581_gsw.c` | `907427d75272376ac4a85704616392b0c41952ed51b94a4d774819e9be896bed` | `0b19e2cffa6aad4441da1bc0deb06d062ffd33ff8ac73ff2e2680e6a66ed1705` |
| `en7581_fp_work_lag/en7581_fp.ko` | `5b900d15a6c4d38b86903bd75bb66cc7370cf257115282e17c1b758dcb813ce0`（1,355,264 B） | 见 §2 |
| `en7581_fp_work_b02/en7581_gsw.c` | `0b19e2cf…`（未改动） | `0b19e2cf…` |
| `en7581_fp_work_b02/en7581_fp.ko` | `9b87d899…`（未改动） | `9b87d899…` |

- 合并后两树 **全部 `.c/.h` 源清单（20 文件）逐字节一致**（`diff` 为空，
  证据 `00_prestep/raw/lag_src_manifest_post.txt` 与 `b02_src_manifest2.txt`）。
- 补丁在两树均以 `patch -p1 --dry-run` 预检后应用；`patch -p1 -R --dry-run` 可回退。

## 2. 构建身份（canonical 树）

构建配方（与实现波同源）：

```
export PATH=$T/bin:$PATH STAGING_DIR=$T      # $T=...toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
make -C $K M=$L KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers \
  $W/phy_helper/Module.symvers $W/packet_hook/Module.symvers" \
  ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```

- **在 `en7581_fp_work_b02` 原位 clean 重建**：`en7581_fp.ko` =
  `9b87d899dc4f8bf8e383cb7db14ea0dd5f8aa4edf1cc3c73599b973f1eaa6450`
  / 1,359,848 B，与交付成员 **逐字节一致**（模块构建确定性成立）。
- **canonical `en7581_fp_work_lag` 原位 clean 重建**：`a30f3448…` / 1,359,848 B，
  与 `9b87d899…` 仅差 429 字节；差异全部位于 DWARF 调试字符串
  （`DW_AT_name`/`comp_dir` 含构建目录 `en7581_fp_work_lag` vs
  `en7581_fp_work_b02`）及由调试节派生的 GNU build-id。
  `objcopy --strip-debug` 后仅剩 20 字节 `.note.gnu.build-id` 差异；
  `.text/.rodata/.data/.modinfo/.gnu.linkonce.this_module` 等功能节一致。
- **canonical 树同路径映射重建**：追加
  `KCFLAGS="-fdebug-prefix-map=$L=$B"` 后 clean 重建得到
  `9b87d899dc4f8bf8e383cb7db14ea0dd5f8aa4edf1cc3c73599b973f1eaa6450`
  / 1,359,848 B，与交付成员 **逐字节一致**。canonical 树当前保留该字节一致件。
- 结论：源码级合并成立；交付件 `9b87d899…` 可由 canonical 源码 + 记录配方
  字节复现。构建目录路径会进入 DWARF/build-id，这是本内核
  （`CONFIG_DEBUG_INFO_REDUCED=y`）的已知路径敏感性，不影响加载/运行。

## 3. Module.symvers 纪律

- 每次单模块构建前后均备份并恢复 `$K/Module.symvers`，复核
  `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（#142 不变）。
- 证据：`00_prestep/raw/Module.symvers.k142.backup*` 与构建日志。

## 4. FIT 成员独立证明（Boot #47 用）

`dumpimage -T flat_dt -p N` 独立提取 `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12s11r4-b02.itb`
（`6a61f872b7f468a6d5c71d206c4ee1655e626f6a37e8c7d8384d94d1bae818db`
/ 127,523,887 B）：

| 成员 | sha256 | 大小 |
|---|---|---|
| kernel (#142) | `44b7a4143a546c7077d7716609a51577f5a9fb7f89d8b3edf6553070e424c74e` | 17,210,099 B |
| fdt | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 24,281 B |
| ramdisk | `64961af3a6954564410a24ae8f4c88b788f08ff4e2f71e3bcc14ad4bb90efb5a` | 110,287,708 B |

对 ramdisk 做 newc 逐成员扫描（1,567 成员）：`ros/en7581_fp.ko` =
`9b87d899…` / 1,359,848 B（证据 `00_prestep/initrd_member_check.txt`、
`verify_initrd_member.py`）。

（记录结束）
