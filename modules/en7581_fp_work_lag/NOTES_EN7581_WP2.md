# en7581_fp WP2 notes - QDMA0 engine, rings, IRQ banks and NAPI

Status: **WP2 implementation complete (2026-11-27).**  The QDMA0 substrate
builds cleanly together with the WP0+WP1 foundation, links `en7581_fp.ko`,
and exports the four entry points as strong `T` symbols.  The packet movers
remain WP3's `en7581_txrx.c`; WP2 supplies and documents their contract.

Authoritative design: `../airoha_binding/DESIGN_EN7581_BACKEND.md`
(sections 8, 9, 12 WP2, 15 risks 2/3/4).
Foundation contract: `NOTES_EN7581_FOUNDATION.md`.
Upstream reference (register-level only, never linked):
`ros-kernel/linux-6.18.60/drivers/net/ethernet/airoha/airoha_eth.c`.

---

## 1. Files and line counts

| File | LOC | Purpose |
|---|---:|---|
| `en7581_qdma.h` | 306 | WP2-private constants, IRQ pin maps, ring helpers, WP3 contract |
| `en7581_qdma.c` | 821 | QDMA0 init/start/stop/cleanup, 4 IRQ banks, NAPI wrappers, QOS/LMGR globals |
| `en7581_ring.c` | 578 | RX/TX/TX-IRQ ring allocation, skb_bin RX posting/refill, exact-base release |
| **total** | **1,705** | design estimate 1,600 LOC |

Only these three files and this note are new.  The foundation `Makefile` is
not edited (the one-line object append is an integration step, section 8).

---

## 2. Coverage

Implemented as strong definitions (the weak WP2 stubs in
`en7581_wip_stubs.c` are overridden at link time):

| Symbol | Behaviour |
|---|---|
| `en7581_qdma_init()` | QDMA0 only: dummy NAPI netdev, 4 IRQ banks, all 32 RX rings, 4 TX rings, 2 TX completion queues, LMGR hardware-forward queues, QOS/TRTCM and QDMA globals.  Does not enable DMA/NAPI. |
| `en7581_qdma_start()` | master `ndo_open`: post RX buffers, enable the 34 NAPI instances, arm the upstream RX/TX mask set on all 4 banks, start RX+TX DMA. |
| `en7581_qdma_stop()` | master `ndo_stop`: mask every source, disable NAPI, stop both DMA engines and wait for idle, release all in-flight RX/TX buffers; ring bases stay programmed for the next start. |
| `en7581_qdma_cleanup()` | remove/init-error: stop + `netif_napi_del` for all NAPI, drain rings, free the dummy netdev, clear the QDMA state. |

Substrate added for WP3 (also strong):

| Symbol | Purpose |
|---|---|
| `en7581_qdma_rx_refill(q, qid)` | allocate/map/post free RX descriptors, ring `RX_CPU_IDX` |
| `en7581_qdma_rx_unmap(q, qid, idx)` | `dma_sync`+`dma_unmap_single(FROM_DEVICE)`, return exact base, clear slot |
| `en7581_qdma_tx_release(q, qid, idx)` | unmap TX buffer, free exact skb_bin base, clear slot |
| `en7581_qdma_rx_drain()` / `_tx_drain()` | full teardown/recycle of one ring |
| `en7581_qdma_rx/tx_napi_poll()` | NAPI wrappers: call WP3 mover, `napi_complete`, IRQ re-arm, TX-queue ack |
| inline helpers | `en7581_qdma_tx_kick`/`_rx_kick`, `en7581_fp_buf_base`, ring free/full, qdma back-pointer lookup |

Explicitly **not** implemented (WP3/WP4/WP5):

- RX descriptor processing, port-tag byte write, `switch_rx_fast` /
  `fast_path_rx_noinvalidate_nostats` hand-up, RX drop accounting (WP3);
- TX descriptor construction from `fp_buf`, SP_TAG/FPORT encoding, padding,
  doorbell policy, `switch_tx()` accounting (WP3);
- `port_xmit_fast` per-CPU port latch (WP4 ops) and master queue selection;
- GDM netdevs, phylink/PHY, GSW/switch ops, stats (WP4/WP5);
- QDMA1 (PON) — WP8.

---

