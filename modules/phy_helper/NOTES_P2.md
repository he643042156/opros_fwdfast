# phy_helper.ko - P2 (SFP/QSFP framework + bit-banged I2C) implementation notes

Vendor artifact: RouterOS 7.26beta7 arm64 `phy_helper.ko` (Linux 5.6.3,
234,264 B, sha256
`802668315c9be1ee3a51bf2c4ba861e3b0ee60e3810b25c6684486dbe2b17b17`).
Target: Linux 6.18.60, XG-040G-MD / IPQ9574.
Work package: **P2 - sfp cluster (88 functions) + i2c_gpio cluster
(16 functions) = 104 vendor functions**, plus the 12 exported `sfp_*`/
`i2c_*` symbols and the 17 non-exported `phy_sfp_*` internals that P1
calls.

## 1. Files and sizes

| File | LOC | Contents |
|---|---:|---|
| `phy_sfp.h` | 240 | P2-private constants, state/event enums, i2c-gpio object layouts, cross-file prototypes, mode-bitmap inlines |
| `phy_sfp.c` | 1509 | `sfp_of_get/init`, request/free gpios, `phy_sfp_create/destroy`, `phy_sfp_check_state/get_state/set_state`, GPIO faces, soft state, drvinfo, accessors |
| `phy_sfp_fsm.c` | 1007 | FSM dispatcher + module_not_ready/probe/high_power/tx_enable/tx_ok/error handlers, module EEPROM probe, encoding/mode tables |
| `phy_sfp_eeprom.c` | 464 | raw i2c read/write under segment lock, page select, SFP A0/A2 and QSFP paged EEPROM, direct ethtool access, pca954x mux detection |
| `phy_sfp_quirks.c` | 296 | vendor quirk DB (10 edge-100G + 1 fsqsfp-100G + 7 GPON/ONU table names plus the individual part quirks), implied lower-speed modes, QSFP mode fixup, rate-select/LPMODE config, copper link-mode write |
| `phy_i2c_gpio.c` | 455 | `i2c_gpio_*`, `i2c_sfp_*`, PCA9555-compatible expander transfers, indirect PHY helpers |
| `phy_helper.h` | +156 (append only) | sanctioned P2 append: `struct sfp_of`, `struct phy_sfp` |
| **total** | **3971** | |

Nothing else was modified. `phy_stubs_wip.c`, `Makefile`, all P1 files
except the header append, and the kernel tree are untouched. No Marvell/
mtd code is present.

## 2. Function coverage (all 104 vendor functions)

Legend: **exp** = vendor export, now a strong definition; **int** = required
non-exported P1/P2 internal, strong; **static** = internal helper.

### i2c_gpio cluster (16/16)

| Vendor addr | Vendor name | P2 implementation |
|---|---|---|
| 0x103418 | `FUN_00103418` | `phy_i2c_atomic_andnot()` (helper, no in-module caller) |
| 0x103430 | `FUN_00103430` | `phy_i2c_atomic_or()` (helper, no in-module caller) |
| 0x103448 | `i2c_sfp_reset` | `i2c_sfp_reset` **exp** |
| 0x103468 | `FUN_00103468` | `phy_i2c_expander_read_reg()` |
| 0x103520 | `i2c_gpio_get` | `i2c_gpio_get` **exp** |
| 0x1035e8 | `FUN_001035e8` | `phy_i2c_send2()` |
| 0x1036c8 | `i2c_sfp_set` | `i2c_sfp_set` **exp** |
| 0x103710 | `FUN_00103710` | `phy_i2c_expander_write_reg()` |
| 0x1037a0 | `i2c_gpio_set` | `i2c_gpio_set` **exp** |
| 0x103848 | `i2c_gpio_config` | `i2c_gpio_config` **exp** |
| 0x1038e8 | `i2c_gpio_init` | `i2c_gpio_init` **exp** |
| 0x103980 | `FUN_00103980` | `phy_i2c_sfp_read_raw()` |
| 0x103ac0 | `FUN_00103ac0` | `phy_i2c_sfp_read_retry()` |
| 0x103b1c | `i2c_sfp_try_get` | `i2c_sfp_try_get` **exp** |
| 0x103ce8 | `FUN_00103ce8` | `phy_i2c_indirect_read()` (helper, no in-module caller) |
| 0x103d18 | `FUN_00103d18` | `phy_i2c_indirect_mod()` (helper, no in-module caller) |

