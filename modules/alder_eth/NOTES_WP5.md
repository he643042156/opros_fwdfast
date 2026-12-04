# WP5 notes - switch backend ops, SFP, Miami link

Status: **WP5 implementation complete.**  The `switch_ops` (34), `sfp` (23)
and `board_miami` (2) clusters from `INVENTORY.md` are implemented or folded,
the real `struct switch_type` instance replaces WP1's weak stub, and a
combined throwaway build of **all landed objects** (WP1+2+3+4+5+6) reaches
rc=0 with W=1.  The only unresolved symbols in a no-shim link are the six
WP7 symbols listed in section 6.

Vendor source of truth: `alder_eth.ko` 7.26beta7 arm64 (Linux 5.6.3,
sha256 `9ce5de7a...aa36b8`).  Host: Linux 6.18.60, board XG-040G-MD
(IPQ9574).  Instruction-level disassembly (`objdump -d`) was consulted for
every control-flow or argument ambiguity that the Ghidra pseudocode left
open; the `.rela.data` relocation table is the authority for the three data
tables.

---

## 1. Files

| File | LOC | Purpose |
|---|---:|---|
| `alder_switch_ops.c` | 1059 | switch_ops cluster, `alder_switch_type`, `__ppe_flush_qid`, `ppe_apply_port_opts`, `ppe_ndo_set_l2mtu`, queue map |
| `alder_sfp.c` | 601 | PPE SFP ops table + callbacks, `qca_uniphy_reg_read/write`, `port_id_to_uniphy_index`, GMAC/VSI stat helpers and tables |
| `alder_miami.c` | 236 | `miami_link`, `miami_link_changed`, Miami SFP ops table, `miami_sfp_setup` |
| `alder_wp5.h` | 260 | WP5-private cross-file declarations, phy_helper ABI subset, vendor settings-block layout, glb/register helpers |
| `NOTES_WP5.md` | this file | handoff |

No canonical shared file was modified: `Makefile`, `alder_wip_stubs.c`,
`alder_eth.h`, `alder_switch.h`, `alder_ppe.h`, `alder_phy.h`,
`alder_edma.h` are byte-identical to the WP4/WP6 state.

The `/tmp` validation also used a **throwaway-only**
`alder_wp5_shims.c` (weak WP7 symbols); it is **not** in the canonical
module directory and must never be copied there.

---

## 2. Function coverage

### 2.1 `switch_ops` cluster (34/34)