## 3. Hardware model as implemented

### 3.1 Rings (phase 1 = QDMA0, LAN)

| Object | Count | Sizing (frozen constants) | Notes |
|---|---:|---|---|
| RX rings | 32 | `EN7581_RX_DSCP_NUM(qid)` = 1024 (q0), 128 (q2/4/11/15), 32 (others) | all initialised, exactly like upstream `RX_DONE_INT_MASK` covers all 32 |
| TX rings | 4 | `EN7581_TX_DSCP_NUM` = 1024 each | CPU-affine master queues 0..3 (design open decision 6); `tx[4..31].ndesc = 0`, every walker skips them |
| TX completion queues | 2 | `EN7581_IRQ_QUEUE_LEN(0/1)` = 2048 / 1024 u32 entries | one NAPI each, `netif_napi_add_tx()` |
| IRQ banks | 4 | one `platform_get_irq(pdev, 0..3)` each | `IRQF_SHARED`, names `en7581_fp.<index>` |
| RX NAPI | 32 | one per ring, weight `NAPI_POLL_WEIGHT` | registered on the dummy netdev (`alloc_netdev_dummy(0)`, `threaded = true`) |

Ring base/size/threshold/DMA-index/scatter and TX blocking/drop programming
mirror `airoha_qdma_init_rx_queue()` / `airoha_qdma_init_tx_queue()` /
`airoha_qdma_tx_irq_init()` field for field.

One deliberate register difference: **RX scatter-gather is disabled on all
rings** (`RX_RING_SG_EN_MASK = 0`).  Upstream enables SG on its non-LRO
queues because page_pool hands out 2 KiB fragments; this backend's
skb_bin buffer always holds a whole frame, and the WP3 mover processes one
frame per descriptor (no `QDMA_DESC_MORE_MASK` aggregation in DESIGN 8.2).
With SG off an oversized frame is reported with `QDMA_DESC_DROP_MASK`
(overflow) instead of being silently split into descriptors the mover would
mistake for separate frames.  The usable frame length per RX slot is
`en7581_rx_map_len()`; with the foundation's default `l2mtu` 1600 it is
1664 bytes, with jumbo (`l2mtu` 9198) it is 9216 bytes.

### 3.2 RX buffer convention (the backend-side ownership fix)

For every descriptor slot:

1. `base = skb_bin_alloc_buffer(GFP_ATOMIC | __GFP_NOWARN)`.
2. Reject the buffer (free, stop filling) unless
   `((unsigned long)base & 0x7ff) == 0`.  Every kmalloc cache >= 2 KiB has a
   power-of-two object size and page-aligned slabs, so this holds in
   practice; the check turns a violated design assumption into a dropped
   slot instead of a later bad `kfree()`.
3. `map_len = min(ksize(base), skb_bin_state.max_len) - 0x40`, clamped to
   16 bits.  `skb_bin_state.max_len` is the size class recorded by the
   foundation's `skb_bin_request(dev->name, l2mtu + 0x52)`; `ksize()` is
   the hard allocation bound.  The design's "requested maximum" is thus
   read directly from the frozen exported state, not duplicated.
4. `dma_map_single(dev, base + 0x40, map_len, DMA_FROM_DEVICE)`; descriptor
   `ctrl.len = map_len`, `addr = dma`, `data = next index`, messages 0.
5. `rx->bufs[idx] = {base, dma, map_len}`.  The exact base is therefore
   always available to the backend.

`en7581_qdma_rx_unmap()` returns `base` to WP3 and clears the slot before
the frame leaves backend ownership.  WP3 then:
- GSW/GDM1: writes `sptag & 0x7` at `base + 0x3f`, sets
  `fp_buf_set(&fpb, base + 0x3f, len + 1)`, calls `switch_rx_fast()`;
- GDM4: `fp_buf_set(&fpb, base + 0x40, len)`, calls
  `fast_path_rx_noinvalidate_nostats()`;
- drop: `skb_bin_free_buffer(base)` exactly.
The port byte is inside the 0x40-byte headroom, so the 0x3f/0x40 convention
is preserved byte for byte.

### 3.3 TX exact-base bookkeeping

