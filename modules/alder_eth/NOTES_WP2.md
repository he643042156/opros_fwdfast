# WP2 notes - MDIO bus + QCA8084/QCA808x/QCA81xx PHY drivers

Status: **WP2 complete, self-validated in throwaway build copies, and
integration-linked against the landed WP3 and WP4 objects.**
Vendor target: `alder_eth.ko`, RouterOS 7.26beta7 arm64 (Linux 5.6.3), sha256
`9ce5de7adfa389c36573a41657ff688e79152a596c0688e4ee85a579beaa36b8`.
Host target: Linux 6.18.60 (patched tree), board XG-040G-MD (IPQ9574 Alder).

The three files below are new; no WP1 file was modified.  They replace the
weak `mdio_*` stubs at link time (verified with `nm`: the five stub names are
strong `T` symbols in `alder_eth.ko`).

## 1. Files and size

| File | LOC | Contents |
|---|---:|---|
| `alder_mdio.c` | 1359 | MDIO bus layer, section lock/token, scan, PHY-id table, reset GPIOs, async bulk engine, MHT clock database (5 cluster functions) |
| `alder_phy_qca808x.c` | 1000 | QCA8084 package + QCA808x port PHY driver and `phy_qca8084_ops` |
| `alder_phy_qca81xx.c` | 891 | QCA81xx PHY driver and `phy_qca81xx_ops` |

### Validation performed

1. Isolation build (WP1 objects + the three WP2 files + a throwaway
   `wp2_build_stubs.c` for not-yet-landed WP3/WP5 symbols):

   ```
   make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- \
        M=/tmp/alder_wp2 KBUILD_EXTRA_SYMBOLS=$W/switch/Module.symvers modules
   rc=0, zero compiler warnings
   ```

   Only modpost line: `missing MODULE_DESCRIPTION()` - the expected
   `CONFIG_MODULE_STRIPPED=y` artifact documented in NOTES_WP1.md.

2. Integration link WP1+WP2+**real WP3** (`alder_uniphy.o alder_clk.o
   alder_ssdk_mht.o`), `KBUILD_EXTRA_SYMBOLS` = switch + phy_helper:
   every WP2<->WP3 symbol resolves; only WP3's WP4 dependencies remain
   unresolved (list in section 4).

3. Integration link WP1+WP2+WP3+**real WP4** (`alder_ppe_core.o
   alder_port_mac.o alder_adpt_hppe.o`): **no WP2-related unresolved symbol
   remains**.  Remaining gaps are WP3/WP4-internal:
   `port_id_to_uniphy_index`, `qca_uniphy_reg_read`, `qca_uniphy_reg_write`,
   `ppe_apply_port_opts`, `__ppe_flush_qid`, `switch_alder_ppe_init` (WP5).

`nm` proof from the isolation module:

```
T mdio_init / mdio_cleanup / mdio_addr_fixup / mdio_scan_devices
T mdio_get_phy_id_by_index
T alder_mdio_read / alder_mdio_write / cux_alder_mdio_read / cux_alder_mdio_write
T mdio_section_lock / mdio_section_unlock / mdio_section_read / mdio_section_write
T alder_mdio_bulk
T FUN_00109c50 / FUN_00109f88 / FUN_0010a080 / FUN_0010a178
T qca8084_phy_* / qca808x_phy_* / qca81xx_phy_* (see coverage)
T qca81xx_soc_modify          (plus EXPORT_SYMBOL, the .ko's single export)
W uniphy_init / ppe_init / ppe_ops_init / edma_* / nss_data_plane_init
  (WP3-WP7 weak stubs remain weak; only the WP2 stubs were overridden)
```

## 2. Function coverage

`phy_drv` inventory: 93 entries.  **89 implemented**, **4 not separately
implemented** because another WP absorbed or made them dead (section 4).
Ghidra-only names are mapped to the source name in parentheses.

### 2.1 MDIO layer + MHT clock database (alder_mdio.c) - 26/26 entries

