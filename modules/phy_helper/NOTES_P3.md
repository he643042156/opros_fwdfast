# phy_helper.ko — P3 (Airoha EN8801S/EN8811 + MediaTek + QCA/Atheros) notes

Source: RouterOS 7.26beta7 arm64 `phy_helper.ko` (Linux 5.6.3).
Target: Linux 6.18.60, XG-040G-MD / IPQ9574.
Work package: **P3 — the six Airoha/MediaTek/QCA/Atheros ops tables and every
function reachable from them.**

Deliverable files (all in this directory):

| File | LOC | Contents |
|---|---:|---|
| `phy_airoha.h` | 66 | internal-only shared definitions (LED private object, board-name helper, private-area accessors); **not** part of the frozen ABI |
| `phy_airoha.c` | 1001 | EN8801S/EN8811/MediaTek backends, Airoha SDK/PBUS/SMI helpers, `phy_airoha_ops`/`phy_en8811_ops`/`phy_mediatek_ops` |
| `phy_qca.c` | 421 | QCA8081/Atheros backends, QCA indirect-register helpers, `phy_qca8081_ops`/`phy_atheros_ops`/`phy_atheros_led_ops` |

Total 1,488 lines.

## 1. Function coverage

52 functions implemented, 2 deliberately deferred. Vendor addresses are the
Ghidra/REA addresses (vendor `.text` base 0x1006c0).

### 1.1 `airoha_mediatek` cluster — 18/18

| Vendor | Vendor name | Port symbol | Notes |
|---|---|---|---|
| 0x119240 | phy_airoha_cleanup | `phy_airoha_cleanup` | LED object free; ADAPTED: unregister before kfree |
| 0x119260 | FUN_00119260 | `en8811_indirect_rd` | page-4 32-bit read via regs 0x15..0x18 |
| 0x1192ec | phy_en8811_enable | `phy_en8811_enable` | 0xc0ff PHY-ID2 boot sequence else default |
| 0x119388 | FUN_00119388 | `en8811_smi_page` | MMD7 reg 0x20 select |
| 0x1193c0 | FUN_001193c0 | `en8811_sgmii_adv` | reg4/reg9/MMD7-0x20 advert bits |
| 0x119434 | phy_en8811_set_settings | `phy_en8811_set_settings` | forced 10/100/1000/2500 |
| 0x119500 | phy_airoha_init | `phy_airoha_init` | phase1 + set_adv + board-gated LED + force_disable |
| 0x119600 | phy_en8811_get_settings | `phy_en8811_get_settings` | 2500/AN decode |
| 0x11969c | phy_en8811_init | `phy_en8811_init` | default init + supported-bit tweak |
| 0x1197c8 | phy_airoha_setup_leds | `phy_airoha_setup_leds` | MMD 0x1f LED groups, DT/board gated |
| 0x119a18 | phy_airoha_enable | `phy_airoha_enable` | setup_leds + default enable |
| 0x119a30 | phy_airoha_led_act_set | `phy_airoha_led_act_set` (static) | LED brightness callback |
| 0x119d50 | FUN_00119d50 | `en8801s_phase2_init` | PBUS type-4 phase 2 |
| 0x11a6e8 | phy_mediatek_cleanup | `phy_mediatek_cleanup` | empty (vendor no-op) |
| 0x11a6ec | phy_mediatek_set_settings | `phy_mediatek_set_settings` | forced speed + 100-jiffy link latch |
| 0x11a958 | phy_mediatek_enable | `phy_mediatek_enable` | reset + AN restart |
| 0x11a9c4 | phy_mediatek_get_settings | `phy_mediatek_get_settings` | link decode + link latch |
| 0x11ab00 | phy_mediatek_init | `phy_mediatek_init` | default init + MMD1f + force_disable |

### 1.2 `airoha_sdk` cluster — 16/18 (+2 outside-cluster helpers)

