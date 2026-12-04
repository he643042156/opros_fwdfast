# WP7 notes - EDMA RX/TX fast path, data-plane netdev, ethtool

Status: **WP7 implementation complete.**  The WP7 slice of the `edma` cluster
(RX/TX movers, commit/doorbell, data-plane netdev, open/close) and the
`ethtool_stats` cluster (minus the five queue-window helpers already owned by
WP5) are implemented.  A **full no-shim build of every landed WP file**
(WP1..WP7, 18 objects, no `alder_wip_stubs.o`, no `/tmp` shims) reaches
**rc=0 with zero unresolved symbols** and no new compiler or modpost
warnings.  The six symbols WP5/WP1/WP6 expect are strong `T` definitions, and
`qca81xx_soc_modify` is still the module's only export.

Vendor source of truth: `alder_eth.ko` 7.26beta7 arm64 (Linux 5.6.3,
sha256 `9ce5de7a...aa36b8`).  Host: Linux 6.18.60, board XG-040G-MD
(IPQ9574).  Instruction-level `objdump` was consulted for every register
offset, descriptor word and ring index semantic; the vendor kernel behavior
(`ether_setup`, `alloc_switchdev`, `dev_get_stats` in the recovered
Image726.elf) was used to identify patched net_device fields.

---

## 1. Files

| File | LOC | Purpose |
|---|---:|---|
| `alder_edma_txrx.c` | 855 | `edma_clean_tx`, `edma_clean_rx`, `edma_ring_xmit_fast`, doorbell/commit, TX wake, the four `ndo_fast_path_xmit` wrappers, standalone `ndo_start_xmit` |
| `alder_dp.c` | 879 | `nss_data_plane_init`, `nss_dp_open`/`nss_dp_close`, three `netdev_ops` variants, `ethtool_ops`, `ppe_update_stats*`, `ppe_reset_stats_items` |
| `alder_wp7.h` | 33 | WP7-private cross-file prototypes |
| `NOTES_WP7.md` | this file | handoff |

No canonical shared file was modified: `Makefile`, `alder_wip_stubs.c`,
`alder_eth.h`, `alder_edma.h`, `alder_ppe.h`, `alder_phy.h`,
`alder_switch.h`, `alder_wp5.h`, `alder_compat.h` are untouched.  WP7
includes the sanctioned `alder_wp5.h` and does **not** redefine
`eth_stat_items_alder_gmac[]`, `alder_vsi_stat_items[]`, `FUN_00110118()` or
`FUN_001101d8()`.

---

## 2. Function coverage

### 2.1 EDMA cluster - WP7 functions

| # | Ghidra | Implementation | Status |
|---:|---|---|---|
| 1 | 0x103f68 | `thunk_FUN_00103f70` | folded: constant 0 (open/close branch simplification) |
| 2 | 0x103f70 | `FUN_00103f70` | folded: constant 0 |
| 3 | 0x103f84 | `FUN_00103f84` | folded: `this_cpu_ptr` base |
| 4 | 0x103f8c | `alder_dp_up_check` (static) | strong |
| 5 | 0x104084 | `edma_switch_xmit_fast` | strong |
| 6 | 0x10409c | `edma_standalone_xmit_fast` | strong (vendor alias of 0x104084) |
| 7 | 0x1040a0 | `edma_alder_switch_xmit_fast` | strong |
| 8 | 0x104180 | `nss_dp_close` (static) | strong |
| 9 | 0x104208 | - | folded into `nss_dp_close` (compiler outline) |
| 10 | 0x104230 | `nss_dp_open` (static) | strong |
| 11 | 0x104310 | - | folded into `nss_dp_open` (compiler outline) |
| 12 | 0x104338 | `edma_standalone_start_xmit` | strong (ETH_ZLEN pad + packet_hook) |
| 13 | 0x1043b8 | `edma_alder_switch_port_xmit_fast` | **strong, WP5 contract** |
| 14 | 0x1043f8 | `nss_data_plane_init` | **strong, WP1 contract** |
| 15 | 0x104d40 | - | folded: atomic DRV_XOFF clear + session start (`netif_tx_wake_queue`) |
| 16 | 0x104d58 | - | folded into `nss_dp_open` |
| 17 | 0x104d70 | - | replaced by `dma_map_single()` (virt_to_phys) |
| 18 | 0x104dc8 | - | folded: `this_cpu_ptr` base |
| 19 | 0x104dd0 | `edma_rx_buffer_len` (static) | strong |
| 20 | 0x104df8 | `edma_rd32` (static inline) | folded readl |
| 21 | 0x104e18 | - | folded: unmap + `skb_bin_free_buffer()` drop path |
| 22 | 0x104e88 | `edma_clean_rx` | **strong, WP1/WP6 contract** |
| 23 | 0x105478 | - | folded: `this_cpu_ptr` base |
| 24 | 0x105480 | `edma_rd32` | folded readl |
| 25 | 0x1054a0 | - | folded: `skb_bin_free_buffer()` (vendor recycle bin not ported, P0 rule 5) |
| 26 | 0x1054f0 | `edma_tx_wake` (static) | strong |
| 27 | 0x105588 | `edma_tx_kick` (static) | strong |
| 28 | 0x10566c | - | folded into `edma_tx_kick` (latch clear) |
| 29 | 0x105678 | `edma_xmit_commit` | strong |
| 30 | 0x1056a8 | `edma_clean_tx` | **strong, WP1/WP6 contract** |
| 31 | 0x1058c8 | `edma_tx_reclaim` (static) | strong |
| 32 | 0x105960 | `edma_ring_xmit_fast` (static) | strong |
| 33 | 0x105c70 | - | folded: `netif_tx_stop_queue()` (atomic DRV_XOFF set) |
| 34 | 0x105c88 | - | folded: `this_cpu_ptr` base |
| 35 | 0x105c90 | - | folded: `edma_rd32` |

