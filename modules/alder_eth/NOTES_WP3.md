# WP3 notes - UNIPHY, MHT, SSDK/GCC clocks, resets

Status: **WP3 complete; self-validated throwaway build rc=0, zero compiler
warnings from the WP3 translation units.**  Three files were added to
`work/fwdfast_kmod/alder_eth/` exactly as listed in `RECOVERY_PLAN.md` §WP3:

| File | LOC | Vendor range covered |
|---|---:|---|
| `alder_clk.c` | 687 | SSDK/GCC clock provider, clock enable/rate/parent helpers, speed-clock mapping (0x112f90-0x113b78) |
| `alder_uniphy.c` | 1505 | UNIPHY bring-up, MAC-mode selection, afe register programming, resets (0x1123a4-0x115708) |
| `alder_ssdk_mht.c` | 1072 | Miami/MHT SerDes + indirect-MII + MHT GCC clock + pinmux (0x107c68-0x10b2c0) |

No WP1 header, no WIP stub, no Makefile, no kernel file was modified.
Vendor source of truth: Ghidra pseudocode for `alder_eth.ko` 7.26beta7 plus
instruction-level disassembly of the vendor `.ko` for every call whose
arguments Ghidra dropped.  Vendor static tables were decoded from
`.rodata`/`.data`/`.rodata.cst4` with an ELF relocation resolver; the decoded
values are embedded in the three files and documented below.

---

## 1. Function coverage (88/88)

All 88 `uniphy_clk` functions from `inventory.tsv` are implemented in source.
`static` helpers may be inlined (and therefore absent from `nm`), and four
Ghidra-only helpers were given descriptive static names; both cases are marked
below.

### 1.1 `alder_ssdk_mht.c` (30/30)

| Vendor addr | Vendor symbol | Source symbol |
|---|---|---|
| 0x107c68 | `mht_interface_uqxgmii_mode_set` | same |
| 0x1081e8 | `mht_uniphy_mode_check` | same |
| 0x108230 | `mht_port_speed_clock_set` | same |
| 0x1082d0 | `mht_uniphy_xpcs_speed_set` | same |
| 0x108358 | `mht_uniphy_uqxgmii_function_reset` | same |
| 0x108408 | `mht_uniphy_xpcs_autoneg_restart` | same |
| 0x1084f8 | `mht_port_link_update` | same |
| 0x1085d0 | `qca_mht_mem_ctrl_set` | same |
| 0x108650 | `qca_mht_serdes_addr_get` | same |
| 0x1086c8 | `qca_mht_ephy_addr_get` | same |
| 0x108740 | `qca_mht_port_id_get` | same |
| 0x108790 | `qca_mht_cfg_addr` | same |
| 0x10a3a0..0x10a5d0 | `ssdk_mht_clk_is_asserted/assert/deassert/enable/disable/reset` | same |
| 0x10a608/0x10a670 | `ssdk_mht_port_clk_reset/en_set` | same |
| 0x10a6f0 | `ssdk_mht_gcc_clock_init` | same |
| 0x10ac18 | `ssdk_mht_port_clk_rate_set` | same |
| 0x10acf8 | `FUN_0010acf8` | static `FUN_0010acf8` (inlined, type-3 pin records unused in this image) |
| 0x10ad14 | `ssdk_mht_pinctrl_init` | same |
| 0x10b040/0x10b0e0/0x10b170 | `qca_mht_mii_read/write/update` | same |
| 0x10b1c4/0x10b230 | `qca_mht_mii_field_get/set` | same |
| 0x10b2c0 | `FUN_0010b2c0` | non-static `FUN_0010b2c0` (called by WP2 `qca81xx_phy_speed_fixup`) |

### 1.2 `alder_clk.c` (21/21)