| # | Ghidra | Implementation | Status |
|---:|---|---|---|
| 1 | 0x1105b0 | `ppe_ops_set_bandwidth` | strong, no-op as vendor |
| 2 | 0x1105b4 | `ppe_ops_set_aging` | strong (`0x60034 = aging & 0xfffff`) |
| 3 | 0x1105c4 | `ppe_ops_set_mirror` | strong |
| 4 | 0x11064c | `ppe_ops_read` | strong (`alder_ppe_rd32`) |
| 5 | 0x110654 | `ppe_ops_write` | strong (`alder_ppe_wr32`) |
| 6 | 0x110660 | `ppe_ops_rx` | strong, NOT-SUPPORTED print |
| 7 | 0x110690 | `ppe_ops_cleanup` | strong, TODO print (vendor behavior) |
| 8 | 0x1106b0 | `ppe_ops_fdb_set` | strong, TODO print |
| 9 | 0x1106d0 | `ppe_ops_port_set_vlan_opts` | strong, TODO print |
| 10 | 0x1106f0 | `ppe_ops_set_bridge` | strong, TODO print |
| 11 | 0x110710 | `ppe_ops_set_stp` | strong |
| 12 | 0x110790 | `ppe_ops_set_mac_address` | strong |
| 13 | 0x110818 | `ppe_ops_update_stats` | folded 4-byte tail branch to WP7 `ppe_update_stats_switch_alder_ppe` |
| 14 | 0x11081c | `ppe_ops_info` | strong |
| 15 | 0x110834 | `ppe_ops_rx_fast` | strong (pop port tag, pull 1 byte via `fp_buf_addr`/`fpb_pull`) |
| 16 | 0x11085c | `__ppe_flush_qid` | strong (WP4 calls this name) |
| 17 | 0x110924 | - | folded: compiler split of the flush-timeout `printk` call (4-byte tail branch) |
| 18 | 0x110978 | `ppe_vlan_entry_find` (static) | strong |
| 19 | 0x110a3c | `ppe_ops_port_add_vlan` | strong |
| 20 | 0x110b88 | `ppe_ops_port_del_vlan` | strong |
| 21 | 0x110fa0 | `ppe_ops_set_l2mtu` | strong (`ppe_ndo_set_l2mtu(mac->dev, l2mtu)`) |
| 22 | 0x111638 | `ppe_ops_link_changed` | strong (`FUN_001111c0(port, NULL)`) |
| 23 | 0x111640 | `ppe_ops_port_flush` | strong (`FUN_001110e4(port->id)`) |
| 24 | 0x111648 | `ppe_apply_port_opts` | strong (WP4 calls this name) |
| 25 | 0x111880 | `ppe_ops_set_opts` | strong, adapted (section 4.3) |
| 26 | 0x1118b8 | `ppe_ops_set_enabled` | strong |
| 27 | 0x111980 | `ppe_ops_set_switched` | strong |
| 28 | 0x1119e8 | `setup_napa` | strong (exported for WP7) |
| 29 | 0x111a2c | `ppe_ops_reset` | strong |
| 30 | 0x111af8 | `ppe_ops_init` | strong (overrides WP1 weak stub) |
| 31 | 0x111db8 | `switch_alder_ppe_init` | strong (`register_switch_type`) |
| 32 | 0x111dd8 | `switch_alder_ppe_exit` | strong (`unregister_switch_type`) |
| 33 | 0x111df8 | - | folded: atomic print counter inside `__ppe_flush_qid` timeout path |
| 34 | 0x111e14 | - | folded: compiler split of the spinlock/BH slow path; WP4 already folds it into `ppe_flush_flow` |

### 2.2 `sfp` cluster (23/23)

| # | Ghidra | Implementation | Status |
|---:|---|---|---|
| 1 | 0x10f9f0 | `ppe_sfp_disable` | strong static (table) |
| 2 | 0x10fa78 | `ppe_sfp_init` | strong static (table) |
| 3 | 0x10faa0 | `ppe_sfp_adv_flag` (static) | strong |
| 4 | 0x10fae0 | `ppe_sfp_set_settings` | strong static (table) |
| 5 | 0x10fd10 | `ppe_sfp_get_settings` | strong static (table) |
| 6 | 0x10fe90 | `alder_switch_ppe_ops_init_sfp_sub` | strong, called by `ppe_ops_init` |
| 7 | 0x10fef8 | `alder_switch_ppe_ops_info_sfp_sub` | strong, called by `ppe_ops_info` |
| 8 | 0x10ff98 | `ppe_sfp_eeprom_pigtail` (static) | strong |
| 9 | 0x1100c8 | `ppe_sfp_eeprom_read` (static) | strong, in table slot +0x40 |
| 10 | 0x1100e8 | - | folded: identical `dmb oshld` + read body of `alder_ppe_rd32` |
| 11 | 0x110118 | `FUN_00110118` | strong (WP7 calls this name) |
| 12 | 0x1101d8 | `FUN_001101d8` | strong (WP7 calls this name) |
| 13 | 0x111e30 | `miami_sfp_disable` | strong static (Miami table) |
| 14 | 0x111e40 | `miami_sfp_init` | strong static (Miami table) |
| 15 | 0x112098 | `miami_sfp_get_settings` | strong static (Miami table) |
| 16 | 0x112130 | `miami_sfp_set_settings` | strong static (Miami table) |
| 17 | 0x1121a0 | `miami_sfp_setup` | strong, exported for WP7 |
| 18 | 0x1121e0 | - | folded in WP3 `alder_uniphy.c` (be32 swap; no symbol needed) |
| 19 | 0x1121e8 | - | folded in WP3 `alder_uniphy.c` (nsscc writel; no symbol needed) |
| 20 | 0x112210 | `alder_uniphy_base` (static) | strong |
| 21 | 0x112280 | `port_id_to_uniphy_index` | strong (needed by WP3/WP4; was undefined) |
| 22 | 0x1122e0 | `qca_uniphy_reg_read` | strong (WP3 declares, WP5 defines) |
| 23 | 0x112340 | `qca_uniphy_reg_write` | strong (WP3 declares, WP5 defines) |