### 2.2 ethtool_stats cluster

| # | Ghidra | Implementation | Status |
|---:|---|---|---|
| 1 | 0x104030 | `alder_nss_dp_ethtool_stats` (static) | strong |
| 2 | 0x104070 | `alder_nss_dp_self_test` (static) | strong |
| 3 | 0x1040d8 | `alder_nss_dp_get_drvinfo` (static) | strong, reserved2 preserved |
| 4 | 0x1102a8 | `ppe_update_stats` (static) | strong |
| 5 | 0x110330 | `ppe_update_stats_switch_alder_ppe` | **strong, WP5 contract** |
| 6 | 0x110420 | `ppe_reset_stats_items` | **strong, WP5 contract** |
| 7 | 0x1104d0/0x1104d8 | - | already folded by WP5 (`alder_switch_ops.c`) |
| 8 | 0x1104ec/0x110518/0x110540 | - | already folded by WP5: `alder_ppe_rd32/wr32` and the queue enable windows |

`ppe_update_stats()` is static and inlined by GCC into the ethtool callback
(nm shows no separate symbol); this is expected.

---

## 3. RX/TX flow (vendor-faithful, with the P0 adaptations)

### 3.1 TX enqueue (`edma_ring_xmit_fast`, 0x105960)

Called by the three `ndo_fast_path_xmit` wrappers with
`(mac, fpb, port, vsi_flags)`:

1. `cpu = raw_smp_processor_id()`; the per-CPU txdesc ring record is
   `hw->txdesc_ring_mem + cpu*0x40`.  The vendor indexes it with the current
   CPU unguarded; WP7 clamps to `txdesc.count` (4).
2. `dev_sw_netstats_tx_add(mac->dev, 1, fp_buf_len(fpb))` - the vendor
   increments its per-CPU stats before the ring-space check, so a dropped
   frame is still counted.
3. Full check: `(producer+1) & mask == cached_consumer`.  On full (or a
   non-empty target buffer slot) `edma_tx_reclaim()` runs
   `edma_clean_tx()` + doorbell under `local_bh_disable()` exactly like the
   vendor helper 0x105538.
4. Store the canonical (sign-extended) `fp_buf` VA in the WP6 TX buffer
   table and the port byte in the 0x20680 table.
5. Build the 0x20-byte vendor txdesc:
   `+0x00` DMA address (low 32, 32-bit mask enforced), `+0x08` buffer slot,
   **`+0x10` = `0x20000000 | (port & 0xfff) << 16`**, `+0x14` = frame
   length.  WP6's comment swaps `+0x10`/`+0x14`; the vendor instructions at
   0x105798..0x1057b8 are authoritative and WP7 follows them.
6. `dma_map_single(DMA_TO_DEVICE)` replaces the vendor `__clean_dcache_area_poc`
   + manual `virt_to_phys`.
7. Advance the software producer (+0x2a - WP6's accessor name is inverted,
   see section 7).
8. P0 rule 2 commit list: the first packet of a ring burst sets the +0x2f
   latch and appends `mac->dev` to
   `this_cpu_ptr(&per_cpu_fp_state)->xmit_switched[count++]` (cap 16).  If
   the 16-entry list is already full, WP7 rings the doorbell immediately
   instead of overflowing it; `edma_xmit_commit()` clears the latch.
9. Return 1 when queued, 0 when dropped (the fpb buffer is freed on drop).

Doorbell (`edma_tx_kick`, 0x105588): read the hardware txdesc consumer from
`+0x1008`, store it in the cached-consumer field (+0x2c), `dsb(st)`, write
the producer to `+0x1004`; for standalone mode stop the matching netdev TX
queue when fewer than 9 slots remain, then optionally clear the +0x2f latch.
`edma_xmit_commit()` calls this for the current CPU and returns 0.

### 3.2 TX completion (`edma_clean_tx`, 0x1056a8)