`struct en7581_tx_buf` (frozen, tagged [3]) carries both the exact tagged
`fp_buf` word and the allocation base.  WP3 stores the base with
`en7581_fp_buf_base(fpb)` (or the exact `skb_bin_alloc_buffer()` result for
its own slow-path copies) and the DMA address/length.  Completion calls
`en7581_qdma_tx_release(q, qid, idx)`, which unmaps `DMA_TO_DEVICE` and
frees `base`.  If a mover only stored the tagged word, the helper falls
back to `en7581_fp_buf_base(&b->fpb)`, which rounds the (possibly
interior, header-pulled) address down with the design's 0x7ff mask.  No
code path in this module frees an interior pointer.

`en7581_qdma_tx_drain()` uses the same release primitive, so stop/remove
never leak a forwarded frame.  It deliberately does not call `switch_tx()`:
the foundation master stop runs `switch_stop()` first, and
`switch_pre_start()` resets the per-port queue/`in_transmit` area on the
next start — the same teardown model the frozen core uses.

### 3.4 IRQ/NAPI plumbing

- Bank pin maps are the upstream masks: bank0 `0x839f`, bank1 `0xffe00000`,
  bank2 `0x20`, bank3 `0x40`.  Only 22 of the 32 rings have a bank pin;
  all 32 are still initialised and NAPI-registered (upstream behaviour).
- `en7581_qdma_irq_handler()` reads `REG_INT_STATUS(0..4)`, keeps only the
  bank's enabled bits, writes them back, disables the RX done/TX done
  sources it is about to service and schedules the owning NAPI, exactly
  like `airoha_irq_handler()`.
- The RX NAPI wrapper re-enables `BIT(qid % 16)` in `INT_ENABLE1/2` for
  every bank whose pin map contains the ring, only after
  `napi_complete()`.
- The TX NAPI wrapper calls the WP3 mover, writes `REG_IRQ_CLEAR_LEN` for
  the consumed count (0x80 chunks + remainder, upstream sequence) and
  re-enables `TX_DONE_INT_MASK(id)` on bank 0.
- `priv->started` gates the handler: before `start`/after `stop` the masks
  are all zero and the handler returns `IRQ_NONE`.  All masks are zeroed
  at init as well, so probe cannot schedule NAPI; the full upstream mask
  set is installed by `en7581_qdma_start()`.

### 3.5 QDMA globals / LMGR

`en7581_qdma_hw_init()` mirrors `airoha_qdma_hw_init()`: clear pending
interrupts, TX ring -> IRQ blocking map bit, the exact `GLOBAL_CFG` value
(DMA preference 3, CPU TXR RR, byte swap, multicast modify/enable,
IRQ0/IRQ1 enable, TX WB done, max issue 2), QOS/WRR/PSE/TRTCM/SLA init,
per-ring RX delay interrupt off, TX congestion drop bits and the per-channel
QOS counters.

`en7581_ring_init_hfwd()` mirrors `airoha_qdma_init_hfwd_queues()`: the
`qdma0-buf` reserved-memory window (32 MiB parsed by the foundation) is
used as the LMGR buffer base and the descriptor count is
`size / 2048 = 16384`; without a window it falls back to 2048 descriptors
(a 64 KiB coherent descriptor array plus a 4 MiB coherent buffer).
`LMGR_INIT_CFG` is started
and polled for 30 ms; failure is fatal to probe, as upstream.

---

## 4. WP3 contract (en7581_txrx.c)

The full prose contract is in `en7581_qdma.h`; this is the integration
summary.

### 4.1 Functions WP3 implements (strong; WP2 ships loud weak fallbacks)

```c
int en7581_qdma_rx_process(struct en7581_rx_ring *rx, int budget);
int en7581_qdma_tx_process(struct en7581_tx_irq *irq, int budget);
```

RX mover rules:
- Consume up to `budget` descriptors with `QDMA_DESC_DONE_MASK`.
- Remember `desc->ctrl/msg0/msg1` and
  `rx->bufs[rx->tail].map_len`; then
  `base = en7581_qdma_rx_unmap(q, qid, rx->tail)`, advance
  `rx->tail = (rx->tail + 1) % rx->ndesc`.
- Drop on `QDMA_DESC_DROP_MASK`, CRC/runt/long bits, `len == 0`,
  `len > map_len`, or unknown SPORT; free `base` exactly.