### 2.3 `board_miami` cluster (2/2)

| # | Ghidra | Implementation | Status |
|---:|---|---|---|
| 1 | 0x111e50 | `miami_link` | strong |
| 2 | 0x112144 | `miami_link_changed` | strong |

### 2.4 Deferred to WP7 (not implemented here, by design)

`ppe_reset_stats_items` (0x110420), `ppe_update_stats_switch_alder_ppe`
(0x110330), `edma_alder_switch_port_xmit_fast` (0x1043b8),
`edma_clean_tx` (0x1056a8), `edma_clean_rx` (0x104e88),
`nss_data_plane_init` (0x1043f8) and the rest of the RX/TX/DP/ethtool
slice.

---

## 3. `struct switch_type alder_switch_type` - field map

Vendor instance `.data+0x22f0` (Ghidra 0x11a398), size 0x200.  The rebuilt
object is at `.data+0x178` in the throwaway `alder_eth.ko`; its relocation
list is byte-for-byte the vendor slot map:

| Offset | Member | Value / function |
|---:|---|---|
| 0x00 | list | zero; filled by `register_switch_type` |
| 0x10 | id | `0x29` |
| 0x14 | tx_reserve | 1 |
| 0x18 | overhead | 0 |
| 0x1c | flags | 1 |
| 0x20 | max_l2mtu | 9198 (`0x23ee`) |
| 0x24 | fdb_size | 0 |
| 0x28 | bond_count | 0 |
| 0x2c | vlan_bitmap_size | 0 |
| 0x30 | flags2 | 0 |
| 0x34 | reserved | 0 |
| 0x38 | queue_map | `alder_queue_map` (vendor `.rodata+0x1fa8`, 43 x 16-byte entries) |
| 0x40 | phy_ops | `&alder_switch_type.phy_ops_store` |
| 0x48 | set_bandwidth | `ppe_ops_set_bandwidth` |
| 0x50 | set_switched | `ppe_ops_set_switched` |
| 0x58 | set_isolation | NULL |
| 0x60 | set_enabled | `ppe_ops_set_enabled` |
| 0x68 | set_mac_address | `ppe_ops_set_mac_address` |
| 0x70 | port_xmit | NULL |
| 0x78 | port_xmit_fast | `edma_alder_switch_port_xmit_fast` (**WP7**) |
| 0x80 | link_changed | `ppe_ops_link_changed` |
| 0x88 | info | `ppe_ops_info` |
| 0x90 | set_stp | `ppe_ops_set_stp` |
| 0x98 | set_bridge | `ppe_ops_set_bridge` |
| 0xa0 | set_aging | `ppe_ops_set_aging` |
| 0xa8 | set_opts | `ppe_ops_set_opts` |
| 0xb0 | port_flush | `ppe_ops_port_flush` |
| 0xb8 | port_add_vlan | `ppe_ops_port_add_vlan` |
| 0xc0 | port_del_vlan | `ppe_ops_port_del_vlan` |
| 0xc8 | port_set_vlan_opts | `ppe_ops_port_set_vlan_opts` |
| 0xd0..0x100 | flush_vlan/mdb/mdb_update/mc_flooding/bond_* | NULL |
| 0x108 | fdb_set | `ppe_ops_fdb_set` |
| 0x110 | fdb_get | NULL |
| 0x118 | init | `ppe_ops_init` |
| 0x120 | cleanup | `ppe_ops_cleanup` |
| 0x128 | reset | `ppe_ops_reset` |
| 0x130 / 0x138 | check / stop | NULL |
| 0x140 | rx | `ppe_ops_rx` |
| 0x148 | rx_fast | `ppe_ops_rx_fast` |
| 0x150 | set_l2mtu | `ppe_ops_set_l2mtu` |
| 0x158 | set_mirror | `ppe_ops_set_mirror` |
| 0x160 | set_mirror_port | NULL |
| 0x168 | read | `ppe_ops_read` |
| 0x170 | write | `ppe_ops_write` |
| 0x178 | update_stats | `ppe_ops_update_stats` |
| 0x180..0x1a8 | dump/dump2/self_test/ioctl/reserved | NULL |
| 0x1b0 | phy_ops_store | `default_ops = &phy_default_ops`; every other slot NULL |
| 0x200 | end | |

