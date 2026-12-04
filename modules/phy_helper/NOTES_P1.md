# phy_helper.ko — P1 (core ABI) implementation notes

Source: RouterOS 7.26beta7 arm64 `phy_helper.ko` (Linux 5.6.3, 234,264 B,
sha256 `802668315c9be1ee3a51bf2c4ba861e3b0ee60e3810b25c6684486dbe2b17b17`).
Target: Linux 6.18.60, XG-040G-MD / IPQ9574.
Work package: **P1 — core ABI, cl22/cl45/mmd, lifecycle, settings, EEPROM,
hwmon callbacks, module init.**

Build tree: `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/phy_helper`.

## 1. Files and sizes

| File | LOC | Contents |
|---|---:|---|
| `phy_helper.h` | 554 | frozen public ABI: `struct phy` (0x310), `struct phy_ops` (0x50), `struct phy_group` (0x20), packed settings block (0x88) + view (0x60), all 77 export prototypes, internal cross-package API, layout static asserts |
| `phy_main.c` | 95 | module init/exit, `sizeof(struct phy)` print, timer/work setup, optional `get_hcfg`/`is_ampere_routerboard` shims |
| `phy_core.c` | 1026 | group/DT, lifecycle, poll timer/work, `phy_update_state`, `phy_refresh_settings`, `phy_update_link_modes`, `phy_calc_link_modes`, default ops table, macsec blobs, 34-entry link-mode table |
| `phy_cl22_cl45.c` | 271 | cl22/cl45/MMD primitives, reset, debug dump |
| `phy_settings.c` | 618 | settings blocks, `phy_default_get/set_settings`, `set_adv`, pause/FEC, ethtool wrappers, SFP settings merge |
| `phy_eeprom.c` | 200 | A0/A2 cache, checksums, ethtool eeprom entry points |
| `phy_hwmon.c` | 78 | four hwmon temperature callbacks |
| `phy_stubs_wip.c` | 223 | **weak** WIP stubs for P2/P3/P4 exports and P2-internal SFP helpers |
| `Makefile` | 17 | external-module Kbuild, P1 objects only |

Total 3,082 lines.

## 2. Export coverage — all 77 vendor symbols

Legend: **P1** = implemented here; **stub** = weak no-op in
`phy_stubs_wip.c`, owned by another WP (the integration agent removes the
stub file when the owner lands).

### P1 implemented (51 symbols: 48 functions + 3 data)

| Symbol | Kind | Owner |
|---|---|---|
| `phy_cl22_rd` `phy_cl22_wr` `phy_cl22_is_ready` `phy_cl22_set` `phy_cl22_clear` `phy_cl22_mod` `phy_cl22_reset` `phy_cl22_dump` | func | P1 |
| `phy_cl45_rd` `phy_cl45_wr` `phy_cl45_bit` `phy_cl45_set` `phy_cl45_clear` `phy_cl45_mod` `phy_cl45_wait` | func | P1 |
| `phy_mmd_rd` `phy_mmd_wr` | func | P1 |
| `phy_group_alloc` `phy_group_free` `phy_get_ops_from_dt` | func | P1 |
| `phy_setup` `phy_cleanup` `phy_enable` `phy_disable` `phy_force_disable` `phy_reapply_settings` `phy_manual_update` `phy_get_link` `phy_dump` | func | P1 |
| `phy_get_settings` `phy_set_settings` `phy_get_pauseparam` `phy_set_pauseparam` `phy_get_fecparam` `phy_set_fecparam` | func | P1 |
| `phy_default_init` `phy_default_enable` `phy_default_disable` `phy_default_dump` `phy_default_get_settings` `phy_default_set_settings` `phy_default_set_adv` `phy_default_set_adv_sfp` `phy_resolve_pause2` | func | P1 |
| `phy_read_eeprom` `phy_write_eeprom` `phy_read_eeprom_from_ethtool` `phy_write_eeprom_from_ethtool` | func | P1 |
| `phy_default_ops` | data 0x50 | P1 |
| `macsec_empty_ops` `macsec_nss_ops` | data 0x98 each (zero .bss) | P1 |

