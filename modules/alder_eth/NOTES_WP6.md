# WP6 notes - EDMA rings, IRQ, NAPI, session state, MDIO helpers

Status: **WP6 implementation complete**.  The EDMA ring/IRQ/NAPI share of the
`edma` cluster (37 functions per `INVENTORY.md`) is implemented as strong
code, the vendor `edma_hw` leading region is mapped, and the throwaway-copy
build reaches rc=0 with no compiler warnings.  Only the expected
`missing MODULE_DESCRIPTION()` modpost warning remains (the target kernel has
`CONFIG_MODULE_STRIPPED=y`; WP1 and `switch.ko` show the same warning).

Vendor source of truth: `alder_eth.ko` 7.26beta7 arm64 (Linux 5.6.3,
sha256 `9ce5de7a...aa36b8`).  Host: Linux 6.18.60, board XG-040G-MD
(IPQ9574).  P0 rules from `INTEGRATION_NOTES_P0_FIX.md` were applied
(rule 5 kmalloc buffer model, rule 6 DMA-API cache maintenance).

---

## 1. Files

| File | LOC | Purpose |
|---|---:|---|
| `alder_edma_ring.c` | 1959 | all 37 WP6 functions, renamed helpers, `edma_hw` strong definition |
| `alder_edma.h` | +264 appended | sanctioned WP6 append: leading-region map, ring-record accessors, session/IRQ/NAPI API, MDIO helper API |
| `NOTES_WP6.md` | this file | handoff |

No other shared file was touched; `alder_wip_stubs.c`, the canonical
`Makefile`, and the kernel tree are unchanged.

Validation build (throwaway copy `/tmp/alder_wp6`, WP1 objects + WP6 object +
a `/tmp`-only weak shim for WP3/WP4/WP7 symbols):

```
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export PATH=$T/bin:$PATH STAGING_DIR=$T
make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- M=/tmp/alder_wp6 \
  KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers $W/packet_hook/Module.symvers \
                        $W/phy_helper/Module.symvers" modules
```

Result: rc=0.  `grep -i warning` over the full log returns only
`WARNING: modpost: missing MODULE_DESCRIPTION() in alder_eth.o`.

The same build was repeated from a fresh copy of the deployed canonical
directory (`/tmp/alder_wp6_final`) with identical results.  A combined
compile of every landed WP file (WP1+WP2+WP3+WP4+WP6, 15 objects) also
compiles cleanly against the appended `alder_edma.h`; that combined link
still fails modpost only on symbols owned by the not-yet-landed WP5/WP7
(e.g. `port_id_to_uniphy_index`, `switch_alder_ppe_init`), which is expected
at this point in the wave.

nm proof in the throwaway `alder_eth.ko`:

```
B edma_hw                       (strong, overrides the WP1 weak stub)
T edma_module_init / edma_module_cleanup
T edma_hw_init_res / edma_hw_cleanup_res
T edma_session_init / _cleanup / _prepare / _unprepare
T edma_napi / alder_edma_napi_ctx
T alder_mdio_wait_busy / _cmd_data / _cmd_addr / _cmd_exec / _timer_rearm
T alder_mdio_phy_reset_set / _switch_reset_set / _lock_cmpxchg / _lock_barrier
B alder_mdio_{section_timer,section_cur,section_retry,
              phy_reset_gpiod,switch_reset_gpiod}
W edma_clean_tx / edma_clean_rx  (supplied by WP7 at integration; the /tmp
                                  shim is weak)
```

---

## 2. Function coverage (37/37)