1. Read `producer = readl(ring*0x1000 + 0x79004) & 0xffff`,
   `consumer = readl(...+0x79008) & 0xffff`; equal means no work.
2. For every completion record (0x10 bytes): the vendor loads the full 64-bit
   first word and rejects it when `>= entries`; otherwise the low 32 bits are
   the buffer index.  WP7 reproduces this (`Invalid TXCMPL store index`).
3. Take and clear the TX buffer table entry and port byte.
4. 6.18 addition: `dma_unmap_single(DMA_TO_DEVICE)` using the DMA address and
   frame length still in `txdesc[buf_index]` (`+0x00`/`+0x14`); the slot
   cannot have been recycled because the producer cannot lap the cached
   consumer.
5. Free the buffer with `skb_bin_free_buffer()` (untag/sign-extend first).
6. Batch contiguous completions per data-plane netdev and call
   `edma_tx_wake()` per run: variant != -1 -> `switch_tx(mac, rel,
   count)` (switch.ko pops the port ids and wakes port queues); variant -1
   -> refresh the cached consumer and `netif_tx_wake_queue()` once 32 slots
   are free.
7. `dsb(st)` and write the new consumer to `+0x79008`.

### 3.3 RX completion (`edma_clean_rx`, 0x104e88)

1. `producer = readl(ring*0x1000 + 0x39004) & 0xffff`,
   `consumer = readl(...+0x39008) & 0xffff`; the driver-maintained buffer
   slot cursor is `ring+0x32` (WP6 accessor).
2. For each descriptor while `done < budget`:
   - port tag = `status & 0xfff` when `(status & 0xf000) == 0x2000`;
     frame length = `length & 0x3ffff`, clamped to the RX buffer length.
   - buffer table lookup is indexed by the **rxdesc** ring relative index
     (vendor path), while the paired rxfill descriptor at the same slot owns
     the DMA address and mapped length.
   - `dma_sync_single_for_cpu(FROM_DEVICE)` replaces the vendor
     `__inval_dcache_area`; then `dma_unmap_single()` because the consumers
     below take ownership and free the buffer through
     `skb_bin_free_buffer()`.
   - invalid port / empty buffer / missing data-plane netdev: rate-limited
     vendor diagnostic, unmap + free, advance.
   - build the fp_buf in `this_cpu_ptr(&per_cpu_fp_state)->scratch` (the
     vendor uses the same per-CPU slot as a local).
   - variant -1: `dev_sw_netstats_rx_add(dev, len)` then
     `fast_path_rx_noinvalidate_nostats(dev, fpb)`.
   - variant 0x29: alder PPE tag - write the port byte at `buf+0x3f`, set
     the fp_buf address to `buf+0x3f` and length to `len+1`, then
     `switch_rx_fast(mac, fpb)`; switch.ko's `ppe_ops_rx_fast` reads the
     byte and `fpb_pull()`s back to `buf+0x40`.
   - other variants: `switch_rx_fast(mac, fpb)` untagged.
3. Store the updated buffer-slot cursor at `ring+0x32`.
4. Refill: for every free rxfill producer slot (`(producer+1)&mask !=
   consumer`, buffer slot empty): allocate with
   `skb_bin_alloc_buffer(GFP_ATOMIC|__GFP_NOWARN)`, map `buf+0x40` with
   `dma_map_single(FROM_DEVICE)`, fill the 0x10-byte rxfill descriptor
   (`addr`, `len<<16`, `index`), publish the buffer table entry, advance the
   producer; `dsb(st)` + write `+0x29004` when at least one buffer was
   re-posted.
5. `dsb(st)` and write the new rxdesc consumer to `+0x39008`; return the
   processed descriptor count.

The vendor's separate invalidate pass and process pass are merged into one
pass (same descriptor order and same clamp/min semantics; only the timing of
the cache maintenance relative to the following descriptors changes, with no
observable effect).

### 3.4 Open/close

`nss_dp_open`: state check (bit2 of mac+0x5360 must be clear), prime the port
frame size through `ndo_change_l2mtu(dev, dev->l2mtu)`, `skb_bin_request(
dev->name, dev->l2mtu + 0x52)`, `edma_session_init()`, set latch bit0, wake
TX queue 0, `phy_enable()`/`switch_start()`, `edma_session_prepare()`, set
bit2.  `nss_dp_close` mirrors it (stop queue, phy/switch stop, session
unprepare/cleanup, `skb_bin_release`, clear bit2).

---

## 4. The three netdev_ops variants (vendor vs 6.18)

Vendor tables: `.rodata+0x950` (alder PPE), `.rodata+0xb80` (standalone),
`.rodata+0xdb0` (generic switch), all recovered from `.rela.rodata`.
The 6.18 `struct net_device_ops` is reordered, so the build preserves the
**semantic slot map**, not the vendor byte offsets.  Our linked table
relocations (base addresses from the capstone `.ko`):

