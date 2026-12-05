# wp12s11r9 · Boot #50 FIT / initrd 规格说明（MACsec 部分）

- 文档 ID：`WP12S11R9-BOOT50-FITSPEC-20261206`
- 用途：把 **内核 #147 + macsec.ko** 并入 Boot #50（与并行 mesh/ovpn 波次合并后的最终 FIT）；本文件只定义 MACsec 相关成员与规则，不替代集成波次的最终 ITS。
- 依据：`$S/mom_impl/macsec/wp12s11r9_macsec_impl.md` §3/§4/§6；r8 调研 §4.2（安装路径）与 §7.1（板级门禁）。

## 1. 身份

| 对象 | sha256 | 大小 | 来源/说明 |
|---|---|---|---|
| 内核 #147 `Image.gz` | `1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5` | 17,089,243 | **`$D/fit/Image.gz-k147`**（`$D/build/` 同哈希原件）；banner `#147 SMP Sat Dec  5 23:41:18 CST 2026` |
| `macsec.ko` | `a985c919bcc5280a61f370a0913d2b72d4b836423618387d77fd13e7fc5943dd` | 454,456 | **`$D/fit/macsec.ko`**（`$D/build/` 同哈希原件）；vermagic `6.18.60 SMP mod_unload aarch64` |
| 参考 initrd（QEMU 验证件） | `7113a84047ad2e001d8218121d3cc3667c598a324b8d1a91e99811a0ec46fc10` | 118,544,492 | `$D/qemu/initrd-macsec-k147-v4.cpio` = 生产 initrd `c3d878e3…` + 4 成员 |
| 静态 helper（仅 QEMU 排障） | `12caae0dc19204d2d8932817ce701290a463c6d0a2575cb8f4db3785fad685c9` | 408,904 | `ros/lib/macsec_probe`；**板级 Boot #50 可不放** |
| `Module.symvers` 基线 | `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b` | 565,219 | #147 新基线（+3 macsec 模块自身 GPL 导出；见实施记录 §3.3） |

## 2. FIT（ITS）规格

kernel 成员用 #147；fdt/ramdisk 沿用集成波次的生产件：

```
/dts-v1/;
/ {
    description = "xg-md-fwdfast-p0-wp12s11r9-macsec";
    #address-cells = <1>;
    images {
        kernel {
            description = "k";
            data = /incbin/("$D/fit/Image.gz-k147");
            type = "kernel"; arch = "arm64"; os = "linux";
            compression = "gzip";
            load = <0x82000000>; entry = <0x82000000>;
        };
        fdt {
            description = "d";
            data = /incbin/("<集成波次生产 DTB>");
            type = "flat_dt"; arch = "arm64"; compression = "none";
            load = <0x8fc00000>;
        };
        ramdisk {
            description = "r";
            data = /incbin/("<集成波次最终 initrd>");
            type = "ramdisk"; arch = "arm64"; os = "linux";
            compression = "none";
            load = <0x90000000>;
        };
    };
    configurations { default = "conf";
        conf { kernel = "kernel"; fdt = "fdt"; ramdisk = "ramdisk"; };
    };
};
```

- load/entry/地址沿用 Boot #49 FIT（`b4729890…`）家族：kernel `0x82000000`、fdt `0x8fc00000`、ramdisk `0x90000000`。
- **bootargs 不变**：保持生产 12 模块 `ros.insmod=/packet_hook.ko,/phy_helper.ko,/switch.ko,/bridge2.ko,/air_en8811h.ko,/en7581_fp.ko,/xt_misc.ko,/cls_fw.ko,/ebtables.ko,/ebtable_filter.ko,/ebtable_nat.ko,/portinfo.ko`。
  - **不要**把 `macsec.ko` 加入 `ros.insmod`：官方语义是 `/nova/bin/dot1x` 在 `/interface macsec add` 时按 `/lib/modules/<release>/kernel/drivers/net/macsec.ko` 自主 insmod（QEMU 已证，实施记录 §5.2）。
  - 排障 boot 可在临时 bootargs 增加 `/macsec.ko`（initrd 可选成员，见 §3），正式 Boot #50 不启用。

## 3. initrd 成员规则（与 mesh/ovpn 波次合并时）

在最终生产 initrd 中**新增**（原成员逐字节不变）：

| 成员名 | mode | 内容 |
|---|---|---|
| `lib/modules/6.18.60/kernel/drivers/net/macsec.ko` | 0644 | `macsec.ko`（官方 dot1x insmod 路径，必需） |
| `ros/lib/modules/6.18.60/kernel/drivers/net/macsec.ko` | 0644 | `macsec.ko`（交付镜像/核对，建议保留） |
| `ros/macsec.ko` | 0644 | 可选预载路径（排障用；正式 bootargs 不引用） |
| `ros/lib/macsec_probe` | 0755 | 可选：QEMU 排障 helper；板级 Boot #50 可不放（放了不影响） |

- 插入方法（已验证，保持既有成员字节不变）：
  ```bash
  python3 -I $S/bridge2_ko/tools/mkinitrd_add.py <生产 initrd> <输出 initrd> \
    "lib/modules/6.18.60/kernel/drivers/net/macsec.ko=$D/build/macsec.ko" \
    "ros/lib/modules/6.18.60/kernel/drivers/net/macsec.ko=$D/build/macsec.ko" \
    "ros/macsec.ko=$D/build/macsec.ko" \
    "ros/lib/macsec_probe=$D/tools/macsec_probe@755"
  ```
- 父目录 `lib/modules/6.18.60/kernel/drivers/net/` 与 `ros/lib/modules/6.18.60/kernel/drivers/net/` 在生产 initrd 中已存在（v4 构造时程序化核对 1,569 个原成员逐字节不变）。
- 与 mesh/ovpn 合并顺序：先合并对方模块成员，再追加本表成员；同名冲突时以本表路径为准（`macsec.ko` 不与 mesh/ovpn 模块重名）。

## 4. 板级门禁

直接引用实施记录 §6.2 的 Boot #50 门禁文本（拓扑 ether3↔peer eth4、peer `wpa_supplicant-macsec -D macsec_qca` CAK/CKN、CLI 序列、`monitor [find name=…] once`、`print stats`、双向 ping 5/5、peer tcpdump 0x88E5/明文对照、清理判据）。

## 5. 回退

- 内核：Boot #49 FIT（kernel #146 `b73a1054…` + bridge2）可直接回退；#146 `Image.gz` 保留在 `$S/bridge2_ko/build/Image.gz-k146`。
- 配置：`$K/.config` 回退为 `$D/prestate/dotconfig.k146`；官方交付 defconfig 回退为 `$D/prestate/delivered_defconfig.k146_prebridge2`（或 `git checkout -- kernel/config/xg-040g-md-realdev.config`，未 commit）。
- initrd：删除上表 4 个成员即回到 Boot #49 行为（macsec 功能不可用，`/interface macsec add` 退回 `status="invalid"`）。

## 6. 待证

- 最终 FIT 的集成波次 DTB 与 initrd 哈希由集成波次生成并登记；本文件只固定 MACsec 成员与内核身份。
- 板级 MKA/数据流见实施记录 §7 待证 1–3。
