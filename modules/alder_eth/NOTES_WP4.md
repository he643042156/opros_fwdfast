# WP4 handoff notes - PPE hardware core (alder_eth on Linux 6.18.60)

Status: **WP4 complete**.  The ppe_core cluster is implemented as strong
definitions in three new translation units; the WP1 weak `ppe_init` stub is
overridden.  Both the mandated throwaway build (WP1 + WP4) and a combined
build with the already-landed WP3 objects compile with rc=0 and no compiler
warnings.

Vendor target: `alder_eth.ko`, RouterOS 7.26beta7 arm64 (Linux 5.6.3), sha256
`9ce5de7adfa389c36573a41657ff688e79152a596c0688e4ee85a579beaa36b8`.
Host target: Linux 6.18.60, board XG-040G-MD (IPQ9574 Alder).

---

## 1. Files and sizes

| File | LOC | Purpose |
|---|---:|---|
| `alder_ppe_core.c` | 1742 | ppe_init, register accessors, frame size, RFS, reset/flush, port init, link handler, SFP/port lookup, TDM/RSS/queue-table programming |
| `alder_adpt_hppe.c` | 658 | adpt_hppe_* registers: flow control, port mux/mac, ucast/RSS/ring queue tables, mgmtctrl profiles, uniphy->port map |
| `alder_port_mac.c` | 689 | GMAC/XGMAC port MAC layer, bridge TX-MAC bit, ISISC/MHT XMMD helpers |

Total 3089 lines (including the 3632-byte vendor scheduler/TDM data blob
embedded in `alder_ppe_core.c`).  Only these three files were created; no WP1
header, no canonical Makefile, no other module was touched.

---

## 2. Function coverage

Authoritative list: `INVENTORY.md` `ppe_core (69)`.  Every entry is covered
except `ppe_ndo_set_l2mtu`, which is deferred to WP5 (section 6).

Legend: **impl** = separate strong function; **folded** = vendor out-of-line
copy of a barrier/spinlock helper, implemented with identical semantics as a
static accessor inside its callers; **deferred** = assigned to WP5.

### 2.1 alder_ppe_core.c

| Ghidra | Vendor name | Source symbol | Status |
|---|---|---|---|
| 0x10c2f8 / 0x10c328 | register read / write primitives | `ppe_rd32` / `ppe_wr32` (static) | folded |
| 0x10c478 | `ppe_read_reg64` | `ppe_read_reg64` | impl |
| 0x10c4ac | `ppe_read_regs` | `ppe_read_regs` | impl |
| 0x10c4ec | `ppe_write_regs` | `ppe_write_regs` | impl |
| 0x10c52c | `ppe_set_port_frame_size` | `ppe_set_port_frame_size` | impl |
| 0x10c650 | `ppe_rfs_program` | `ppe_rfs_program` | impl |
| 0x10c858 | `ppe_init` | `ppe_init` | impl |
| 0x10c350 | `FUN_0010c350` (not in INVENTORY) | `ppe_tdm_init` (static) | impl |
| 0x10dea0 | `ppe_port_reinit` | `ppe_port_reinit` | impl |
| 0x10ff28 | `ppe_release_sfp` | `ppe_release_sfp` | impl |
| 0x110fa8 | `ppe_flush_flow` | `ppe_flush_flow` | impl |
| 0x111054 | Ghidra-only (bh-enable split) | - | folded into `ppe_flush_flow` |
| 0x111098 | `ppe_sw_tx_timeout` | `ppe_sw_tx_timeout` | impl |
| 0x1110e4 | `FUN_001110e4` | `alder_ppe_port_queue_flush` + `FUN_001110e4` alias | impl |
| 0x1111c0 | `FUN_001111c0` | `alder_ppe_link_changed_sub` + `FUN_001111c0` alias | impl |
| 0x1119f8 | `ppe_phy_link_changed` | `ppe_phy_link_changed` | impl |
| 0x111a04 | `ppe_reset_hardware` | `ppe_reset_hardware` | impl |
| 0x111a50 | `ppe_initialize_port` | `ppe_initialize_port` | impl |
| 0x10f928 | `FUN_0010f928` | `alder_ppe_port_by_phy` + `FUN_0010f928` alias | impl |
| 0x110c30 | `ppe_ndo_set_l2mtu` | - | **deferred to WP5** |