| Vendor | Vendor name | Port symbol |
|---|---|---|
| 0x118fc8 | FUN_00118fc8 | `airoha_smi_wr` |
| 0x11903c | FUN_0011903c | `airoha_smi_rmw` |
| 0x1190c8 | FUN_001190c8 | `phy_board_cmp` / `phy_board_is` |
| 0x1190f4 | FUN_001190f4 | `airoha_dt_prop_u32` |
| 0x119170 | FUN_00119170 | `airoha_led_amber_index` |
| 0x1191d8 | FUN_001191d8 | `airoha_led_green_index` |
| 0x119a78 | FUN_00119a78 | `airoha_pbus_wr` |
| 0x119af8 | FUN_00119af8 | `airoha_pbus_rd` |
| 0x119b74 | FUN_00119b74 | `phy_raw_wr` (leaf; also used as the generic MDIO write) |
| 0x119b84 | FUN_00119b84 | `airoha_indirect_wr` |
| 0x119be0 | FUN_00119be0 | `airoha_pbus_cmd` |
| 0x119c60 | FUN_00119c60 | `airoha_indirect_wr1` |
| 0x119cb4 | FUN_00119cb4 | `airoha_indirect_rd` |
| 0x119d08 | FUN_00119d08 | `airoha_indirect_rmw1` |
| 0x11a208 | en8801s_phase1_init | `en8801s_phase1_init` |
| 0x11a4b0 | en8801s_read_status | `en8801s_read_status` (the `phy_airoha_ops.get_settings` slot) |

Deferred:
- **0x118460 `FUN_00118460`** — bit-reader whose only caller is
  `mtd_init` 0x118b30 (P5 Marvell SDK). Not reachable from any P3 table;
  belongs to P5.
- **0x119a74 `FUN_00119a74`** — byte-identical duplicate of 0x119a78 with no
  caller in the module. Not ported (dead vendor code).

Needed by these backends but classified under other survey clusters:
- 0x1196c4 `get_sgmii_cfg` (marvell_sdk label, Airoha-only callers) —
  `get_sgmii_cfg()`.
- 0x119738 `get_polarity_cfg` (marvell_sdk label) —
  `get_polarity_cfg()`.
- 0x103ce8 `FUN_00103ce8` (i2c_gpio label) — `qca_ireg_rd`.
- 0x103d18 `FUN_00103d18` (i2c_gpio label) — `qca_ireg_rmw`.

### 1.3 `qca_atheros` cluster — 14/14

| Vendor | Vendor name | Port symbol |
|---|---|---|
| 0x103d90 | phy_qca8081_enable | `phy_qca8081_enable` |
| 0x103dc8 | phy_atheros_enable | `phy_atheros_enable` |
| 0x103f50 | phy_atheros_led_act_set | `phy_atheros_led_act_set` (static) |
| 0x103fa4 | phy_atheros_led_cleanup | `phy_atheros_led_cleanup` |
| 0x103fbc | phy_qca8075_led_act_set | `phy_qca8075_led_act_set` (static) |
| 0x1040b0 | phy_atheros_led_enable | `phy_atheros_led_enable` |
| 0x1040f8 | phy_qca8081_dump | `phy_qca8081_dump` |
| 0x104240 | phy_qca8081_set_settings | `phy_qca8081_set_settings` |
| 0x10436c | phy_qca8081_led_act_set | `phy_qca8081_led_act_set` (static) |
| 0x1045b8 | FUN_001045b8 | `phy_qca_led_classdev_register` |
| 0x104660 | phy_atheros_init | `phy_atheros_init` |
| 0x1046f8 | phy_qca8081_init | `phy_qca8081_init` |
| 0x1047c0 | phy_atheros_led_init | `phy_atheros_led_init` |
| 0x104850 | phy_qca8081_get_settings | `phy_qca8081_get_settings` |

## 2. Ops tables — exact vendor slot maps

Verified slot-by-slot against the vendor `.rela.data` relocations
(`phy_default_ops` = `.data+0x0`). Every table is `struct phy_ops`, exactly
0x50 bytes, with `.base = &phy_default_ops` where the vendor has one.

`phy_airoha_ops` (vendor `.data+0x610`):

| Slot | Vendor | Port |
|---|---|---|
| 0x00 base | `phy_default_ops` | `&phy_default_ops` |
| 0x08 init | phy_airoha_init | `phy_airoha_init` |
| 0x10 cleanup | phy_airoha_cleanup | `phy_airoha_cleanup` |
| 0x18 enable | phy_airoha_enable | `phy_airoha_enable` |
| 0x20 disable | NULL | NULL (default chain) |
| 0x28 set_settings | NULL | NULL (default chain) |
| **0x30 get_settings** | **en8801s_read_status** | `en8801s_read_status` |
| 0x38 dump | NULL | NULL |
| 0x40/0x48 eeprom | NULL | NULL |