| 6.18 slot | Offset | alder ops (0x40b0) | standalone ops (0x4358) | generic ops (0x4600) |
|---|---:|---|---|---|
| `ndo_open` | 0x10 | `nss_dp_open` | `nss_dp_open` | `nss_dp_open` |
| `ndo_stop` | 0x18 | `nss_dp_close` | `nss_dp_close` | `nss_dp_close` |
| `ndo_start_xmit` | 0x20 | `alder_dp_fast_start_xmit`1 | `alder_dp_standalone_start_xmit`2 | `alder_dp_fast_start_xmit`1 |
| `ndo_fast_path_xmit` | 0x28 | `edma_alder_switch_xmit_fast` | `edma_standalone_xmit_fast` | `edma_switch_xmit_fast` |
| `ndo_xmit_commit` | 0x30 | `edma_xmit_commit` | `edma_xmit_commit` | `edma_xmit_commit` |
| `ndo_change_l2mtu` | 0x38 | `ppe_ndo_set_l2mtu` | `ppe_ndo_set_l2mtu` | `ppe_ndo_set_l2mtu` |
| `ndo_select_queue` | 0x48 | `switch_select_queue` | `switch_select_queue` | `switch_select_queue` |
| `ndo_set_mac_address` | 0x60 | `switch_set_mac_address` | `switch_set_mac_address` | `switch_set_mac_address` |
| `ndo_validate_addr` | 0x68 | `eth_validate_addr` | `eth_validate_addr` | `eth_validate_addr` |
| `ndo_do_ioctl` | 0x70 | `switch_ioctl` | `switch_ioctl` | `switch_ioctl` |
| `ndo_change_mtu` | 0xa0 | `switch_change_mtu` | `switch_change_mtu` | `switch_change_mtu` |
| `ndo_tx_timeout` | 0xb0 | `ppe_sw_tx_timeout` | `switch_tx_timeout` | `switch_tx_timeout` |
| `ndo_get_stats64` | 0xb8 | `fast_path_get_stats64` | `fast_path_get_stats64` | `fast_path_get_stats64` |

1. wrapper returning `NETDEV_TX_OK` around packet_hook's
   `fast_path_start_xmit()`: the vendor assigned it directly as
   `.ndo_start_xmit`, but the reconstructed export returns `int` while 6.18's
   slot returns `netdev_tx_t`; a direct assignment would add a new
   `-Wincompatible-pointer-types` warning (and the capstone forbids new
   warnings).  Semantics are unchanged - the callee consumes the skb.
2. wrapper around `edma_standalone_start_xmit()`.

Vendor table slots (for comparison): open +0x10, stop +0x18, start_xmit
+0x20, fast +0x28, commit +0x30, NULL +0x38, select_queue +0x40, set_mac
+0x58, validate +0x60, ioctl +0x68, change_mtu +0x78, change_l2mtu +0x80,
tx_timeout +0x90, stats +0x98.  The vendor table leaves the +0x38 custom
slot NULL and stores `ppe_ndo_set_l2mtu` in the slot that vanilla 5.6.3 uses
for `ndo_neigh_setup`; 6.18's `ndo_change_l2mtu` occupies +0x38.  `nss_dp_open()`
therefore calls `dev->netdev_ops->ndo_change_l2mtu` and reaches the same
`ppe_ndo_set_l2mtu`.

### 4.1 ethtool_ops

Vendor table `.rodata+0xfe0`, 6.18 table at `.rodata+0x3e20`
(size 0x290).  Slots: `get_drvinfo` (0x20), `get_link` (0x60),
`get_eeprom_len/get/set` (0x78/0x80/0x88), `get/set_pauseparam`
(0xb8/0xc0), `self_test` (0xc8), `get_strings` (0xd0),
`get_ethtool_stats` (0xe0), `get_sset_count` (0x108),
`get/set_link_ksettings` (0x1f8/0x200).  `get_pauseparam` and
`set_pauseparam` are wrapped because switch.ko exports them with
`int`/`const` shapes while 6.18 wants `void`/non-const.
`get_drvinfo` preserves the vendor `reserved2` words:
`+0xa4 = 0xafaf4554`, `+0xa8` = SFP flags (`sfp_get_drvinfo() | 0x41`
when the master `sfp_of` type is <= 2), `+0xac` = `mac->l2mtu_limit`.

---

## 5. `nss_data_plane_init` sequence and 6.18 substitutions

Vendor sequence reproduced from the disassembly:

1. variant := `data[1]` (0x29 = alder PPE, -1 = standalone, other = generic
   switch); `standalone` DT property selects the standalone/switch paths and
   errors are the vendor ones (`compatible switch not found`, `switch could
   not be a standalone`).
2. `parent-phy-port` and `phy` phandle: for alder/-1 they are ignored with
   the vendor warnings; for other variants the parent port is validated.