- GDM1/GSW hand-up as in 3.2; GDM4 hand-up with
  `dev_sw_netstats_rx_add()` + `fast_path_rx_noinvalidate_nostats()`.
- Always end with `en7581_qdma_rx_refill(q, qid)` (even when the budget was
  exhausted) so the producer index is republished.
- Return the number of descriptors consumed.

TX completion rules:
- `status = en7581_qdma_tx_irq_status(q, id)`;
  `head = FIELD_GET(IRQ_HEAD_IDX_MASK, status) % irq->size`;
  `queued = FIELD_GET(IRQ_ENTRY_LEN_MASK, status)`.
- Consume <= `budget` entries, skip `0xff` sentinels, mark consumed
  entries `0xff`; `qid = FIELD_GET(IRQ_RING_IDX_MASK, val)`,
  `idx = FIELD_GET(IRQ_DESC_IDX_MASK, val)`; only handle `idx < tx->ndesc`.
- Read `desc->ctrl`; honour `DONE`/`DROP`; call
  `en7581_qdma_tx_release(q, qid, idx)`; account one completion per
  queue and call `switch_tx(mac, qid, count)` once per run per queue
  (DESIGN 9.4).  Do not call `netdev_tx_completed_queue()` for switch.ko
  port devices.
- Return the number of entries consumed; the WP2 wrapper does the
  `REG_IRQ_CLEAR_LEN` ack and the interrupt re-arm.

### 4.2 Enqueue-side helpers WP3 consumes

- `tx = &q->tx[qid]`, qid 0..3; `tx->lock` (`spin_lock_bh`) protects
  head/tail/queued.
- `en7581_tx_ring_free(tx)` / `en7581_tx_ring_full(tx)`; the ring keeps
  one descriptor empty (`ndesc - 1` usable).
- Descriptor index = `tx->head`; after filling it,
  `tx->head = (tx->head + 1) % tx->ndesc`, `tx->queued++`, then
  `en7581_qdma_tx_kick(q, qid)` (writes `REG_TX_CPU_IDX = tx->head`).
  The design requires the kick **inside** `ndo_fast_path_xmit` for every
  forwarded frame (DESIGN 9.3); `en7581_tx_commit()` may be an idempotent
  no-op flush.
- `en7581_fp_buf_base(fpb)` is the exact-base helper for the tagged word.
- TX message encoding is frozen in `en7581_regs.h`:
  `CHAN=qid/8`, `QUEUE=qid%8`, `SP_TAG=(tpid<<8)|(1<<port)`,
  `FPORT=EN7581_PSE_PORT_GDM1`, `METER=0x7f`, `NBOQ=0`.

### 4.3 Struct members WP3 owns / reads

Frozen `en7581_fp.h`, tagged [3]: `en7581_tx_buf` (fpb, base, dma, len,
port, tpid), `en7581_tx_ring` (desc/desc_dma/bufs/ndesc/head/tail/queued/
lock), `en7581_rx_buf` (base/dma/map_len), `en7581_rx_ring`
(desc/desc_dma/bufs/ndesc/head/tail/napi/napi_added), `en7581_tx_irq`
(q/dma/size/napi/napi_added).  The module-private helpers to map a ring
pointer back to its QDMA block and qid are inline in `en7581_qdma.h`.

### 4.4 Lifecycle ordering WP3 can rely on

- `qdma_init` (probe): rings/bases programmed, no buffers posted, no
  NAPI enabled, masks zero.
- `qdma_start` (master open, after `skb_bin_request()`): all RX rings
  posted/refilled, NAPI enabled, masks armed, DMA started.
- `qdma_stop` (master stop, after `switch_stop()`): masks zero, NAPI
  disabled, DMA idle, the TX completion queues acknowledged back to empty
  and their software mirrors reset to `0xff`, every RX/TX buffer freed,
  descriptors and CPU/DMA indices reset to 0.  The next `qdma_start`
  re-posts and re-arms.
- `qdma_cleanup`: same plus NAPI deletion and dummy-netdev free.  All
  entry points are idempotent and safe after a partial init failure.

---

## 5. 6.18 substitutions and deliberate deviations