### sfp cluster (88/88)

| Vendor addr | Vendor name | P2 implementation |
|---|---|---|
| 0x108390 | `sfp_get_drvinfo` | `sfp_get_drvinfo` **exp** |
| 0x1083e4 | `sfp_free_gpios` | `sfp_free_gpios` **exp** |
| 0x1084c4 | `_sfp_request_gpios` | `sfp_request_gpios_sfp()` |
| 0x108648 | `_qsfp_request_gpios` | `sfp_request_gpios_qsfp()` |
| 0x108718 | `sfp_request_gpios` | `sfp_request_gpios` **exp** |
| 0x108790 | `sfp_of_get` | `sfp_of_get` **exp** |
| 0x108af0 | `sfp_of_init` | `sfp_of_init` **exp** |
| 0x108b08 | `FUN_00108b08` | `sfp_mode_set()` (P1 `phy_link_mode_set` wrapper) |
| 0x108b28 | `FUN_00108b28` | `sfp_mode_clear()` / inline `sfp_mode_clear_public()` |
| 0x108b48 | `FUN_00108b48` | `sfp_ident_is_qsfp()` |
| 0x108b98 | `FUN_00108b98` | `sfp_ident_is_qsfpdd()` |
| 0x108bb8 | `FUN_00108bb8` | `sfp_ident_changed()` |
| 0x108c04 | `FUN_00108c04` | `sfp_state_has()` |
| 0x108c4c | `FUN_00108c4c` | `sfp_supports_feature()` |
| 0x108c90 | `FUN_00108c90` | `sfp_output_update()` |
| 0x108cb4 | `FUN_00108cb4` | idiom inlined as `sfp_i2c_read(sfp, page, ...)` |
| 0x108cc0 | `FUN_00108cc0` | `sfp_i2c_write_byte()` |
| 0x108ccc | `FUN_00108ccc` | `sfp_i2c_set_page()` |
| 0x108cdc | `__phy_sfp_soft_set_state` | `sfp_soft_set_state_sfp()` |
| 0x108dc0 | `FUN_00108dc0` | `sfp_apply_state()` |
| 0x108e00 | `FUN_00108e00` | `sfp_set_tx_disable_all()` |
| 0x108e40 | `FUN_00108e40` | `sfp_set_legacy_modes()` |
| 0x108ebc | `phy_sfp_fsm_state_module_error` | `sfp_sm_module_error()` |
| 0x108f40 | `phy_sfp_eeprom_write` | `sfp_sfp_eeprom_write()` |
| 0x108f54 | `phy_sfp_eeprom_read` | `sfp_sfp_eeprom_read()` |
| 0x10905c | `FUN_0010905c` | `sfp_set_timer_ms()` |
| 0x109090 | `phy_sfp_find_i2c_mux_core` | `sfp_find_i2c_mux_core()` |
| 0x109118 | `FUN_00109118` | `sfp_gpio_raw_get()` (helper, no in-module caller) |
| 0x109128 | `phy_qsfp_gpio_state_get` | `sfp_qsfp_gpio_state_get()` |
| 0x1091a4 | `FUN_001091a4` | `sfp_gpio_raw_set()` (helper, no in-module caller) |
| 0x1091bc | `phy_qsfp_gpio_state_set` | `sfp_qsfp_gpio_state_set()` |
| 0x109284 | `FUN_00109284` | idiom inlined as `sfp_i2c_read(sfp, 0, ...)` |
| 0x1092a0 | `__phy_qsfpdd_soft_set_state` | `sfp_soft_set_state_qsfpdd()` |
| 0x1093b8 | `__phy_qsfp_soft_set_state` | `sfp_soft_set_state_qsfp()` |
| 0x1094c0 | `phy_qsfp_write_eeprom` | `sfp_qsfp_eeprom_write()` |
| 0x109530 | `FUN_00109530` | `sfp_rate_match_allowed()` |
| 0x109574 | `FUN_00109574` | `sfp_vendor_name_copy()` |
| 0x1095d0 | `FUN_001095d0` | `sfp_mux_deselect()` |
| 0x1095ec | `__phy_sfp_i2c_read` | `sfp_i2c_read()` |
| 0x1096e0 | `FUN_001096e0` | `sfp_ident_is_qsfpdd_family()` |
| 0x109714 | `FUN_00109714` | `sfp_alloc_qbuf()` |
| 0x109768 | `FUN_00109768` | `sfp_select_ops()` |
| 0x109968 | `FUN_00109968` | `sfp_qsfp_mode_fixup()` |
| 0x109a30 | `FUN_00109a30` | `sfp_ident_is_qsfp_plus()` |
| 0x109a4c | `FUN_00109a4c` | `sfp_is_sfp_like()` |
| 0x109a7c | `FUN_00109a7c` | `sfp_get_vendor_name()` |
| 0x109ab4 | `FUN_00109ab4` | `sfp_vendor_is_rj02()` |
| 0x109b00 | `FUN_00109b00` | `sfp_vendor_is_rj10()` |
| 0x109b48 | `FUN_00109b48` | `sfp_qsfp_ready()` |
| 0x109b8c | `FUN_00109b8c` | `sfp_set_timings()` |
| 0x109be4 | `FUN_00109be4` | `sfp_soft_los_status()` |
| 0x109cec | `__phy_qsfp_soft_get_state` | `sfp_soft_get_state_qsfp()` |
| 0x109db4 | `__phy_sfp_soft_get_state` | `sfp_soft_get_state_sfp()` |
| 0x109e68 | `phy_sfp_gpio_state_get` | `sfp_gpio_state_get()` |
| 0x109f4c | `phy_sfp_gpio_state_set` | `sfp_gpio_state_set()` |
| 0x10a010 | `FUN_0010a010` | `sfp_ident_is_qsfp_family()` |
| 0x10a038 | `FUN_0010a038` | `sfp_qsfp_set_present()` |
| 0x10a07c | `FUN_0010a07c` | `sfp_rate_select_config()` |
| 0x10a288 | `FUN_0010a288` | `sfp_link_mode_defaults()` |
| 0x10a3e8 | `phy_sfp_fsm_state_tx_enable` | `sfp_sm_tx_enable()` |
| 0x10a420 | `FUN_0010a420` | `sfp_sm_event()` |
| 0x10a5f8 | `__phy_sfp_i2c_write_byte` | `sfp_i2c_write_byte()` |
| 0x10a6a8 | `phy_sfp_fsm_state_tx_ok` | `sfp_sm_tx_ok()` |
| 0x10a7f0 | `phy_sfp_fsm_state_module_not_ready` | `sfp_sm_module_not_ready()` |
| 0x10a900 | `phy_sfp_fsm_state_module_high_power` | `sfp_sm_module_high_power()` |
| 0x10a9b0 | `FUN_0010a9b0` | `sfp_qsfp_page_read()` |
| 0x10a9e8 | `phy_qsfp_read_eeprom` | `sfp_qsfp_eeprom_read()` |
| 0x10ac50 | `__phy_qsfpdd_soft_get_state` | `sfp_soft_get_state_qsfpdd()` |
| 0x10ad24 | `FUN_0010ad24` | `sfp_sm_probe_eeprom()` |
| 0x10b308 | `phy_sfp_fsm_state_module_probe` | `sfp_sm_module_probe()` |
| 0x10bd68 | `phy_sfp_eeprom_read_direct` | `phy_sfp_eeprom_read_direct` **int** |
| 0x10bdcc | `phy_sfp_eeprom_write_direct` | `phy_sfp_eeprom_write_direct` **int** |
| 0x10be48 | `FUN_0010be48` | `sfp_copper_write_link_modes()` |
| 0x10becc | `phy_sfp_create` | `phy_sfp_create` **int** |
| 0x10c180 | `phy_sfp_destroy` | `phy_sfp_destroy` **int** |
| 0x10c1a4 | `phy_sfp_get_state` | `phy_sfp_get_state` **int** |
| 0x10c1e0 | `phy_sfp_set_state` | `phy_sfp_set_state` **int** |
| 0x10c304 | `phy_sfp_check_state` | `phy_sfp_check_state` **int** |
| 0x10c6e0 | `phy_sfp_read_eeprom` | `phy_sfp_read_eeprom` **int** |
| 0x10c72c | `phy_sfp_write_eeprom` | `phy_sfp_write_eeprom` **int** |
| 0x10c738 | `phy_sfp_get_eeprom` | `phy_sfp_get_eeprom` **int** |
| 0x10c740 | `phy_sfp_get_supported` | `phy_sfp_get_supported` **int** |
| 0x10c74c | `phy_sfp_get_copper_speed` | `phy_sfp_get_copper_speed` **int** |
| 0x10c754 | `phy_sfp_copper_adjust_mac_mode` | `phy_sfp_copper_adjust_mac_mode` **int** |
| 0x10c764 | `phy_sfp_copper_set_link_modes` | `phy_sfp_copper_set_link_modes` **int** |
| 0x10c768 | `phy_sfp_has_mac_mode_ctrl` | `phy_sfp_has_mac_mode_ctrl` **int** |
| 0x10c774 | `phy_sfp_has_adv_ctrl` | `phy_sfp_has_adv_ctrl` **int** |
| 0x10c780 | `phy_sfp_has_rate_matching` | `phy_sfp_has_rate_matching` **int** |