### 3.1 SFP ops tables

`alder_switch_ppe_sfp_ops` (vendor `.data+0x21f0`, 0x50 bytes):

| Offset | Slot | Function |
|---:|---|---|
| 0x00 | default_ops | NULL |
| 0x08 | init | `ppe_sfp_init` |
| 0x20 | disable | `ppe_sfp_disable` |
| 0x28 | set_settings | `ppe_sfp_set_settings` |
| 0x30 | get_settings | `ppe_sfp_get_settings` |
| 0x40 | `reserved_40` (phy_helper read_eeprom) | `ppe_sfp_eeprom_read` |

`alder_miami_sfp_ops` (vendor `.data+0x24f0`, static in `alder_miami.c`):
init `miami_sfp_init`, disable `miami_sfp_disable`, set `miami_sfp_set_settings`,
get `miami_sfp_get_settings`; all other slots NULL.

### 3.2 Other vendor data reproduced

* `alder_queue_map` - raw 344 x u16 from `.rodata+0x1fa8` (43 records x 16
  bytes; `u16[0]` selector, `u16[1]` queue; a next-record `u16[0] == 0xffff`
  terminates the switch.ko walk).
* `eth_stat_items_alder_gmac` - `.rodata+0x1bd0`, 44 x 16 bytes, `{-1,-1}`
  terminator; **non-static**, declared `extern` in `alder_wp5.h` so WP7's
  `ppe_reset_stats_items` can share it (do not define a second copy).
* `alder_vsi_stat_items` - `.data+0x2240`, 29 x 6 bytes; also exported to
  WP7 through `alder_wp5.h`.

---

## 4. Vendor quirks and deliberate adaptations

### 4.1 `ppe_ops_set_switched` uses the *third* argument
Vendor switch.ko calls `type->set_switched(port, set, clr)` and the alder
handler dereferences only the third pointer (`clr`).  Verified in the
vendor switch.ko disassembly at 0x659c..0x65e4 (alder switch_type +0x50)
and reproduced.  The second argument is ignored.

### 4.2 `ppe_apply_port_opts` follows the assembly expression tree
The Ghidra output swapped the two stack buffers.  The implementation uses
the disassembly: per port 1..`ipq->port_num`, build the 8-byte config value
from the option record at `alder_ppe_opts + port*0x14` and write
`0x63800 + port*0x10` / status `0x60300 + port*4` when changed; then write a
16-byte scheduler selector to `0x204000 + port*0x10` and finally `0x63880`.
A dead stack store in the vendor zero-mask path is omitted (no observable
effect).  `ppe_ops_set_switched` writes record `port-1` while
`ppe_apply_port_opts` reads record `port`; this is a vendor off-by-one that
is preserved (record 0 is otherwise unused).

### 4.3 `ppe_ops_set_opts` argument ABI
The vendor alder handler takes four option bytes as arguments (x1..x4), and
the vendor switch.ko derives them from the ioctl word.  The recovered
switch.ko calls `type->set_opts(port)` and stores the same values in
`port->opts` first:
`bit0 = arg0, bit2 = arg1, bit3 = arg2, bit4 = arg3` (bit1 is the ignored
fifth argument).  `ppe_ops_set_opts` therefore rebuilds the four bytes from
`port->opts`.  If switch.ko is ever changed to pass the vendor arguments
explicitly, this is the one function to revisit.