| Item | Upstream | This backend | Why |
|---|---|---|---|
| RX buffer source | page_pool 2 KiB fragments | `skb_bin_alloc_buffer()` + `dma_map_single` | mandatory frozen-layer ownership rule (DESIGN 1.3/8.1) |
| RX scatter-gather | enabled on non-LRO rings | disabled on every ring | one skb_bin buffer == one complete frame; WP3 does not aggregate `MORE` descriptors |
| NAPI/DMA enable point | probe (after `airoha_hw_init`) | `ndo_open` (`en7581_qdma_start`) | design defers the data path to switch0 up; masks stay zero until then |
| TX rings | 32 x 1024 | 4 x 1024 | design queue map has 4 CPU-affine master queues; array stays 32-sized |
| LRO | queues 24..31 with 16 KiB pages | none; every ring is a plain 2 KiB-class skb_bin ring | no LRO in phase 1 (WP3 does not build LRO skbs) |
| PPE/NPU/hardware forwarding | fully initialised | LMGR queues initialised, PPE/NPU absent | standalone backend never enables PPE (DESIGN 6.6) |
| QDMA1 | initialised with qdma0 | left un-programmed | PON is WP8; the foundation calls `qdma_init` once |
| Dummy NAPI netdev | `eth->napi_dev` field | `fp->napi_node` slot, stored through an explicit cast | the frozen slot is typed `struct device_node *` but documented as the WP2 dummy netdev; it is never dereferenced as a node |
| DMA mask | driver sets 32-bit | foundation `probe` sets 32-bit | unchanged contract (en7581_main.c) |
| IRQ request | `platform_get_irq(pdev, 4*id+i)` | indices 0..3 for QDMA0 | same order/DT layout |
| Interrupt enable timing | in `airoha_qdma_hw_init` | values identical, written by `qdma_start` | see enable-point row |

No kernel-tree file, frozen module, Makefile/Kconfig or build script was
edited.  No `airoha_eth` helper is linked or patched.

---

## 6. Build evidence (throwaway copy, 2026-11-27)

Environment:

```
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export PATH=$T/bin:$PATH STAGING_DIR=$T
make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- W=1 \
     KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers \
                          $W/phy_helper/Module.symvers \
                          $W/packet_hook/Module.symvers" \
     M=/tmp/en7581_wp2 modules
```

Throwaway Makefile object append:

```
en7581_abi_check.o en7581_wip_stubs.o en7581_qdma.o en7581_ring.o
```

Result (`/tmp/wp2_build_final_clean.log`, fully clean rebuild after all edits):

- **rc=0**, `en7581_fp.ko` (524,800 bytes).
- Nine object builds; **zero compiler warnings**.
- One modpost line: the known tree-wide `CONFIG_MODULE_STRIPPED=y`
  `missing MODULE_DESCRIPTION()` artefact (same as the WP0+WP1 baseline;
  the source carries `MODULE_DESCRIPTION`).
- `nm`: `T en7581_qdma_{init,cleanup,start,stop}` (weak stubs overridden),
  `T` for every `en7581_ring_*` / `en7581_qdma_*` helper,
  `W en7581_qdma_{rx,tx}_process` (WP3 fallbacks), and only the expected
  WP3/WP4/WP5 `W` entries from `en7581_wip_stubs.c`.
- Undefined symbols: 103, **all resolved** by modpost against the three
  provider symvers sets and `vmlinux`; no `en7581_*` symbol is undefined.
  Breakdown: 26 are exports of `switch`/`phy_helper`/`packet_hook`
  (`Module.symvers` of each), 77 are `vmlinux` exports, **0 unaccounted**.
  The WP2 additions to the import set are `skb_bin_state`,
  `skb_bin_alloc_buffer`, `skb_bin_free_buffer` (packet_hook, already a
  module dependency) plus in-kernel DMA/NAPI helpers.
- Integration-provider check: a second copy with a strong
  `en7581_qdma_{rx,tx}_process` stub object links rc=0 and `nm` shows both
  as `T` — the WP3 strong definitions silently override WP2's weak
  fallbacks, as intended.
- `checkpatch.pl --file`: 0 errors; only the "filename in the file"
  warning that every foundation file also triggers.