### Stubbed for P2 (12 exported + 17 internal helpers)

| Symbol | Kind | Owner |
|---|---|---|
| `sfp_of_init` `sfp_of_get` `sfp_request_gpios` `sfp_free_gpios` `sfp_get_drvinfo` | func | P2 |
| `i2c_gpio_init` `i2c_gpio_config` `i2c_gpio_set` `i2c_gpio_get` `i2c_sfp_reset` `i2c_sfp_set` `i2c_sfp_try_get` | func | P2 |

Non-exported P2 internals P1 calls (weak stubs, no `EXPORT_SYMBOL`):
`phy_sfp_create`, `phy_sfp_destroy`, `phy_sfp_check_state`,
`phy_sfp_get_state`, `phy_sfp_set_state`, `phy_sfp_get_eeprom`,
`phy_sfp_read_eeprom`, `phy_sfp_write_eeprom`,
`phy_sfp_eeprom_read_direct`, `phy_sfp_eeprom_write_direct`,
`phy_sfp_has_adv_ctrl`, `phy_sfp_has_mac_mode_ctrl`,
`phy_sfp_has_rate_matching`, `phy_sfp_copper_adjust_mac_mode`,
`phy_sfp_copper_set_link_modes`, `phy_sfp_get_copper_speed`,
`phy_sfp_get_supported`.

### Stubbed for P3 (6 data tables)

`phy_airoha_ops`, `phy_en8811_ops`, `phy_mediatek_ops`,
`phy_qca8081_ops`, `phy_atheros_ops`, `phy_atheros_led_ops` — all
`struct phy_ops`, 0x50, zero-filled weak.

### Stubbed for P4 (8 data tables)

`phy_mv_88e1545_ops`, `phy_mv_88e1548_ops`, `phy_mv_88e1780_ops`,
`phy_mv_88e2110_ops`, `phy_mv_88x3310_ops`, `phy_mv_88x3540_ops`,
`phy_mv_88x3610_ops`, `phy_marvel_ops` — all `struct phy_ops`, 0x50,
zero-filled weak.

**No vendor export is left undefined.** The final `.ko` exports exactly the
77 vendor names (`Module.symvers` diff empty in both directions).

## 3. Struct layout decisions

- `struct phy` is **exactly 0x310 bytes**; `static_assert`s pin every
  field offset from the vendor disassembly. The first 0x2c0 bytes match the
  already-ported `switch.ko` `struct switch_phy` prefix (ops 0x000, mii
  0x008, link_changed 0x038, list 0x048, active block 0x058, requested
  block 0x0e0, status 0x188, misc_ops 0x2b0, group 0x2b8). `switch_port`'s
  `sfp` pointer at +0x2c8 is the alias of `phy->sfp_of` (phy+0x2c0); the
  remaining 0x50 bytes (sfp/SFP runtime/private/mtd) fit inside
  `switch_port`'s 0x2c8..0x318 reservation.
- `struct phy_ops` is 0x50: `base`, init, cleanup, enable, disable,
  set_settings, get_settings, dump, read_eeprom, write_eeprom.  Lookup is
  the vendor base-chain walk.  The default table fills
  init/enable/disable/set_settings/get_settings/dump exactly like the
  vendor .data table; cleanup and both eeprom slots are NULL.
- The two **0x88 settings blocks** are at phy+0x58 (active) and phy+0xe0
  (requested).  Layout (packed; assembly-verified): 8-byte link header,
  then the 0x60-byte vendor ethtool view at +0x08, pause at +0x68, FEC at
  +0x78.  The block view has speed +0x0c, duplex +0x10, autoneg +0x13,
  SFP mode maps +0x24/+0x2c, supported +0x38, advertising +0x48,
  lp_advertising +0x58.  The embedded 0x60 view has speed +0x04, duplex
  +0x08, autoneg +0x0b, and link-mode arrays at +0x30/+0x40/+0x50.