| Vendor | Implementation |
|---|---|
| 0x106280 `alder_mdio_timer` | static hrtimer callback (bulk engine) |
| 0x106390 `mdio_init` | strong; DT node, reset GPIOs, iomap, Manhattan scan, hrtimer/waitqueue |
| 0x1065f8 `mdio_cleanup` | strong; iounmap + gpiod_put + hrtimer_cancel |
| 0x106620 `mdio_addr_fixup` | strong; calls WP3 `qca_mht_cfg_addr()` |
| 0x1066d8 `mdio_get_phy_id_by_index` | strong; wildcard for phy_id 0/-1 |
| 0x106730/788/7d0 `mdio_phy_addr_to_port_id_get`, `mdio_port_id_to_phy_addr_get/set` | strong |
| 0x106818 `mdio_get_dev_count`, 0x106878 `mdio_get_ids_by_phy_id` | strong |
| 0x1068b8 `mdio_section_lock`, 0x106918 `mdio_section_unlock` | strong (new global symbols; see 5.2) |
| 0x106970 `mdio_section_read`, 0x106ae8 `mdio_section_write` | strong |
| 0x106a48/0x106a98/0x106b98/0x106bd0 `alder_mdio_read/write`, `cux_*` | strong |
| 0x106c18 `mdio_scan_devices` | strong; CL22/CL45 probe, AL6011 correction, Manhattan verify |
| 0x107020 `alder_mdio_bulk` | strong (no in-module caller in the vendor; kept) |
| 0x109c50 `FUN_00109c50` | strong; MHT per-port clock-name list builder |
| 0x109f88 `FUN_00109f88` | strong; MHT clock descriptor lookup (64-entry table) |
| 0x109ff8 `FUN_00109ff8` | `alder_mht_clk_update()` (static) |
| 0x10a080 `FUN_0010a080` | strong; MHT clock parent/mux set |
| 0x10a178 `FUN_0010a178` | strong; MHT clock rate/divider set |

The vendor's low-level MDIO primitives are *not* in the phy_drv list but are
required and were reimplemented as `static` helpers here (survey clustered
them into `edma`/WP6, see section 4): `FUN_00105fd8` -> `mdio_wait_busy`,
`FUN_00106180` -> `mdio_cmd_cl22`, `FUN_00106110` -> `mdio_cmd_cl45_raw`,
`FUN_001061c0` -> `mdio_xfer_start`, `FUN_001060e0` -> `hrtimer_forward` in the
timer callback, `FUN_00106060/0x106088` -> `mdio_gpio_set`,
`FUN_001060b0` -> kernel spinlock.

**MHT clock database:** the five 0x109c50..0x10a178 entries are conceptually
WP3 clock code, but WP3's `alder_ssdk_mht.c` calls them by their Ghidra names
and does not define them, so WP2 implements them.  `FUN_00109f88` searches the
vendor's 64 x 0x38 descriptor table; that table is statically initialised data
in the vendor `.data` section (`.data+0x470`), so it was extracted from the
.ko by resolving `.rela.data` pointer relocations (names, rate arrays, parent
arrays).  The generated C table is embedded in `alder_mdio.c`; field layout:

```
+0x00 s32 rate/divider register offset   (clock + 0xc800000)
+0x04 u32 optional mux register offset   (0: mux shares +0x00)
+0x08 s32 gate/status register offset    } WP3's struct alder_mht_clk_desc
+0x0c u32 gate/assert mask               }
+0x10 char *name
+0x18 u64 *rates; +0x20 count
+0x28 struct { u64 rate; s32 id; u32 mux; } *parents; +0x30 count
```

### 2.2 QCA8084/QCA808x (alder_phy_qca808x.c) - 45/45 entries

Callbacks: `phy_qca8084_enable/set_settings/init/get_settings` (0x107134,
0x107174, 0x107230, 0x107268).  Ops table `phy_qca8084_ops`.

QCA8084 package: `qca8084_phy_hw_init` 0x108900;
`qca8084_phy_interface_set_mode` 0x1089d8 (global, WP3 caller);
`qca8084_phy_fixup_ability` 0x108a68; `qca8084_phy_fifo_reset` 0x108b04;
`qca8084_phy_function_reset` 0x108b28; `qca8084_phy_speed_fixup` 0x108b68
(global); EEE set/get/partner/cap/status 0x108cb0..0x108d64.