Deferred: **0**. Every vendored function has a real implementation. Four
helpers (`0x103418`, `0x103430`, `0x103ce8`, `0x103d18`) and two GPIO
raw helpers (`0x109118`, `0x1091a4`) have no in-module caller in the
vendor binary; they are kept (some `__maybe_unused`) for completeness.
The vendor `FUN_001096e0()`-true branch inside `module_probe` is
unreachable by construction on 5.6.3 (it requires an SFP-like identifier
to also be QSFP-DD); its equivalent byte parse is documented here rather
than duplicated.

## 3. struct decisions

- `struct sfp_of` starts with `u32 type` at +0x00 because P1's
  `phy_sfp_of_is_sfp()/is_qsfp()` cast the pointer to `u32 *`. The next
  fields deliberately keep the vendor byte offsets: +0x04 module-present
  gpio number, +0x0c tx-disable/resetn, +0x10 tx-fault/lp-mode, +0x14
  rx-lose/mod-seln, +0x18/+0x1c rate-select 0/1, +0x20..0x24 polarity
  bytes, +0x28 `adapter->nr`, +0x30 optional i2c-gpio `platform_device`.
  The legacy GPIO *numbers* are kept (set from `desc_to_gpio()`) so
  consumer modules that were built against the vendor header still work.
  QSFP resetn/lp-mode/mod-seln polarities live at +0x25..+0x27 in the P2
  section instead of the vendor's union at +0x1c..+0x1e (those bytes
  overlap rate-select1 in the vendor struct and are not readable by
  consumers). P2-private `gpio_desc *` pointers follow at +0x38.