`phy_en8811_ops` (vendor `.data+0x5c0`):

| Slot | Vendor | Port |
|---|---|---|
| 0x00 base | `phy_default_ops` | `&phy_default_ops` |
| 0x08 init | phy_en8811_init | `phy_en8811_init` |
| 0x18 enable | phy_en8811_enable | `phy_en8811_enable` |
| 0x28 set_settings | phy_en8811_set_settings | `phy_en8811_set_settings` |
| 0x30 get_settings | phy_en8811_get_settings | `phy_en8811_get_settings` |
| cleanup/disable/dump/eeprom | NULL | NULL (default chain) |

`phy_mediatek_ops` (vendor `.data+0x660`): base, init `phy_mediatek_init`,
cleanup `phy_mediatek_cleanup`, enable `phy_mediatek_enable`, set_settings
`phy_mediatek_set_settings`, get_settings `phy_mediatek_get_settings`;
disable/dump/eeprom NULL.

`phy_qca8081_ops` (vendor `.data+0x88`): base, init `phy_qca8081_init`,
cleanup `phy_atheros_led_cleanup` (shared), enable `phy_qca8081_enable`,
set_settings `phy_qca8081_set_settings`, get_settings
`phy_qca8081_get_settings`, dump `phy_qca8081_dump`; disable/eeprom NULL.

`phy_atheros_ops` (vendor `.data+0x128`): base, init `phy_atheros_init`,
cleanup `phy_atheros_led_cleanup`, enable `phy_atheros_enable`;
set/get/dump/eeprom NULL (default chain provides settings).

`phy_atheros_led_ops` (vendor `.data+0xd8`): base, init
`phy_atheros_led_init`, cleanup `phy_atheros_led_cleanup`, enable
`phy_atheros_led_enable`; everything else NULL.

Built module check (`nm` on the throwaway link): six `D` symbols, each
0x50 bytes, one definition each; the `.rela.data` entries of the built
`phy_helper.ko` reproduce the vendor slot map exactly.

## 3. Vendor behaviour encoded

### 3.1 Three register-access schemes

1. **Own address (mii.phy_id)** — P1 `phy_cl22_*`/`phy_cl45_*`/`phy_mmd_*`.
   The MediaTek backend deliberately passes `0x40000000 | reg` with a devad:
   P1's `phy_cl45_rd(phy, devad, reg)` does `reg | devad << 16`, matching the
   vendor instruction `orr w2, w2, w1, lsl #16` at vendor 0x100b28
   (`phy_cl45_rd+0x14`), so the callback sees e.g. `0x40070001`.
2. **Sub-device indirect access (address 0, 1, or phy_id+1)** — raw
   `mii.mdio_read/write` (the P1 cl22 wrappers cannot target another MDIO
   address). Encoding: `reg[31:6]` -> register 0x1f, `reg[5:2]` ->
   register index holding the low 16 data bits, register 0x10 holds the high
   16 bits. Three flavours exist in the vendor and all are reproduced:
   `FUN_00118fc8/0x11903c` (addr = phy_id+1), `FUN_00119b84/0x119cb4`
   (explicit addr), `FUN_00119c60/0x119d08` (hard-coded addr 1).
3. **PBUS command interface (address 0)** — `FUN_00119a78/0x119af8`
   (`reg 0x0d=0x1e, 0x0e=cmd, 0x0d=0x401e, 0x0e=data/read`) and
   `FUN_00119be0` (page 0x52b5; `0x11/0x12` = 32-bit data, `0x10 = cmd|0x8000`).

Truncation is preserved: `FUN_00119a78`'s value parameter is `u16`, so vendor
calls such as `0xffff8014` reach the MDIO callback as `0x8014`, and
`0xffffffff` as `0xffff`.

### 3.2 EN8801S phase state

The vendor keeps a u32 phase counter at **phy+0x190** (P1 exposes that word
as `reserved_190[]`; the port asserts the offset and uses it as
`en8801_phase_state()`). Values: 0 idle, 1 phase-1 done, 2 phase-2 done.
`en8801s_read_status` uses it to trigger the one-shot phase-2 PBUS init when
the first link-up speed is known (state 1) and to run the 0x19e0 link
handshake after a phase-2 link (state 2).

### 3.3 LED private object