QCA808x core: `qca808x_phy_mmd_read/write/modify_mmd` 0x108dcc..0x108e14;
`FUN_00108dac/0x108db0` (`qca808x_mii_read`, both addresses are one helper);
`FUN_00108e54` (`qca808x_phy_fifo_reset_ctl`) 0x108e54;
`qca808x_phy_modify_mii` 0x108e98, `qca808x_phy_reset` 0x108ed8,
`qca808x_phy_read/write/modify_debug` 0x108f04..0x108fa8,
`qca808x_phy_get_partner_ability` 0x109070,
`qca808x_phy_get_ability` 0x109198,
`qca808x_phy_set_autoneg_advertisement` 0x109328,
`qca808x_phy_set_force_speed` 0x109470,
`qca808x_phy_get_status` 0x1095e0, `qca808x_phy_2500caps` 0x1096a8,
`qca808x_phy_fix_get_status` 0x109710 (global, WP3 caller),
`qca808x_phy_function_reset` 0x1097f8,
`qca808x_phy_restart_autoneg` 0x109844,
`qca808x_phy_led_init` 0x109880 (global; WP5 calls it),
`qca808x_phy_init` 0x1099cc (global; WP5 calls it).

### 2.3 QCA81xx (alder_phy_qca81xx.c) - 23/23 entries

Callbacks: `phy_qca81xx_enable/disable/set_settings/get_settings/init`
(0x10739c, 0x1073e4, 0x1073f8, 0x1076d4, 0x107988).  Ops table
`phy_qca81xx_ops`.

Helpers: `FUN_00107360/0x107378/0x107648` -> `wp2_bit_set`,
`wp2_bit_set_cond`, `wp2_modes_from_reg`;
`qca81xx_phy_read/write_mmd`, `set/clear_bits_mmd` 0x10b308..0x10b37c;
`FUN_0010b3bc` -> `qca81xx_xpcs_reset`;
`qca81xx_phy_debug_write/read` 0x10b454/0x10b4a4;
`qca81xx_soc_read/write/modify` 0x10b4dc..0x10b5dc (**soc_modify exported**);
`FUN_0010b60c/0x10b650/0x10b694/0x10b708` -> `qca81xx_soc_gpio0/1`,
`qca81xx_soc_pulse0/1`;
`qca81xx_phy_modify_mmd_changed` 0x10b77c;
`qca81xx_phy_debug_modify` 0x10b7d4;
`qca81xx_phy_speed_clk_set` 0x10b820;
`qca81xx_phy_speed_fixup` 0x10b930 (global; WP5 caller);
`qca81xx_phy_init` 0x10bacc (global; WP5 calls it).

`FUN_0010b2c0` (formally `uniphy_clk`/WP3) is reimplemented privately as
`qca81xx_mmd_modify_next()` (MMD modify at PHY address + 1).  WP3 also has its
own `FUN_0010b2c0()` for a different encoding, so the two do not collide.

## 3. Vendor behaviour notes worth keeping in mind

* MDIO section protocol: `mdio_section_lock()` returns a random token and
  holds a spinlock with BH disabled; `mdio_section_read/write` reject a
  zero/stale token.  This is a vendor consistency check, not an address.
* `alder_mdio_read()/write()` ignore their first (bus) argument.
* CL45 register addresses are `0x40000000 | devad << 16 | reg`; the vendor
  writes control 0x100 inside the CL45 command setup and then 0x102 for a
  CL45 read (two waits); this is preserved.
* PHY-id table is 32 x u32 (`memset 0xff`, 0x80 bytes).  The probe tries CL22
  regs 2/3, then CL45 MMD1 regs 2/3 when CL22 fails or yields 0.
* `mdio_get_phy_id_by_index` wildcards are phy_id 0 and -1 only.  The
  instruction-level check is `(u32)(phy_id - 1) > 0xfffffffd`; WP1 NOTES'
  claim that -2 is also a wildcard is not what the vendor code does.
* QCA81xx secure-control (`qca81xx_soc_*`) address encoding is vendor-specific
  and differs from the mainline qca8084 reference: MDIO address
  `((regaddr | (phy+2)<<24) >> 24) & 0x1f`, command register
  `(((regaddr>>20)&0xf)<<1)|1`, payload `(regaddr>>4)&0xffff`, data 16-bit
  halves at `(regaddr<<1)&0x18` and `+4`.  Vendor disassembly was used, not the
  reference driver.