| # | Ghidra | Source name | Kind |
|---:|---|---|---|
| 1 | 0x1020c0 | `edma_module_init` | strong |
| 2 | 0x1021b8 | `edma_module_cleanup` | strong |
| 3 | 0x102278 | `edma_session_init` | strong |
| 4 | 0x102378 | `edma_session_cleanup` | strong |
| 5 | 0x1023e8 | `edma_session_prepare` | strong |
| 6 | 0x102478 | `edma_session_unprepare` | strong |
| 7 | 0x1024d0 | `edma_this_cpu_skb_bin` | static inline core of `edma_rx_buffer_len()`; the per-CPU recycle bin it serves is not ported (rule 5) |
| 8 | 0x1024e8 | `edma_readl` | static inline; every register read |
| 9 | 0x102508 | `edma_clear_ring_irq_status` | static |
| 10 | 0x1025b8 | `edma_mask_all_ring_irqs` | static |
| 11 | 0x102698 | `edma_kzalloc_ring_state` | static (`__kmalloc(GFP_KERNEL|__GFP_ZERO)`) |
| 12 | 0x1026a0 | `edma_free_rx_buffer` | static; adapted to `skb_bin_free_buffer()` |
| 13 | 0x102708 | `edma_cleanup_txdesc_ring` | static |
| 14 | 0x1027f0 | `edma_cleanup_rxfill_ring` | static |
| 15 | 0x1028c8 | `edma_cleanup_rxdesc_ring` | static |
| 16 | 0x1029e8 | `edma_cleanup_txcmpl_ring` | static (calls `hw->clean_tx` first) |
| 17 | 0x102a28 | `edma_configure_clocks` | static |
| 18 | 0x102b00 | `edma_hw_init_res` | strong |
| 19 | 0x103638 | `edma_hw_cleanup_res` | strong |
| 20 | 0x103828 | `edma_add_napi` | static |
| 21 | 0x103898 | `edma_del_napi` | static |
| 22 | 0x1038e0 | `edma_irq_init` | static |
| 23 | 0x103d98 | `edma_irq_set_mask` | static |
| 24 | 0x103e78 | `edma_irq_deinit` | static |
| 25 | 0x105348 | `edma_prealloc_rx_buffer` | static |
| 26 | 0x105cb0 | `edma_napi` | strong (NAPI poll) |
| 27 | 0x105e70 | `edma_handle_irq` | static IRQ handler |
| 28 | 0x105f50 | `edma_handle_misc_irq` | static IRQ handler |
| 29 | 0x105fd8 | `alder_mdio_wait_busy` | strong |
| 30 | 0x106060 | `alder_mdio_phy_reset_set` | strong |
| 31 | 0x106088 | `alder_mdio_switch_reset_set` | strong |
| 32 | 0x1060b0 | `alder_mdio_lock_cmpxchg` | strong |
| 33 | 0x1060dc | `alder_mdio_lock_barrier` | strong (empty, as vendor) |
| 34 | 0x1060e0 | `alder_mdio_timer_rearm` | strong |
| 35 | 0x106110 | `alder_mdio_cmd_data` | strong |
| 36 | 0x106180 | `alder_mdio_cmd_addr` | strong |
| 37 | 0x1061c0 | `alder_mdio_cmd_exec` | strong |

Not implemented here by design (WP7): `edma_clean_rx` 0x104e88,
`edma_clean_tx` 0x1056a8, `edma_ring_xmit_fast` 0x105960, `edma_xmit_commit`
0x105678, `nss_data_plane_init` 0x1043f8 and the rest of the RX/TX/DP slice.

### Deliberate divergences

1. **Session init failure is recoverable.**  Vendor latches the error bit
   forever and leaks the ring memory until module unload; this port unwinds
   `hw_cleanup_res`/`irq_deinit`/`del_napi`, clears the attempt flags and lets
   a later `ndo_open` retry.
2. **IRQ unwind on txcmpl request failure.**  Vendor jumps to the error exit
   without freeing already-requested lines or setting the error bit; this
   port unwinds all groups and always records the error.
3. **RX preallocation stops at the first failed buffer** so the device
   producer never exposes a hole with a zero DMA address (vendor continues and
   can wrap produced past a hole).
4. **RX/TX buffer tables are zeroed before descriptor allocation** so a
   partial-init unwind is safe.

---

## 3. `edma_hw` leading region map

`edma_hw` remains exactly 0x23040 bytes.  Unexplained gaps are marked
reserved.  Offsets are enforced by `static_assert()` in the header append.