### 4.4 glb per-port bounds
Vendor sites index `glb.port[port_id - 1]` without checks.  WP5 uses
`alder_glb_port()` which returns NULL for ids outside 1..6; writes are
skipped (and the SFP init error is still logged).  Port ids come from the
DT, so this prevents an out-of-bounds write on a malformed tree.  No
behavioral change for the vendor 1..6 range.

### 4.5 switch.h vs phy_helper.h
`switch.h` declares `phy_setup`, `phy_get_settings`, `sfp_of_get`,
`sfp_free_gpios`, ... with `struct switch_phy *`/`void *` weak prototypes;
`phy_helper.h` declares the same symbols with `struct phy *`/`struct sfp_of *`.
The two headers cannot be included in one translation unit (hard type
conflict).  WP5 therefore keeps a private ABI subset in `alder_wp5.h`
(struct `alder_phy_settings_block`, 0x88 bytes with layout asserts, plus
the four phy_helper exports and the `phy_en8811_ops` data symbol).  This
mirrors WP2's file-local `wp2_phy_settings`.  **Do not** add
`phy_helper.h` to these files.

### 4.6 phy_helper calls the SFP set/get ops with a settings block
`phy_core.c` invokes `ops->get_settings(phy, &block)` /
`ops->set_settings(phy, &block)` with a 0x88-byte vendor settings block,
even though the switch.h slot type says `ethtool_link_ksettings *`.  Both
sides share the vendor 0x60-byte view, so the callbacks cast the pointer
and access the block fields directly.

### 4.7 `miami_sfp_setup` and `sfp_of_init`
Vendor `miami_sfp_setup(mac, node)` passes the data-plane node to
`sfp_of_init(node)`.  The ported phy_helper freezes `sfp_of_init(void)`
(whole-tree `sfp_of_get(NULL)`); WP5 calls it without the node and documents
the signature difference.  `sfp_of_init()` returns NULL on failure.

### 4.8 `ppe_ops_init` MDIO callbacks
`port->phy.mii.mdio_read/write` are set through two small adapters
(`alder_port_mdio_read/write`, `cux_port_mdio_read/write`) because WP2's
`alder_mdio_read(bus, phy, reg)` keeps the vendor's ignored leading bus
argument while `mii_if_info` passes the net_device there.  Direct
function-pointer assignment is rejected by `-Werror=incompatible-pointer-types`.

### 4.9 `ppe_ndo_set_l2mtu` 6.18 mapping
`dev->l2mtu` replaces the vendor `dev+0x22c`; `netdev_priv(dev)` replaces
`dev+0x880`; `mac+0x5340` (base port id) and `mac+0x5360` (bit2 up,
bit3 closed, bit4 l2mtu-configured latch) are preserved from WP6's layout;
the port-netdev array is `edma_hw+0x620` (six entries, WP6 accessor
`ALDER_EDMA_HW_PTR`).  `dev_close()` returns void in 6.18 and `dev_open()`
takes an `extack` (NULL).  The vendor control flow, including the
"reopen peers" branch, is reproduced from the disassembly.

### 4.10 Statistics helpers
`FUN_001101d8` (GMAC) advances its register window by 4 bytes per table
entry and reads two raw 32-bit words for stat slots 0x10/0x1d (overlapping
the next entry, vendor-faithful).  `FUN_00110118` (VSI) trims only the high
word of a wide entry and only a single word of a narrow entry; the legacy
`> 0x80000000` masking rule is reproduced.  Output slots start at +0x10 of
the 0x3f0-byte port stats block (`port+0x318` / `mac+0x35c8`).

---

## 5. Device tree / board properties consumed

WP5 itself parses no DT node.  It consumes:

