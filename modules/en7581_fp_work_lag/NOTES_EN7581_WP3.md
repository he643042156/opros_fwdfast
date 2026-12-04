# en7581_fp WP3 notes - packet movers, doorbell policy and statistics

Status: **WP3 implementation complete (2026-11-27).**  The four movers plus
the stats updater are strong `T` symbols; the pre-WP5 capstone build
(foundation + WP2 + WP3 + WP4) is rc=0 with only the six WP5 weak stubs
remaining.  One frozen-layer defect found by the mandatory RX
buffer-ownership trace is escalated: the frozen `skb_bin_free_buffer()` is a
plain `kfree()` and cannot recover the allocation base of any RX buffer that
packet_hook itself releases (section 3.5).

Authoritative design: `../airoha_binding/DESIGN_EN7581_BACKEND.md`
(sections 8, 9, 12 WP3, 15 risks 2/3/4).
WP2 contract: `NOTES_EN7581_WP2.md` section 4 and `en7581_qdma.h`.
WP4 interface: `NOTES_EN7581_WP4.md` section 5.4 (TX tag latch) and 7.4
(slow-path buffer consumption).
Foundation contract: `NOTES_EN7581_FOUNDATION.md`.
Upstream reference (register-level only, never linked):
`ros-kernel/linux-6.18.60/drivers/net/ethernet/airoha/airoha_eth.c`.

---

## 1. Files and line counts

| File | LOC | Purpose |
|---|---:|---|
| `en7581_txrx.h` | 109 | WP3-private per-CPU counter block, drop reasons, unaccounted-port marker, commit-purge prototype |
| `en7581_txrx.c` | 722 | RX/TX completion walkers, TX descriptor builder, slow skb copy path, immediate doorbell, commit-list append/purge, idempotent commit |
| `en7581_stats.c` | 132 | per-CPU counter definition, snapshot aggregation, throttled `en7581_stats_update()` |
| **total** | **963** | design estimate 1,200 LOC |

Only these three files and this note are new.  No frozen module, kernel-tree
file, Makefile or build script was edited.  The module `Makefile` deliberately
still lists only the foundation objects; the object append is an integration
step (section 8).

---

## 2. Coverage

Strong replacements for the weak stubs (all verified `T` in the capstone
`.ko`):

| Symbol | Behaviour |
|---|---|
| `en7581_qdma_rx_process()` | Consumes up to `budget` completed RX descriptors, decodes DONE/DROP/CRC/runt/long/MORE, clamps the length to the mapped capacity, decodes SPORT (GDM1/GSW, GDM4, everything else drops), writes the GSW port byte at `base+0x3f` or hands `base+0x40` to packet_hook, frees drops at the exact base, always refills and republishes `RX_CPU_IDX`. |
| `en7581_qdma_tx_process()` | Reads `REG_IRQ_STATUS` once, walks `min(queue length, budget)` entries, marks each `0xff`, releases the slot only when its descriptor reports DONE/DROP, decrements `tx->queued`, and calls `switch_tx()` once per TX queue for frames that were switch-port accounted.  Never writes `REG_IRQ_CLEAR_LEN` or the interrupt masks (WP2 wrapper owns both). |
| `en7581_tx_skb()` | Master/management slow path: `skb_copy_bits` into a fresh `skb_bin` buffer at `+0x40`, pad to `ETH_ZLEN`, management flood tag `BIT(2)|BIT(3)|BIT(4)`, enqueue, consume the skb on every path. |
| `en7581_tx_fast()` | The `ndo_fast_path_xmit` body: descriptor built from the tagged `fp_buf`, `SP_TAG = en7581_gsw_tx_tag_value()` (WP4 latch), buffer mapped, doorbell rung immediately, device appended to the frozen per-CPU commit list. |
| `en7581_tx_commit()` | Idempotent no-op (`return 0`); frames are already on the ring. |
| `en7581_stats_update()` | 90-jiffy throttled aggregation of the per-CPU/per-ring counters plus `en7581_update_fp_stats()`, which folds packet_hook's per-CPU `fp_dev` counters and refreshes `dev->fp.xmit`. |

Additional strong helpers added beyond the stub list:

| Symbol | Purpose |
|---|---|
| `en7581_stats_snapshot()` | Sum every online CPU's `en7581_txrx_stats` block. |
| `en7581_tx_commit_purge()` | Remove the backend master from every CPU's frozen `per_cpu_fp_state.xmit_switched[]` list.  WP5 must call it from `en7581_dp_stop()` with the data path stopped (section 8). |

Explicitly **not** implemented (WP5/WP8):