`FUN_0010c350` is not listed in the INVENTORY cluster table but is called
only from `ppe_init()` (control-packet/RFDB profile setup); it is implemented
as `ppe_tdm_init()`.

### 2.2 alder_adpt_hppe.c

| Ghidra | Source symbol | Status |
|---|---|---|
| 0x10ea80 / 0x10eab0 | `adpt_rd` / `adpt_wr` (static) | folded |
| 0x10ead8 | `adpt_appe_mgmtctrl_tunnel_decap_set` | impl |
| 0x10eb08 | `adpt_hppe_mgmtctrl_rfdb_profile_set_ex` | impl |
| 0x10eb90 | `adpt_hppe_mgmtctrl_ctrlpkt_profile_add` | impl |
| 0x10efb0 | `adpt_hppe_flow_ctrl_get` | impl |
| 0x10f0a4 | `adpt_hppe_flow_ctrl_set` | impl |
| 0x10f21c | `_adpt_appe_port_mux_mac_set` | impl |
| 0x10f2e0 | `adpt_hppe_port_gmac_reconfig` | impl |
| 0x10f324 | `adpt_hppe_port_xgmac_promiscuous_mode_set` | impl |
| 0x10f364 | `adpt_hppe_port_xgmac_reconfig` | impl |
| 0x10f410 | `adpt_hppe_port_mux_mac_type_set` | impl |
| 0x10f548 | `adpt_hppe_ucast_queue_base_profile_set` | impl |
| 0x10f5cc | `adpt_hppe_ucast_priority_class_set` | impl |
| 0x10f5fc | `adpt_hppe_ucast_hash_map_set` | impl |
| 0x10f628 | `set_qos_port_queue_map` | impl |
| 0x10f688 | `adpt_hppe_ring_queue_map_set` | impl |
| 0x10f6dc | `adpt_hppe_rss_hash_config_set` | impl |
| 0x113ec0 | `adpt_hppe_port_get_by_uniphy` | impl |

### 2.3 alder_port_mac.c

| Ghidra | Source symbol | Status |
|---|---|---|
| 0x10deb8 / 0x10dee8 | `pmac_rd` / `pmac_wr` (static) | folded |
| 0x10df10 | `port_mac_type_get` (vendor name `get_port_type`) | impl |
| 0x10df98 | `port_mac_get` | impl |
| 0x10dfb8 | `port_mac_speed_set` | impl |
| 0x10e178 | `port_mac_duplex_set` | impl |
| 0x10e1d0 / 0x10e258 / 0x10e27c | `port_mac_tx_status_set` / `_both` / `_get` | impl |
| 0x10e2f8 / 0x10e388 / 0x10e3ac | `port_mac_rx_status_set` / `_both` / `_get` | impl |
| 0x10e420 / 0x10e4b8 / 0x10e4dc | `port_mac_txfc_status_set` / `_both` / `_get` | impl |
| 0x10e558 / 0x10e5e8 / 0x10e60c | `port_mac_rxfc_status_set` / `_both` / `_get` | impl |
| 0x10e688 | `port_bridge_txmac_set` | impl |
| 0x10e6e0 / 0x10e858 / 0x10e87c | `port_mac_max_frame_size_set` / `_both` / `_get` | impl |
| 0x10e8f8 / 0x10e990 | `port_mac_reset_stats` / `_both` | impl |
| 0x10e9ac / 0x10ea58 | `port_mac_mib_status_set` / `_both` | impl |
| 0x107a68 | `_isisc_frame_max_size_set` | impl |
| 0x107b10 | `_isisc_frame_max_size_get` | impl |
| 0x107b58 | `FUN_00107b58` (exported for WP3) | impl |
| 0x107b7c | `FUN_00107b7c` (exported for WP3) | impl |
| 0x107bbc | `FUN_00107bbc` (exported for WP3) | impl |
| 0x107bf8 | `FUN_00107bf8` (exported for WP3) | impl |