| Offset | Size | Content | Confidence |
|---:|---:|---|---|
| 0x0000 | 0x620 | 4 x 0x188 vendor `struct napi_struct` slots | **high** (netif_napi_add stride; NAPI pointer `hw + cpu*0x188` in `edma_handle_irq`) |
| 0x0620 | 0x30 | `struct net_device *netdev[6]`, index `port_id - 1` | **high** (`edma_module_cleanup`, `nss_data_plane_init`, `edma_clean_tx`) |
| 0x0650 | 0x08 | `struct device_node *edma_node` | **high** (`dts_edma_of_get_data`, `edma_module_init`) |
| 0x0658 | 0x08 | `struct platform_device *edma_pdev` | **high** (same; WP1 `hw->pdev`) |
| 0x0660 | 0x04 | `u32 edma physical base` (+4 pad) | **high** (resource->start stored) |
| 0x0668 | 0x08 | `void __iomem *edma_base` | **high** (ioremap result; all register helpers use it). WP1 calls this `field_668`; it is *not* a shadow table |
| 0x0670 | 0x08 | `struct resource *edma_region` | **high** (request_mem_region result; release path) |
| 0x0678 | 0x08 | reserved (unreferenced) | low |
| 0x0680 | 0x10000 | RX buffer-pointer table: 4 rings x 0x800 slots x 8 B; slot index `(rxdesc ring id - rxdesc.start)*0x800 + slot` | **high** (`edma_prealloc_rx_buffer`, `edma_clean_rx`, both cleanups) |
| 0x10680 | 0x10000 | TX buffer-pointer table: same geometry; entry is the tagged `fp_buf` value (low 48 address, high 16 length) | **high** (`edma_ring_xmit_fast`, `edma_clean_tx`, txdesc cleanup) |
| 0x20680 | 0x2000 | TX per-entry port/queue byte: 4 rings x 0x800 B | **high** (`edma_ring_xmit_fast` writes, `edma_clean_tx` reads) |
| 0x22680 | 0x9c0 | WP1 tail (ring-array pointers, windows, IRQ arrays, init fields) | WP1 |

**6.18 NAPI relocation.**  `sizeof(struct napi_struct)` is 0x1f0 on 6.18
(measured by a probe module), while the vendor stride is 0x188.  The four
NAPI instances therefore live in the module-private
`alder_edma_napi_store[4]` array (`alder_edma_napi_ctx(cpu)`); the
`+0x000..0x620` region is reserved and must not be used for anything else.
Everything from +0x620 onward keeps the vendor layout.

**WP1 rxfill-record defect.**  `struct alder_edma_rxfill_ring` declares
`u16 pad_18; u16 entries;` so `entries` is at +0x1a, but the vendor writes the
rxfill entry count at +0x1c.  The frozen struct was not edited; use
`alder_edma_rxfill_entries(rec)` (returns a `u16 *` at +0x1c).  Do **not**
use `rec->entries` on an rxfill record.

---

## 4. Ring and descriptor formats

Ring windows come from the DT (`start`, `count`, `end = start + count`):
vendor 4/4/4/4 with starts txdesc 4, txcmpl 4, rxfill 4, rxdesc 12.  Ring
state records are 0x40 bytes, allocated with `kzalloc(count * 0x40)`:

| Ring | 0x40-byte record fields used by the port |
|---|---|
| txdesc | +0x00 index, +0x08 desc VA, +0x10 shadow VA, +0x18 desc DMA, +0x20 shadow DMA, +0x28 u16 entries, +0x2a u16 consumer, +0x2c u16 cached producer, +0x2e u8 setup flags (bits0-2 -> EDMA 0x1010), +0x2f u8 xmit_switched latch |
| txcmpl | +0x00 index, +0x08 desc VA, +0x10 desc DMA, +0x18 u16 entries |
| rxfill | +0x00 index, +0x08 desc VA, +0x10 desc DMA, **+0x1c u16 entries** (use the accessor) |
| rxdesc | +0x00 index, +0x08 paired rxfill record, +0x10 desc VA, +0x18 shadow VA, +0x20 desc DMA, +0x28 shadow DMA, +0x30 u16 entries, +0x32 u16 cached consumer |

Descriptor memory, all `dma_alloc_attrs(dev, size, &dma, GFP_KERNEL, 0)`
with a 32-bit coherent mask:

* txdesc: 2 arrays (primary + shadow) x `entries * 0x20`
* txcmpl: 1 array x `entries * 0x10`   (hardware completion records)
* rxfill: 1 array x `entries * 0x10`
* rxdesc: 2 arrays (primary + shadow) x `entries * 0x20`

Descriptor layouts:

```
rxfill (0x10):  +0x00 u32 DMA address (low 32)
                +0x04 u32 buffer length << 16
                +0x08 u32 buffer index
                +0x0c u32 zero
txdesc (0x20):  +0x00 u32 DMA address (low 32)
                +0x08 u32 buffer index
                +0x10 u32 length << 16 | 0x2000_0000
                +0x14 u32 frame length
txcmpl (0x10):  +0x00 u32 buffer index (hardware-written; the only field
                the port consumes)
rxdesc (0x20):  hardware-written status/length; +0x10 port/status word,
                +0x14 length (consumed by WP7)
```