- GDM4/eth1 netdev and its own `ndo_fast_path_xmit`/`ndo_start_xmit`; the
  GDM4 RX hand-up here only requires `fp->eth_gdm[GDM4_IDX-1]` to be created.
- PHY/phylink, master open/stop, port pcpu stats.
- QDMA1/PON (WP8).

---

## 3. RX buffer ownership - the mandatory free-call-site trace

### 3.1 What the frozen free actually does

`packet_hook/skb_bin.c:47-51`:

```c
void skb_bin_free_buffer(void *addr)
{
	kfree(addr);
}
```

`skb_bin_init()` (`skb_bin.c:70-76`) sets `skb_bin_state.mask = 0`.  The
built `packet_hook.ko` matches the source: `objdump -d` of
`skb_bin_free_buffer` at `0x2104` is `bl kfree` with no mask arithmetic.
DESIGN 1.3/8.3 assumed `kfree(addr & ~skb_bin_state.mask)` with mask
`0x7ff`; that masking is **not present** in the frozen reconstruction.

Consequence: any path that frees the *current* `fp_buf` address is
base-exact only if that address happens to be an allocation base.  Our RX
convention makes it interior by construction (`base+0x40` at the very
least), so the trace below records the exact pointer each site passes.

### 3.2 Call-site table

Pointer column: "current" = `fp_buf_addr(fpb)` at the time of the free,
i.e. the descriptor address after every handler `fpb_pull()` and after the
`switch_rx_fast()` port-tag pull.  For our hand-ups that is
`base + 0x40 + N`, N >= 0.  "fresh base" = a buffer created inside the site
with `skb_bin_alloc_buffer()`/`skb_to_fp_buf()`, whose address is the exact
allocation base.

| # | Frozen site | Pointer freed | Reachable from EN7581 RX hand-up? | Base-exact? |
|---|---|---|---|---|
| 1 | `packet_hook/skb_bin.c:94` (`fp_buf_to_skb`, skb alloc failure) | current | yes: every `fp_buf_to_skb` caller below | no, interior |
| 2 | `packet_hook/skb_bin.c:99` (`fp_buf_to_skb`, success) | current | yes | no, interior |
| 3 | `packet_hook/fastpath.c:180` (`fast_path_tx_regular`) -> site 2 | current | yes: egress device has no `ndo_fast_path_xmit` | no |
| 4 | `packet_hook/fastpath.c:198` (`fast_path_tx_slow`) -> site 2 | current | yes: bridge2 slow path, vlan/pppoe/mpls slow fallbacks | no |
| 5 | `packet_hook/fastpath.c:252` (`fast_path_tx`, egress queue stopped) | current | yes: hot congestion path (switch port in-flight budget reached) | no |
| 6 | `packet_hook/fastpath.c:357` -> `fp_rx_slow_handler` (`main.c:456-460`, prio 23) -> site 2 | current | yes: **every unclaimed frame** (local delivery, ARP, management) | no |
| 7 | `switch/switch_port.c:318` (`switch_rx_fast` fallback: unknown port, no port netdev, port down) | current, after `rx_fast` pull | yes: GDM1 frame on a disabled/unknown front-panel port | no |
| 8 | `packet_hook/rps.c:299` (`fp_rps_flush_target`, target ring full) | current | yes when RPS is enabled and the target ring overflows | no |
| 9 | `packet_hook/rps.c:513` (`fp_rps_free_leftovers`, ring) | current | teardown only, but of RX buffers | no |
| 10 | `packet_hook/rps.c:522` (`fp_rps_free_leftovers`, staging) | current | teardown only | no |
| 11 | `packet_hook/vlan.c:215` (`vlan_dev_fast_path_xmit`, tag push after a fresh allocation) | `src = fpb_data(fpb)` = current | yes: forwarding to a VLAN egress device | no |
| 12 | `pppoefp/pppoefp.c:200` (PPPoE egress, alloc failure) | current | yes: forwarding to a PPPoE session | no |
| 13 | `pppoefp/pppoefp.c:218` (PPPoE egress, success) | current | yes | no |
| 14 | `mpls_fp/mpls_fp.c:335` (MPLS PW egress, label push after a fresh allocation) | current | yes: forwarding to a pseudowire | no |
| 15 | `dot1x/dot1x.c:128` (priority-20 handler drops EAPOL) | current | yes when 802.1X filtering is active | no |
| 16 | `romon/romon.c:264` (priority-6 handler consumes RoMON) | current | yes when RoMON is enabled | no |

Non-reachable or base-exact sites that the same trace found (kept for a
complete audit):