Coverage summary: 63 of the 69 cluster functions as separate symbols, 5
compiler-split helper bodies folded with identical behaviour, 1 deferred to
WP5, plus one unlisted helper (`FUN_0010c350`) required by `ppe_init`.

### 2.4 Notes on the folded bodies

* `0x10deb8/0x10dee8/0x10ea80/0x10eab0` are per-source-file out-of-line
  copies of the same read/write primitive (`dmb oshld` after the load,
  `dmb oshst` before the store, `dsb st` after it).  They are static inlines
  in the reconstructed source; defining four identical global symbols would
  not improve fidelity.
* `0x111054` is the out-of-line tail of `local_bh_enable()` after the vendor
  spinlock release (Ghidra also split `0x111e14`, which WP5 owns).  It is
  folded into `ppe_flush_flow()`.

---

## 3. Reconstructed PPE register-block map

All offsets are 32-bit-word byte offsets into `g_ioregs.ppe_base` (the
ess-switch window; 0x3a000000 on IPQ9574, size 0x1000000).  "R/W" means the
driver does read-modify-write.  This map was reconstructed from the
instruction-level masks, not from the decompiler output.

| Offset | Access | Purpose / user |
|---|---|---|
| 0x00000010 | R/W | Global port mux/mac-type bits (per-port bit8..13) - `_adpt_appe_port_mux_mac_set` |
| 0x0000f000 | R/W | Global queue control, bit0 cleared in ppe_init |
| 0x0000f050..0x0000f06b | R/W | Per-queue misc config, bits5-6 cleared; companion 0x20024..0x20038 low bytes set to 0x34 |
| 0x00020000..0x0002004f | R/W | Scheduler/queue control words (0x20000 2-bit fields, 0x20020/0x2003c low bytes 0x1e, 0x20040, 0x20044 bit2 set then bit0 cleared) |
| 0x00020400..0x0002048f | R/W | 9 per-port scheduler class blocks (byte5 = enable<<1 \| class<<2 \| old bit0) |
| 0x00024000 + i*4 | R/W | Per-L1-entry config page, bits2-3 cleared |
| 0x00026000/i, 0x00026100 + i*4 | R/W | Miami (IPQ5332) port control: low16=0x303, companion 0xa004+i*4 |= 7 |
| 0x000302000 + i*0x10 | R/W | Per-port XGMII control, dword2 |= 0x20000 |
| 0x000400000..0x000400037 | R/W | TM global limits: +0x18=8, +0x14=0x80, +0x10=0x2c2, +0x8 low5=0x14, +0x30 ports=299, +0x34 queues=0x3f; +0x0 = TDM table count |
| 0x000401000..0x000408fff | R/W | L0 queue tables: 0x402000 record, 0x40400/0x40600 class pointers, 0x408000 port id, 0x428000 valid-bit clear |
| 0x00041a000..0x00041cfff | R/W | Scheduler node tables (300 nodes; top 2 bits preserved, valid bits cleared, next-index fields) |
| 0x00042a000 + idx*0x40 | W | Ring->queue maps, four 0x28-byte blocks (idx 0..3) |
| 0x000440000..0x0004460ff | R/W | L1 scheduler tables: 0x440000 record, 0x44200/0x44400 class pointers, 0x446000 port id, 0x46a000 valid clear |
| 0x00045c000..0x00045e0ff | R/W | Further scheduling-node tables (64 entries) |
| 0x000470000 / 0x000472000 + i*0x10 | R/W | Queue enable: 0x472000 |= 0x3fffffff, 0x470000 bit0 clear |
| 0x00047a000 + i*0x10 | W | Port scheduler (TDM) table, count from TM tick mode (10/59/59 entries) |
| 0x00060008 / 0x00060010 / 0x00060030 | W/R | Per-queue flush command (0x430 / 0x740 encodings) and queue-status register (bit4 busy) |
| 0x00060038 | R/W | PPE global reset/misc control, sets 0xc0 in ppe_init/reset |
| 0x00060040 | R/W | PPE global control (low half forced to pattern 0xf0f) |
| 0x000601000 + i*0x10 | R/W | Per-port scheduler credit / queue-map words (two separate passes) |
| 0x00060200 | R | Queue status block (port id at bits18-23, type fields) |
| 0x00060300 + i*4 | R/W | Port bridge/scheduler control; bit16 = bridge TX-MAC enable (`port_bridge_txmac_set`); init writes count\|0x80000000 |
| 0x00060a00 + i*4 | R/W | Port control bit16 |
| 0x00063400 + i*0x10 | R | Control-packet profile table, 32 entries (scan/match) |
| 0x0006340*16 + slot*0x10 | W | Control-packet profile entry write (12-byte packed profile) |
| 0x00063800 + port*0x10 | R/W | Per-port option table (WP5 `FUN_00111648` consumer) |
| 0x00065000..0x00066000 (step 0x10) | R/W | Per-port frame/credit blocks; byte4 OR 3, two credit passes |
| 0x00068000 + i*0x400 + j*0x20 | W | RFS bucket blocks (24 bytes, u16 at +0x0e) |
| 0x000800000 | R/W | Flow-table flush queue id register (`__ppe_flush_qid`) |
| 0x000810000 + q*0x10 | W | Unicast queue-base profile table (q = index*0x100 + base + 0x800/0x400/offset) |
| 0x000830000 + (map<<8\|idx)*0x10 | W | Unicast hash-map table |
| 0x000842000 + (class<<4\|prio)*0x10 | W | Unicast priority-class table |
| 0x000848000..0x000848fff | R/W | Scheduler queue->port table (256 x 16 B), credit fields |
| 0x00084a000..0x00084a2bf | R/W | Scheduler queue->port remap (44 entries) |
| 0x00084c000 | R/W | Scheduler credit/timeout: 2000 (500 on IPQ5332) at bits4-14 |
| 0x000b0000/0x000b0010 + i*0x200 | W | RFS key blocks (12-byte key + 8-byte constant) |
| 0x000b2000/0x000b2010 + i*0x200 | W | RFS constants |
| 0x000b4000 + (i*4+j)*4 | W | RFS per-bucket valid bit |
| 0x000b4318/0x000b431c/0x000b4320.. | W | RSS hash engine B configuration (id 0/2) |
| 0x000b4380/0x000b4384/0x000b4390.. | W | RSS hash engine A configuration (id 0/1) |
| 0x000c000 + i*0x10 | W | Port scheduler L0 (TDM) table; 32 (Miami) / 100 (Alder) entries |
| 0x00100000..0x0010001f | R/W | TDM chain control words (set to 4) |
| 0x00100040 | W | TDM descriptor value (0x584 IPQ9574 / 0x1ff others) |
| 0x00100088 | R/W | TDM field4 insert ((value & 0x1ff) << 22) |
| 0x0010020 | W | TDM enable = 1 |
| 0x00104000 + chain step | W | TDM next-index chain (value/count from .data descriptor: 512 IPQ9574 / 400 others) |
| 0x001e0000 + i*4, 0x001e0020 | R/W | Global queue controls (bits0/1) |
| 0x001e0404/0x001e045c/0x001e047c | W | RFS global control / shifts |
| 0x000c600*8 + idx*8 | R/W | RFDB profile register (idx = 0x1f in ppe_init) |
| 0x0018400*4 + idx*4 | R/W | Tunnel-decap enable bits (256 entries) |