- `struct phy_sfp` is the 1024-byte vendor runtime with the same logical
  field map; the vendor's callback table at +0x1c8..+0x210 is replaced by
  two enums (`kind`, `fsm`) plus a switch, so no code pointers are stored
  and no P1 ABI changes are needed.
  Maps: +0x00 phy, +0x08 i2c adapter, +0x10 pca954x mux core, +0x18 type,
  +0x1c lanes, +0x20 supported[2] (ETHTOOL mask), +0x30 flags (bit0
  vendor-quirk, 1 adv-ctrl, 2 mac-mode, 3 rate-matching), +0x38 work
  stamp, +0x40 copper speed, +0x44 speed-changed, +0x46 copper link
  modes, +0x48 copper write state, +0x4c gpio[6], +0x64 gpio_alt[4],
  +0x74 gpio polarity, +0x78 gpio mask, +0x7c output cache, +0x80 i2c
  block, +0x84/0x88/0x8c start-up/wait/init ms, +0x90 A0 cache (A2 at
  +0x80), +0x190 page, +0x194 adapter nr, +0x198 paged buffer,
  +0x1a0 state mask 0x30430, +0x1a4 caps mask 0x3fdf2, +0x1a8 per-lane
  state[8], +0x208 timer, +0x218 retries, +0x21c retry ms, +0x220 probe
  attempts.