| Site | Pointer | Verdict |
|---|---|---|
| `switch/switch_port.c:964/968` (copy path for `type->overhead != 0`) | `old = fp_buf_addr(fpb)` | not reachable: EN7581 sets `overhead = 0` (`en7581_switch_ops.c:221`) |
| `switch/switch_port.c:976` (`!type->port_xmit_fast` fallback) | current | not reachable: WP4 installs `port_xmit_fast` |
| `packet_hook/tunnel.c:381/451` | fresh base from `skb_to_fp_buf` | base-exact, raw ipproto skb path, not an RX `fp_buf` |
| `packet_hook/skb_bin.c:118` (`skb_to_fp_buf` copy failure) | fresh base | base-exact |
| `packet_hook/main.c:422/436` (`custom_packet_hook_rx`, `netif_receive_try_fp`) | fresh base from `skb_to_fp_buf` | base-exact, skb entry |
| `l2tp/l2tp.c:2803/2813` | fresh `skb_bin_alloc_buffer()` | base-exact |
| `bridge2/fast_path.c:48/50/163` | no direct free; forwards via `fast_path_tx()` (site 5/3), recurses into `fast_path_rx_noinvalidate()` (site 6) | inherits the interior free |
| `packet_hook/fasttrack.c`, `fasttrack6.c`, `sniffer.c`, `bond.c`, `gre.c`, `handler.c` | no `skb_bin_free_buffer` | read-only/return-device handlers |
| `alder_eth/alder_edma_txrx.c:772` and completion | interior `fp_buf` address | not reachable from this board's RX (alder is not built), same convention, same frozen exposure |

**Verdict: 16 reachable frozen call sites; 0 of them are base-exact for a
frame that entered through an EN7581 RX ring.**  Every one frees the current
`fp_buf` address; none has access to the allocation base WP2 stored.

### 3.3 Why no backend-side convention can make them base-exact

Three independent reasons, each sufficient:

1. **The GSW tag contract forces a pull.**  `en7581_gsw_rx_fast()`
   (`en7581_gsw.c:1616-1625`, WP4) reads the port byte at
   `fp_buf_addr(fpb)` and calls `fpb_pull(fpb, 1)`.  switch.ko calls it on
   every GDM1 frame (`switch_port.c:300`).  The minimum address delivered to
   packet_hook is therefore `hand-up + 1`.  Making that equal the allocation
   base requires the tag byte to live one byte *before* the allocation,
   which would be heap corruption.
2. **Handlers pull further.**  The VLAN RX handler pulls 4 bytes
   (`vlan.c:291`), PPPoE re-points into the buffer, MPLS and tunnels move
   the payload; each pull moves the address packet_hook later frees further
   from any base.
3. **The free reads the address field, not a side table.**  `struct fp_buf`
   is a single 64-bit word (`include/fwdfast.h`, `kernel/ros_fastpath.h`);
   there is no second "buffer base" field a driver could populate.  The
   frozen free sites pass `fp_buf_addr(fpb)` / `fpb_data(fpb)` with no
   companion pointer.

Alternatives considered and rejected:

- Hand GDM4 frames at `base` instead of `base+0x40` (requires WP2 to DMA at
  `base`, outside this WP, and still fails once the VLAN handler pulls);
- Allocate a 1-byte guard before every buffer so `base-1` is writable
  (kmalloc adjacency cannot be guaranteed; the allocator's base would no
  longer be the kfree target);
- Register a private fast-path handler at a free priority to intercept
  before the slow handler (site 6) and free the base ourselves: does not
  cover site 5 (`fast_path_tx` congestion), sites 11-14 (egress handlers)
  or site 7, changes the frozen handler chain semantics, and is outside the
  WP3 boundary;
- Set `skb_bin_state.mask = 0x7ff`: the frozen free never reads it.

### 3.4 Backend-side convention chosen

The movers keep the design offsets because they are the only convention
that matches the frozen switch/packet_hook data path:

- GDM1/GSW: `*(u8 *)(base + 0x3f) = sptag & 0x7`;
  `fp_buf_set(&fpb, base + 0x3f, len + 1)`; `switch_rx_fast(mac, &fpb)`.
  `rx_fast` pulls back to `base+0x40` and returns the port id.
- GDM4: `fp_buf_set(&fpb, base + 0x40, len)`;
  `dev_sw_netstats_rx_add(eth1, len)`;
  `fast_path_rx_noinvalidate_nostats(eth1, &fpb)`.
- Every backend-owned release uses the exact base: RX drops call
  `skb_bin_free_buffer(base)` with WP2's stored base; TX completion calls
  `en7581_qdma_tx_release()`, which frees `b->base` recorded by the mover.
  No backend code path ever frees an interior pointer.