### 3.1 Port MAC blocks

| Block | Offsets | Functions |
|---|---|---|
| GMAC, port*0x200 | +0xe00 control (tx/rx status bit0/1, duplex bit4, txfc bit6, rxfc bit5), +0xe04 speed code (0=10M, 1=100M, 2=1G, 4=2.5G), +0xe18 max-frame read (>>8 &0x3fff), +0xe34 stats/MIB control, +0x1018/+0x101c/+0x1030 frame-size programming | `port_mac_*` type-1 |
| XGMAC, 0x4fc000 + port*0x4000 | +0x0 control (tx status bit0), +0x4 status/config (rx status bit0, max-frame read >>16), +0x8 promiscuous/reconfig, +0xc reconfig, +0x70 TX flow control (+bit1, enable ORs 0xffff0002), +0x90 RX flow control (bit0), +0x800 stats/MIB | `port_mac_*` type-2 |
| XGMAC protocol, 0x500000 + (port-1)*0x4000 | +0x4 max-frame (bits16-29), +0xc second max-frame word | `port_mac_max_frame_size_*` type-2 |
| Shared bridge, 0x60300 + port*4 | bit16 | `port_bridge_txmac_set` |
| MHT/ISISC | via `qca_mht_mii_field_set/get` and MHT serdes MMD (`qca808x_phy_mmd_*`) | `_isisc_frame_max_size_*`, `FUN_00107b*` |