- Per-lane state bits follow the vendor numbering: 0x1 present,
  0x2 tx-disable, 0x4 tx-fault, 0x8 LOS, 0x10/0x20 RS0/RS1, 0x40/0x80/
  0x100/0x200 QSFP resetn/modseln/lpmode/rs0, 0x400 forced/autoneg-off,
  0x800 eeprom-ok, 0x1000 FSM error, 0x2000/0x4000 A0 pending/valid,
  0x8000 vendor quirk, 0x10000 special, 0x20000 attached.  The supported
  link-mode bitmap at +0x20 uses the 6.18 ETHTOOL bit numbers, which are
  identical to the vendor's backported UAPI for every bit the vendor uses.
- The two i2c-gpio consumer objects are defined in `phy_sfp.h`
  (`struct phy_i2c_gpio`, `struct phy_i2c_sfp`) with the exact vendor
  layout (adapter nr at +0x00 / +0x104, 0x100-byte EEPROM cache).

## 4. Device-tree properties consumed

`sfp_of_get(NULL)` scans for `compatible` = `"rb,sfp"` (type 0),
`"rb,qsfp"` (1) or `"rb,qsfpdd"` (2).  One node per cage.

SFP (`rb,sfp`):
- `module-present-gpios` (required, index 0)
- `tx-disable-gpios` (required, 0)
- `tx-fault-gpios` (required, 0)
- `rx-lose-gpios` (required, 0)
- `rate-select-gpios` (optional, indices 0 and 1)
- `i2c-bus` (required phandle to the i2c adapter/bus node)

QSFP/QSFP-DD (`rb,qsfp` / `rb,qsfpdd`):
- `module-present-gpios` (required, 0)
- `resetn-gpios` (required, 0)
- `lp-mode-gpios` (required, 0)
- `mod-seln-gpios` (required, 0)
- `rate-select-gpios` is not parsed for QSFP in the vendor either
- `i2c-bus` (required phandle)

Polarity is taken from the standard OF active-low flag
(`GPIO_ACTIVE_LOW`).  For module-present the vendor inverts the flag; all
other lines use it directly.  The GPIOs are requested at parse time with
`fwnode_gpiod_get_index(..., GPIOD_ASIS, ...)` and directions are applied
by `sfp_request_gpios()`.  The board DTS author must therefore not also
request these lines from another driver.

## 5. 6.18 substitutions

1. `of_get_named_gpio_flags()` was removed in 6.18.  `sfp_of_get()` uses
   `fwnode_gpiod_get_index(of_fwnode_handle(np), con_id, index,
   GPIOD_ASIS, label)` and `gpiod_is_active_low()`; `sfp_request_gpios()`
   uses `gpiod_direction_input/output_raw`, `gpiod_get/set_raw_value_
   cansleep`, `gpiod_put`.  A legacy `gpio_request()`+`gpio_to_desc()`
   fallback keeps re-request after `sfp_free_gpios()` and hand-built
   `sfp_of` objects working (vendor used integer GPIOs).
2. `i2c_adapter->nr` is read through the real 6.18 member (vendor read
   hardcoded +0x268); the `i2c_algorithm` callback is reached through
   `i2c_get_functionality()`; the `i2c_lock_operations` calls use
   `i2c_lock_bus(adap, I2C_LOCK_SEGMENT)` / `i2c_unlock_bus()`.
   `__i2c_transfer()` is still exported in 6.18 and keeps the vendor's
   raw-transfer-under-segment-lock discipline.
3. The vendor built throw-away `struct i2c_client` objects on the stack
   for `i2c_smbus_*`/`i2c_transfer_buffer_flags`.  Those private 5.6
   layouts are private in 6.18, so the expander and EEPROM helpers use
   explicit `struct i2c_msg` arrays and `i2c_transfer()`.  The write/read
   split of the vendor SFP raw read (write offset, STOP, read) is
   replaced with the standard repeated-start 2-message transfer.