3. MAC address: `mac-offset` selects root-node MAC (and warns when the
   data-plane node has its own), then the vendor 24-bit big-endian offset
   arithmetic (carry only into byte 3) is applied.
4. Port mask: alder accumulates `1 << reg` over all data-plane child ports;
   standalone/generic use the single enumerated port.
5. `alloc_switchdev(index, 0x5380, 4)`, `index = -1` for standalone, an
   incrementing `switch%d` index otherwise.
6. `dev->l2mtu = 0x640` (not MTU: the vendor field is the patched l2mtu at
   dev+0x22c), `dev->watchdog_timeo = 500`,
   `dev->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS` (6.18 requirement, see
   below), ethtool_ops, and the variant netdev_ops.
7. `addr_len = ETH_ALEN` + `eth_hw_addr_set()` (6.18: the vendor writes six
   bytes into `dev->dev_addr` while its `switch_setup_dev` leaves
   `addr_len == 0`; 6.18's `dev_addr_shadow`/`dev_addr_check()` at
   `dev_open()` forbids that raw write).
8. mac: `dev`, `variant`, `tx_buffer_count = 0x800`, `l2mtu_limit = 0x23ee`,
   `flags |= 1`, base port id at +0x5340, pdev at +0x5348, master
   `mii_if_info` (phy_id from the `phy` handle, mask 0x1f, reg_num_mask
   0x1f, `supports_gmii`, dev/read/write adapters, bulk callback at
   mac+0x88), vendor shadow copy at mac+0x28 and into `master_phy.mii`.
9. `master_phy.link_changed`: IPQ5332 -> `miami_link_changed` unless the
   data-plane node has `has-sfp` (then NULL); otherwise
   `ppe_phy_link_changed`.  `setup_napa(&master_phy)` for the NAPA board
   bits.
10. `SET_NETDEV_DEV(dev, &pdev->dev)`, `rtnl_lock()`,
    `register_netdevice()`, then `edma_hw.netdev[port-1] = dev` for every
    masked port.
11. alder: `switch_init_of(mac, node, data)`; reset stat region block 0
    (group 0, force) and stat-values block 0; per-port MIB bitmap reset.
    standalone/generic: `ppe_initialize_port(base)`,
    `ppe_reset_hardware()`, then (standalone) `miami_sfp_setup()` for an
    `sfp` node or `phy_get_ops_from_dt()`, `phy_setup()`, MIB reset; generic
    then `switch_init_of()`.  Standalone without a real phy ops fails with
    the vendor `standalone have no phy_ops`.
12. Vendor-style per-port summary log, `rtnl_unlock()`, and the
    `Data plane %s added [...]` line.

Failure handling unregisters/clears the netdev slots/`free_netdev()` and
prints `Data plane '%s' failed`, matching the vendor.

### 6.18 substitutions

| Vendor 5.6.3 / RouterOS patch | 6.18 port |
|---|---|
| `dev+0x22c` patched l2mtu | `dev->l2mtu` |
| `dev+0x720` per-CPU stats pointer (RouterOS layout; 32-bit counters at `+0x14/+0x1c`) | `dev->tstats` via `dev_sw_netstats_{tx,rx}_add()`; request `NETDEV_PCPU_STAT_TSTATS` so `register_netdevice()` allocates it; `alder_dp_init_port_stats()` also allocates the block for switch.ko port netdevs (they are created with `pcpu_stat_type == NONE`, see risk 11) |
| `dev+0x650` data-plane node (standalone) | `dev->dev.of_node` |
| `dev+0x508` parent device | `SET_NETDEV_DEV(dev, &pdev->dev)` |
| `dev+0x1f0/0x1f8` ops pointers | named `dev->netdev_ops`/`dev->ethtool_ops` |
| features/hw_features = `0x1000` (NETIF_F_LLTX) | skipped: `NETIF_F_LLTX` was removed upstream; no 6.18 equivalent |
| `priv_flags |= 0x80000` (IFF_NO_QUEUE) | `dev->priv_flags |= IFF_NO_QUEUE` |
| raw 6-byte `dev->dev_addr` write (addr_len 0) | `dev->addr_len = ETH_ALEN; eth_hw_addr_set()` |
| `dev->dev_addr` pointer at +0x300 | `eth_hw_addr_set()` |
| `alder_mdio_read/write` stored directly in `mii_if_info` | `alder_dp_mdio_read/write` adapters (bus argument 0) |
| `of_get_mac_address()` returning a pointer | `int of_get_mac_address(np, u8 mac[6])` |
| `__skb_pad(skb, pad, 1)` + manual len/truesize bump | `__skb_pad(skb, pad, true)` + `skb_put(skb, pad)` |
| vendor `dev_close()`/`dev_open(dev,0)` | `void dev_close()` / `dev_open(dev, NULL)` (WP5) |
| `virt_to_phys`/`__clean_dcache_area_poc`/`__inval_dcache_area` | `dma_map_single()`, `dma_sync_single_for_cpu/device()`, `dma_unmap_single()` |
| `skb_bin` recycle handshake | `skb_bin_alloc_buffer(gfp)` / `skb_bin_free_buffer()` (P0 rule 5) |
| per-CPU `cpu_number` / `tpidr_el1` arithmetic | `raw_smp_processor_id()`, `this_cpu_ptr()` |
| `local_bh_disable`/`__local_bh_enable_ip` | `local_bh_disable()`/`local_bh_enable()` |