Port argument encoding: low 16 bits are the 1-based port id; bits 16-17
force the MAC class (1 = GMAC, 2 = XGMAC).  With no forced class the class
comes from `glb.port[port_id - 1].state` (1 or 2).  `*_both()` helpers apply
the same operation to both classes.

---

## 4. Device-tree properties consumed

WP4 itself reads no DT properties directly; everything arrives through the
WP1/WP3-populated globals:

| Source | Consumer in WP4 |
|---|---|
| ess-switch `reg` -> `g_ioregs.ppe_base` (via `uniphy_init`) | every register accessor |
| `tm_tick_mode` -> `glb.tm_tick_mode` | `ppe_init` port-scheduler table select/validation (0/1/2) |
| `bm_tick_mode` -> `glb.bm_tick_mode` | `ppe_init` validation (max = platform bit) |
| `switch_mac_mode0..2` -> `glb.switch_mac_mode[]` | indirectly via `uniphy_mac_mode()` in port mux/speed/link code |
| `port_scheduler_resource` / `port_scheduler_config` children (parsed by WP1 `ssdk_bootup_shceduler_cfg_get`) | `ppe_init` L0/L1 queue/base-profile programming |
| platform descriptor `ipq->{port_num,uniphy_num,field_08,field_0c,field_10,frame_len}` | `ppe_init` loop bounds, 0x600100/0x601000 tables, 0x600290 frame length |
| board id (`g_board_info`, from `mikrotik,hw-config` + machine compatible + MDIO) | IPQ9574/IPQ5332/MA53M/AL6011/AL660 branching |
| `acl-rfs` -> `glb.acl_rfs` | not used by WP4 (kept for WP5) |
| `trunk_ports`/`switch_*_bmp` | not used by WP4 (WP5) |

No new DT binding requirements are introduced by WP4.  The scheduler
resource/config children must exist for every used port id, as already
documented in `NOTES_WP1.md` section 6.4/6.5; `ppe_init` fails with
"Could not read scheduler configuration" otherwise.

---

## 5. 6.18 substitutions and divergences vs the in-tree reference

Vendor behaviour wins for every item below.  The staged 6.18 reference
(`ref-6.18-ipq9574/qualcommax-ethernet/qca_ppe_*.c`) implements the same IP
through a different, regmap-based rewrite; its register layout, table sizes
and helper APIs differ substantially.

1. **Register layout.** Vendor uses flat offsets in the ess-switch window
   (0x10 .. 0x1e047c, 32-bit accesses).  The 6.18 reference uses named bases
   (`PPE_TM_BASE 0x400000`, QM/AC/TM sub-blocks) with different field layouts
   and regmap accessors.  WP4 keeps the vendor offsets/widths and the vendor
   dsb/dmb ordering.
2. **Scheduler table sizes.** Vendor: 300 L0 records, 64 L1 records, 10/59
   port-scheduler records, 32/100 TDM records.  Mainline uses different
   counts and a class-node API.  The vendor `.data` tables are embedded
   verbatim as a 0xe30-byte blob (`alder_sched_blob`).
3. **RFS.** Vendor programs the receive-flow-steering key/bucket tables at
   0x1e04xx/0xb0000/0x68000.  The 6.18 reference has no RFS code (it was
   dropped in the rewrite), so no reference comparison was possible; the
   implementation follows the disassembly.  The vendor builds the second
   key constant from partially initialised stack space (three reserved bits);
   the port sets those bits to zero.
4. **Flow-control group register.** Vendor address form
   `(group + 0x8012f) * 4` (group 2 -> 0x2004c4) has no mainline equivalent.