4. `kmem_cache_alloc(kmalloc_caches[...], GFP_KERNEL|__GFP_ZERO)` is
   `kzalloc()`: `sfp_of` is `sizeof(struct sfp_of)`, `phy_sfp` is 1024 B,
   and the QSFP paged buffer is 4*0x80 B.
5. GPIO raw helpers use `gpiod_*_cansleep` (vendor called the same
   `gpiod_*_cansleep`/`_raw` functions); `dev_name()` became
   `netdev_name()` because `mii.dev` is a `struct net_device *` in this
   ABI.
6. `usleep_range(40000,41000)` after every SFP EEPROM byte write and
   `usleep_range(4000,4100)` after QSFP reset are preserved.  Vendor
   `__const_udelay()` for the TX-fault retry is `usleep_range(10ms)`.
7. `CONFIG_I2C_MUX=n` in the target tree, so the pca954x code compiles
   and runs but will not find a mux; no i2c-mux symbols are linked.
8. `platform_device_register()/unregister()` are kept for the optional
   `sfp_of->platform_dev` provided by a consumer (i2c-gpio style).

## 6. Build / validation

Throwaway-copy builds against `/home/free/.../linux-6.18.60`
(`ARCH=arm64`, `CROSS_COMPILE=aarch64-openwrt-linux-musl-`):

- **P2 objects + P1 + P3 (`phy_airoha.o`, `phy_qca.o`), no stub file:
  rc=0, zero compiler warnings.**  This is the full stubs-free
  integration simulation.
- **P2 objects + P1 + P3/P4 data portions of the stub file (P2 stub block
  removed): rc=0, zero compiler warnings.**  `.ko` 622,544 B, sha256
  `a702a488dcac655bfcdd9523d2a385aa1eea2a05b1bf06e36266e4e2d5787a76`.
- **Weak + strong coexistence (full `phy_stubs_wip.c`): link succeeds and
  all 77 strong/weak symbols resolve to the strong P2 definitions, but
  modpost FAILS with 12 errors of the form**
  `ERROR: modpost: phy_helper: 'sfp_of_get' exported twice`.
  `KBUILD_MODPOST_WARN=1` does not downgrade this error.  Integration
  **must** remove the P2 block from `phy_stubs_wip.c` (or the whole file
  once P3/P4 land); weak/strong does not help because both objects carry
  `EXPORT_SYMBOL`.
- With `phy_stubs_wip.o` removed and P3 not yet linked: only 4 undefined
  symbols remain (`phy_airoha_ops`, `phy_en8811_ops`, `phy_atheros_ops`,
  `phy_qca8081_ops`) because P1's DT match table references them.  The
  Marvell ops tables are not referenced by P1 and do not block linking;
  they are only needed to keep the vendor export set complete.
- Export check: `__ksymtab_strings` is **77/77 names identical to the
  vendor**, and the P2 12 exports are strong `T`.  The 17 `phy_sfp_*`
  internals are strong as well.  No weak symbols remain in the P2 build.
- `W=1` produces only the pre-existing P1 warning
  `phy_core.c:747 variable 'lane_span' set but not used`; P2 files are
  warning-free.
- A fresh build from the *installed* module-directory copies
  (`phy_sfp*.c`, `phy_i2c_gpio.c`, `phy_helper.h`, P1 and P3 objects, no
  stub file) is also rc=0 with zero warnings.

## 7. Integration instructions

1. Add to `phy_helper-y` in `Makefile` (order does not matter):
   `phy_sfp.o phy_sfp_fsm.o phy_sfp_eeprom.o phy_sfp_quirks.o
   phy_i2c_gpio.o`.
2. Remove `phy_stubs_wip.o` from the object list.  Required because of
   modpost duplicate-export (see §6).  If P3/P4 have not landed, either
   keep its data-only remainder or accept the four P3 ops-table
   undefineds.
3. `phy_helper.h` already contains the P2 append (`struct sfp_of`,
   `struct phy_sfp`).  Do not remove it: `phy_sfp.c` and consumers need
   the definitions.  P1's frozen structs and asserts are unchanged.