---

## 7. Frozen-header defects found (do not edit; use these workarounds)

1. **WP6 `alder_edma.h` txdesc accessors are swapped.**  The vendor
   instructions prove `+0x2a` is the software **producer** (incremented on
   enqueue, written to the +0x1004 tail register) and `+0x2c` is the cached
   **hardware consumer** (refreshed from +0x1008).  WP6's
   `alder_edma_txdesc_consumer()` returns +0x2a and
   `alder_edma_txdesc_cached_producer()` returns +0x2c.  WP7 does not use
   them; `alder_edma_txrx.c` has local `edma_txdesc_producer()` /
   `edma_txdesc_cached_consumer()` helpers.  A future header cleanup should
   rename them (no other WP uses the accessors today).
2. **WP6 TX descriptor comment swaps +0x10/+0x14.**  Vendor: `+0x10 =
   0x20000000 | port<<16`, `+0x14 = frame length`.  WP7 writes the vendor
   layout.
3. WP6's rxfill `entries` accessor (`alder_edma_rxfill_entries()`, +0x1c)
   is used as documented.

---

## 8. Device-tree / board expectations

WP7 consumes:

| Source | Use |
|---|---|
| switch core match data on the data-plane node | `{0x29, 0x29}` for `rb,switch-alder-ppe` -> alder path; NULL data / `rb,switch` -> standalone (requires a `standalone` property) or generic switch; any other id -> generic switch |
| `standalone` (empty boolean or u32) | selects standalone; mutually exclusive with switch match data |
| `parent-phy-port` (u32) | vendor base-port selection for alder; WP7 uses it when present and in 1..port_num, otherwise falls back to the last enumerated port (see risk 6) |
| `phy` phandle | master mii phy_id (ignored, forced -1, for alder and standalone unless a standalone child port supplies its own) |
| `mac-offset`, `mac-address` | MAC address selection and the vendor 24-bit offset arithmetic |
| child port nodes with `reg` 1..6 | alder port mask; standalone/generic first port |
| child port `phy` phandle | standalone master phy id |
| `has-sfp` | IPQ5332 only: suppress `miami_link_changed` |
| `sfp` compatible node | `miami_sfp_setup(mac, node)` |
| `g_board_info` | IPQ9574/IPQ5332 platform and NAPA (`0xc00`) bits, populated by WP1 |
| EDMA `reg`/ring/IRQ/clock/reset properties | WP6 (unchanged) |
| DMA domain (`dma-ranges`/`iommus`) | WP6 reselects the 32-bit coherent mask; WP7 enforces `upper_32_bits(dma) == 0` |

The XG-040G-MD data-plane nodes should be `rb,switch-alder-ppe` with
`data = {0x29,0x29}` for the switch personality, and should set
`parent-phy-port` to the base port if the vendor base-port quirk is required.
For a standalone (MAC-only) personality use compatible `rb,switch`, no match
data, and add an empty `standalone` property.

---

## 9. Build validation (capstone, throwaway-copy method)

Environment (same as WP5/WP6):

```
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export PATH=$T/bin:$PATH STAGING_DIR=$T
rm -rf /tmp/alder_wp7 && cp -a $W/alder_eth /tmp/alder_wp7
# in /tmp/alder_wp7: Makefile object list = ALL landed WPs + WP7 (no stubs)
make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- \
     M=/tmp/alder_wp7 W=1 modules \
     KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers \
                          $W/phy_helper/Module.symvers \
                          $W/packet_hook/Module.symvers"
```

Results (log `/tmp/wp7_final.log`):

* **rc=0**, full `alder_eth.ko` linked (1,386,208 bytes for the
  `/tmp/alder_wp7` tree, sha256
  `b04adee41f0c42b6cc911fa021c18f5c937bb66459751de29404070fc3c1a66f`).
  Like every external-module build here the hash and size shift with the
  build directory because `CONFIG_DEBUG_INFO` records the build path; a
  fresh copy in another directory was verified to produce identical code,
  symbol addresses/sizes and warnings.
* **Zero unresolved symbols** (modpost clean; `nm -u` shows only symbols
  satisfied by vmlinux/switch/phy_helper/packet_hook).