5. **Locking.** Vendor uses a private spinlock plus `local_bh_disable()`
   around the flow-table flush; WP4 uses a static `DEFINE_SPINLOCK` and the
   6.18 `local_bh_disable/enable` helpers.  The Ghidra-only `0x111054` /
   `0x111e14` bodies are compiler splits of these calls, not source
   functions.
6. **Allocation of the scheduler object.** The vendor `ppe_init` indexes
   `kmalloc_caches[0][12]` (`ldr [kmalloc_caches,#0x60]`) with
   `GFP_KERNEL`, i.e. a 4 KiB kmalloc object, not a dedicated `kmem_cache`.
   WP4 uses `kmalloc(4096, GFP_KERNEL)`.  (NOTES_WP1.md section 3 said
   "kmem_cache"; this is the corrected reading of 0x10c858.)
7. **Port/netdev access.** Vendor reaches `switch_mac` through
   `netdev_priv(dev)` and uses two un-recovered fields:
   `mac+0x5340` (base port id) and `edma_hw+0x620` (six data-plane
   net_device pointers).  WP4 uses `ALDER_EDMA_HW_PTR()` for the latter and
   a documented byte offset for the former; WP6/WP7 must not move them.
8. **switch_phy fields.** The link handler reads `phy+0x58` (link),
   `phy+0x64` (speed), `phy+0x68` (duplex), `phy+0xc8`/`phy+0xcc` (RX/TX
   flow control).  These are inside `switch.h`'s `pad_040` and are modelled
   by the local `struct alder_phy_link_state` (asserted offsets); see
   section 7 for the proposed header addition.
9. **Printk arguments.** Several vendor log calls pass fewer arguments than
   their format string expects (e.g. the tick-mode errors); WP4 prints the
   actual values instead.  RouterOS's leading severity digit ('3'/'4'/'6')
   is replaced by `pr_err/pr_warn/pr_info` via WP1's `alder_pr_*` wrappers.
10. **`ppe_read_reg64` quirk.** The vendor clears bit 31 of the high word
    when the high word is strictly greater than 0x80000000; reproduced as
    an unsigned `>` comparison.
11. **`port_mac_speed_set` GMAC 2.5G encoding.** Value 4 is used only when
    both `g_board_info` bits 0x10000000 and 0x01000000 are set; otherwise
    1000M encoding 2.  Reproduced exactly.

---

## 6. Overlap with WP5 (switch_ops boundary)

* **`ppe_ndo_set_l2mtu` (0x110c30) is not implemented here.**  The task
  boundary and `RECOVERY_PLAN.md` section WP5 assign it to the switch_ops
  cluster; `INVENTORY.md` nevertheless lists it under `ppe_core`.  It is
  deferred to WP5 (`alder_switch_ops.c`) to avoid a duplicate strong
  symbol.  It must call the WP4 helpers that are exported for exactly this
  purpose:
  - `port_mac_get(port_mac_max_frame_size_get, port)`
  - `ppe_set_port_frame_size(port, size)`
  - `_isisc_frame_max_size_set(size)`
  - `port_mac_max_frame_size_get/_set`
  - the `edma_hw+0x620` port-netdev array for the cross-port MTU check.
* WP5's `ppe_ops_port_flush` should call `FUN_001110e4` (alias of
  `alder_ppe_port_queue_flush`).
* WP5's `ppe_ops_link_changed` should call `ppe_phy_link_changed`
  (`FUN_001111c0` is also exported as an alias).
* WP5's `ppe_sfp_disable` should call `FUN_0010f928` (alias of
  `alder_ppe_port_by_phy`).
* `ppe_ops_reset` calls `ppe_reset_hardware`, which calls WP5's
  `FUN_00111648` (declared here as `ppe_apply_port_opts`).
* `ppe_flush_flow` calls WP5's `FUN_0011085c` (declared here as
  `__ppe_flush_qid`; the vendor string reveals that name).
* `ppe_init` calls `switch_alder_ppe_init()` (WP5, declared in
  `alder_switch.h`).
* All `port_mac_*`, `adpt_hppe_*`, `ppe_set_port_frame_size`,
  `ppe_initialize_port`, `ppe_port_reinit`, `ppe_flush_flow`,
  `ppe_reset_hardware`, `ppe_sw_tx_timeout` and `ppe_release_sfp` symbols
  are exported from WP4 for the ops table.