- TX frames arrive as `fp_buf` words whose address may be interior
  (`base+0x40` from RX, `base+0x44` after a VLAN pull, `base` from
  `skb_to_fp_buf`).  The mover stores `en7581_fp_buf_base(fpb)` = address
  rounded down with WP2's 0x7ff mask.  This is exact for every skb_bin
  allocation because WP2 refuses non-0x800-aligned RX buffers
  (`en7581_ring.c:207-213`) and every `kmalloc` size class >= 2 KiB is
  power-of-two aligned.

With a corrected frozen free (`addr & ~0x7ff`), all 16 sites become
base-exact for any realistic pull depth (< 0x800), so the convention is
forward-compatible with the design's original masking assumption.

### 3.5 Escalation E1 - frozen-layer defect

**Defect:** `packet_hook/skb_bin.c:47-51` frees the raw pointer with
`kfree()` while DESIGN 1.3/8.3 and the backend's RX convention depend on a
`0x7ff` address mask.  This is not a backend-fixable difference; it is a
mismatch between the frozen reconstruction and its own design contract.

**Impact:** every RX frame that packet_hook releases itself (16 sites in
3.2) calls `kfree()` on `base+0x40+N`.  SLUB treats the interior pointer as
an object: it decrements the slab's inuse count and inserts the unaligned
address into the freelist.  On a multi-object slab the next allocation from
that cache can return `base+0x40`, overlapping a live neighbour object; on
a single-object slab the page can be freed while the real object is still
recorded as allocated.  The observable failure is slab corruption under
memory pressure, not an immediate panic.  Forwarded traffic that is claimed
by FastTrack/bridge2 may avoid the slow-handler free (site 6) but still
hits site 5 whenever a port queue is stopped, and hits sites 11-14 on VLAN,
PPPoE and MPLS egress.

**Proposed fix (NOT applied - frozen module):** make the frozen free honour
the vendor mask, which is a one-function change in `packet_hook/skb_bin.c`:

```c
void skb_bin_free_buffer(void *addr)
{
	kfree((void *)((unsigned long)addr & ~(unsigned long)skb_bin_state.mask));
}
```

and initialise `skb_bin_state.mask = 0x7ff` in `skb_bin_init()` (and keep
it across `skb_bin_request()`).  This restores DESIGN 8.3 exactly; WP2's
0x800 alignment guarantee makes it safe for every buffer this backend hands
out, and for packet_hook's own `skb_to_fp_buf` allocations.  **User
authorisation is required because packet_hook is frozen.**

**If the freeze cannot be lifted:** do not ship local-delivery or
VLAN/PPPoE/MPLS egress traffic on this backend until the allocator damage is
understood; forwarded-only traffic still exercises site 5 under congestion.
This is a go/no-go item for board bring-up, not a WP3 code issue.

### 3.6 Secondary frozen observations

- The reference driver (`airoha_eth.c:976-1140`) walks RX descriptors by the
  DONE bit alone although its 32-slot rings are smaller than the NAPI budget
  (64).  Once the posted descriptors are exhausted, the next free slot still
  holds a stale DONE control word, so the reference can consume a slot it no
  longer owns.  The WP3 mover closes this with a `rx->bufs[slot].base` guard
  (no buffer means the slot is not hardware-owned) before the DONE test.
- `switch/switch_port.c:964/968` and `:976` are dormant for this chip
  (`overhead == 0`, `port_xmit_fast` installed).  If WP4 ever changes either
  field, those sites become additional interior frees.
- `packet_hook/rps.c:299` frees a *staged* `fp_buf` word captured after the
  GSW pull; the same interior-free defect applies even on a CPU that never
  ran the slow handler.
- `alder_eth` uses the identical convention and has the same exposure; it is
  not built on this board but is evidence that the mask is a tree-wide
  contract, not an EN7581 quirk.

---

## 4. Movers

### 4.1 RX (`en7581_qdma_rx_process`)

Per descriptor, in order:

1. Free-slot guard (section 3.6), then read `ctrl` and test
   `QDMA_DESC_DONE_MASK`; `dma_rmb()`; read `msg0`/`msg1` and
   `rx->bufs[slot].map_len`.
2. `base = en7581_qdma_rx_unmap(q, qid, slot)` (WP2 syncs and unmaps
   `DMA_FROM_DEVICE`, returns the exact base, clears the slot);
   `rx->tail = (slot + 1) & (ndesc - 1)`; `done++`.