4. Consumers (`alder_eth`, `switch`, `al`, `qca_nss_gmac`, `ath8327`):
   - `sfp_of_init()/sfp_of_get(np)` return an `ERR_PTR` on failure.
   - `sfp_get_drvinfo()`'s frozen prototype says `struct phy *`, but the
     vendor argument is the `sfp_of *` (consumers pass `phy->sfp_of`).
   - `i2c_gpio_init/config/set/get` and `i2c_sfp_*` first parameters are
     opaque pointers to `struct phy_i2c_gpio`/`struct phy_i2c_sfp`
     (defined in `phy_sfp.h`), **not** `struct device *`; the frozen
     header's type is a survey artifact.  Their layouts are the vendor's
     (+0x104 adapter number for `i2c_sfp_*`).
5. Lifecycle: `phy_setup()` creates the runtime, `phy_cleanup()`
   destroys it.  Call `sfp_free_gpios()` only after the runtime is
   destroyed; it releases the descriptors (and tolerates being called
   twice) and unregisters the optional platform device.
6. `phy_sfp_check_state()` is polled from P1's 10-jiffy work; it may sleep
   (i2c/GPIO) and must not be called from atomic context.

## 8. Deviations / approximations / open questions

1. **Module-probe checksums**: the vendor's second A0/A2 checksum path
   loses part of its stack layout in the decompilation.  P2 implements
   the standard SFF-8472/SFF-8636 two-checksum scheme (0x3f/0x5f and
   upper 0xbf/0xdf; QSFP-DD A2 0xde), tolerating a bad second checksum
   like the vendor.  Modules whose second checksum is broken but whose
   first is valid should behave the same.
2. **RJ10 firmware-version gate** for the `adv_ctrl` flag: the vendor
   parses a `d.dd` pattern from a decompiler-lost stack buffer; P2 reads
   it from the part-number area (`eeprom[base+0x28]`) and applies the
   recovered reject predicate `(minor < 18 || major not in {2,3}) &&
   major < 4`.  A wrong PN layout only changes whether the Adv-Mode
   control flag is set; it cannot crash.
3. **QSFP paged buffer**: the vendor only allocates the 0x198 page buffer
   for identifiers 0x18/0x1e, yet its page-0x10/0x11 read paths index it
   for any QSFP.  P2 allocates it for every QSFP-family identifier
   (`sfp_alloc_qbuf`), avoiding a NULL dereference; the vendor's
   identifier gate is documented in the function.  QSFP+ upper-page
   reads that the vendor returns as zero still return zero.
4. **i2c_gpio line masking**: the vendor indexes its bitmap with
   `line >> 3` without an upper bound; P2 masks to 0/1 (a 16-line
   expander).  Callers with line >= 16 would have corrupted memory in
   the vendor.
5. **i2c_sfp_try_get buffer size**: the vendor always memsets/memcpys
   0x100 bytes regardless of the `len` argument; P2 keeps that for
   compatibility with vendor consumers, whose buffers are 0x100 bytes.
6. **FSM exit event**: the vendor calls the *pre-transition* handler
   with event 2 before entering the new state; P2 preserves this
   (`sfp_sm_handler_state(entry_state, SFP_E_REMOVE)`).
7. **`sfp_of` QSFP polarity offsets** differ from the vendor union
   (+0x25..+0x27 vs +0x1c..+0x1e); no consumer is known to read them.
8. **GPON/ONU vendor quirk** sets state bit 0x8000 and suppresses the A2
   diagnostic page read exactly like the vendor; the quirk requires
   `SFP_FLAG_VENDOR_QTAG` (i2c_designware parent), so on a different
   controller it is inactive.
9. Open question for hardware bring-up: verify the Tx-fault/LOS polarity
   mapping (state bits 0x4/0x8 and the `phy_sfp_gpio_state_set` inversion
   rule) against the XG-040G-MD cage, and validate multi-lane QSFP-DD
   mode selection with P1's `phy_update_link_modes()`.
10. Open question for the alder_eth DTS wave: the exact `i2c-bus` phandle
    target (direct controller vs pca954x child adapter) and whether the
    board uses `rate-select-gpios` on the SFP cage.