---

## 7. Integration instructions

### 7.1 Makefile

The canonical Makefile was not modified.  For the integration build append:

```
alder_eth-y := alder_main.o alder_dts.o alder_util.o \
               alder_ppe_core.o alder_adpt_hppe.o alder_port_mac.o \
               <WP2 objects> <WP3 objects> <WP5 objects> <WP6>/<WP7> objects
```

and delete `alder_wip_stubs.o` (and `alder_wip_stubs.c`) as instructed by
WP1.  The strong `ppe_init` in `alder_ppe_core.o` already overrides the weak
WP1 stub; keeping the stub file would mask a missing implementation.

`KBUILD_EXTRA_SYMBOLS` must include `../switch/Module.symvers`,
`../phy_helper/Module.symvers` (for `sfp_free_gpios`) and, when WP7 lands,
`../packet_hook/Module.symvers`.  WP2/WP3/WP5 objects are linked into the
same module.

### 7.2 Proposed header additions (WP1 headers are frozen)

Move the following declarations into `alder_ppe.h` (or a new WP4 header) at
integration; for now they are duplicated as `extern` blocks in the three
WP4 `.c` files:

* `struct alder_ucast_profile` (0x18) and `struct alder_rfdb_profile`
  (packed `{u16, u32}`) - currently defined identically in
  `alder_ppe_core.c` and `alder_adpt_hppe.c`.
* `struct alder_phy_link_state` overlay for the un-recovered `switch_phy`
  fields at +0x58/+0x64/+0x68/+0xc8/+0xcc - or add these fields to
  `switch.h`'s `switch_phy` (preferred; WP5/WP7 need the same view).
* Prototypes: all `port_mac_*`, all `adpt_hppe_*`, `ppe_set_port_frame_size`,
  `ppe_rfs_program`, `ppe_port_reinit`, `ppe_initialize_port`,
  `ppe_reset_hardware`, `ppe_flush_flow`, `ppe_sw_tx_timeout`,
  `ppe_release_sfp`, `ppe_phy_link_changed`, `alder_ppe_link_changed_sub`,
  `alder_ppe_port_queue_flush`, `alder_ppe_port_by_phy`, `_isisc_frame_max_size_set/get`,
  `FUN_00107b58/7b7c/7bbc/7bf8`, and the WP5/WP3 peer prototypes listed in
  section 6.
* WP3 prototypes currently declared only in WP3's `.c` files:
  `qca_gcc_uniphy_port_clock_set`, `ssdk_gcc_uniphy_sys_set`,
  `gcc_port_speed_clock_set`, `uniphy_usxgmii_autoneg_completed`,
  `uniphy_usxgmii_speed_set`, `uniphy_usxgmii_duplex_set`,
  `uniphy_port_adapter_reset`, `ssdk_port_mac_clock_reset`,
  `mht_port_link_update`, `qca_mht_mii_field_get/set`,
  `qca_mht_serdes_addr_get`.
* WP2 prototypes: `qca808x_phy_mmd_read` (`u16`), `qca808x_phy_mmd_write`
  (`u16` value), `qca81xx_phy_speed_fixup`.
* WP5 prototypes: `__ppe_flush_qid` (vendor `FUN_0011085c`),
  `ppe_apply_port_opts` (vendor `FUN_00111648`).

### 7.3 Obsolete stubs

* `alder_wip_stubs.c`: `ppe_init` weak stub is superseded.  Delete the file
  at integration.
* WP5's `ppe_ops_init` weak stub is unrelated to WP4 and must be replaced by
  WP5 as planned.

### 7.4 Load order and validation

Keep the existing load order `phy_helper -> switch -> packet_hook ->
alder_eth`.  WP4 introduces no new module dependencies beyond those.

---

## 8. Build and validation evidence

Host: lab server `ax3lab`, toolchain
`.../toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`, kernel
`/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60`.

Mandated throwaway build (WP1 objects + WP1 weak stubs + the three WP4
objects, canonical Makefile copied and extended only inside `/tmp`):

```
make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- \
     M=/tmp/alder_wp4 KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers \
     $W/phy_helper/Module.symvers /tmp/peer_wp4.symvers" modules
```