| Source | Use |
|---|---|
| `g_board_info & ALDER_BOARD_MV88X3540_PORT6` (bit0, AL6006) | port 6: `phy_mv_88x3540_ops` + `cux_alder_mdio_read/write` + vendor `struct phy.priv` words at phy+0x2d0/0x2e8/0x2f0 |
| `g_board_info & ALDER_BOARD_QCA81XX_PORT6` (bit2, AL660) | port 6: `phy_qca81xx_ops` + `alder_mdio_*` + `qca81xx_phy_init(phy_id)` |
| `g_board_info & ALDER_BOARD_AIROHA_PORTS14` (bit3, CRS830) | ports 1..4: `phy_airoha_ops` + `alder_mdio_*` (else `phy_qca8084_ops` + led/phy init) |
| `g_board_info >> 29 & 1` (bit29, IPQ5332 Miami) | `port_id_to_uniphy_index`: ports 2..4 map to uniphy 1 instead of 0 |
| `port->cfg & 3` | non-zero selects the PPE SFP ops (`alder_switch_ppe_sfp_ops`) |
| data-plane node compatible `"sfp"` | WP7 calls `miami_sfp_setup(mac, node)` (vendor `of_device_is_compatible`) |
| data-plane node property `"has-sfp"` | WP7 must **not** install `miami_link_changed` when present; the phy_helper SFP state machine owns link handling |
| port node `"sfp"`/`"sfp-plus"`/`"qsfp-*"` property | switch.ko fills `port->sfp` with `sfp_of_get(node)`; `ppe_ops_init`'s SFP path requires it and logs `no sfp signals` otherwise |

For the DTS wave: give every SFP-capable port node the appropriate `sfp`
property (and a matching SFP child with `i2c-bus` + GPIOs for
`phy_helper`), and set `mikrotik,hw-config`/`routeros,hw-config` (or the
machine default) so the board bits above are correct.  The WP1 default
`any` selects none of the MV/QCA81xx/Airoha paths.

---

## 6. WP7 extern expectations (the symbols shimmed in `/tmp`)

Exactly these six symbols were unresolved in a no-shim link of all landed
objects; all other references are satisfied by WP3/WP4/WP6 or the provider
modules:

```c
/* WP5 consumes: */
int  edma_alder_switch_port_xmit_fast(struct switch_port *port,
                                      struct fp_buf *fpb, void *iso_ctx);
void ppe_reset_stats_items(void *stats, int group, int force);
void ppe_update_stats_switch_alder_ppe(struct switch_mac *mac);

/* Landed WP1/WP6 consume: */
int  edma_clean_tx(struct alder_edma_hw *hw,
                   struct alder_edma_txcmpl_ring *ring);
unsigned int edma_clean_rx(struct alder_edma_hw *hw,
                           struct alder_edma_rxdesc_ring *ring,
                           unsigned int budget);
int  nss_data_plane_init(struct platform_device *pdev,
                         struct device_node *node, void *data);
```

The `/tmp` shim file defined all six `__weak`.  Integration must provide
strong definitions (WP7) and must **not** ship the shim.

WP7 also needs to know:

* It may include `alder_wp5.h` for the table structs, the `FUN_00110118()` /
  `FUN_001101d8()` prototypes and the `eth_stat_items_alder_gmac[]` /
  `alder_vsi_stat_items[]` externs.  The header only includes the frozen
  WP1/switch headers and is safe to share.
* `ppe_update_stats_switch_alder_ppe()` should call `FUN_00110118()` /
  `FUN_001101d8()` (declared in `alder_wp5.h`) for stat groups 1/2, and
  `ppe_reset_stats_items()` should iterate `eth_stat_items_alder_gmac[]` /
  `alder_vsi_stat_items[]` (defined in `alder_sfp.c`, layouts in
  `alder_wp5.h`); do not redefine those tables.
* `switch_alder_ppe_init()` is already called by WP4's `ppe_init()`;
  `ppe_ops_init()` is called by switch.ko through `type->init`.
* Master wiring: install `ppe_ndo_set_l2mtu` as `ndo_change_l2mtu`; call
  `setup_napa(&mac->master_phy)` when `g_board_info & ALDER_BOARD_NAPA_MASK`;
  for a Miami data plane call `miami_sfp_setup(mac, node)` when the node is
  compatible `"sfp"`, otherwise set `mac->master_phy.link_changed =
  miami_link_changed` unless the node has `"has-sfp"` (then NULL, per the
  vendor `nss_data_plane_init`).