- The 0x60 view is **byte-compatible with 6.18
  `struct ethtool_link_ksettings`**; this is asserted at compile time
  (`base.cmd/speed/duplex/autoneg`, `link_modes.supported/advertising/
  lp_advertising`).  `phy_get_settings`/`phy_set_settings` therefore copy
  0x60 bytes straight into/out of the kernel structure, and switch.ko's
  direct pass-through is correct.  This resolves the survey's top ABI
  risk in the favourable direction (no translation needed for the link
  settings blob).
- 6.18 changed the pause/FEC UAPI layouts.  The block keeps the 5.6.3
  byte order in private `struct phy_pauseparam`/`struct phy_fecparam`
  (pause: autoneg/rx/tx/reserved; FEC: cmd/fec/active_fec/reserved); the
  exported wrappers translate field-by-field against 6.18
  `ethtool_pauseparam` (`cmd/autoneg/rx_pause/tx_pause`) and
  `ethtool_fecparam` (`cmd/active_fec/fec/reserved`).  Backends reading
  the block see the vendor order.
- Bitmaps are `u64[2]` because they are packed at 4-byte-aligned offsets.
  Never take the address of a packed member: use `PHY_ACTIVE_BLOCK()`,
  `PHY_REQUESTED_BLOCK()`, `PHY_BLOCK_MEMBER()`, `PHY_FORCED_MODE()`.
- `phy+0x108` (forced link-mode index) aliases byte 4 of
  `requested.mode_map0`; use `PHY_FORCED_MODE()`.
- The EEPROM cache is one 256-byte buffer at phy+0x194.  The A2 page is
  read into the same buffer at +0x80; A0 checksums at 0x3f/0x5f, A2 at
  0xbf/0xdf.  (The survey's "A2 cache at 0x214" is the same buffer at
  +0x80.)