3. Drop, freeing `base` exactly and counting one reason:
   - `QDMA_DESC_DROP_MASK` -> `DESC_OVERFLOW` (the SG-off oversized-frame
     signal, WP2 risk 3);
   - `RXMSG_CRC_ERR`, `RXMSG_RUNT`, `RXMSG_LONG`;
   - `QDMA_DESC_MORE_MASK` (aggregation must not happen with SG off);
   - `len == 0`, `len > capacity`, or `len >= 0xffff` (cannot be carried
     as `len+1`);
   - unknown SPORT: GDM2/PON `0x02..0x04`, GDM3/PCIe `0x16/0x17`, reserved;
   - missing `mac` (GDM1) or missing `eth_gdm[3]` (GDM4).
4. GDM1 (`SPORT 0x10..0x14`): tag byte at `base+0x3f`,
   `fp_buf_set(base+0x3f, len+1)`, `switch_rx_fast(mac, &fpb)`.
5. GDM4 (`SPORT 0x18` eth, `0x19` usb): `fp_buf_set(base+0x40, len)`,
   `dev_sw_netstats_rx_add(eth1, len)`,
   `fast_path_rx_noinvalidate_nostats(eth1, &fpb)`.
6. Always `en7581_qdma_rx_refill(q, qid)` before returning, so the
   producer index is republished even when the budget was exhausted.

The ring is owned by its NAPI context; no lock is taken.  The function
returns the number of descriptors consumed (including drops), which the WP2
wrapper uses only for the NAPI budget.

### 4.2 TX completion (`en7581_qdma_tx_process`)

1. Read `REG_IRQ_STATUS` once: `head = FIELD_GET(IRQ_HEAD_IDX_MASK) %
   irq->size`, `queued = FIELD_GET(IRQ_ENTRY_LEN_MASK)` clamped to
   `irq->size`.
2. Walk exactly `min(queued, budget)` entries.  The reported queue length is
   authoritative, so a valid completion encoded `0x000000ff` (TX ring 0 /
   descriptor 255) is processed, not mistaken for the `0xff` sentinel
   (WP2 risk 12).  Entries outside the length are never read.
3. For each entry: decode `qid` (5 bits) and `idx` (16 bits); reject
   out-of-range rings/slots; take `tx->lock`; skip if `tx->queued == 0`;
   read `desc->ctrl` and require DONE or DROP; skip entirely empty slots;
   remember `b->port`; call `en7581_qdma_tx_release()` (unmap + exact-base
   free + slot clear); advance `tx->tail`, decrement `tx->queued`.
4. Count `tx_completed[qid]` (and `tx_hw_drops[qid]` for DROP).  For frames
   whose slot `b->port != 0xff`, increment a per-queue count and call
   `switch_tx(mac, qid, count)` once per run per queue after the walk.
   `netdev_tx_completed_queue()` is deliberately not used: switch.ko port
   devices are `IFF_NO_QUEUE` and use their own accounting (DESIGN 9.4).
5. Return the number of entries consumed; the WP2 wrapper acknowledges
   `REG_IRQ_CLEAR_LEN` and re-arms the interrupt.

Queue selection is `smp_processor_id() & 3` (one CPU-affine ring per master
queue).  On the four-core EN7581 this equals the CPU index switch.ko uses
for `switch_port_ring_push()`; `switch_tx()` must use the same index.  On a
kernel/VM with more than four CPUs the two indices diverge and port
accounting would need a wider queue map (open question 4).

### 4.3 Switch-accounted vs backend-only frames

`struct en7581_tx_buf` is frozen and has no accounting flag, so WP3 uses
`port = 0xff` (`EN7581_TX_PORT_UNACCOUNTED`) for frames that did not pass
through switch.ko's port transmit path.  This is a documented private
extension of the tagged `port` field (valid GSW ids are 0..7):

- `en7581_tx_fast()` from `switch_port_xmit()`/`switch_port_xmit_fast()`:
  WP4's latch is set, `port` is 0..7, completion calls `switch_tx()`.
- `en7581_tx_skb()`: master/management path, no switch ring push, `port` is
  0xff, completion does not call `switch_tx()` (otherwise it would consume
  a port ring slot that was never produced).
- `en7581_tx_fast()` with a zero latch (never latched on this CPU): falls
  back to the management flood tag and marks the slot unaccounted.

WP5 must not reuse the two movers for a GDM4/eth1 egress path: both encode
`FPORT = FE_PSE_PORT_GDM1` and the GSW SP_TAG.  A standalone GDM4 netdev
needs its own descriptor builder with `FPORT = EN7581_PSE_PORT_GDM4` and no
SP_TAG (DESIGN 6.5).

---

## 5. Immediate doorbell and the frozen commit contract