---

## 7. 6.18 substitutions / adaptations

| Vendor 5.6.3 | 6.18 port |
|---|---|
| `dev+0x22c` (patched l2mtu field) | `dev->l2mtu` |
| `dev+0x880` / `param+0x5bc0` | `netdev_priv(dev)`; `mac+0x5340` kept |
| `dev_close(dev)` (int) / `dev_open(dev,0)` | `void dev_close(dev)` / `dev_open(dev, NULL)` (6.18 per-device ops lock) |
| `ldr w,[addr]; rev` MAC byteswap | `swab32(get_unaligned_le32(addr))` |
| `*(u64*)(fp_buf) | 0xffff000000000000` | `fp_buf_addr()` / `fpb_pull()` helpers |
| `printk("alder_eth:...")` level-prefixed strings | `alder_pr_err/info()` with the same visible text |
| vendor `struct phy_settings_block`, `PHY_ST_SFP`, `PHY_ACTIVE_BLOCK` | private `struct alder_phy_settings_block`, `ALDER_PHY_ST_SFP`, `ALDER_PHY_ACTIVE_BLOCK` (switch.h/phy_helper.h conflict) |
| vendor `sfp_of_init(node)` | frozen `sfp_of_init(void)` |
| vendor `ppe_ops_set_opts(port,a,b,c,d)` | recovered switch.ko calls `(port)`; bytes rebuilt from `port->opts` |
| `__const_udelay`/`Yield()` | `usleep_range(100,100)` / `cpu_relax()` |
| `memset(&DAT_0013df50, 0, 0x8c)` | `memset(alder_ppe_opts, 0, sizeof(alder_ppe_opts))` |

---

## 8. Build validation (throwaway-copy method)

Environment:

```
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
```

The validation tree was an isolated `/tmp/wp5_build/` with
`alder_wp5` (copy of the canonical dir), and `switch/`, `include/`
symlinks to the canonical provider dirs (the copy needs
`-I$(src)/../switch -I$(src)/../include` to resolve).  The copy's Makefile
listed **all landed objects** (WP1+2+3+4+5+6) plus a /tmp-only
`alder_wp5_shims.c`; `alder_wip_stubs.o` was excluded (integration state).

```
make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- \
     M=/tmp/wp5_build/alder_wp5 \
     KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers \
                          $W/phy_helper/Module.symvers \
                          $W/packet_hook/Module.symvers" W=1 modules
```

Results (log `/tmp/wp5_build_w1_final.log`):

* rc=0; `alder_eth.ko` linked.
* **No warning from any WP5 file.**
* Two pre-existing W=1 warnings in landed files (outside WP5 ownership,
  deliberately not modified):
  `alder_mdio.c:1057 'alder_mht_clk_table_size' defined but not used`
  (WP2) and `alder_edma_ring.c:636 variable 'dev' set but not used` (WP6).
* Only the known `missing MODULE_DESCRIPTION()` modpost warning (the target
  kernel has `CONFIG_MODULE_STRIPPED=y`; WP1/switch.ko show the same one).
* No-shim run: rc!=0 with modpost undefined symbols **exactly** the six WP7
  symbols of section 6 (log `/tmp/wp5_noshim.log`).

nm evidence in the shim build:

```
D alder_switch_type                    (strong, 0x200)
D alder_switch_ppe_sfp_ops
d alder_miami_sfp_ops
T ppe_ops_init / ppe_ops_cleanup
T ppe_apply_port_opts / __ppe_flush_qid
T ppe_ndo_set_l2mtu / setup_napa
T switch_alder_ppe_init / switch_alder_ppe_exit
T port_id_to_uniphy_index / qca_uniphy_reg_read / qca_uniphy_reg_write
T FUN_00110118 / FUN_001101d8
T miami_link / miami_link_changed / miami_sfp_setup
R eth_stat_items_alder_gmac / alder_vsi_stat_items
U register_switch_type / unregister_switch_type   (switch.ko)
W edma_alder_switch_port_xmit_fast / ppe_reset_stats_items /
  ppe_update_stats_switch_alder_ppe / edma_clean_tx / edma_clean_rx /
  nss_data_plane_init                            (/tmp shims only)
```