Our RX path maps `buf + 0x40` (0x40-byte headroom) with
`dma_map_single(FROM_DEVICE, len)` where `len` is
`per_cpu_skb_bin.max_len`, falling back to `skb_bin_state.max_len`; the
mapping length is stored in the rxfill descriptor's length field so cleanup
can unmap with the exact same size.

---

## 5. DT properties consumed by WP6

Through WP1's `dts_edma_of_get_data()`:
`reg` / `reg-names` (`edma-reg-base`, resource 0), and
`qcom,txdesc-ring-start`, `qcom,txdesc-rings`, `qcom,txcmpl-ring-start`,
`qcom,txcmpl-rings`, `qcom,rxfill-ring-start`, `qcom,rxfill-rings`,
`qcom,rxdesc-ring-start`, `qcom,rxdesc-rings`.

Directly:
* `interrupts` on the `qcom,edma` platform device, **vendor order**
  txcmpl0..3, rxdesc0..3, rxfill0..3, misc (13 entries).  WP1's inferred
  IPQ9574 SPIs are 363-366, 331-334, 355-358, 499.
* `clocks` / `clock-names`: `nss-edma-clk` for the coalescing timer rate plus
  the 26 vendor table names (see `edma_clock_table[]`), gated by
  `g_board_info` platform bits.  On IPQ9574 (0x10000000) 21 names are
  programmed; the WP1 20-name list is a subset (see OQ-2).
* `resets` / `reset-names`: `misc_resets(1)` is always called, `misc_resets(2)`
  only on IPQ5332; the names themselves are consumed by WP3.
* DMA domain: `of_dma_configure(&pdev->dev, node, true)` (dma-ranges/iommus).

Not consumed by WP6 (WP4/WP7): `qcom,rx-page-mode`, `qcom,tx-map-priority-level`,
`qcom,rx-map-priority-level`, `qcom,ppeds-*`, `qcom,txdesc-map`,
`qcom,txdesc-fc-grp-map`, `qcom,rxfill-map`, `qcom,rxdesc-map`,
`qcom,rx-queue-start`, `qcom,rx-ring-queue-map`.  WP6 does program the
vendor's fixed queue-map tables (`.data` port-range table and the 0xb9000
block) from the recovered constants.

---

## 6. 6.18 substitutions