* Warnings are exactly the three known pre-existing ones:
  `alder_mdio.c:1057` unused table (WP2), `alder_edma_ring.c:636` unused
  `dev` (WP6), and `WARNING: modpost: missing MODULE_DESCRIPTION()`.
  **No warning from any WP7 file.**
* Six-symbol proof (`nm -S`): `T edma_alder_switch_port_xmit_fast 0x40`,
  `T edma_clean_tx 0x36c`, `T edma_clean_rx 0x7e0`,
  `T ppe_reset_stats_items 0xe8`,
  `T ppe_update_stats_switch_alder_ppe 0xdc`,
  `T nss_data_plane_init 0xc60`.
* Export proof: exactly one `__ksymtab` entry,
  `__ksymtab_qca81xx_soc_modify`.
* `alder_switch_type` `.data` relocation at +0x78 ->
  `edma_alder_switch_port_xmit_fast`; `+0x178` -> `ppe_ops_update_stats`
  (WP5 wrapper calling our `ppe_update_stats_switch_alder_ppe`).
* `modinfo`: `depends=packet_hook,switch,phy_helper`, license GPL, the two
  vendor module params (`hw_config`, `netinstall`).

---

## 10. Integration instructions (exact)

1. **Makefile** (`alder_eth-y`, complete object list; no `alder_wip_stubs.o`):

   ```make
   obj-m := alder_eth.o
   alder_eth-y := alder_main.o alder_dts.o alder_util.o \
                  alder_clk.o alder_mdio.o alder_phy_qca808x.o \
                  alder_phy_qca81xx.o alder_ppe_core.o alder_port_mac.o \
                  alder_sfp.o alder_ssdk_mht.o alder_switch_ops.o \
                  alder_uniphy.o alder_adpt_hppe.o alder_edma_ring.o \
                  alder_miami.o alder_edma_txrx.o alder_dp.o
   ccflags-y := -I$(src) -I$(src)/../switch -I$(src)/../include
   ```

   Delete `alder_wip_stubs.c` from disk and from the Makefile; the full
   no-shim link proves every stub has a strong replacement.
2. **`alder_wip_stubs.c` is fully obsolete.**  It defines exactly these
   symbols, all now provided by landed WPs:
   `mdio_init`, `mdio_cleanup`, `mdio_addr_fixup`, `mdio_scan_devices`,
   `mdio_get_phy_id_by_index` (WP2, `alder_mdio.c`);
   `uniphy_init` (WP3, `alder_uniphy.c`);
   `ppe_init` (WP4, `alder_ppe_core.c`);
   `ppe_ops_init`, the `alder_switch_type` weak instance (WP5,
   `alder_switch_ops.c`);
   `edma_module_init`, `edma_module_cleanup`, `edma_hw_init_res`, the weak
   `edma_hw` object (WP6, `alder_edma_ring.c`);
   `nss_data_plane_init` (WP7, `alder_dp.c`).
   That is 14 stub definitions / 12 functions + 2 objects.
3. **KBUILD_EXTRA_SYMBOLS**: `switch/Module.symvers`,
   `phy_helper/Module.symvers`, `packet_hook/Module.symvers`.
4. **Load order**: `phy_helper -> switch -> packet_hook -> alder_eth`
   (unchanged).
5. **No header edits are required.**  WP7 includes `alder_wp5.h` (sanctioned)
   and reads the frozen `alder_edma.h` / `switch.h` / `fwdfast.h` as-is.
6. **Provider prerequisite before hardware RX** - see risk 1 below: the
   kmalloc reconstruction of `skb_bin_free_buffer()` frees the frame address
   handed up by the driver.  With the WP6 +0x40 RX headroom (and the one-byte
   alder port tag) that address is not the kmalloc allocation base.  The
   vendor tolerated this because its `skb_bin` was a recycling pool keyed by
   arbitrary pointers; `kfree()` does not.  This must be resolved in
   packet_hook (round/track to the allocation base) or by changing the RX
   buffer convention, before real-board RX.  WP7 cannot fix it without
   editing a frozen provider or violating the mandated switch_rx_fast tag
   path.

---

## 11. Open questions / hardware bring-up risks

1. **`skb_bin_free_buffer()` vs RX payload address (top risk).**
   `packet_hook`'s reconstruction does `kfree(addr)`.  RX-consumed buffers
   are handed up at `allocation + 0x40` (standalone/generic) or, for alder,
   after `ppe_ops_rx_fast`'s one-byte pull, at `allocation + 0x40` too; the
   alder path first writes the tag at `allocation + 0x3f`.  The vendor's
   pool accepted those interior pointers; kmalloc does not.  Expected failure
   modes: freelist corruption / wrong object reuse, not necessarily an
   immediate crash.  Recommended fix: make `skb_bin_free_buffer()` track or
   round the pointer back to the allocation base (e.g., record base in a
   small header, or have WP6 allocate the payload at the allocation base and
   have WP7 bypass the tag), then re-validate RX.  See section 10.6.