| Vendor addr | Vendor symbol | Source symbol |
|---|---|---|
| 0x112f90/98/fc0 | `uniphy_clks_recalc_rate/determine_rate/set_rate` | same |
| 0x112ff0 | `FUN_00112ff0` | static `alder_clk_prepare_enable` |
| 0x113030 | `FUN_00113030` | static `alder_uniphy_clock_enable` |
| 0x1130b0 | `FUN_001130b0` | static `alder_port5_clock_parent_set` |
| 0x113150 | `FUN_00113150` | static `alder_uniphy_clock_rate_set` |
| 0x1131b8 | `qca_gcc_uniphy_port_clock_set` | same (global) |
| 0x113280 | `qca_gcc_mac_port_clock_set` | same (global) |
| 0x1132c0 | `ssdk_port_speed_clock_set` | same (global) |
| 0x113334 | `ssdk_uniphy_raw_clock_reset` | same (global) |
| 0x1133f0 | `ssdk_uniphy_raw_clock_set` | same (global) |
| 0x113580 | `uniphy_raw_clocks_enable` | same (global; called from `alder_uniphy.c`) |
| 0x113688 | `ssdk_clock_rate_set_and_enable` | same (frozen header prototype) |
| 0x113748 | `ssdk_clock_init` | same (frozen header prototype) |
| 0x113938 | `ssdk_gcc_uniphy_sys_set` | same (global) |
| 0x113a88/0x113a94/0x113adc/0x113ae0 | `sgmiiplus/sgmii/pqsgmii/usxgmii_speed_clock_set` | same (static; `sgmiiplus`/`pqsgmii` are `__maybe_unused`, matching the vendor's unreferenced helpers) |
| 0x113b78 | `gcc_port_speed_clock_set` | same (global) |

### 1.3 `alder_uniphy.c` (37/37)

| Vendor addr | Vendor symbol | Source symbol |
|---|---|---|
| 0x1123a4 | `uniphy_mac_mode_init` | same |
| 0x1124f0 | `cfg_port_from_uniphy_mac_mode` | same |
| 0x112698 | `uniphy_init` | same (strong; replaces the WP1 weak stub) |
| 0x112bc8 | `FUN_00112bc8` | static `FUN_00112bc8` (afe field RMW) |
| 0x112d38 | `afe_common_settings` | static `afe_common_settings` (inlined) |
| 0x113c20/13c40/13d34/13da8/13e2c/13e54 | Ghidra helpers | static, vendor names kept |
| 0x113f40/113f70/113fb4 | `uniphy_mac_mode_set/mode_and_ppe_port_reinit/mac_mode` | same |
| 0x113fe0/114068 | Ghidra port reg read/write | static `FUN_00113fe0`/`FUN_00114068` |
| 0x1140f0 | `uniphy_mac_mode_by_port` | same |
| 0x114100 | `disable_10g_r` | same (global) |
| 0x114124 | `_adpt_hppe_uniphy_10g_r_mode_set` | static |
| 0x114280 | `__adpt_hppe_uniphy_10g_r_linkup` | same (global) |
| 0x114310 | `__adpt_hppe_uniphy_uxgmii_mode_set` | static |
| 0x114730 | `__adpt_hppe_uniphy_usxgmii_mode_set` | static |
| 0x1149b0 | `uniphy_sgmii_link_status` | same (global) |
| 0x114a14/114bb8/114cc0 | `uniphy_usxgmii_autoneg_completed/speed_set/duplex_set` | same (global) |
| 0x114d30/115170 | `uniphy_speed_force_mode_set/get` | same (global) |
| 0x114d6c/114ff0 | `__adpt_hppe_uniphy_sgmii_mode_set/sgmiiplus_mode_set` | static |
| 0x115188 | `FUN_00115188` | static reset toggle |
| 0x115280 | `FUN_00115280` | static port-mac reset |
| 0x1154b8 | `FUN_001154b8` | static adapter reset pulse (inlined) |
| 0x115510 | `ssdk_uniphy_reset` | same (global) |
| 0x1155e0 | `misc_resets` | same (frozen header prototype) |
| 0x1156d8 | `ssdk_port_mac_clock_reset` | same (global) |
| 0x115708 | `uniphy_port_adapter_reset` | same (global) |

Deferred: none.  The two sfp-cluster helpers `FUN_001121e0`/`FUN_001121e8`
(0x1121e0/0x1121e8) are **not** implemented as symbols; their exact behaviour
(`be32_to_cpu` of DT `reg` cells and a `writel` to `g_ioregs.nsscc_base + off`
with `dmb oshst` / `dsb st`) is folded inline in `uniphy_init` - see §5.

---

## 2. Vendor tables decoded and embedded

| Table | Vendor location | Content |
|---|---|---|
| ess-switch clock list | `.rodata+0x23e0` | 12 x `{flags,name,rate}`: `cmn_ahb_clk` 0, `cmn_sys_clk` 0, `gcc_nsscc_clk` 100M, `gcc_nssnoc_nsscc_clk` 100M, `gcc_nssnoc_snoc_clk` 342857143, `gcc_nssnoc_snoc_1_clk` 342857143, `uniphy{0,1,2}_sys_clk` 24M (flags 0x10/11/12), `uniphy{0,1,2}_ahb_clk` 100M (flags 0x10/11/12) |
| 14 mac/PPE clocks | `.rodata+0x2500` | `port1..6_mac_clk`, `nss_ppe[_cfg]_clk`, `nssnoc_ppe[_cfg]_clk`, `nss_edma[_cfg]_clk`, `nss_ppe_ipe_clk`, `nss_ppe_btq_clk`, all set to 353 MHz |
| 28 NSS port clocks | `.rodata+0x2580` | `nss_port1..6_{rx,tx}_clk`, `uniphy0_port1..5_{rx,tx}_clk`, `uniphy1_port5_{rx,tx}_clk`, `uniphy2_port6_{rx,tx}_clk`, `nss_port5_{rx,tx}_clk_src` |
| uniphy gcc clocks | `.data+0x2540..0x2780` | 6 x `struct alder_uniphy_clk`: `uniphyN_gcc_{rx,tx}_clk`, initial rate 125 MHz, clk_ops = recalc/determine/set, no parents |
| afe field registers | `.rodata+0x22b4` | selector->register: 0x024, 0x19c, 0x7c0, 0x7b0, 0x7c4, 0x7d8 |
| MHT port->MMD map | `.rodata.cst4` | `{31, 26, 27, 28}` for MHT ports 1..4 |
| MHT mac clock tables | `.rodata+0x15b0/15e0/1610/1640` | macN tx / srds1_chN xgmii tx / srds1_chN xgmii rx / macN rx |
| MHT pin config | `.data 0x119318` | 14 type-2 records: ports 0,1,6..15,20,21 with values 1/2/3; the vendor type-3 branch has no entries in this image |
| reset descriptors | `.data 0x11a828..0x11aae0` | 12-byte `{offset,bit-or-mask,flags}` records; flags bit0 valid, bit1 GCC absolute (+0x01800000, ioremapped), bit2 mask mode. IPQ9574 uniphy 19, Miami uniphy 19, IPQ9574 port-mac 6 + aux 6, Miami port-mac 2 + aux 4, IPQ9574 misc 2, Miami misc 3 |
| reset index tables | `.rodata 0x117e88/0x117e98/0x117ea4` | IPQ9574 uniphy first `{0,2,4}`, extra `{10,11,12}`; Miami pairs `{0x0f,0x10}`, `{0x11,0x12}` |

---

## 3. Device-tree properties consumed (for the DTS wave)

### 3.1 Nodes

| Node (by name) | Properties consumed by WP3 |
|---|---|
| `ess-uniphy` | `reg` = `<phys size>` (raw big-endian cells, **no** `of_address_to_resource` translation; one merged window 0x7a00000/0x30000 on IPQ9574) |
| `nsscc` | `reg` = `<phys size>` (0x39b00000/0x80000 on IPQ9574) |
| `ess-switch` | `reg` = `<phys size>` (PPE window, 0x3a000000/0x1000000); `switch_mac_mode`, `switch_mac_mode1`, `switch_mac_mode2` (u32; absent = 0xff); `tm_tick_mode`, `bm_tick_mode` (u32); `trunk_ports` (u32 array, 1..port_num, max 6, zeros/out-of-range rejected with a warning); `acl-rfs` (presence sets `glb.acl_rfs`); `clocks`/`clock-names` (see 3.2) |

`uniphy_init()` requires **all three** nodes; it ioremaps the uniphy, nsscc and
PPE windows into `g_ioregs` (WP4/WP5 use `ppe_base`, WP2 uses `mdio_base`
from its own init).

### 3.2 Clock names looked up on the `ess-switch` node

The driver looks every name up with `of_clk_get_by_name()` on the ess-switch
node.  Missing names are logged and skipped (the vendor has the same
"Failed to get CLK %s" message; it does not fail the probe).

* 12 from `.rodata+0x23e0`: `cmn_ahb_clk`, `cmn_sys_clk`, `gcc_nsscc_clk`,
  `gcc_nssnoc_nsscc_clk`, `gcc_nssnoc_snoc_clk`, `gcc_nssnoc_snoc_1_clk`,
  `uniphy0_sys_clk`, `uniphy1_sys_clk`, `uniphy2_sys_clk`,
  `uniphy0_ahb_clk`, `uniphy1_ahb_clk`, `uniphy2_ahb_clk`.
  The six `uniphyN_{sys,ahb}_clk` are only looked up when the matching
  `switch_mac_modeN` is not 0xff (index < `ipq->uniphy_num`).
* 14 mac/PPE clocks: `port1_mac_clk` .. `port6_mac_clk`, `nss_ppe_clk`,
  `nss_ppe_cfg_clk`, `nssnoc_ppe_clk`, `nssnoc_ppe_cfg_clk`, `nss_edma_clk`,
  `nss_edma_cfg_clk`, `nss_ppe_ipe_clk`, `nss_ppe_btq_clk`.
* 28 NSS/uniphy port clocks: as listed in §2.  On IPQ9574 indices 22/23
  (`uniphy1_port5_*`) are skipped; on IPQ5332 only the bitmap `0xc0300f`
  subset is looked up.  All except indices 26/27 (`nss_port5_*_clk_src`) are
  also prepared+enabled.

`cmn_ahb_clk` is additionally fetched separately and stored in
`glb.cmn_ahb_clk`; a failure there aborts `uniphy_init` with -ENODEV, exactly
like the vendor.

The six `uniphyN_gcc_{rx,tx}_clk` clocks are **registered by this driver**
with `clk_register()` (global CCF names, no DT provider node).  They are used
internally through `clk_hw->clk`; no DTS reference is required.

### 3.3 Resets

**WP3 does not consume `resets`/`reset-names`.**  Like the vendor, every reset
is a raw read-modify-write of an NSSCC register (offset table §2) or of a GCC
register at physical `0x01800000 + offset` (ioremapped per toggle).  The
`reset-names` list in the WP1 binding spec is informational for this driver;
if the integration DTS wants the kernel reset framework to know about the
lines for other consumers, it can still list them, but WP3 will not use them.

---

## 4. 6.18 substitutions / adaptations

| # | Vendor (5.6.3 / QSDK) | 6.18 implementation | Where |
|---|---|---|---|
| 1 | `__ioremap(phys, size, prot)` with `0x68000000000{7,0}f{7,f}07` and `arm64_use_ng_mappings` | `ioremap(phys, size)` for the uniphy/nsscc/PPE windows and the 4-byte GCC reset registers; normal device attributes.  Failure is now checked (vendor continues with NULL) | `uniphy_init`, `FUN_00115188` |
| 2 | `clk_register(NULL, hw)` (5.6 signature) | kept; still `EXPORT_SYMBOL_GPL` in 6.18 and still populates `hw->clk` | `ssdk_clock_init` |
| 3 | `determine_rate(hw, &rate)` semantics | `struct clk_rate_request *req`; the vendor 5.6.3 kernel already carries this QSDK backport, signature is identical in 6.18 | `uniphy_clks_determine_rate` |
| 4 | `FUN_00112ff0` = `clk_prepare()` + `clk_enable()`, unprepare on enable failure | same calls (not `clk_prepare_enable`) so the error/return path stays bit-identical | `alder_clk_prepare_enable` |
| 5 | `__clk_get_hw()`, `clk_hw_is_prepared()`, `clk_disable()`, `clk_unprepare()` | unchanged; all exported GPL in 6.18 | `alder_uniphy_clock_enable`, `alder_uniphy_raw_clocks_enable` |
| 6 | `__const_udelay(0x418958 / 0x10c7 / 0xa7c6 / 0x68dbc)` | `mdelay(1)` / `udelay(1)` / `udelay(10)` / `udelay(100)`; the 1 ms busy-wait uses WP1's `alder_mdelay()` | MHT + uniphy calibrations |
| 7 | `FUN_001121e0` = `rev w0` (`be32_to_cpu`) | `be32_to_cpu()` on the two `reg` cells | `alder_of_read_reg_raw` |
| 8 | `FUN_001121e8` = `dmb oshst; str w1,[nsscc_base+w0]; dsb st` | inlined `alder_nsscc_write()` / `alder_nsscc_read()` with `dmb(oshst)`, `dsb(st)`, `dmb(oshld)` | `uniphy_init` (Miami block) |
| 9 | `mdio_section_lock()` returns a random u32 token; read/write/unlock take it | kept exactly; declared locally as `u32 mdio_section_lock(void)`, `int mdio_section_unlock(u32)`, `u32 mdio_section_read(u32,int,u32)`, `void mdio_section_write(u32,int,u32,u32)`.  **WP1 `alder_phy.h` declares read/write with `int bus` as first argument** - see open questions | `alder_ssdk_mht.c` |
| 10 | `ssdk_clock_rate_set_and_enable` returns the `struct clk *` as an integer | frozen WP1 prototype returns `int`: 0 on success, `-ENODEV` if the clock is missing; all callers ignore the value | `alder_clk.c` |
| 11 | vendor reset loops dereference a NULL table pointer on an out-of-range index | return with the vendor's "invalid/not exist" diagnostic instead (latent vendor bug, unreachable with valid callers) | `ssdk_uniphy_reset`, `FUN_00115280`, `misc_resets` |
| 12 | MHT GCC bitmap loop indexes `local[6]` without a bound | bounded to the 6 entries | `ssdk_mht_gcc_clock_init` |
| 13 | `glb.port[]` is addressed as `glb+0x18+(id-1)*8`, including id 0 | helper maps id -1 to the aliased `glb.port_zero` slot without out-of-bounds pointer arithmetic | `alder_glb_port_raw/state` |
| 14 | vendor passes `ERR_PTR` clocks to `clk_set_parent`/`__clk_get_hw` when a DT clock is missing | `IS_ERR_OR_NULL()` guards with the vendor's error message | `alder_clk.c`, `alder_uniphy.c` |
| 15 | log strings with embedded `\x01\x33` syslog level prefix | WP1 `alder_pr_err/warn/info()` macros, message text preserved | all files |

Raw register access through `qca_uniphy_reg_read/write` (WP5) and
`readl/writel` on the WP1-frozen windows is used exactly where the vendor does
raw pokes; no register access was converted to a higher-level API because none
exists for the UNIPHY/MHT blocks.

---

## 5. Overlaps with other work packages

| Symbol / function | Owner per inventory | Handling |
|---|---|---|
| `port_id_to_uniphy_index` (0x112280) | WP5 `alder_sfp.c` | called externally (frozen header prototype) |
| `qca_uniphy_reg_read/write` (0x1122e0/0x112340) | WP5 `alder_sfp.c` | called externally (`u32 (u32 uniphy,u32 off)`, `void (u32,u32,u32)`) |
| `FUN_001121e0/e8` (0x1121e0/0x1121e8) | inventory cluster `sfp` | **not called**; equivalent logic folded inline (see §4 #7/#8).  They remain WP5's to implement if their own code needs them |
| `adpt_hppe_port_get_by_uniphy`, `ppe_port_reinit` | WP4 `alder_ppe_core.c` | called externally |
| `FUN_00107b58/7b7c/7bbc/7bf8` | WP4 `alder_ppe_core.c` (Ghidra-only names) | called externally by the MHT code; signatures documented in `alder_ssdk_mht.c` |
| `qca808x_phy_mmd_read/modify_mmd/modify_mii/reset`, `qca808x_phy_fix_get_status`, `mdio_port_id_to_phy_addr_get`, `alder_mdio_read/write`, `mdio_get_dev_count`, `mdio_section_*` | WP2 `alder_mdio.c` / PHY files | called externally |
| `qca8084_phy_interface_set_mode` | WP2 | called from `__adpt_hppe_uniphy_uxgmii_mode_set` |
| `FUN_00109f88/09c50/0a080/0a178` | WP2 `phy_drv` (Ghidra-only names) | called externally by the MHT clock code |
| `helper_switch_id_str` | WP1 `alder_util.c` | used in the UQXGMII sanity message |

The WP2/WP4 Ghidra-only names are the only available cross-package contract.
**Integration must make sure these exact symbols exist** (or add aliases).
They are listed again in §8.

---

## 6. Build validation (throwaway-copy method)

```
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
cp -a $W/alder_eth /tmp/alder_wp3build          # copy, canonical dir untouched
# copy Makefile: add extstubs.o (throwaway cross-WP weak stubs),
#                alder_clk.o alder_uniphy.o alder_ssdk_mht.o
make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- \
     M=/tmp/alder_wp3build KBUILD_EXTRA_SYMBOLS=$W/switch/Module.symvers modules
```

Result:

* **rc=0**.
* **Zero compiler warnings** from `alder_clk.c`, `alder_uniphy.c`,
  `alder_ssdk_mht.c`.  (The only warnings in the copy come from the
  throwaway `extstubs.c`; the only modpost warning is the expected
  `missing MODULE_DESCRIPTION()` from `CONFIG_MODULE_STRIPPED=y`, identical
  to WP1's build.)
* Strong-symbol proof (`nm /tmp/alder_wp3build/alder_eth.ko`):

```
T cfg_port_from_uniphy_mac_mode     T gcc_port_speed_clock_set
T misc_resets                       T qca_mht_mii_read
T ssdk_clock_init                   T ssdk_gcc_uniphy_sys_set
T ssdk_mht_gcc_clock_init           T uniphy_init
T uniphy_mac_mode_init              T uniphy_port_adapter_reset
```

  `uniphy_init` is `T` (strong), i.e. it overrides the `__weak` WP1 stub.
  No `W uniphy_init` remains.
* Undefined symbols referenced by the three WP3 objects are exactly the
  cross-WP dependencies of §5 (plus ordinary vmlinux exports); the throwaway
  weak stubs satisfied them for this link.

---

## 7. Integration instructions (exact)

1. **Makefile** (`work/fwdfast_kmod/alder_eth/Makefile`), at full integration:
   ```
   alder_eth-y := alder_main.o alder_dts.o alder_util.o \
                  alder_clk.o alder_uniphy.o alder_ssdk_mht.o \
                  <WP2 objects> <WP4 objects> <WP5 objects> <WP6 objects> <WP7 objects>
   ```
   Do **not** add `alder_wip_stubs.o`; delete `alder_wip_stubs.c`.
   WP3's only weak stub is `uniphy_init`; the strong definition is now in
   `alder_uniphy.c`.
2. **Headers**: the three files carry a local block of global prototypes
   because WP1's headers are frozen and the build enables
   `-Wmissing-prototypes`.  Integration should move those blocks into a
   header (extend `alder_uniphy.h` or add a private `alder_wp3.h`) and remove
   the local copies, keeping every prototype identical.  Cross-WP functions
   that must be declared for other packages:
   * WP4/WP5 consumers: `qca_gcc_uniphy_port_clock_set(int,int,int)`,
     `ssdk_gcc_uniphy_sys_set(u32,int)`, `disable_10g_r(u32)`,
     `__adpt_hppe_uniphy_10g_r_linkup(u32,u64)`,
     `uniphy_sgmii_link_status(u32,u32*)`,
     `uniphy_usxgmii_autoneg_completed(int)`,
     `uniphy_usxgmii_speed_set(u32,u32)`,
     `uniphy_usxgmii_duplex_set(u32,int)`,
     `uniphy_speed_force_mode_set/get`, `uniphy_port_adapter_reset(int)`,
     `ssdk_port_mac_clock_reset(u32)`, `gcc_port_speed_clock_set(u32,u32)`,
     `qca_gcc_mac_port_clock_set(int,int)`,
     `ssdk_port_speed_clock_set(int,unsigned long)`,
     `ssdk_uniphy_raw_clock_reset/set`, `uniphy_raw_clocks_enable`,
     `ssdk_uniphy_reset(u32,int)`.
   * WP2 consumers: `qca_mht_mii_read/write/update/field_get/field_set`,
     `qca_mht_mem_ctrl_set`, `qca_mht_cfg_addr`,
     `qca_mht_serdes_addr_get`, `qca_mht_ephy_addr_get`,
     `qca_mht_port_id_get`, `mht_interface_uqxgmii_mode_set(void)`,
     `ssdk_mht_gcc_clock_init(u32,u64)`, `ssdk_mht_pinctrl_init(void)`,
     `mht_uniphy_mode_check(u32,u16)`, `mht_uniphy_xpcs_autoneg_restart(int)`,
     `mht_uniphy_uqxgmii_function_reset(int)`,
     `mht_port_speed_clock_set(u32,u32)`, `mht_uniphy_xpcs_speed_set(u32,u32)`,
     `mht_port_link_update(u32,int,int,int)`, `FUN_0010b2c0(...)`.
3. **mdio_section API**: either change the WP1 `alder_phy.h` prototypes
   `mdio_section_read/write(int bus, ...)` to the vendor token type
   (`u32 token`) and add `u32 mdio_section_lock(void)` /
   `int mdio_section_unlock(u32)`, or have WP2 provide those exact
   declarations.  WP3 currently declares them locally with the token type.
4. **DT**: author the DTS per §3 (ess-uniphy + nsscc + ess-switch with the
   clock names; `reg` cells are raw big-endian, not translated).  The
   `reset-names` list is not consumed by WP3.
5. **Unload**: `clk_register()`-ed uniphy clocks and the three ioremaps are
   never unregistered/unmapped, matching the vendor (the vendor has no
   cleanup).  If rmmod support is required, a WP3 cleanup helper must be
   added and called from `nss_alder_module_exit()`; this needs a frozen-header
   change and is left to integration.
6. **Build**: keep `KBUILD_EXTRA_SYMBOLS=$(W)/switch/Module.symvers`; add the
   `phy_helper` and `packet_hook` symvers files at full integration.

---

## 8. Open questions / risks

1. **WP2 Ghidra-only MHT clock database symbols.**  `FUN_00109f88`,
   `FUN_00109c50`, `FUN_0010a080`, `FUN_0010a178` are the only contract
   between WP2 and WP3 for the Miami clock tree.  If WP2 renames them, the
   integration must add aliases.  Their expected record layout/behaviour is
   documented at the top of `alder_ssdk_mht.c` (descriptor base at +8, mask
   at +0xc, 64 x 0x38-byte records inside WP2).
2. **WP4 Ghidra-only XPCS helpers.**  `FUN_00107b58/7b7c/7bbc/7bf8` are used
   by the MHT path with signatures `u16(u32 mmd,u32 reg)`,
   `void(u32,u32,u16)`, `void(u32,u32,u16,u16)`, `void(u32 port,u32 reg,u16
   mask,u16 val)`.  Same aliasing risk.
3. **`mdio_section_*` first argument.**  The vendor uses a random lock token,
   not a bus number; the frozen `alder_phy.h` prototype says `int bus`.
   Confirm WP2's implementation keeps the token semantics and fix the header.
4. **IPQ9574 reset table verification.**  The 19-entry table and the
   `ssdk_gcc_uniphy_sys_set` index maps were decoded from the vendor binary;
   the mapping to the DT `reset-names` list is only inferred.  Validate
   `ssdk_uniphy_reset(10/11/12)` and the `0x28a24` mask entries on hardware.
5. **Clock-name completeness.**  `ssdk_clock_init()` looks up 12+14+28 names.
   The vendor MA53m DT exposes a 29-name subset; the IPQ9574 nsscc provider
   (patches 0352/0354) may not define every name in the 28-entry list.  Missing
   clocks only log errors, but ports whose clocks are missing will not link.
   Cross-check against the final `nsscc` driver's `clk` table.
6. **`uniphyN_gcc_*` clock registration is global and permanent.**  If the
   DTS also has a provider clock with the same name (possible if the nsscc
   driver grows uniphy gcc clocks), `clk_register()` will create a duplicate
   name.  The vendor has the same behaviour; decide during DTS bring-up
   whether the nsscc provider should own these names instead.
7. **MHT pin table type-3 branch.**  The vendor code supports type-3 records
   with a pointer to a pin list; this image contains only type-2 records, so
   the type-3 path was not reproduced (its helper `FUN_0010acf8` is kept).
   If a future board DTB needs type-3 entries, extend
   `ssdk_mht_pinctrl_init()`.
8. **MHT clock bitmap width.**  `ssdk_mht_gcc_clock_init(mode, bitmap)` is
   called by WP2 with `bitmap=0`; the vendor loop can overrun a 6-byte stack
   array if a caller ever passes bits >= 6.  WP3 bounds it to 6 ports; note
   the divergence if WP2 expects more.