| Vendor 5.6.3 | 6.18 port |
|---|---|
| `__ioremap(phys, size, PROT_NORMAL_NC)` | `ioremap()` (Device memory). If the block turns out to need Normal-NC semantics, switch to `memremap(..., MEMREMAP_WC)`; `arm_noncoherent_io` is never set (rule 6) |
| manual `virt_to_phys` (`_physvirt_offset`, `_vabits_actual`, `_kimage_voffset`) | `dma_map_single()` / `dma_unmap_single()` with `dma_mapping_error()`; mappings must fit 32 bits (checked) |
| `__inval_dcache_area`, `__clean_dcache_area_poc`, `__dma_unmap_area` | RX: `dma_map_single(FROM_DEVICE)` + `dma_sync_single_for_cpu()` (WP7 read) / `for_device()` (WP7 refill); teardown: `dma_unmap_single()` |
| skb_bin request/release + per-CPU recycle (`FUN_001026a0`) | `skb_bin_alloc_buffer(gfp)` / `skb_bin_free_buffer(va)` (rule 5) |
| `netif_napi_add(dev, napi, poll, 0x40)` | `netif_napi_add_weight(dev, napi, edma_napi, 0x40)` (inline; exports `..._locked`) |
| NAPI embedded at `edma_hw + cpu*0x188` | private `alder_edma_napi_store[4]` (`sizeof(struct napi_struct)` = 0x1f0) |
| `__irq_set_affinity(irq, cpu_bit_bitmap + i, 0)` | `irq_set_affinity(irq, cpumask_of(i))`, only when `i < nr_cpu_ids` |
| `request_threaded_irq(irq, edma_handle_irq, NULL, 0x80, name, pdev)` | unchanged: flags 0x80 = `IRQF_SHARED`, thread_fn NULL (the survey's "IRQF_ONESHOT / handler NULL" note is contradicted by the disassembly) |
| `irq_modify_status(irq, 0, 0x80000)` | `IRQ_DISABLE_UNLAZY` |
| `hrtimer_forward(timer, timer->base->get_time(), 30000)` | `hrtimer_forward_now(&timer, ns_to_ktime(30000))` |
| `__const_udelay(0x1f752)` | kept verbatim (exported symbol) |
| `dma_set_coherent_mask(dev, 0xffffffff)` | `DMA_BIT_MASK(32)` |
| `of_dma_configure(dev, node, 1)` | unchanged (inline `of_dma_configure_id`) |
| `of_clk_get_by_name(node, "nss-edma-clk")` | unchanged + `clk_put()` after `clk_get_rate()` |
| netdev private at `dev + 0x880`, variant at `+0x88c` | `netdev_priv(dev)`, `mac->variant`, `mac->master_phy` (switch.h) |

---

## 7. Boundaries and overlaps

* **WP7 (EDMA RX/TX/DP).**  WP6 provides: ring state, descriptor memory,
  IRQ lines, NAPI instances, `edma_hw`, the `clean_tx`/`clean_rx` function
  pointers, the RX buffer preallocation and all teardown.  WP7 must define
  `edma_clean_tx()`/`edma_clean_rx()` with the prototypes in the header
  append.  WP7 must:
  - store each data-plane netdev in `alder_edma_lead(&edma_hw)->netdev[port_id - 1]`;
  - use `alder_edma_rxfill_entries()` for rxfill records;
  - use `dma_sync_single_for_cpu()` before reading an RX payload and
    `dma_sync_single_for_device()` before re-posting a buffer;
  - use `dma_map_single()`/`dma_unmap_single()` for TX instead of the manual
    physical-address arithmetic;
  - use the 0x20 txdesc / 0x10 txcmpl / 0x20 rxdesc / 0x10 rxfill descriptor
    strides from the header append.
  `edma_xmit_commit` (WP7) is drained by `edma_napi()` through
  `dev->netdev_ops->ndo_xmit_commit()` exactly once per queued device.
* **WP2 (MDIO/PHY).**  The survey assigns 0x105fd8..0x1061c0 to WP6 even
  though they are MDIO bus helpers.  WP6 implements them as `alder_mdio_*`
  and exports the shared vendor state (`alder_mdio_section_timer`,
  `alder_mdio_section_cur`, `alder_mdio_section_retry`,
  `alder_mdio_phy_reset_gpiod`, `alder_mdio_switch_reset_gpiod`).
  Mapping from the vendor code: `FUN_00105fd8 -> alder_mdio_wait_busy`,
  `FUN_00106180 -> alder_mdio_cmd_addr`,
  `FUN_00106110 -> alder_mdio_cmd_data`,
  `FUN_001060b0 -> alder_mdio_lock_cmpxchg`,
  `FUN_001060e0 -> alder_mdio_timer_rearm`,
  `FUN_001061c0 -> alder_mdio_cmd_exec`,
  `FUN_00106060/00106088 -> alder_mdio_phy/switch_reset_set`,
  `FUN_001060dc -> alder_mdio_lock_barrier`.

  **Boundary note (survey contradiction):** WP2 landed `alder_mdio.c`
  before this file and implements the same low-level helpers privately
  (`static int mdio_wait_busy()`, its own `struct mdio` timer/GPIO state),
  so the two implementations currently coexist without symbol conflicts:
  WP6's `alder_mdio_*` functions and globals are exported but not called by
  WP2.  Integration can either leave the duplication (safe, ~150 dead
  lines) or refactor `alder_mdio.c` to consume the WP6 API.  Do not delete
  the WP6 functions without also confirming that no WP2 code references
  them.
* **WP3.**  WP6 calls `misc_resets(u32)` and
  `ssdk_clock_rate_set_and_enable(node, name, rate)`.
* **WP4/WP5.**  WP6 calls the WP4 definitions
  `int adpt_hppe_ucast_priority_class_set(u32 cls, u32 prio, u32 val)` and
  `int adpt_hppe_ucast_hash_map_set(u32 map, u32 idx, u8 val)` (verified
  against the landed `alder_adpt_hppe.c`/`alder_ppe_core.c`), plus
  `void ppe_release_sfp(struct switch_mac *)`.  The header append declares
  all three with those exact signatures; WP4 must not change them without
  updating `alder_edma.h`.
* **WP1.**  `edma_hw.pdev`/`field_668` are the WP1 names for lead `pdev`/`base`.
  WP6 fills both (and the separate `alder_edma_*` globals) in
  `edma_module_init()`.  The rxfill-record defect above is the one WP1
  layout issue found; it is worked around, not edited.

---

## 8. Integration instructions

1. **Header append** (already applied to the canonical `alder_edma.h`): the
   WP6 block starts at the comment `WP6 append - EDMA leading-region map`
   and ends at the final `#endif /* _ALDER_EDMA_H */` (it lives *inside*
   the include guard; the WP1 text before it is byte-identical to the
   original, verified by md5 reconstruction).  To re-apply it to a fresh
   WP1 header, insert the block immediately before the header's final
   `#endif`.  It is append-only and compiles in every WP TU.
2. **Makefile** (lead edit; WP6 must not touch it): add `alder_edma_ring.o`
   to `alder_eth-y`.  Keep `alder_wip_stubs.o` while other WPs are missing;
   the strong WP6 `edma_hw`, `edma_module_init`, `edma_module_cleanup` and
   `edma_hw_init_res` override the weak stubs.  Delete the stub object only
   when every WP has landed.
3. **Provider symvers**: add `packet_hook/Module.symvers` (skb_bin API,
   `per_cpu_fp_state`, `per_cpu_skb_bin`), `phy_helper/Module.symvers`
   (`phy_cleanup`) and `switch/Module.symvers` (`switch_cleanup`) to
   `KBUILD_EXTRA_SYMBOLS`.
4. **Required symbols from other WPs**: WP3 `misc_resets`,
   `ssdk_clock_rate_set_and_enable`; WP4 `adpt_hppe_ucast_*`,
   `ppe_release_sfp`; WP7 `edma_clean_tx`, `edma_clean_rx`.
5. **Load order** stays `phy_helper -> switch -> packet_hook -> alder_eth`.
   `edma_module_init()` runs at module init (after `ppe_init`), while the
   ring/IRQ/NAPI resources are created lazily on the first `ndo_open`
   (`edma_session_init`) and torn down on the last close.

---

## 9. Open questions

* **OQ-1 IRQ numbers.**  The vendor order (txcmpl, rxdesc, rxfill, misc) is
  implemented; the IPQ9574 SPI numbers are WP1's inference.  Verify on
  hardware.
* **OQ-2 Alder clock set.**  The vendor 26-entry table is authoritative; it
  contains nine names not present in WP1's 20-name `clock-names` list
  (`nss-nsscnoc-atb-clk`, `nss-imem-{qsb,ahb}-clk`,
  `nss-nssnoc-imem-{qsb,ahb}-clk`, `nss-mem-noc-nssnoc-clk`, `nss-tbu-clk`,
  `nss-nssnoc-mem-noc-1-clk`, `nss-nssnoc-memnoc-clk`).  The target DTS must
  provide them (or WP3's helper must tolerate misses) or those clocks stay at
  the bootloader rate.
* **OQ-3 packet_hook per-CPU tail.**  Vendor `edma_napi` also flushes a GRO
  list and a pending-port slot at `per_cpu_fp_state + 0x2ab0 / +0x2c38`.
  The 6.18 packet_hook reconstruction does not define that state (the
  offsets live in `struct fp_state.pad`), so the port only drains the
  documented `xmit_switched[]`/`xmit_switched_count` commit list.  If
  packet_hook later implements the tail, `edma_napi()` must flush it.
* **OQ-4 TX DMA teardown.**  Completed TX buffers are unmapped/freed by
  WP7's `edma_clean_tx`; WP6's teardown only frees leftover TX buffers with
  `skb_bin_free_buffer()`.  Outstanding TX mappings at an abnormal teardown
  are not unmapped (vendor has the same hole in its manual-phys model).
* **OQ-5 ioremap attribute.**  Vendor maps the EDMA window Normal-NC;
  6.18 `ioremap()` gives Device-nGnRnE.  Register accesses are ordered
  correctly; switch to `memremap(MEMREMAP_WC)` if hardware shows NC-only
  requirements.
* **OQ-6 `ppe_release_sfp` signature.**  Assumed
  `void ppe_release_sfp(struct switch_mac *)` from the vendor call
  (`dev + 0x880` = netdev private).  WP4/WP5 must confirm.