`.data` relocations of `alder_switch_type` were compared slot-by-slot with
the vendor `.rela.data` table: identical (queue_map at +0x38, embedded
phy_ops at +0x40, port_xmit_fast at +0x78, init/cleanup/reset at
+0x118/+0x120/+0x128, read/write/update_stats at +0x168/+0x170/+0x178,
phy_ops_store.default_ops at +0x1b0).  `modinfo` shows
`depends: packet_hook,phy_helper,switch`.

---

## 9. Integration instructions (exact)

1. **Makefile** (canonical file is frozen; the integration owner edits it):
   append the WP5 objects to `alder_eth-y`:

   ```
   alder_eth-y += alder_switch_ops.o alder_sfp.o alder_miami.o
   ```

   (with the other WPs' objects; **delete `alder_wip_stubs.o`** and remove
   `alder_wip_stubs.c`).  No `ccflags-y` change is required: WP5 does not
   include `phy_helper.h`; it relies on the existing
   `-I$(src)/../switch -I$(src)/../include`.
2. **Obsolete stubs in `alder_wip_stubs.c`** at minimum:
   `alder_switch_type` and `ppe_ops_init` (both now strong in
   `alder_switch_ops.c`).  `ppe_ops_cleanup`, `switch_alder_ppe_init` and
   `switch_alder_ppe_exit` never had stubs.
3. **KBUILD_EXTRA_SYMBOLS**: `switch/Module.symvers`,
   `phy_helper/Module.symvers`, `packet_hook/Module.symvers` (packet_hook
   is needed by WP6).  Do not add the WP5 `/tmp` shim.
4. **WP7**: provide the six symbols of section 6, wire
   `ppe_ndo_set_l2mtu`/`setup_napa`/`miami_sfp_setup`/`miami_link_changed`
   as described there, and use (do not redefine)
   `eth_stat_items_alder_gmac`, `alder_vsi_stat_items`,
   `FUN_00110118`, `FUN_001101d8`.
5. **Load order**: unchanged (`phy_helper -> switch -> packet_hook ->
   alder_eth`).

---

## 10. Open questions / risks

1. `ppe_ops_set_opts` is the only ABI adaptation that depends on the
   recovered switch.ko passing the option bits inside `port->opts`; a
   future switch.ko change to the vendor 5-argument call must be mirrored
   here.
2. `port_id_to_uniphy_index` returns board bit 29 for ports 2..4; the
   XG-040G-MD is Alder (bit 29 clear), so 0.  If the target is ever booted
   with a Miami-style DT on Alder silicon, this mapping is wrong by design
   (vendor rule).
3. The default hw-config (`any`) selects neither AL6006 (MV88X3540) nor
   AL660 (QCA81xx) nor CRS830 (Airoha).  If the XG-040G-MD port 6 is a
   QCA8081, the board table/DT must set bit2 or the port ends up with
   `phy_id = -1`.
4. `miami_sfp_setup` uses the whole-tree `sfp_of_init()` rather than the
   vendor's node-scoped search; there is one SFP node on this platform, so
   the result is the same.
5. The MAC-address write uses `swab32` (vendor `rev`); this is correct for
   the arm64 LE build only.
6. `ppe_ops_rx_fast` relies on the packet_hook `fp_buf` 48-bit VA
   convention (`fp_buf_addr()` sign-extends).  Same assumption as
   WP6/WP7/packet_hook.
7. The two W=1 warnings in WP2/WP6 files are pre-existing and out of WP5
   scope; they should be cleaned by their owners at integration if a fully
   W=1-clean module is required.
8. The `struct switch_type` layout is asserted only in `switch.ko`'s
   `switch_abi_check.c`; the WP5 build consumes the same frozen
   `switch.h`, and the `.data` relocations were verified against the
   vendor image, but a runtime smoke test on hardware is still required
   for the SFP I2C/GPIO paths.