- The doorbell (`REG_TX_CPU_IDX = tx->head`) is rung **inside**
  `en7581_tx_enqueue()`, with `tx->lock` held, immediately after every
  descriptor is published.  The frozen packet_hook drains
  `per_cpu_fp_state.xmit_switched[]` only in `fast_path_start_xmit()` ->
  `fp_xmit_commit_flush()`; the forwarding path is
  `fast_path_tx()` -> `ndo_fast_path_xmit()` and never reaches that flush.
  A deferred kick would leave every forwarded frame untransmitted (DESIGN
  9.3 / risk 4).
- The kick is under the producer lock because a ring can be shared when
  `smp_processor_id() & 3` aliases (more CPUs than rings); an unlocked kick
  could publish an older head after a newer one.
- `en7581_tx_commit()` is an idempotent no-op (`return 0`): there is never a
  pending doorbell.  `en7581_tx_fast()` nevertheless appends the device to
  this CPU's frozen `xmit_switched[]` list (deduplicated, bounded at 16,
  IRQs disabled so the purge IPI cannot interrupt a half-finished append),
  honouring the documented `ndo_fast_path_xmit`/`ndo_xmit_commit` contract.
- Because the forwarding path never drains that list, the appended netdev
  pointers would outlive the device.  `en7581_tx_commit_purge()` removes
  the master from every CPU's list via `on_each_cpu()`; WP5 must call it
  from `en7581_dp_stop()` after `en7581_qdma_stop()` and before the netdev
  is unregistered/freed, with no transmit in flight.  If the integration
  wave prefers the DESIGN 9.3 stance (do not append at all), deleting the
  `en7581_tx_commit_append()` call is safe; commit stays a no-op either way.

---

## 6. Statistics

- `en7581_txrx_pcpu` (per CPU, defined in `en7581_stats.c` and declared in
  `en7581_txrx.h`) counts: RX packets/bytes, RX drops per reason (9
  reasons), TX packets/bytes (padded on-wire length), TX drops,
  ring-full/map-error/invalid-completion failures, per-queue completions
  and hardware drops.
- The movers update only the local CPU's block with bottom halves disabled;
  no atomics in the hot path.  arm64 64-bit loads make the process-context
  snapshot tear-free per field.
- `en7581_stats_update(mac)` (90-jiffy throttle through
  `en7581_fp.stats_stamp`, one updater at a time via a trylock):
  1. snapshots the per-CPU blocks into the module totals;
  2. calls the foundation's `en7581_update_fp_stats(mac)`, which runs
     `fast_path_update_stats()` for the master, every front-panel port and
     every backend GDM device.