- Bonuses: a snapshot combining the foundation + WP2 + the concurrently
  landed WP4 objects (`en7581_gsw.o en7581_switch_ops.o`, 2026-11-27
  23:27) also builds **rc=0** with only the same modpost warning, and no
  symbol overlap exists between the two work packages (WP4 sources do not
  reference any WP2 symbol).  The WP2-only strong/weak map is unchanged in
  that build.
- The temporary strong-WP3 integration copy is
  `/tmp/en7581_wp2_wp3` (outside the module directory, throwaway only).

---

## 7. Register/bring-up checklist for the board

1. Probe: read back `REG_QDMA_GLOBAL_CFG` (expected value written in
   `en7581_qdma_hw_init()`), all four `REG_INT_ENABLE(bank, idx)` = 0,
   `REG_RX_RING_BASE(qid)` / `REG_TX_RING_BASE(0..3)` non-zero and
   32-bit, `REG_LMGR_INIT_CFG.START` self-cleared.
2. Open: `REG_QDMA_GLOBAL_CFG` has TX_DMA_EN|RX_DMA_EN set and the 4 bank
   `INT_ENABLE` registers carry the upstream mask set; pending status
   cleared.
3. Loopback (optional, before connecting the GSW): set
   `GLOBAL_CFG_QDMA_LOOPBACK_MASK` and `GLOBAL_CFG_LPBK_RXQ_SEL_MASK`
   (bits 16 and 13:8) to loop TX ring 0 into an otherwise idle RX ring,
   post one descriptor through the WP3 TX builder and verify the RX
   completion path and base bookkeeping.  Clear the loopback bits again
   before enabling the real data path.
4. Confirm the FE routes GDM1/GDM4 to `FE_PSE_PORT_CDM1` (WP5) — WP2
   initialises every RX ring but does not select one.
5. kmemleak/KASAN: unload/reload and ifdown/ifup must show no RX/TX buffer
   leaks; `skb_bin_free_buffer` must only ever see 0x800-aligned bases.

---

## 8. Integration instructions

1. **Module Makefile** (one line; not edited by WP2):

   ```
   en7581_fp-y := en7581_main.o en7581_dts.o en7581_hw.o \
                  en7581_abi_check.o en7581_wip_stubs.o \
                  en7581_qdma.o en7581_ring.o
   ```

   Add WP3 (`en7581_txrx.o en7581_stats.o`) next; WP3's strong
   `en7581_qdma_{rx,tx}_process` definitions replace the WP2 weak
   fallbacks automatically.  Keep `en7581_wip_stubs.o` until WP3/WP4/WP5
   all land; the four WP2 entries in it are already dead (strong wins)
   and can be deleted in the cleanup pass, together with the two WP2
   weak hooks in `en7581_qdma.c` once WP3 is proven.
2. **Kbuild flags**: none beyond the foundation's
   `-I$(src) -I$(src)/../switch -I$(src)/../include`; `en7581_qdma.h`
   lives in `$(src)`.
3. **Symvers**: unchanged three-provider set
   (`switch`, `phy_helper`, `packet_hook`); `skb_bin_state`,
   `skb_bin_alloc_buffer` and `skb_bin_free_buffer` are packet_hook GPL
   exports already in the dependency.
4. **Load order**: `packet_hook -> switch -> phy_helper -> en7581_fp`.
5. **Open ordering**: `skb_bin_request(dev->name, l2mtu + 0x52)` must run
   before `en7581_qdma_start()` (the foundation master open already does
   this); otherwise the default 0x76e bin class gives 1454-byte slots.
6. **WP8**: `en7581_qdma_init/start/stop` are written for QDMA0 only.
   Adding QDMA1 means looping the same helpers over `fp->qdma[1]`
   (irq indices 4..7, `EN7581_RX_DSCP_NUM` table identical, 1 KiB LMGR
   payload) and extending the private state to per-QDMA.
7. **Do not** add `en7581_qdma.c`'s weak hooks to `en7581_wip_stubs.c`;
   they are intentionally local so `nm` distinguishes WP2-first
   (W) from WP3-integrated (T).

---

## 9. Open questions / risks