* `qca8084_phy_speed_fixup` / `qca81xx_phy_speed_fixup` operate on the vendor
  5-word status array (`[0]=link, [1]=speed, [2]=duplex, [3]/[4] raw MII bits`).
* MHT clock rate setting reads the *current* mux from the rate register, finds
  the first parent-table entry with that mux (given its rate), computes
  `div = (parent_rate*2)/rate - 1`, falls back to `parent_rate/10`, mux 9 when
  the divider does not fit 5 bits, and finally writes the divider and commits
  via the `base - 4` update register.  Rates must be in the descriptor's rate
  list.  78.125 MHz is special-cased to divider 0 and mux 3.

## 4. Overlaps found (cluster assignments vs. semantics)

| Vendor | Size | Disposition |
|---|---:|---|
| `FUN_00109c50` 0x109c50 | 484 | **implemented by WP2** in alder_mdio.c; WP3 calls it by name |
| `FUN_00109f88` 0x109f88 | 104 | **implemented by WP2**; vendor 64-entry descriptor table extracted from `.data+0x470` |
| `FUN_00109ff8` 0x109ff8 | 120 | **implemented by WP2** as static `alder_mht_clk_update()` |
| `FUN_0010a080` 0x10a080 | 224 | **implemented by WP2** |
| `FUN_0010a178` 0x10a178 | 496 | **implemented by WP2** |
| `FUN_00107118` 0x107118 | 32 | not needed: it is the atomic cmpxchg primitive behind the vendor raw spinlock wrapper `FUN_001060b0`; WP2 uses `spin_lock_bh()`, and WP6's `alder_edma_ring.c` provides its own `cmpxchg()` version. No symbol is referenced |
| `FUN_0010c2f8` 0x10c2f8 | 36 | not needed: WP4's `ppe_read_reg64()` reads the PPE window directly; the helper is dead in the landed WP4 code |
| `FUN_0010c328` 0x10c328 | 28 | not needed: WP4's `ppe_write_regs()` writes the PPE window directly |
| `FUN_0010c350` 0x10c350 | 284 | WP4-owned (management-control profile setup); the landed WP4 code mentions it only in a comment and nothing calls it |

Additional cross-cluster overlap in the other direction: WP6's `edma` cluster
contains `FUN_00105fd8`, `0x106110`, `0x106180`, `0x1061c0`, `0x106060`,
`0x106088`, `0x1060b0`, `0x1060dc`, `0x1060e0`.  These are MDIO/GCC primitives,
not EDMA; WP2 reimplemented their behaviour privately in `alder_mdio.c`
(static).  **WP6 must not define a second copy under these names.**

## 5. Cross-WP symbol contract (validated by the integration links)

### 5.1 Symbols WP2 needs

From WP3 (same module; all resolved in the WP1+WP2+WP3 link):

```c
int  qca_mht_cfg_addr(int phy_addr, int phy_addr2);      /* mdio_addr_fixup */
int  qca_mht_mem_ctrl_set(u32 reg, int value);            /* interface_set_mode */
int  mht_interface_uqxgmii_mode_set(void);
void ssdk_mht_gcc_clock_init(u32 clock, unsigned long rate);
int  ssdk_mht_pinctrl_init(void);
int  mht_uniphy_mode_check(int uniphy, u32 mask);
int  qca_mht_port_id_get(u32 phy_addr);
int  mht_uniphy_xpcs_autoneg_restart(int port);
int  mht_port_speed_clock_set(u32 port, int speed);
int  mht_uniphy_xpcs_speed_set(u32 port, int speed);
int  ssdk_mht_port_clk_en_set(u32 port, u32 clk, int enable);
int  ssdk_mht_port_clk_reset(u32 port, u32 clk);
int  mht_uniphy_uqxgmii_function_reset(int port);
u8   uniphy_mac_mode_by_port(int port_id);      /* already in alder_uniphy.h */
/* used by the MHT clock database: */
int  qca_mht_mii_read(u32 addr, u32 *val);
int  qca_mht_mii_write(u32 addr, u32 val);
int  qca_mht_mii_update(u32 addr, u32 mask, u32 value);
```

From `phy_helper.ko` (add `phy_helper/Module.symvers` to
`KBUILD_EXTRA_SYMBOLS`):