- The master slow path additionally updates `dev->fp.stats`
  `sp_tx_packet/sp_tx_byte` on success and `tx_drop` on failure, because
  those are the fields `fast_path_get_stats64()`/ethtool publish; no
  per-ring counter is copied into `fp_dev` (that would double count frames
  packet_hook's handlers already account).
- `type->update_stats` currently points at WP4's
  `en7581_ops_update_stats()` -> `en7581_gsw_update_stats()`.  To make the
  QDMA snapshot and the packet_hook refresh run on the ethtool/stats path,
  the integration wave should call `en7581_stats_update(mac)` there as well
  (section 8.4).

---

## 7. 6.18 substitutions and deliberate deviations

| Item | Upstream / vendor | This backend | Why |
|---|---|---|---|
| RX buffer | page_pool frags; `napi_build_skb` | skb_bin kmalloc buffer, DMA map at `base+0x40`; hand-up as a raw `fp_buf` | frozen ownership contract (DESIGN 1.3/8.1) |
| RX aggregation | SG/LRO on some queues | SG off; one frame per descriptor; MORE drops | WP2 ring programming |
| RX descriptors | DONE-only walk | DONE plus `bufs[].base` ownership guard | stale-DONE free-slot hazard (3.6) |
| TX completion | skb + `netdev_tx_completed_queue()` + BQL | `fp_buf` + exact-base free + `switch_tx()` | switch.ko port devices are `IFF_NO_QUEUE` (DESIGN 9.4) |
| TX doorbell | deferred to `ndo_xmit_commit` flush | immediate kick under the producer lock; commit idempotent | frozen flush point (DESIGN 9.3) |
| TX padding | `skb_put_padto` before DMA | zero-fill in the skb_bin buffer in place | no skb in the fast path; bin has headroom |
| Cache maintenance | manual invalidate/clean | DMA API (`dma_map_single`, WP2 `dma_sync`/`unmap`) | 6.18 module-visible API |
| TX skb release | `dev_kfree_skb` | `dev_kfree_skb_any` | xmit/BH context |
| Queue selection | `smp_processor_id()` (switch.ko) | `smp_processor_id() & (ACTIVE_TX_RINGS-1)` | four CPU-affine rings (DESIGN open decision 6) |
| Commit-list purge | vendor bin drain | `on_each_cpu()` rewrite + IRQ-safe append | frozen list never drained on the forwarding path |

No kernel-tree file, frozen module, Makefile/Kconfig or build script was
edited.  No `airoha_eth` helper is linked or patched.

---

## 8. Integration instructions

1. **Module Makefile object append** (not edited by WP3):

   ```
   en7581_fp-y := en7581_main.o en7581_dts.o en7581_hw.o \
                  en7581_abi_check.o en7581_wip_stubs.o \
                  en7581_qdma.o en7581_ring.o \
                  en7581_txrx.o en7581_stats.o \
                  en7581_gsw.o en7581_switch_ops.o
   ```

   `en7581_txrx.o` references WP4's `en7581_gsw_tx_tag_value/port/tpid`
   (the latch API), so WP3 links only together with `en7581_gsw.o`.  The
   order in the list does not matter; keep WP2 before WP3 for readability.
2. **Stubs:** the four WP3 entries in `en7581_wip_stubs.c`
   (`en7581_tx_skb`, `en7581_tx_fast`, `en7581_tx_commit`,
   `en7581_stats_update`) are dead and can be deleted now.  Keep the WP5
   entries and the WP4 weak `switch_type` copy until WP5 lands; WP2's weak
   movers in `en7581_qdma.c` are also dead (strong WP3 wins) and can be
   removed with the WP2 cleanup.
3. **Hook up the stats refresh:** make
   `en7581_ops_update_stats()` (`en7581_switch_ops.c:211`) call
   `en7581_stats_update(mac);` next to `en7581_gsw_update_stats(mac);`, or
   replace the slot body with a combined helper.  Without this,
   `en7581_stats_update()` has no caller; packet_hook's own counters still
   work through `fast_path_get_stats64()`, but the throttled QDMA snapshot
   and the `dev->fp.xmit` refresh do not run from the ethtool path.
4. **WP5 teardown:** call `en7581_tx_commit_purge()` from
   `en7581_dp_stop()` after `en7581_qdma_stop()` and before the master is
   unregistered.  It sleeps (`on_each_cpu`); process context only.  If the
   integration wave drops the commit-list append instead (DESIGN 9.3's
   original stance), this call becomes unnecessary.
5. **WP5 eth1/GDM4:** do not route eth1 egress through `en7581_tx_fast()` or
   `en7581_tx_skb()`; both force `FPORT = GDM1`.  GDM4 needs its own
   descriptor builder (`FPORT = EN7581_PSE_PORT_GDM4`, no SP_TAG).
6. **Symvers:** unchanged three-provider set (`switch`, `phy_helper`,
   `packet_hook`); the new imports are all vmlinux or packet_hook exports
   (`skb_bin_*`, `per_cpu_fp_state`, `fast_path_rx_noinvalidate_nostats`) or
   switch exports (`switch_rx_fast`, `switch_tx`).
7. **Load order:** `packet_hook -> switch -> phy_helper -> en7581_fp`.
8. **Build command** (capstone arrangement):

   ```
   K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
   W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
   T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
   export PATH=$T/bin:$PATH STAGING_DIR=$T
   make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- W=1 \
        KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers \
                             $W/phy_helper/Module.symvers \
                             $W/packet_hook/Module.symvers" \
        M=<copy> modules
   ```

---

## 9. Build evidence (throwaway copy, 2026-11-27)

Environment as above; throwaway copy `/tmp/en7581_wp3` (foundation + WP2 +
WP3 + WP4 objects, `en7581_wip_stubs.o` kept for WP5).

Result:

- **rc=0**, `en7581_fp.ko` = 1,030,016 bytes, clean rebuild (11 objects) from
  the authoritative `en7581_fp/` files copied to `/tmp/en7581_wp3_final`.
- Zero compiler warnings with `W=1`.  One modpost line: the known
  tree-wide `CONFIG_MODULE_STRIPPED=y` `missing MODULE_DESCRIPTION()`
  artefact (the source carries `MODULE_DESCRIPTION`); identical to the
  WP2/WP4 baselines.
- `nm`: all WP3 movers and helpers are strong `T`:
  `en7581_qdma_rx_process`, `en7581_qdma_tx_process`, `en7581_tx_skb`,
  `en7581_tx_fast`, `en7581_tx_commit`, `en7581_stats_update`,
  `en7581_stats_snapshot`, `en7581_tx_commit_purge`.
- Remaining weak symbols are exactly the six WP5 stubs:
  `en7581_dp_{init,cleanup,open,stop}`, `en7581_phy_{init,cleanup}`.
  This is the pre-WP5 proof.
- Undefined symbols: 118, all resolved by modpost against the three
  provider symvers sets plus `vmlinux`; **0 `en7581_*` undefined** and
  **0 modpost "undefined!"** lines.
- WP3 object imports are exactly the expected sets:
  `en7581_txrx.o`: `en7581_fp`, `en7581_gsw_tx_tag_{value,port,tpid}`,
  `en7581_qdma_rx_{refill,unmap}`, `en7581_qdma_tx_release`,
  `en7581_txrx_pcpu`, `per_cpu_fp_state`, `skb_bin_{alloc_buffer,
  free_buffer,state}`, `switch_rx_fast`, `switch_tx`,
  `fast_path_rx_noinvalidate_nostats`, `skb_copy_bits`, `on_each_cpu`,
  DMA helpers;
  `en7581_stats.o`: `en7581_fp`, `en7581_update_fp_stats`,
  `en7581_txrx_pcpu`, `jiffies`.
- `checkpatch.pl --no-tree --file`: 0 errors; only the "filename in the
  file" warning every foundation file also triggers (1 per file).
- The real module directory was not built and its Makefile was not edited;
  the capstone lives only in `/tmp/en7581_wp3`.

---

## 10. Open questions / risks for WP5 and board bring-up

1. **E1 is blocking** (section 3.5).  Do not treat a working ping as proof
   of memory safety until the frozen free honours `skb_bin_state.mask` or
   the absence of local/VLAN/PPPoE/MPLS traffic is guaranteed.
2. **Stale-DONE guard is new backend logic.**  It is harmless for valid
   rings but differs from the reference driver; watch for a ring that
   stops refilling if the guard ever sees a NULL base for a posted slot
   (would indicate a WP2 refill/head ordering bug).
3. **Four CPUs / four rings.**  `switch_tx()` and switch.ko's port ring
   push use the CPU index as the queue id.  The EN7581 has four cores; a
   build/VM with more CPUs would need `EN7581_ACTIVE_TX_RINGS` and the
   queue map widened together, or a different queue-selection contract.
4. **Latch staleness for master-direct fast frames.**  The design only
   delivers fast-path egress through `switch_port_xmit_fast()` (latch set
   immediately before the call).  A handler that returns `switch0` itself
   would reuse the last latched port; the zero-latch case falls back to the
   flood map.  Confirm that RouterOS never routes/forwards directly to the
   master netdev; otherwise WP5 must provide a per-call port source.
5. **WP4 latch value zero.**  `en7581_gsw_tx_tag_value()` returns 0 until
   the first `port_xmit_fast()` on a CPU.  WP3 treats it as "not
   switch-accounted" and uses the flood tag; if hardware shows stray
   broadcasts before the first port transmit, that is why.
6. **TX completion 0xff encoding.**  WP3 trusts the reported queue length,
   so ring 0 / descriptor 255 completes correctly; verify on hardware that
   the QDMA really updates `IRQ_ENTRY_LEN_MASK` before the entry is read
   (the reference driver assumes it).
7. **GDM4 eth index.**  The mover reads `fp->eth_gdm[GDM4_IDX-1]` (slot 3),
   matching the foundation's `gdm[id-1]` convention and the
   `eth_gdm[]` comment (eth0/eth1/eth5).  WP5 must place eth1 there.
8. **Refill OOM.**  `en7581_qdma_rx_refill()` is best effort; on OOM the
   ring keeps fewer than `ndesc-1` posted descriptors and the mover simply
   drains what exists.  The private `rx_drops` counters do not cover refill
   failures (WP2 logs only `dev_warn_once`); add a WP2 counter if bring-up
   sees ring starvation.
9. **`stats_stamp` throttle.**  90 jiffies matches WP4's MIB refresh; if
   ethtool polling needs fresher QDMA numbers, lower
   `EN7581_TXRX_STATS_INTERVAL` (one updater at a time; no locking change
   needed).
10. **Per-reason counters are not exposed.**  They are aggregated into a
    static total (`en7581_totals`) for a future debugfs/WP5 consumer;
    expose them on the board if drop diagnosis needs them.
11. **l2mtu growth while up** (WP2 open question 2) still applies: RX slot
    capacity is fixed at ring fill time; oversized frames surface as
    `DESIGN_OVERFLOW` drops and are counted.
12. **RX DMA before `switch_start()`** (WP2 open question 10): frames can
    reach the mover before the switch core is started.  The mover handles a
    NULL `mac`/`eth1` by freeing the base, but a valid `mac` with a
    half-initialised type would go through `switch_rx_fast()`; validate the
    open ordering on hardware.