Vendor keeps only an 8-byte pointer in `phy->priv` (+0x2d0, P1's union
area). The object itself is allocated from a kmem_cache and carries
`phy`, a last-brightness `int` (vendor +0x1c), a 16-byte `%s-phy` name
buffer and a `struct led_classdev` at vendor +0x20. The port uses `kzalloc`,
a 20-byte name buffer and real 6.18 structure members; the brightness
callbacks map back with `container_of()` instead of hard offsets. Board/machine
gating and all register writes are vendor-identical (see below).

## 4. 6.18 substitutions / adaptations

1. `__const_udelay(0x418958)` == `udelay(1000)` (0x418958 = 1000*0x10c7) and
   `__const_udelay(0x8312b0)` == `udelay(2000)`. Spelled out as `udelay()`.
   The 10x / 500x loops therefore stay 10 ms / 500 ms busy-waits.
2. Vendor `BUG()` on a duplicate/missing LED classdev -> `pr_err` + return
   (same policy as P1's other BUG adaptations).
3. Vendor frees a still-registered `led_classdev` in the cleanup paths.
   The port calls `led_classdev_unregister()` first when registration
   succeeded, then `kfree()`.
4. The vendor's hardcoded `struct led_classdev` offsets (name +0x00,
   brightness_set +0x20, default_trigger +0x70 relative to its 5.6 struct)
   are replaced by real 6.18 members. `led_classdev_register_ext(NULL, cdev,
   NULL)` is stable in 6.18.
5. `sprintf()` into the vendor's 16-byte name field -> `snprintf(name, 20)`.
6. `get_hcfg()` may be absent on 6.18, so `phy_board_name()` can return NULL.
   Vendor `strcmp()`s it unconditionally; the port treats an unknown board as
   "differs from every name" (that is what a valid but unlisted RouterOS
   board name does in the vendor).
7. `of_find_node_by_name(NULL, "airoha-phy")` is looked up per call and
   released with `of_node_put()`; the vendor caches the node and never
   drops the reference.
8. The vendor LED object comes from `kmem_cache_alloc()`; the port uses
   `kzalloc()` (the object is private to the module).
9. `phy->status_lo` (P1 union at +0x188) is read in `phy_atheros_enable`
   exactly like the vendor's `*(int *)(phy+0x188)`.
10. All fixed-width truncations/zero-extensions of the vendor ABI are kept
    (u16 MDIO data, u16 `FUN_00119a78` value, 24-bit page in reg 0x1f,
    32-bit indirect reads zero-extended before the u64 masks).
11. 2500BASE-T uses `ETHTOOL_LINK_MODE_2500baseT_Full_BIT` = 47, matching
    the vendor's `0x800000000000` bit.

## 5. Build / validation

Throwaway-copy method (`/tmp/phy_helper_p3`, never the shared module dir):

- **Stub-free P3 build** (P1 objects + `phy_airoha.o` + `phy_qca.o`, plus a
  throwaway `p3_link_stubs.c` providing the 17 weak P2-internal
  `phy_sfp_*` symbols because P2 has not landed yet):
  `make -C linux-6.18.60 ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- M=/tmp/phy_helper_p3 modules`
  -> **rc=0**, **zero compiler warnings**. The only modpost line is the
  expected `WARNING: modpost: missing MODULE_DESCRIPTION() in phy_helper.o`
  (`CONFIG_MODULE_STRIPPED=y` strips module metadata; every green module in
  this tree emits it, see NOTES_P1.md §5).
- Clean rebuild from scratch (`make ... clean` first) repeats rc=0 / zero
  warnings.
- Ops-table audit of the built `phy_helper.ko`: six `D` symbols, 0x50 bytes
  each, one definition each; `.rela.data` reproduces the vendor table maps
  exactly (`phy_mediatek_ops` at +0x68, `phy_airoha_ops` at +0xb8,
  `phy_en8811_ops` at +0x108, `phy_atheros_ops` at +0x160,
  `phy_atheros_led_ops` at +0x1b0, `phy_qca8081_ops` at +0x200 in the port;
  relative order differs from the vendor but slots/pointers match).