1. **Frozen `skb_bin_free_buffer` is plain `kfree()`, mask is 0.**
   DESIGN 1.3/8.3 describe a 0x7ff address mask in the frozen free path;
   the actual `packet_hook/skb_bin.c` does `kfree(addr)` and sets
   `skb_bin_state.mask = 0`.  The backend guarantees 0x800-aligned
   allocations and base-exact frees in its own paths, and recovers TX
   bases with the design's mask.  But any buffer that packet_hook itself
   frees from an interior address (`fp_buf_to_skb()` on local delivery,
   `fast_path_tx_regular()`) would not be base-exact.  That is a frozen
   layer issue the backend cannot fix without violating the no-edit
   rule; raise it before shipping locally-delivered fast-path traffic.
2. **MTU growth after open.**  RX slot capacity is fixed when the ring is
   filled from `skb_bin_state.max_len` (which only grows via
   `skb_bin_request`).  If `ndo_change_l2mtu` raises the MTU while the
   master is up, existing slots stay small and oversized frames are
   dropped (SG is off).  Needed: re-request the bin class and
   drain/refill all RX rings on l2mtu growth (WP5/master ndo or a WP2
   helper extension).
3. **LMGR init is fatal.**  Probe fails if `LMGR_INIT_CFG.START` does not
   self-clear within 30 ms.  This mirrors upstream and depends on the
   `qdma0-buf` reserved-memory window or the 4 MiB coherent fallback.
   Confirm on the real board before WP6 locks the DTS.
4. **4 TX rings vs upstream 32.**  WP3 must never touch `tx[4..31]`
   (`ndesc == 0`).  If forwarding throughput later needs more queues,
   raise `EN7581_ACTIVE_TX_RINGS` and the queue map together.
5. **SG off / max frame per slot.**  A frame larger than `map_len` is
   reported as an RX overflow (`QDMA_DESC_DROP_MASK`), not scattered.
   WP3 must check DROP before touching the buffer.
6. **IRQ pin-map hypothesis.**  The 0x839f/0xffe00000/0x20/0x40 maps and
   the `4*id+i` interrupt order come from upstream; only hardware
   validation can confirm the board's routing.
7. **`fp->napi_node` type.**  The frozen field is `struct device_node *`
   although its comment says "dummy napi netdev"; WP2 stores the
   `net_device *` through an opaque cast and never treats it as a node.
   A future header cleanup should widen the type.
8. **TX drain vs switch_tx.**  Stop-time release of in-flight frames does
   not call `switch_tx()`; this relies on `switch_pre_start()` resetting
   the port queue area on the next start.  If the frozen core ever keeps
   `in_transmit` across start, WP2's drain must pop the corresponding
   queue entries instead.
9. **No per-reason drop counters.**  Buffer allocation/map failures only
   emit `dev_warn_once`.  WP3's stats file should add the per-reason
   counters required by DESIGN risk 2; the QDMA substrate has no stats
   surface of its own in the frozen ABI.
10. **RX DMA is enabled before `switch_start()`.**  The foundation open
    order is `skb_bin_request -> qdma_start -> dp_open -> switch_start`.
    Residual/pending FE frames can therefore reach the WP3 mover and
    `switch_rx_fast()` in the short window before the switch core has run
    `type->reset`/port enable.  If this proves harmful on hardware, split
    the DMA-enable part of `en7581_qdma_start()` into a post-`switch_start`
    step (foundation contract change, not a WP2-local fix).
11. **ifdown/ifup hardware state.**  `qdma_stop` resets RX/TX CPU and DMA
    indices to zero, acknowledges the hardware TX completion queues back
    to empty and re-arms their software mirrors, then reuses the rings on
    the next start (the upstream unload cleanup plus the extra queue reset
    needed by an interface cycle).  The QDMA block itself is not soft-reset
    on an interface cycle; validate a repeated open/stop/open sequence on
    the board.
12. **TX completion entry `0xff` ambiguity (inherited from upstream).**
    `airoha_qdma_tx_napi_poll()` treats an IRQ-queue value of `0xff` as
    "empty", but a valid completion for TX ring 0 / descriptor 255 encodes
    to exactly `0x000000ff`.  WP3 should prefer the queue length reported
    in `REG_IRQ_STATUS` and only use `0xff` as a secondary guard; watch for
    a stuck ring-0 completion at index 255 on hardware.
13. **Loopback validation** is still required on hardware; the build
    server cannot exercise DMA.