- `struct phy_group` is 0x20 in a 128-byte zeroed allocation
  (`kzalloc(128)` replaces the vendor's kmalloc-128 cache); `flags` at
  +0x1a is the SFP FSM latch cleared by the poll task.

## 4. Vendor-symbol shims

- `get_hcfg` (vendor flash.ko) and `is_ampere_routerboard` (vendor
  vmlinux) are **weak externs** resolved once in `phy_main.c` via
  `symbol_get()`.  A per-symbol `got_*` flag gates `symbol_put()` on exit
  (6.18 `symbol_put()` BUG_ONs when the symbol is absent).  The shims are
  exposed to P3/P4/P5 as `phy_board_name()` and
  `phy_is_ampere_routerboard()`; no code path has a hard link dependency.
- At load time on 6.18 both lookups fail and may print one
  `symbol_get` warning each; this is expected and harmless.
- `phy_board_name()` returns `get_hcfg(0x17, 0)` or NULL;
  `phy_is_ampere_routerboard()` returns false when absent.

## 5. Compile / ABI verification

- Clean external-module build: `make -C $K ... M=$W/phy_helper modules`
  → **rc=0**, **no compiler warnings**.
- The only modpost message is
  `WARNING: modpost: missing MODULE_DESCRIPTION() in phy_helper.o`,
  which every green module in this tree emits because
  `CONFIG_MODULE_STRIPPED=y` strips author/description from `.modinfo`.
- Export diff vs vendor: **77/77 names, no missing, no extra**.
- Symbol kind/size diff vs vendor `.symtab`: **0 mismatches**.  48 strong
  functions (`T`), 3 strong data (`phy_default_ops` 0x50 +
  `macsec_*_ops` 0x98 each), 26 weak stubs (12 P2 funcs + 14 ops tables).
- `.ko`: 349,752 bytes, sha256
  `e0f3066d32af1a27dde3898e45098b1d2bb8288d727c536a501638f1ace62d6b`.
- Struct asserts: phy 0x310, ops 0x50, group 0x20, block 0x88, view 0x60,
  plus every field offset listed above and the ksettings compatibility
  asserts.  Any drift fails the build.

## 6. Deliberate adaptations (6.18 / safety)

1. **Double enable/disable**: the vendor executes `BUG()`; the port logs
   an error and returns.  The ported switch.ko checks the state bit, so
   this should not fire.
2. **SFP create failure**: the vendor BUG()s; the port warns and leaves
   `phy->sfp = NULL`.
3. **Timers**: `del_timer_sync` → `timer_delete_sync`; `cleanup_module`
   stops the timer and cancels the work item (vendor exit is a no-op, but
   unloading with an armed 10-jiffy timer would be unsafe).
4. **`phy_get_capabilities()` returns 0.**  The vendor loads
   `dev->ethtool_ops` from `net_device+0x1f8`, calls slot +8 (get_drvinfo
   in the vendor's backported ethtool_ops layout) and reads a private u32
   at buffer+0xa8; no 6.18 contract exists and the buffer index does not
   match any mainline drvinfo member.  Consequence: capability-bit-8
   branches (SFP MAC-mode forcing, lane reinit) take the default path.
   The branches themselves are ported in `phy_refresh_settings()`,
   `phy_call_set_settings()` and `phy_reinit_lane()`; they go live once
   alder_eth exposes a real capability query.  **Open item for the
   alder_eth survey / integration agent.**
5. **`phy_default_enable()` timing probe** uses `ktime_get()` instead of
   `cntpct_el0`; the print is a one-time debug line.
6. **netdev carrier/queue state**: `dev->state` bit 2 is replaced by
   `netif_carrier_ok()`; the vendor's direct `_tx[i].trans_start` loop
   uses `WRITE_ONCE(netdev_get_tx_queue(dev, i)->trans_start, jiffies)`.
7. **Poll list removal** zeroes node->next/prev after `list_del()` to keep
   the vendor's "re-add when prev == NULL" semantics on re-enable.
8. **Pause `reserved` word**: the vendor's fourth pause word is treated as
   a second pause-mode flag.  `phy_set_pauseparam()` zero-fills it because
   6.18 `struct ethtool_pauseparam` has no such field; hardware validation
   of RX-only pause advertisement is advised.

## 7. What P2/P3/P4/P5 and integration must know

- **The header is frozen.**  Do not change `struct phy`, `struct phy_ops`,
  `struct phy_group`, `struct phy_settings_block`, `struct phy_settings`
  or the state bits.  Add new private structures to your own file, not to
  `phy_helper.h`; if a cross-package field is genuinely required, raise it
  before editing the frozen layout (the static asserts will catch drift).
- **Ops tables**: define `struct phy_ops <name>` (0x50) with `.base`
  pointing at `phy_default_ops` where the vendor does.  The P1 DT match
  table binds `"en8801"`→`phy_airoha_ops`, `"en8811"`→`phy_en8811_ops`,
  `"atheros"`→`phy_atheros_ops`, `"qca8081"`→`phy_qca8081_ops`.
  `phy_get_ops_from_dt()` falls back to `phy_default_ops`.
- **Callbacks**: `init/cleanup/enable/disable/set_settings/get_settings/
  dump` are `void` in this ABI (the vendor's actual functions return
  void); `read_eeprom`/`write_eeprom` return `int`.  P3/P4 tables must
  match the header.
- **Backends receive the block base**, not the 0x60 view:
  `set_settings(phy, struct phy_settings_block *)`.  Use the
  `PHY_BLOCK_MEMBER()` byte helpers; block fields are packed.
- **P2 SFP internals** must provide the 17 functions listed in §2 with
  the exact signatures in `phy_helper.h`.  Remove the corresponding weak
  stubs (integrate by dropping `phy_stubs_wip.o` from the Makefile) so
  the strong definitions win and the export table has no duplicates.
- **P2 owns the exported `sfp_*`/`i2c_*` symbols**; P3/P4 own the ops
  tables; P5 owns `marvell_mtd.h`.  P1 deliberately does not declare
  `mtd_init/mtd_get/mtd_cleanup`.
- **hwmon**: P4 registers
  `devm_hwmon_device_register_with_groups(parent, name, phy, groups)`;
  the P1 callbacks fetch the phy with `dev_get_drvdata(dev)` and take
  `rtnl_lock()` around clause-45 reads.
- **Module init** is in `phy_main.c`; do not add another
  `module_init()`.  `phy_core_init()` sets up the timer/work.
- **EEPROM**: P2's `phy_sfp_read_eeprom()` may be called with
  `buf == NULL` (vendor path) and must tolerate it.
- The **link-mode table** (`phy_link_mode_table[34]`, `.rodata+0x3e8` in
  the vendor) is provided by P1 and used by P2's QSFP/QSFP-DD mode
  selection through `phy_calc_link_modes()`.
- Helpers available to all WPs from `phy_cl22_cl45.c`:
  `phy_cl22_rd/wr/set/clear/mod/reset/is_ready/dump`,
  `phy_cl45_rd/wr/bit/set/clear/mod/wait`, `phy_mmd_rd/wr`,
  `phy_name()`.
- Internal settings/lifecycle helpers available module-wide:
  `PHY_ACTIVE_BLOCK()`, `PHY_REQUESTED_BLOCK()`, `PHY_BLOCK_MEMBER()`,
  `PHY_FORCED_MODE()`, `phy_link_mode_set/test()`,
  `phy_reset_settings/reset_status_block()`, `phy_reinit_lane()`,
  `phy_force_requested_settings()`, `phy_call_set_settings()`,
  `phy_refresh_settings()`, `phy_update_link_modes()`,
  `phy_update_state()`, `phy_get_sfp_settings()`, `phy_lane0()`,
  `phy_lane_sfp()`, `phy_is_lane0()`, `phy_sfp_of_is_sfp/qsfp()`.

## 8. Known approximations / open questions

1. `phy_update_link_modes()` (vendor `FUN_00102388`) is ported
   structurally, including the per-lane SFP state mask and the
   `sfp_mode.mode/lane/data` bookkeeping.  The vendor's multi-lane
   mode-alignment decision (the `(len-1) & lane` / lane-count checks and
   the `iVar4` comparison) is reproduced from the disassembly but could
   not be validated against silicon.  P2/QSFP validation must exercise
   `phy_qsfp_set_settings` on a multi-lane module.
2. `phy_refresh_settings()` (vendor `FUN_00102a0c`) now follows the
   vendor's label flow (`cap_apply` / `check_adv` / `reinit_lanes` /
   `tail`).  The capability-gated paths are inert while
   `phy_get_capabilities()` returns 0.
3. The vendor's `phy_get_capabilities()` itself appears to read an
   uninitialised/private drvinfo field; the vendor behaviour is not
   reproducible on 6.18.  Treat the capability API as an alder_eth
   integration item.
4. `phy_default_set_adv_sfp()` passes flags=0 to
   `phy_default_set_adv()` (Ghidra lost the fifth argument).  The SFP
   branch sets the internal flag anyway when `sfp_of` says SFP.
5. `phy_cl22_dump()`/`phy_default_enable()` use the vendor's
   `"\001c"` RouterOS log marker and `%lluns` timing format verbatim.
6. The vendor's DAC quirk in the link-change path (`XS+31LC10D`,
   `XS+27LC15D`, `XS+33LC15D`: A2 bytes 0x6e/0x76 rewritten) is
   reproduced; it only runs for non-SFP-cage ports with a valid A0
   checksum.
7. `struct phy` is arm64-only by construction (`unsigned long` fields);
   the module is not intended for 32-bit builds.