- Export surface: P3 contributes exactly the six ops-table names to
  `__ksymtab`, one entry each (the validation build also exports P1's
  symbols; P2's 12 exported stubs were intentionally absent).
  `phy_led_register`, `phy_led_unregister`, `phy_board_cmp` are
  module-internal (no `EXPORT_SYMBOL`).
- **Weak+strong coexistence experiment** (P1 `phy_stubs_wip.o` kept in the
  build): the LD step succeeds and the strong definitions win (exactly six
  `D`/0x50 table symbols in the linked `phy_helper.o`, zero-filled weak
  duplicates were dropped), but **modpost hard-fails** with
  `ERROR: modpost: phy_helper: 'phy_airoha_ops' exported twice. Previous
  export was in phy_helper.ko` (same for all six). Consequence: the six
  P3 stubs must be deleted from `phy_stubs_wip.c` (or the file dropped once
  P2/P4 land); leaving them in place cannot produce a loadable module.

## 6. Integration instructions

1. Add the two objects to `phy_helper-y` in `Makefile` (order does not
   matter):
   ```
   phy_airoha.o \
   phy_qca.o
   ```
   `ccflags-y := -I$(src)` already covers `phy_airoha.h`.
2. Keep `phy_airoha.h` in the module directory (included by both .c files).
3. In `phy_stubs_wip.c`, delete exactly the six P3 data stubs together with
   their `EXPORT_SYMBOL()` lines:
   `phy_airoha_ops`, `phy_en8811_ops`, `phy_mediatek_ops`,
   `phy_qca8081_ops`, `phy_atheros_ops`, `phy_atheros_led_ops`.
   Leave the eight P4 Marvell tables and all P2 `sfp_*`/`i2c_*`/
   `phy_sfp_*` stubs untouched until their owners land. (Once P2 and P4 have
   landed the whole file can be dropped.)
4. No header, DT-match or `phy_main.c` changes are required. The P1 DT table
   entries `"en8801"->&phy_airoha_ops`, `"en8811"->&phy_en8811_ops`,
   `"atheros"->&phy_atheros_ops`, `"qca8081"->&phy_qca8081_ops` now resolve
   to the strong tables; `phy_atheros_led_ops` and `phy_mediatek_ops` are
   exported for their external consumers (`prestera_dx_mac.ko`,
   `mtk_eth.ko`).
5. Do not edit any P1 file for P3. The one behavioural integration item below
   is a P1-side change and is required for these backends to run.

## 7. CRITICAL integration item — P1 `phy_refresh_settings()` dispatches the
wrong ops slot and omits the copper path

Vendor `FUN_00102a0c` (`phy_refresh_settings`) uses ops slot **+0x30
(`get_settings`)**, not +0x28 (`set_settings`), in both dispatch sites:

- **Top of the function**: after the block prologue,
  `tbz x0,#39,...` at vendor 0x102a5c tests `phy->status` bit 39
  (`PHY_ST_SFP`). When the port is not an SFP port, the vendor walks the base
  chain and calls `ops->get_settings(phy, &block)`, then jumps straight to the
  commit (`LAB_00102bf0`: clear speed/duplex when link==0 and copy the block
  back). Disassembly: vendor 0x102a5c branches to 0x102ca0; 0x102ca0 loads
  `[ops,#0x30]`, 0x102c88..0x102c90 sets `x0=phy, x1=&block` and `blr x2`.
- **Tail**: condition `phy->sfp_mode.mode != NULL ||
  (phy_get_capabilities(phy) & 0x100)`, then the same slot +0x30 walk is
  called. Disassembly: vendor 0x102c80 `ldr x2,[x0,#0x30]` + `blr x2`.

P1's landed `phy_refresh_settings()` (phy_core.c) omits the first branch
entirely and calls `ops->set_settings` at the tail. Consequence on this
board: for copper (non-SFP) ports such as the EN8801S/EN8811/QCA ports, the
backend `get_settings` callbacks never run, so `phy->settings` never receives
the backend link/speed decode and link state cannot track hardware.

Required P1 fix (sketch; not applied here because P1 files are out of P3
scope):

```c
/* in phy_refresh_settings(), right after the b.cmd/pause/fec prologue */
if (!(phy->status & BIT_ULL(39))) {          /* vendor: tbz status,#39 */
    const struct phy_ops *ops;

    for (ops = phy->ops; ops; ops = ops->base)
        if (ops->get_settings) {
            ops->get_settings(phy, &b);
            break;
        }
    goto commit;                             /* vendor LAB_00102bf0 */
}
... existing SFP machinery ...

tail:
    if (phy->sfp_mode.mode || (phy_get_capabilities(phy) & 0x100)) {
        const struct phy_ops *ops;

        for (ops = phy->ops; ops; ops = ops->base)
            if (ops->get_settings) {
                ops->get_settings(phy, &b);
                break;
            }
    }
commit:
    if (b.link == 0) { b.speed = 0; b.duplex = 0; }
    memcpy(cur, &b, sizeof(b));
    ...
```

(Note: the non-SFP vendor path commits the block immediately; it does not
run `phy_get_sfp_settings()`/`phy_update_link_modes()`. The tail dispatch
must also stay `get_settings`; `set_settings` is reached only through the
exported `phy_set_settings`/`phy_call_set_settings()` path, which P1 already
dispatches correctly.)

## 8. Open questions / silicon-validation items

1. **EN8801S PBUS firmware handshake**: the phase-1 sequence (1500 ms wait,
   probe `0x17a5` at address 0x1e then 1, `0xcf8` polarity implant,
   `0x19a8` SMI address renew, PHY-ID `0x9461` poll, BMCR reset poll) and the
   phase-2 magic tables (`0x6fb90a`, `0x2ebaef`, PBUS commands 0xf82..0x3aa,
   the 0x1c08/0x1c38/0x1c30 handshake) are reproduced verbatim from
   pseudocode. Only an EN8801S board can confirm the constants, timing and
   the PBUS-type detection (`0x18e0 & 0xf == 4`).
2. `get_sgmii_cfg()` returns 0x9140 for every machine that is not
   alleycat5/en7523/CRS830-8XB/CRS830-24XG, i.e. 0x9140 on XG-040G-MD.
   `get_polarity_cfg()` returns 2 on XG-040G-MD. Both are board-identity
   decisions from `of_machine_is_compatible()`; confirm against the board DT.
3. LED class devices are only registered on board names `e50`/`e60`/`e62`
   (Airoha) and `c52-cp`/`s53-cp`/`c53-cp`/`c22-cp` plus machines
   `ma53m`/`ma00g` (QCA). On XG-040G-MD `get_hcfg()` is absent -> NULL ->
   no classdev is registered, but `phy_airoha_setup_leds()` still programs the
   LED source groups during enable (vendor does the same when the private LED
   pointer is NULL). The `"dark-mode-trigger"` default trigger is a RouterOS
   trigger; 6.18 LED core will register the classdev but may log a missing
   trigger.
4. `airoha_dt_prop_u32()` expects an `airoha-phy` DT node with
   `green-led`/`amber-led`/`invert-green`/`invert-amber` 32-bit big-endian
   properties. Missing node/property yields the vendor defaults
   (9/3/absent->0x8001/0x8008).
5. The vendor mdio callbacks must accept 24-bit page values in register 0x1f
   and the `0x40000000`-tagged clause-45 register encoding. Both are MAC
   driver (alder_eth/switch) contracts; confirm against their mdio_read/write
   implementations.
6. `phy_atheros_enable()`'s LED/status tail reads `phy->status_lo` and
   branches on values 9/10/11. Those values are written by the consumer
   (switch.ko port state), not by phy_helper; confirm the consumer's encoding
   on the board.
7. MediaTek speed decode maps PHY register 0x1d bits [4:2] minus one through
   {100, 1000, 2500}; only a MediaTek PHY can confirm the mapping.
8. QCA indirect register pair defaults to 0x1d/0x1e (vendor `.data+0x80/0x84`)
   and switches to 0x1e/0x1f after the Motorcom ID 0x4f51e91b is seen. The
   pair is module-global as in the vendor.
9. Phase-1 runs a 500 ms busy-wait (`udelay(1000)` x500) and a 1500 ms
   `msleep()`; the vendor does the same, but the consumer must call
   `phy_setup()` from process context.
10. The internal cross-object symbols `phy_led_register`,
    `phy_led_unregister` and `phy_board_cmp` are not exported. If a later
    work package defines a same-named global, rename these three in
    `phy_airoha.h`/both .c files (no ABI impact).

## 9. Deferred coverage summary

- Implemented: 52 vendor functions (18 + 16 + 14 + 4 helpers) plus the six
  ops tables and the LED/brightness callbacks.
- Deferred: `FUN_00118460` (P5 `mtd_init` helper) and `FUN_00119a74` (dead
  duplicate) — 2 functions, neither reachable from any P3 table.
- Marvell functions and `phy->mtd` (+0x308) untouched, per the user directive.