Result: **rc=0**, no compiler warnings (also clean with `W=1` for the three
WP4 files).  The only warning is the known `missing MODULE_DESCRIPTION()`
baseline caused by the target kernel's `CONFIG_MODULE_STRIPPED=y` (see
NOTES_WP1 section 1; `switch.ko` builds the same way).

Because WP2/WP5 had not landed when WP4 was validated, the throwaway build
used a temporary peer-export manifest `/tmp/peer_wp4.symvers` on the lab
server (not a repository file) listing the exact expected peer symbol names
and module owners.  It is a validation-only artifact; the real integration
resolves these against the landed WP2/WP3/WP5 objects.

Secondary compatibility build: the same copy plus the already-landed WP3
objects (`alder_uniphy.o alder_clk.o alder_ssdk_mht.o`) and a WP2 peer
manifest.  Result: **rc=0**, only the same MODULE_DESCRIPTION warning.
This proves the real WP3 `.c` files link against the WP4 definitions
(`FUN_00107b58/7b7c/7bbc/7bf8` signatures match WP3's externs; no duplicate
symbols; all `qca_gcc/uniphy_usxgmii/mht_port_link_update/ssdk_*` references
resolve).

Symbol proof (`nm /tmp/alder_wp4/alder_eth.ko`, strong `T`): `ppe_init`,
`ppe_read_regs`, `ppe_write_regs`, `ppe_read_reg64`, `ppe_set_port_frame_size`,
`ppe_rfs_program`, `ppe_port_reinit`, `ppe_initialize_port`,
`ppe_reset_hardware`, `ppe_flush_flow`, `ppe_sw_tx_timeout`,
`ppe_release_sfp`, `ppe_phy_link_changed`, `alder_ppe_link_changed_sub`,
`alder_ppe_port_queue_flush`, `alder_ppe_port_by_phy`, the 30 `port_mac_*` /
`_isisc_*` / `FUN_00107b*` symbols, the 17 `adpt_hppe_*` symbols and the
three `FUN_0010f928` / `FUN_001110e4` / `FUN_001111c0` aliases.  `ppe_init`
is `T`, not the weak `W` stub.

WP4 source checksums (server copy in
`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/alder_eth/`):

```
bd542731030348326dc5a0102e6e08616aed8e051430247ded03f82d64c5f80f  alder_ppe_core.c
48d2f8c16acd5a0388419bb28ae66f165287e2aa8527007f8c6790be0b2c1ed1  alder_adpt_hppe.c
b31df0ed8ead907968d8f690a237a9c40f1399ebfd2b335dc8dba142320e7951  alder_port_mac.c
```

---

## 9. Open questions

1. **WP5 naming.** WP4 exports `ppe_apply_port_opts` for vendor
   `FUN_00111648` and `__ppe_flush_qid` for vendor `FUN_0011085c`.  If WP5
   uses different names, add an alias (its own INVENTORY entries show these
   addresses as Ghidra-only bodies; `__ppe_flush_qid` is the vendor string).
2. **`switch_phy` fields +0x58/0x64/0x68/0xc8/0xcc** are not in the frozen
   `switch.h`.  The local overlay is asserted but should move into
   `switch.h` so WP5/WP7 see the same layout.
3. **`mac+0x5340` (base port id)** and **`edma_hw+0x620` netdev array** are
   vendor-internal offsets that WP6/WP7 must preserve.  WP4 documents them
   but does not own their definitions.
4. **RFS reserved bits.** The second RFS key constant is built from
   partially initialised vendor stack memory (bits 61-63 of the 8-byte
   constant); WP4 assumes zero.  This should be harmless (reserved field)
   but worth confirming on hardware if RFS is used.
5. **`ppe_ndo_set_l2mtu` ownership ambiguity** (INVENTORY vs task/RECOVERY
   PLAN) is resolved by deferring to WP5; if the integrator instead wants
   it in WP4, port 0x110c30 into `alder_ppe_core.c` and remove it from WP5.
6. **Scheduler object allocation size**: vendor uses kmalloc-4096; WP1's
   note said `kmem_cache`.  WP4 uses `kmalloc(4096, GFP_KERNEL)`.