```c
extern struct switch_phy_ops phy_default_ops;   /* data */
void phy_default_set_adv(struct switch_phy *phy, u32 speed, char duplex,
                         char sfp, u32 flags);
void phy_resolve_pause2(struct switch_phy *phy, void *block, u32 bmsr,
                        u32 bmsr_lp);
```

None of these phy_helper functions is declared in the frozen headers; WP2
declares them locally in the two PHY files.  `phy_default_ops` is typed
`struct switch_phy_ops` here while phy_helper defines `struct phy_ops`; the
tables are layout-identical (0x50 bytes) and `CONFIG_MODVERSIONS` is off.

### 5.2 Symbols WP2 provides for other WPs

In `alder_mdio.c`:

```c
u32  mdio_section_lock(void);
int  mdio_section_unlock(u32 token);
void alder_mdio_bulk(void *ctx, struct alder_mdio_xfer *xfer);

void *FUN_00109f88(const char *name);            /* WP3 alder_ssdk_mht.c */
int  FUN_00109c50(u32 port, u32 clk_type, const char **out);
void FUN_0010a080(const char *name, int parent);
int  FUN_0010a178(const char *name, u32 rate);
```

WP3's `alder_ssdk_mht.c` already declares and uses the four `FUN_00109*`
symbols and `mdio_section_lock()`, so no header change is strictly required.
Adding the two section prototypes to `alder_phy.h` is still recommended.

In `alder_phy_qca808x.c` (vendor-global symbols; WP3 and WP4 call these):

```c
u16  qca808x_phy_mmd_read(u32 phy_addr, u32 mmd, u32 reg);
void qca808x_phy_mmd_write(u32 phy_addr, u32 mmd, u32 reg, u16 val);
void qca808x_phy_modify_mmd(u32 phy_addr, u32 mmd, u32 reg, u16 mask,
                            u16 val);
void qca808x_phy_modify_mii(u32 phy_addr, u32 reg, u16 mask, u16 val);
void qca808x_phy_reset(u32 phy_addr);
int  qca8084_phy_interface_set_mode(int ctx, int mode);
int  qca8084_phy_speed_fixup(u32 phy_addr, int *status);
int  qca808x_phy_fix_get_status(u32 phy_addr, int *status);
int  qca808x_phy_led_init(u32 phy_addr);
int  qca808x_phy_init(u32 phy_addr);
/* plus the other qca8084_phy_* / qca808x_phy_* helpers listed in 2.2 */
```

In `alder_phy_qca81xx.c`:

```c
int  qca81xx_phy_speed_fixup(u32 phy_addr);   /* WP5 path 0x1111c0 */
void qca81xx_phy_init(u32 phy_addr);          /* WP5 ppe_ops_init */
u32  qca81xx_phy_debug_read(u32 phy_addr, u16 reg);
void qca81xx_soc_modify(int phy_addr, u32 regaddr, u32 clear, u32 set);
     /* exported: EXPORT_SYMBOL(qca81xx_soc_modify) */
```

Confirmed vendor call sites: WP5 `ppe_ops_init` 0x111af8 calls
`qca808x_phy_led_init(phy_addr)`, `qca808x_phy_init(phy_addr)` and
`qca81xx_phy_init(phy_addr)`; `setup_napa` 0x1119e8 calls
`qca808x_phy_init(phy_addr)`; WP3 `mht_port_link_update` 0x1084f8 calls
`qca808x_phy_fix_get_status()`; WP5 path 0x1111c0 calls
`qca81xx_phy_speed_fixup()`; `__adpt_hppe_uniphy_uxgmii_mode_set` 0x114310
calls `qca8084_phy_interface_set_mode(1, 0x15)`.

## 6. Device-tree properties consumed by WP2

All are under the node found by name `mdio` (WP1 spec section 6.8):