2. **TX descriptor `+0x10` word.**  WP7 follows the vendor instructions:
   `0x20000000 | port<<16`, with the frame length at `+0x14`.  WP6's header
   comment says `length<<16 | 0x20000000`; that would be a real HW-visible
   difference.  Confirm with a register-level trace on the first TX.
3. **Unused fourth xmit argument.**  `edma_alder_switch_port_xmit_fast`
   latches `(iso_ctx != NULL) << 3` into `per_cpu_vsi_num`, and
   `edma_alder_switch_xmit_fast` passes it as the fourth argument of
   `edma_ring_xmit_fast` - but the vendor's 0x105960 never reads that
   argument.  If isolation/VSI information is actually required in the PPE
   TX port word, the fourth argument (or the port byte) must be folded into
   the descriptor by a future patch; the current code is vendor-exact.
4. **Doorbell/commit timing.**  `packet_hook` flushes the per-CPU commit
   list after every `fast_path_start_xmit`, so on the normal path each burst
   is one frame and `edma_xmit_commit()` rings one doorbell per frame.  The
   +0x2f latch still coalesces bursts that originate from
   `switch_port_xmit_fast`/direct `ndo_fast_path_xmit` calls.  When the
   16-entry commit list is full WP7 rings the doorbell immediately; watch
   for lost commits if packet_hook is ever changed to drain lazily.
5. **Statistics model.**  The vendor increments 32-bit per-CPU counters at
   fixed offsets; WP7 uses 6.18's 64-bit `dev_sw_netstats_*`.  The
   `fast_path_get_stats64()`/`fast_path_get_eth_stats()` path still reports
   `dev->fp` counters; the two views can differ slightly during a race.
   NETIF_F_LLTX is not reproducible on 6.18 (removed flag).
6. **Alder base port ID.**  The vendor reads `parent-phy-port`, warns
   "ignoring", but still stores `parent-1` at mac+0x5340.  WP7 uses the
   property when it is present and in range and otherwise falls back to the
   last enumerated port instead of storing `0xfffffffe`.  The DT wave should
   set `parent-phy-port` explicitly if the vendor value matters for
   `ppe_ndo_set_l2mtu`/`ppe_update_stats`.
7. **RX two-pass vs one-pass.**  WP7 merges the vendor invalidate pass and
   process pass.  The descriptor order and `min(length, max_len)` clamp are
   identical; if a hardware erratum requires invalidating ahead of the
   processing window, this is the place to revisit.
8. **IRQ numbering / clocks / ioremap attributes** remain WP6 open
   questions (IPQ9574 SPI inference, nine extra `nss-*` clock names,
   Device-nGnRnE vs Normal-NC).  WP7 adds no new DT requirements beyond
   section 8.
9. **Miami `has-sfp` path** is only wired for the IPQ5332 board bit; the
   XG-040G-MD (IPQ9574) data planes always use `ppe_phy_link_changed` from
   the master PHY, matching the vendor condition.
10. **`addr_len` change.**  WP7 sets `ETH_ALEN` on the switch netdev (the
    vendor left it 0 while writing six MAC bytes).  This is required by
    6.18's `dev_addr_check()` and makes the master MAC visible to userspace;
    if any vendor-compatible tooling depends on `addr_len == 0`, this is the
    one deliberate divergence.

11. **switch.ko port-netdev per-CPU stats (worked around in WP7).**
    `switch_port_create()` uses `alloc_etherdev_mqs()` + `register_netdevice()`
    without setting `pcpu_stat_type`, so on 6.18 those port netdevs have
    `dev->tstats == NULL`; yet `switch_rx_fast()` and `switch_port_xmit()`
    call `dev_sw_netstats_{rx,tx}_add()` on them.  The vendor kernel's
    patched net_device allocated this block unconditionally.  WP7's
    `alder_dp_init_port_stats()` allocates a standard
    `pcpu_sw_netstats` block for every created port netdev after
    `switch_init_of()`; the normal netdev teardown frees it through
    `pcpu_stat_type`.  This is the second provider-side 6.18 gap that must be
    validated on hardware (the first is risk 1).  A future switch.ko cleanup
    belongs in `switch_port_create()`; the WP7 workaround is harmless if
    switch.ko later does it itself (the `pcpu_stat_type` check makes it a
    no-op).

12. **RX ring pairing assumes equal rxdesc/rxfill counts.**  The vendor
    clean-rx process path indexes the buffer table by the rxdesc relative
    ring index (`ring - hw->rxdesc.start`), while prealloc/refill index it by
    the rxfill relative index.  The vendor DT uses 4 rxdesc + 4 rxfill rings
    with matching order, so both are the same 0..3 on this board (WP6 pairs
    rxdesc i with rxfill i % rxfill_count).  A future DT with different
    counts would need the process path switched to the rxfill index (or a
    slot mapping) - the current code is vendor-exact for 4/4.