| Property | Type | Use |
|---|---|---|
| `reg` (index 0) | 2 cells | `dts_of_iomap(0,np,0)`; at least 0x54 bytes; accesses +0x40..+0x50. IPQ9574: 0x90000/0x64 |
| `phy-reset-gpios` | gpio | optional; requested only when board bit 11 is set (MA53M). **6.18 naming:** `fwnode_gpiod_get_index(np, "phy-reset", ...)` looks for the plural `-gpios` property, so the DTS must use `phy-reset-gpios`, not the vendor's singular `phy-reset-gpio` |
| `switch-reset-gpios` | gpio | same, con_id `switch-reset` |
| child `phy@ADDR` + `manhattan` | bool | when board bits 1/2 (AL6011/AL660) are set, selects the child whose `reg` becomes `mdio_mahattan_phy_addr`; the child is also expected to carry `#phy-cells` per the vendor binding |
| `reg` on the `manhattan` child | u32 | dynamic Manhattan PHY address (default -1) |

Board bits used by WP2 (from WP1's board table / DT `mikrotik,hw-config`):
bit1 `AL6011` and bit2 `AL660` enable the Manhattan scan/fixup and the
AL6011 CL22 id correction; bit11 `MA53M` enables the reset GPIOs; bit24
`ALDER_BOARD_RT_MANHATTAN_PORT` is the runtime Manhattan flag (set by WP1
after `mdio_scan_devices` finds id 0x4dd180) and switches the QCA808x code to
the QCA8084 package paths.  On the current XG-040G-MD default (`any`, board
bit 15) none of the Manhattan/GPIO paths run.

No clock properties are consumed by WP2: the vendor `mdio_init` does not call
`of_clk_get_by_name`; MDIO timing is fixed by the hardware.

## 7. 6.18 substitutions made

| Vendor (5.6.3) | WP2 (6.18.60) |
|---|---|
| `gpiod_get_from_of_node(node, prop, 0, 3, label)` | `fwnode_gpiod_get_index(of_fwnode_handle(np), "phy-reset", 0, GPIOD_OUT_HIGH, label)`; property becomes `*-gpios` |
| `hrtimer_init(&t, 1, 0)` + `t.function = cb` | `hrtimer_setup(&t, cb, CLOCK_MONOTONIC, HRTIMER_MODE_ABS)`; callback returns `enum hrtimer_restart`; `hrtimer_start(..., HRTIMER_MODE_REL)` matches the vendor's start mode 1 |
| `__init_waitqueue_head(wq, "&mdio_wait", key)` | `init_waitqueue_head(wq)`; the vendor overlapped the lockdep key with its flags word at +0xf8 - now a private `flags` field |
| raw spinlock word + manual `local_bh_disable` + `get_random_bytes` token | `spin_lock_bh()` + `get_random_u32()`; token protocol preserved |
| `queued_spin_lock_slowpath` / `FUN_00107118` cmpxchg | kernel spinlocks (helper not needed) |
| `__const_udelay(0x1f752/0x68dbc/0x418958)` | `udelay(30)` / `udelay(100)` / `mdelay(1)` loops (the constants are 30 us, 100 us and 1 ms) |
| manual waitqueue + `schedule_timeout(MAX)` in `alder_mdio_bulk` | `wait_event(mdio.wait, mdio.bulk_done)` with the timer setting the latch |
| `ktime_get()` / 64-bit compare in qca81xx init | `ktime_add_ns()` + `ktime_after()` (kept 64-bit; no truncation) |
| `Yield()` | `cond_resched()` |
| raw MMIO stores + `dmb oshst/oshld` | `readl()`/`writel()` (arm64 accessors already carry the barriers) |
| vendor 0x88-byte settings block passed as `void *` | `struct wp2_phy_settings` packed view with static asserts; `switch.h`'s `struct ethtool_link_ksettings *` is only the ABI pointer type |
| `memset(&table, 0xff, 0x80)` on 32-entry table | `u32 phy_id[32]` (same 0x80 bytes) |
| static MHT clock descriptor table in vendor `.data+0x470` | extracted into a C `static const` table in `alder_mdio.c` (all 64 entries, rates and parent arrays) |
| vendor `.bss` default parent rates (4 x u64) | private `alder_mht_parent_rate[4]`, zero treated as 312.5 MHz (WP3 keeps its own copy of the same defaults) |
| no cleanup of GPIO/hrtimer | `gpiod_put()` for valid descriptors and `hrtimer_cancel()` in `mdio_cleanup()` (safety addition) |

## 8. Integration instructions (exact)

1. Append to `alder_eth-y` in the canonical Makefile (order is irrelevant):

   ```
   alder_mdio.o alder_phy_qca808x.o alder_phy_qca81xx.o
   ```

   Keep `alder_wip_stubs.o` until every WP has landed; the strong WP2
   definitions override the five weak `mdio_*` stubs (verified by `nm`).
   At final integration delete `alder_wip_stubs.o` and the file.

2. Add the provider symvers to `KBUILD_EXTRA_SYMBOLS`:

   ```
   $W/switch/Module.symvers $W/phy_helper/Module.symvers
   ```

   `phy_helper/Module.symvers` supplies `phy_default_ops`,
   `phy_default_set_adv`, `phy_resolve_pause2`.  If a later WP also references
   `switch_*`, keep the switch symvers as well.

3. Recommended (not done - headers are frozen) addition to `alder_phy.h`:

   ```c
   u32  mdio_section_lock(void);
   int  mdio_section_unlock(u32 token);
   ```

   WP3 already repeats these two declarations locally.  The
   `FUN_00109f88/0x109c50/0x10a080/0x10a178` prototypes are likewise repeated
   in `alder_ssdk_mht.c`.  Optional: declare the phy_helper imports
   (`phy_default_ops`, `phy_default_set_adv`, `phy_resolve_pause2`) in
   `alder_phy.h` to avoid repeating them in each WP.

4. The following `alder_wip_stubs.c` entries become obsolete **only after**
   WP2 is in the build: `mdio_init`, `mdio_cleanup`, `mdio_addr_fixup`,
   `mdio_scan_devices`, `mdio_get_phy_id_by_index` (all five are now strong).

5. DTS: use `phy-reset-gpios`/`switch-reset-gpios` on the mdio node (section
   6), and set `mikrotik,hw-config` to `al6011`/`al660` if the Manhattan PHY
   path is required.  For the plain `any` board nothing special is needed.

## 9. Open questions / deliberate divergences

1. **WP3/WP4 internal gaps remain after the WP1+WP2+WP3+WP4 link**
   (`port_id_to_uniphy_index`, `qca_uniphy_reg_read/write`,
   `ppe_apply_port_opts`, `__ppe_flush_qid`, `switch_alder_ppe_init`).
   None of them is referenced by WP2.  `switch_alder_ppe_init` is WP5's
   `switch_type` init entry; WP1's stub file does not provide it, so the final
   link needs WP5.
2. **Reset GPIO property name.**  `fwnode_gpiod_get_index()` cannot look up
   the vendor's singular `phy-reset-gpio`; the integration DTS must use the
   plural `-gpios` spelling.  This path is inactive on `any` boards.
3. The vendor calls `gpiod_get_from_of_node()` twice on the error path; the
   port keeps that retry (harmless, same result).
4. Manhattan verification indexing is bounds-clamped to 0..31; the vendor
   trusts `mdio_mahattan_phy_addr` and could read past the 32-entry table.
5. `alder_mdio_bulk` has no in-module caller in the vendor binary.  It is kept
   for completeness; its waitqueue handling is expressed with `wait_event()`
   instead of the vendor's manual `schedule_timeout()`.
6. `qca8084_phy_get_eee_status()` zero-initialises its local advertisement
   words; the vendor read uninitialised stack words and OR'd them.
7. The QCA808x `FUN_00108e54` "board bit 24" path is a runtime flag
   (`ALDER_BOARD_RT_MANHATTAN_PORT`), set by WP1 after the MDIO scan; before
   that flag is set the non-package path is used, exactly like the vendor.
8. `mdio_mahattan_phy_addr` stays at the board-table value when no
   `manhattan` child is present; `any`/`ma53`/`ma53m` boards leave it -1 and
   skip `mdio_addr_fixup()`.
9. The vendor scan correction write (reg0 = 0x9823, poll bit15, read reg1) is
   blind hardware sequencing reproduced as-is; it needs a real AL6011 board
   to validate.
10. `phy_default_ops` is declared as `struct switch_phy_ops` (layout-identical
    to phy_helper's `struct phy_ops`); if `CONFIG_MODVERSIONS` is ever enabled
    the two headers should be unified.
11. The MHT descriptor table is vendor `.data`, extracted mechanically.
    The rate selection follows the vendor's "first parent with the current
    mux" rule; if a board reports a mux value whose first matching parent has
    a different rate than the actual parent clock, the divider inherits the
    vendor's ambiguity.
