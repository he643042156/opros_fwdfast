# Design: EN7581 chip backend for the RouterOS fast-path port

Target board: Nokia XG-040G-MD (Airoha EN7581 / AN7581)
Host kernel: PONWRT 6.18.60, arm64
Recovered reference: RouterOS 7.26beta7 `switch.ko`, `packet_hook.ko`,
`alder_eth.ko`, `phy_helper.ko`
Status: design complete, implementation not started (read-only survey,
2026-11-27)
Design directory: `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/airoha_binding/`

---

## 1. Constraints: frozen generic layer

This section overrides parts of the original task brief. Every work package
below is designed around it.

### 1.1 Frozen modules

The following recovered modules are **read-only contracts**. Their source,
headers, signatures, data layouts, exported symbol sets and behavior must not
change:

- `packet_hook` (NETLINK 27/29, fast-path handlers, `fast_path_*`, skb_bin)
- `switch` (`switch_type` registry, `switch_mac`/`switch_port`, NETLINK 31,
  switchdev, `switch_rx_fast`, `switch_tx`, `alloc_switchdev`)
- `bridge2`
- `romon` and the nine protocol modules
- `phy_helper`

If the EN7581 hardware needs something these contracts do not provide, the
adaptation is made **inside the new backend module**, never in the frozen
layer. No new fields, no new ops, no new events, no header moves, no ABI
version bump.

### 1.2 No in-tree driver patches, no linking to `airoha_eth`

The PONWRT in-tree EN7581 driver
(`drivers/net/ethernet/airoha/airoha_eth.c`, `airoha_ppe.c`, `airoha_npu.c`)
is **register-level reference only**:

- no hooks added to it, no exported symbols added, no ops table swaps;
- no linking against it (it is built into `vmlinux` and its helpers are not
  exported);
- no modification of its private netdevs or `net_device_ops`.

The backend is a **standalone vendor-layer module**, modeled on
`alder_eth.ko`: it owns the hardware blocks it uses, creates its own netdevs,
and implements its own DMA rings and movers. It may read the GPL source to
learn register offsets, reset sequences, DMA descriptor formats and queue
semantics; the code it ships is its own.

Consequence: the EN7581 backend must reimplement the FE/QDMA/GDM subset it
needs. It cannot call `airoha_fe_init()`, `airoha_dev_xmit_common()`,
`airoha_qdma_fill_rx_queue()` or any other non-exported helper.

### 1.3 RX buffer ownership is solved backend-side

The packet_hook reconstruction's `skb_bin_free_buffer()` ultimately does a
`kfree()` after masking the address with `skb_bin_state.mask` (0x7ff). The
frozen layer will not change. The backend therefore:

- allocates every fast-path RX buffer with the frozen `skb_bin_alloc_buffer()`;
- maps and fills the hardware ring from those buffers;
- passes `fp_buf` addresses in the established convention
  (`base + 0x40` for data, `base + 0x3f` with a one-byte port tag for
  `switch_rx_fast`);
- stores the **exact allocation base** (the tagged `fp_buf.buf` word) in the
  TX descriptor bookkeeping, and frees that base on TX completion;
- never hands packet_hook a page_pool page or any pointer that `kfree()`
  cannot recover.

No packet_hook change is required or permitted.

### 1.4 Work-package boundary

A work package may create or edit only:

1. files under the new backend module directory
   `work/fwdfast_kmod/en7581_fp/`;
2. its DTS file(s);
3. minimal build-script wiring (module list and `KBUILD_EXTRA_SYMBOLS` in
   `build_all.sh` / `verify.sh` / module `Makefile` / `Kconfig`).

No WP may edit the kernel tree (the single exception is adding its DTS file
and the one-line DTS `Makefile` entry), any frozen module, `alder_eth/`,
`packet_hook/`, `switch/`, `phy_helper/`, or the running Stage-A build
scripts while that agent is active.

### 1.5 Frozen-layer limitations accepted by this design

- **NETLINK 31 object classes.** The reconstructed `switch/switch_nl.c`
  answers switch-level and port-level GET/SET by echo, and returns
  `-EOPNOTSUPP` for VLAN/FDB/MDB/object classes (lines 149-240). This is
  frozen. The backend registers the complete `switch_type` and all ops, but
  userspace queries for those object classes will still receive
  `-EOPNOTSUPP`. `bridge2` uses standard rtnetlink + switchdev, not NETLINK
  31 objects, so bridge/VLAN/FDB control still works through
  `switch_dev.c`.
- **`switch.ko` DT match table.** The backend cannot add a compatible. It
  must reuse an existing entry. This design uses
  `"rb,switch-mt7531ae"` (`{51,39}`), the only MediaTek-family entry with an
  id below the `0x34` family cutoff and no port-id offset.
- **`airoha_eth` remains built-in but must not bind.** The board DTS replaces
  its compatible string; no kernel config change is required. The driver
  stays in `vmlinux` as dead code for this board.
- **PON is out of scope for the first wave.** The backend owns FE/QDMA/GDM
  registers, so `airoha_eth`'s PON data path cannot run concurrently. PON is
  a separate, later work package (section 12, WP8) that should implement the
  `airoha_eth_pon_*` compatibility surface inside the backend module.

---

## 2. Verdict

PONWRT's `airoha_eth` is a competent **MAC/DMA driver**, not a switch
backend. It provides the FE/QDMA/GDM engine, phylink/PCS plumbing, DSA-tag
handling and a PON data path, but it has no `switch_type`, no
`switch_mac`-private master netdev, no `ndo_fast_path_xmit`/`ndo_xmit_commit`
and no `switch_rx_fast` producer. The integrated EN7581 GSW is driven by a
separate DSA driver (`mt7530-mmio` + `mt7530`), which must not bind when the
recovered stack is used.

The recovered `switch.ko` already implements every control-plane and
accounting function that ffsw's `ffsw_core`, `ffsw_switchdev` and
`ffsw_fastpath` were built to provide. The only ffsw code worth salvaging is
its register-level MT7530/EN7581 knowledge and its tag convention.

The correct backend is therefore a new standalone module that:

1. owns FE/QDMA/GDM1/GDM4 and the GSW register window;
2. creates the `switch0` master netdev with `alloc_switchdev()` and lets
   frozen `switch.ko` create the front-panel netdevs;
3. registers a `switch_type` id 51 and implements the GSW ops;
4. implements fast TX/RX movers that speak the frozen `fp_buf` contract;
5. uses frozen `phy_helper` for the GSW PHY layer and standard phylink/PCS
   for the GDM4 2.5G port;
6. leaves PON, USB-PCS port 2 and Ethernet SFP to later work packages.

Expected phase-1 size: about **6,500-8,000 LOC** across 12-14 files,
comparable to the 18-file alder reference.

---

## 3. Board facts (summary)

Full evidence: `EVIDENCE_BOARD_DTS_FACTS.md`.

| Item | Value |
|---|---|
| SoC | Airoha EN7581, 4x A53, 512 MiB |
| FE / QDMA | `0x1fb50000` / `0x1fb54000` (LAN) / `0x1fb56000` (WAN) |
| GSW | `0x1fb58000`, 0x8000 bytes, `EN7581_GSW_RST`, match-table id 51 |
| CPU port | GSW port 6, internal fixed-link 10G to GDM1 |
| Switch user ports | ports 2/3/4 = lan2/lan3/lan4 (1G internal PHYs) |
| Internal PHY MDIO | 10, 11, 12 for ports 2, 3, 4 |
| 2.5G port | GDM4 + EN8811H at MDIO 15, `ethernet-phy-id03a2.a411`, reset GPIO31, `2500base-x` |
| Alternate 2.5G | GDM4 logical port 1 + `usb_pcs` (lan5) in the `usb-sfp` variant |
| PON | GDM2 + `pon_pcs`; EN7572 BOSA on i2c0 0x50; PON, not Ethernet SFP |
| Ethernet SFP | **none** on this board; no `sff,sfp` node |
| QDMA IRQs | qdma0: 37,55,56,57; qdma1: 38,58,59,60 |
| Reserved memory | NPU regions, qdma0-buf 32 MiB, qdma1-buf 16 MiB |
| Netdev naming implied by upstream | eth0=GDM1, eth1=GDM4 2.5G, eth2-4=switch, eth5=PON |

PHY-to-phy_helper match:

- internal GSW PHYs: generic C22; use `phy_default_ops` unless a PHY node is
  explicitly marked `"en8801"`;
- EN8811H: phy_helper only recognizes `"en8811"`, while the board DTS uses
  the standard PHY-ID compatible. The backend DTS adds `"en8811"` if
  phy_helper is chosen, or uses the in-tree `air_en8811h.ko` for GDM4.

---

## 4. `airoha_eth` capability matrix and missing contract points

Full evidence: `EVIDENCE_AIROHA_ETH_INVENTORY.md`.

### 4.1 What exists

| Area | Provides |
|---|---|
| Netdev/ring/NAPI | GDM netdev(s), 32 TX + 32 RX rings per QDMA, one NAPI per RX ring, 2 TX-IRQ NAPI queues, 4 IRQ banks |
| DMA model | page_pool RX (2 KiB / 16 KiB LRO), skb + frags TX, BQL |
| FE | full init: MACC, VIP, PSE reservations, CDM OQ map, CRSN, MC VLAN, frame sizes |
| GDM | per-port MAC config, source-port mapping, multi-netdev children, ingress STAG control |
| DSA | MTK special tag TX extraction and RX SPTAG metadata; conduit mode |
| PPE/NPU | hardware flow offload, NPU firmware, flow stats (not used by this backend in phase 1) |
| PON | GDM2/QDMA1 data path and exported controller API |
| MDIO/PHY | phylink for GDM ports; PCS providers; no SFP code |

### 4.2 What the switch backend contract needs and `airoha_eth` lacks

1. `struct switch_type` instance and `register_switch_type()`.
2. Master netdev whose `netdev_priv()` is `struct switch_mac` (GDM netdev's
   private is `airoha_gdm_dev`).
3. `ndo_fast_path_xmit(dev, fp_buf)` and `ndo_xmit_commit(dev)`.
4. `switch_rx_fast()` producer, including the one-byte port tag convention.
5. `type->port_xmit_fast` tag encoder working on `fp_buf`, not skb.
6. GSW register access, VLAN/FDB/STP/MIB/matrix ops (those live in the DSA
   driver today).
7. A hardware TX completion path that calls `switch_tx()` to wake
   `switch_port` queues.
8. PHY ops tables in the frozen `phy_helper` layout (not phylib).
9. GSW MDIO C22 access for internal PHYs, plus optional C45.

All nine are implemented by this backend, not by changing `airoha_eth`.

### 4.3 Why a hook-based binding is rejected

The original brief proposed adding `airoha_eth` hooks
(`airoha_eth_register_ffsw`-style) through
`kernel/apply_kernel_support.py`. The user directive forbids that. Even
without the directive, the hook model would be insufficient for the
recovered fast path:

- the ffsw hook passes an `sk_buff`, not an `fp_buf`; converting per frame
  would add a copy and lose the TX descriptor bookkeeping;
- the CPU conduit netdev still has `airoha_gdm_dev` private data, so
  switch.ko's master assumptions fail;
- `ndo_fast_path_xmit` cannot be installed on a static const ops table;
- a shared QDMA between two drivers has no ownership/lifetime protocol.

The standalone module avoids all four.

---

## 5. ffsw salvage list

Full evidence: `EVIDENCE_FFSW_SALVAGE.md`.

The exact PONWRT hooks were recovered from git object `b2f0001`,
`ports/xg-040g-md/patches-6.18/999-xg-040g-md-ffsw.patch`; the current kernel
source has been reverted and contains no ffsw symbol.

| Hook / artifact | Signature / call site | Use in new design |
|---|---|---|
| `airoha_ffsw_cpu_dev`, `airoha_ffsw_rx_cb` | static state in `airoha_eth.c` | **Not used**; the backend owns RX |
| `airoha_eth_register_ffsw(cpu_dev, rx_cb)` | `(net_device*, int (*)(net_device*, sk_buff*, u8))` | **Not used**; no in-tree hooks |
| RX divert in `airoha_qdma_rx_process()` | skb + `FIELD_GET(QDMA_ETH_RXMSG_SPTAG, msg0)`; return 0 consumes | Replaced by `fp_buf` + `switch_rx_fast()` |
| `select_queue` CPU-device special case | DSA-like queue mapping | Replaced by `switch_select_queue()` / backend queue map |
| `airoha_get_dsa_tag()` CPU-device case | 4-byte MTK tag -> QDMA `SP_TAG`; untagged returns `BIT(2)|BIT(3)|BIT(4)` | Reimplemented directly in descriptor `SP_TAG` |
| ffsw core/switchdev/fastpath | registry, switchN, notifier, skb RX | **Superseded by frozen `switch.ko`; do not port** |
| `ffsw_abi.h` / `ffsw_switch_hw_ops.h` | ABI mirrors | **Superseded by `switch/switch.h`** |
| `mt7530-ffsw.c` helpers | GSW setup, matrix, VLAN, FDB, STP, MIB, link, MTU | **Primary salvage source** for `en7581_gsw.c` and `en7581_switch_ops.c` |
| `ffsw_mt7530.c` port provider | netdevs eth2-4, phylink, per-port parent device for `of_node`, `ros-name`, `sptag & 0x7` | **Salvage concepts**, not the DSA/ffsw-core parts |
| `mt7530-mmio.c` ffsw compatible | `"airoha,en7581-ffsw"` attach/detach | **Not used**; DSA must not bind |

What switch.ko does natively and must not be duplicated: type registry, DT
match, master/port netdev creation, ndo/ethtool ops, switchdev VLAN/FDB/STP/
bond handling, NETLINK 31 framing, `switch_rx_fast` dispatch, `switch_tx`
accounting and wakeups, lifecycle.

---

## 6. Recommended architecture

### 6.1 Layering

```
+--------------------------------------------------------------+
| /nova/bin/net, bridge2, routing, firewall (userspace)        |
+--------------------------------------------------------------+
| bridge2 (built-in) | packet_hook (frozen) | switch.ko (frozen)|
|  rtnetlink/switchdev  fast_path_* / skb_bin  switch_type ops  |
+--------------------------------------------------------------+
|                 en7581_fp.ko (new, this design)              |
|  switch_type id 51 | master switch0 | GSW regs | FE/QDMA     |
|  fp_buf TX/RX movers | phy_helper glue | phylink/PCS (GDM4)  |
+--------------------------------------------------------------+
| EN7581: FE, QDMA0, GDM1, GDM4, GSW, GSW-MDIO, eth_pcs        |
+--------------------------------------------------------------+
```

`phy_helper.ko` is called only through its existing exported ops and lifecycle
(`phy_default_ops`, `phy_en8811_ops`, `phy_setup`, `phy_enable/disable`,
`phy_get_ops_from_dt`); the backend never edits it.

### 6.2 Netdev model and naming

| Netdev | Private data | Created by | Role |
|---|---|---|---|
| `switch0` | `struct switch_mac` (0x5380) | backend, `alloc_switchdev(0, 0x5380, 4)` | switch.ko master; hardware TX/RX conduit |
| `eth0` | backend `en7581_gdm` | backend | GDM1 CPU conduit / naming / management flood TX; RX is claimed by the switch |
| `eth1` | backend `en7581_gdm` | backend | GDM4 EN8811H 2.5G (lan1); packet_hook direct fast path |
| `eth2`..`eth4` | `struct switch_port` | frozen `switch_port_create()` | GSW ports 2/3/4 (lan2-lan4) |
| `eth5` | backend `en7581_gdm` | backend (WP8) | GDM2 PON |

Creating eth0 and eth1 before `switch_init_of()` guarantees that switch.ko's
`alloc_etherdev_mqs()` ports receive eth2-eth4, matching the naming already
documented in `airoha_eth.c`. Port `of_node` carries
`ros-name = "lan2".."lan4"` for RouterOS userspace.

### 6.3 Master netdev

- `alloc_switchdev(0, sizeof(struct switch_mac)=0x5380, 4)`, set
  `dev->l2mtu`, `watchdog_timeo`, `pcpu_stat_type =
  NETDEV_PCPU_STAT_TSTATS`, ethtool ops, backend `net_device_ops`, then
  `register_netdevice()`.
- `netdev_ops`:
  `.ndo_open` / `.ndo_stop` -> backend hardware up/down + `switch_start()` /
  `switch_stop()`;
  `.ndo_start_xmit` -> backend slow skb TX;
  `.ndo_fast_path_xmit` -> backend `fp_buf` TX;
  `.ndo_xmit_commit` -> idempotent doorbell (see 9.3);
  `.ndo_select_queue = switch_select_queue`;
  `.ndo_change_mtu = switch_change_mtu`, `.ndo_change_l2mtu` -> backend MTU +
  `switch_change_l2mtu`;
  `.ndo_do_ioctl = switch_ioctl`, `.ndo_eth_ioctl = switch_eth_ioctl`,
  `.ndo_siocdevprivate = switch_siocdevprivate`;
  `.ndo_set_mac_address = switch_set_mac_address`,
  `.ndo_validate_addr = eth_validate_addr`;
  `.ndo_tx_timeout = switch_tx_timeout`;
  `.ndo_get_stats64 = fast_path_get_stats64`.
- After `switch_init_of()` succeeds, allocate `pcpu_sw_netstats` for every
  port netdev that has `pcpu_stat_type == NONE` (frozen switch.ko's
  `alloc_etherdev_mqs()` does not request tstats; `switch_rx_fast()` and
  `switch_port_xmit()` call `dev_sw_netstats_*_add()`). This mirrors alder's
  `alder_dp_init_port_stats()`; without it the first frame crashes.
- Call `fast_path_update_stats(dev)` for the master, every port dev and every
  backend GDM netdev so packet_hook switches `dev->fp.xmit` from the regular
  path to `fast_path_tx_queue`.

### 6.4 Switch ports

Frozen `switch_init_of(mac, switch_node, data)` does the work:
`switch_init_add_overhead()` resolves type id 51, allocates rings/FDB, walks
the switch node's direct children, calls `switch_port_create()` for each and
then `type->init(mac)`. The backend must ensure:

- the switch node's children are only `port@2`, `port@3`, `port@4`,
  `port@6`;
- `port@6` has `hidden;` so no netdev is created and it is registered as the
  CPU port (id 6);
- user port nodes have `reg`, `phy = <&gsw_phyN>` and `ros-name`;
- `type->init()` sets each port's `phy.ops` and programs the GSW CPU port.
  The master `mac->mii` must be wired to the GSW indirect MDIO accessors
  (`mdio_read`/`mdio_write`) with `mii.dev = switch0`; frozen
  `switch_port_create()` then installs `switch_port_mdio_read/write` on each
  port and `switch_init_of_port()` takes `phy_id` from the PHY node's `reg`.

### 6.5 GDM4 direct ports

GDM4 is outside the GSW. The backend creates eth1 (EN8811H) as a normal
netdev with its own `ndo_fast_path_xmit`/`ndo_xmit_commit`; RX is delivered to
`fast_path_rx_noinvalidate_nostats(eth1, fpb)`. This lets packet_hook forward
between lan1 and the switch ports without involving `switch.ko` for the GDM4
side. Recommended GDM4 link stack: standard phylink + `PCS_AIROHA_AN7581`
(`eth_pcs`) + in-tree `air_en8811h.ko`, as the upstream driver does. If the
RouterOS PHY semantics (LEDs, vendor EEPROM, force modes) prove necessary,
WP5 can switch GDM4 to frozen `phy_helper` ops using an `"en8811"` DT
compatible; the MAC path is independent of that choice.

The alternate `usb-sfp` logical port (lan5, `usb_pcs`) is deferred to WP8.

### 6.6 PON

Phase 1 does not initialize QDMA1, GDM2, `pon_pcs` or the EN7572. WP8 adds
GDM2 and implements the `<linux/airoha-eth.h>` PON entry points
(`airoha_eth_pon_register_controller`, `_configure`, `_xmit_control`,
`_replace_flows`, stats) inside the backend so the PONWRT `airoha-xpon`
driver can bind unchanged. This is a product-scope decision, not a technical
blocker; it must be resolved before the board loses PON.

WP8 has one build-system precondition: while `CONFIG_NET_AIROHA=y`, the
built-in driver already exports the `airoha_eth_pon_*` names. The WP8 build
must set `CONFIG_NET_AIROHA=n` (removing the dead driver and its exports) or
the backend must use a different, privately named PON API with a thin
in-module adapter. Disabling `CONFIG_NET_AIROHA` also removes the need for
the DTS compatible swap, but it is a config change that must be sequenced
with the integration wave.

### 6.7 Rejected alternatives

| Alternative | Why rejected |
|---|---|
| Patch `airoha_eth.c` with ffsw-style hooks + exports | Forbidden by directive; insufficient `fp_buf`/master-private contract; shared-QDMA ownership |
| Link against built-in `airoha_eth` | Helpers not exported; built-in, not a module |
| Reuse `airoha_eth` GDM netdevs and swap ops | `netdev_ops` is static const; private data is `airoha_gdm_dev`, not `switch_mac` |
| Keep DSA and layer switch.ko on top | Two switch owners for the same GSW; DSA creates the port netdevs switch.ko needs; register conflicts |
| Use NETLINK 31 only, no switchdev | Frozen switch.ko returns `-EOPNOTSUPP` for object classes; bridge2 uses switchdev |

---

## 7. Contract mapping: `struct switch_type`

### 7.1 Instance fields

| Field | Value | Rationale |
|---|---|---|
| `id` | 51 (0x33) | Matches `"rb,switch-mt7531ae"` data `{51,39}`; below the `0x34` cutoff and no port-id offset |
| `tx_reserve` | 1 | One in-flight buffer reserved per port, like alder |
| `overhead` | 0 | MTK special tag travels in the QDMA descriptor, not in frame headroom |
| `flags` | 1 | `supports_gmii` for port `mii_if_info` |
| `max_l2mtu` | 9198 | RouterOS/alder value; validate against GSW max frame (hardware supports ~9220) |
| `fdb_size` | 0 | FDB lives in hardware; no software hash |
| `bond_count` | 0 | Bonding delegated to switch.ko core; no per-chip bond slots in phase 1 |
| `vlan_bitmap_size` | 0 | Same as alder; per-VLAN STP storage disabled |
| `flags2` | 0 | Build queue/stat bitmaps normally |
| `queue_map` | `en7581_queue_map` | 4 entries `{0,0}..{0,3}` + 0xffff sentinel; master has 4 queues |
| `phy_ops` | `&en7581_switch_type.phy_ops_store` | phy_helper ABI |
| `phy_ops_store.default_ops` | `&phy_default_ops` | frozen phy_helper export |

### 7.2 Ops table

Every member is listed. "NULL" is deliberate and matches the alder precedent
where the vendor left the slot unset.

| Op (offset) | EN7581 mechanism / value |
|---|---|
| `set_bandwidth` (+0x48) | NULL |
| `set_switched` (+0x50) | Rebuild GSW PCR matrix and MFC flooding from the `set`/`clr` bitmaps: CPU port + members; `mt7530_ffsw_set_port_matrix()` sequence |
| `set_isolation` (+0x58) | NULL; core tracks isolation and `set_switched` applies the resulting matrix |
| `set_enabled` (+0x60) | GSW port enable/disable: PMCR force TX/RX/speed, PCR matrix, PSC SA_DIS, PVID; hidden CPU port no-op |
| `set_mac_address` (+0x68) | NULL (GSW ports have no per-port MAC) |
| `port_xmit` (+0x70) | Slow skb TX: linearize/copy skb into an skb_bin buffer, encode `SP_TAG=(tpid<<8)|(1<<port)`, enqueue QDMA0 TX to GDM1, return 1 |
| `port_xmit_fast` (+0x78) | Latch `{port, tpid}` in per-CPU backend state; return 0 (alder contract) |
| `link_changed` (+0x80) | Read `phy->settings.status`, program PMCR speed/duplex/pause, `netif_carrier_on/off` |
| `info` (+0x88) | Copper/no-SFP marker (`reserved2+4 = 0`); return 0 |
| `set_stp` (+0x90) | GSW port STP state (SSP/PSC sequence from `mt7530_ffsw_stp_set`) |
| `set_bridge` (+0x98) | NULL in phase 1; bridge membership is applied through PCR/PVID ops |
| `set_aging` (+0xa0) | `MT7530_AAC` aging count |
| `set_opts` (+0xa8) | Port acceptable-frame/learning knobs via PVC/PSC; no-op for untouched bits |
| `port_flush` (+0xb0) | ATU flush for the port |
| `port_add_vlan` (+0xb8) | GSW VTU add (`mt7530_ffsw_vlan_add`) |
| `port_del_vlan` (+0xc0) | GSW VTU delete (`mt7530_ffsw_vlan_del`) |
| `port_set_vlan_opts` (+0xc8) | PVID, acceptable frames, ingress filtering (`mt7530_ffsw_set_pvid/frame_types/ingress_filtering`) |
| `flush_vlan` (+0xd0) | NULL (alder NULL) |
| `mdb_set` (+0xd8) | NULL in phase 1; GSW MFC default flooding provides coverage |
| `mdb_update` (+0xe0) | NULL |
| `update_mc_flooding` (+0xe8) | NULL |
| `bond_flush` (+0xf0) | NULL |
| `bond_add` (+0xf8) | NULL |
| `bond_set_state` (+0x100) | NULL |
| `fdb_set` (+0x108) | ATU write (`mt7530_ffsw_fdb_add/add_static`) |
| `fdb_get` (+0x110) | NULL (alder NULL) |
| `init` (+0x118) | GSW soft init; per-port PHY ops/MDIO; CPU port SPTAG; MIB reset. Called by `switch_init_add_overhead()` after port creation |
| `cleanup` (+0x120) | Disable ports, flush ATU, release no memory |
| `reset` (+0x128) | GSW soft reset + static config; called by `switch_pre_start()` |
| `check` (+0x130) | Read GSW chip/version ID; return 0/-ENODEV |
| `stop` (+0x138) | Disable all GSW MACs/ports |
| `rx` (+0x140) | Slow skb RX: return the port byte stashed in `skb->cb[0]` by the mover (control frames only) |
| `rx_fast` (+0x148) | `port = *(u8*)fp_buf_addr(fpb); fpb_pull(fpb, 1); return port;` |
| `set_l2mtu` (+0x150) | GSW max frame size + GDM1/GDM4 frame size |
| `set_mirror` (+0x158) | NULL in phase 1 |
| `set_mirror_port` (+0x160) | NULL |
| `read` (+0x168) | 32-bit GSW register read, bounded 0..0x7ffc |
| `write` (+0x170) | 32-bit GSW register write, bounded |
| `update_stats` (+0x178) | Refresh GSW MIB counters into each `switch_port+0x318` stat block; phase 1 subset, all-valid bits for implemented counters |
| `dump` (+0x180) | NULL |
| `dump2` (+0x188) | NULL |
| `self_test` (+0x190) | NULL |
| `ioctl` (+0x198) | NULL (userspace scan finds no 0x89F0.. user) |
| `reserved_1a0/1a8` | NULL |
| `phy_ops_store` (+0x1b0) | `default_ops = &phy_default_ops` |

Notes:

- `set_switched` may be NULL if phase-1 bridge testing shows that
  `switch_port_obj_add()` already programs PCR/VLAN correctly. The design
  keeps it because isolation/bond teardown calls it.
- `vlan_bitmap_size=0` means `switch_port_sync_stp()` warns if a non-zero VID
  path is used. This matches alder; `bond_set_state` is NULL so the core's
  per-VLAN replay loop is not entered.
- `update_stats` is the only op whose complete implementation depends on the
  vendor stat-block item layout; WP4 should ship the counters RouterOS
  actually reads first (packets/bytes/drops/errors), with the remaining bits
  marked invalid.
- Compile-time ABI asserts (offsetof of every member above) belong in WP0 so
  a switch.h drift is caught immediately.

### 7.3 Registration sequence

1. Module init: validate ABI, `register_switch_type(&en7581_switch_type)`
   (id 51).
2. Probe: FE/QDMA/GSW hardware init, create `switch0` and put `mac->dev` in it;
   `register_netdevice(switch0)`; `switch_init_of(mac, gsw_node, data)`.
   `switch_init_of` sets `mac->id=51`, `mac->variant=39` from
   `"rb,switch-mt7531ae"` and calls `type->init`.
3. First port open: `dev_open(switch0)` -> backend brings GDM1/QDMA0 up ->
   `switch_start(mac)` -> `type->reset` -> port enable.
4. Module exit: `switch_cleanup(mac)`, unregister netdevs,
   `unregister_switch_type()`.

---

## 8. RX path design (frozen packet_hook + switch.ko)

### 8.1 Buffer allocation

- Every QDMA RX descriptor owns one `skb_bin_alloc_buffer(GFP_ATOMIC |
  __GFP_NOWARN)` buffer.
- `skb_bin_request(ifname, l2mtu + 0x52)` is called on master/eth0/eth1 open
  so the bin class covers jumbo frames; the backend records the requested
  maximum and maps `min(ksize(buf), requested)` bytes.
- DMA map address = `buf + 0x40` (DMA_FROM_DEVICE); the QDMA descriptor
  `ctrl.len` is the mapped capacity; `addr` is the DMA address; `data` is the
  next descriptor index.
- No page_pool, no `napi_build_skb`, no `skb_mark_for_recycle`. This is the
  backend-side ownership fix required by the frozen layer.

### 8.2 Completion

For each descriptor with `QDMA_DESC_DONE_MASK`:

1. `dma_sync_single_for_cpu()` then `dma_unmap_single(FROM_DEVICE)` with the
   stored map length.
2. `len = FIELD_GET(QDMA_DESC_LEN_MASK, ctrl)`; clamp to the buffer capacity.
3. Decode source GDM from msg1 `SPORT` (`0x10..0x14` GDM1, `0x18/0x19`
   GDM4, `0x2..0x4` GDM2 per `airoha_en7581_get_dev_from_sport()`).
4. **GSW frame (GDM1):**
   - `sptag = FIELD_GET(QDMA_ETH_RXMSG_SPTAG, msg0)` (bits 21:14);
   - write `(u8)(sptag & 0x7)` at `base + 0x3f`;
   - `fp_buf_set(&fpb, base + 0x3f, len + 1)`;
   - `switch_rx_fast(mac, &fpb)`.
   `type->rx_fast()` reads the byte at `base+0x3f`, pulls one byte back to
   `base+0x40`, and returns the port id. `switch_rx_fast()` accounts the frame
   on the port device and calls `fast_path_rx_noinvalidate_nostats()`.
5. **GDM4 frame:** `fp_buf_set(&fpb, base + 0x40, len)`;
   `dev_sw_netstats_rx_add(eth1, len)`; `fast_path_rx_noinvalidate_nostats(eth1, &fpb)`.
6. **GDM2/PON:** not initialized in phase 1; drop and count.
7. Refill the slot with a fresh skb_bin buffer, map it, publish the descriptor
   and ring `REG_RX_CPU_IDX(qid)`.

### 8.3 Why every free gets the base

The frozen packet_hook `skb_bin_free_buffer(addr)` computes
`kfree(addr & ~skb_bin_state.mask)` with mask `0x7ff` (current reconstructed
code). All skb_bin allocations are >= 2048 bytes and 2048-aligned, so:

- GDM1: `base+0x3f` -> mask -> `base`;
- after a handler pulls VLAN/PPPoE/IP headers: `base+0x40+N` -> mask -> `base`;
- TX: the backend stores the exact `fp_buf.buf` word and frees
  `fp_buf_addr()` = `base` -> mask is a no-op.

The backend must never hand out a page address or a pointer not returned by
`skb_bin_alloc_buffer()`. If a future packet_hook changes the mask semantics,
the backend is still correct because it always passes base addresses from its
own bookkeeping, and only packet_hook/handlers produce interior RX pointers.

### 8.4 RX queue selection

The FE delivers GDM ingress to PSE ports. The backend configures GDM1 and
GDM4 forwarding (`GDM_OCFQ/MCFQ/BCFQ/UCFQ`) to `FE_PSE_PORT_CDM1` (0), and
keeps the default CDM1 OQ map. **All 32 RX rings are initialized** (as
`airoha_eth` does) so whichever ring the QDMA selects is valid. The RX mover
dispatches per descriptor by source GDM, so ring assignment does not affect
correctness. This is the main hardware hypothesis to validate in WP1.

---

## 9. TX path design

### 9.1 Port-to-master fast path

1. packet_hook handler returns an egress `net_device *` (or bridge2 calls the
   port's fast xmit).
2. `fast_path_tx()` -> port dev `ndo_fast_path_xmit` =
   `switch_port_xmit_fast()`.
3. `switch_port_xmit_fast()` calls `type->port_xmit_fast(port, fpb,
   iso_ctx)`, which stores `{port->id, tpid}` in per-CPU backend state and
   returns 0.
4. `switch_port_xmit_fast()` calls `mac->dev->ndo_fast_path_xmit(switch0,
   fpb)`.
5. The backend builds one QDMA0 TX descriptor:
   - `msg0`: `CHAN = qid/8`, `QUEUE = qid%8`,
     `SP_TAG = (tpid << 8) | (1 << port)`; no checksum/TSO for forwarded
     frames;
   - `msg1`: `FPORT = FE_PSE_PORT_GDM1` (1), `METER = 0x7f`, `NBOQ = 0`;
   - `addr` = `dma_map_single(fpb_addr, fp_buf_len)`;
   - store the exact tagged `fpb->buf` word in the descriptor bookkeeping;
   - pad short frames to `ETH_ZLEN` in place (the skb_bin allocation always
     has room) before mapping, so the GSW never sees a runt;
   - advance producer, ring `REG_TX_CPU_IDX(qid)` **immediately** (see 9.3);
   - return 1.
6. `switch_port_xmit_fast()` pushes one ring slot for the port and applies
   its queue budget.

`tpid` is 0 for an untagged frame, 1 for an 0x8100 VLAN header, 2 for 0x88a8,
selected by inspecting the EtherType at offset 12. This is the same 16-bit
value ffsw/`airoha_get_dsa_tag()` produced; only the transport changes (no
4-byte in-frame insertion).

### 9.2 Slow skb path

- Port `ndo_start_xmit` = `switch_port_xmit()` (or the legacy
  `switch_port_fast_path_start_xmit()`); both call the backend
  `type->port_xmit()`.
- The backend copies the skb linear data (and pads to 64 B if needed) into a
  fresh skb_bin buffer, then uses the same descriptor builder as 9.1 with the
  port id known directly.
- Completion frees the bin buffer; `switch_tx()` is called for wakeups.
- This copy path is not performance-critical; it exists for correctness and
  for management traffic.

### 9.3 Doorbell vs. the frozen commit contract

The frozen `packet_hook` drains the per-CPU `xmit_switched[]` list **only in
`fast_path_start_xmit()`** (`fastpath.c` `fp_xmit_commit_flush()`); the
forwarding path `fast_path_tx()` -> `ndo_fast_path_xmit()` does not drain it.
If the backend deferred the doorbell to `ndo_xmit_commit`, forwarded frames
would never be transmitted.

Backend adaptation (no frozen-layer change):

- `ndo_fast_path_xmit()` rings `REG_TX_CPU_IDX(qid)` immediately for each
  frame or each small burst (threshold tunable). Correctness first; batching
  is a later optimization.
- `ndo_xmit_commit()` is implemented as an idempotent "flush if pending"
  doorbell, but the backend does not rely on it. It does not append to
  `per_cpu_fp_state.xmit_switched[]`, avoiding stale netdev pointers that the
  frozen layer would never drain on the forwarding path. The slot is still
  present and callable if `fast_path_start_xmit()` runs.
- The port ndo selection in `switch_port_create()` sees both
  `ndo_fast_path_xmit` and `ndo_xmit_commit`, so it picks the fast variants.

This is the one place where the backend deliberately does not mimic alder's
deferred-commit model; the reason is the frozen packet_hook drain point, and
it is invisible to switch.ko.

### 9.4 TX completion

- QDMA TX completion is polled by the TX-IRQ NAPI (or the RX NAPI for
  simplicity in phase 1).
- For each completion: unmap, `skb_bin_free_buffer(base)` using the stored
  exact base, accumulate `(queue, count)`, then call
  `switch_tx(mac, queue, count)` once per run. `switch_tx()` decrements
  `switch_port.in_transmit` and wakes the port queue.
- Do not call `netdev_tx_completed_queue()` for switch.ko port devices; they
  are `IFF_NO_QUEUE` and use switch.ko's own accounting. The backend's own
  eth0/eth1 devices may use BQL if they use the skb path; phase 1 keeps them
  simple.

### 9.5 eth0 management TX

eth0 (GDM1 conduit) is not used by switch.ko, but RouterOS/management may
transmit on it. Its `ndo_start_xmit` sends with
`SP_TAG = BIT(2)|BIT(3)|BIT(4)` (flood to the three front-panel ports) when
the frame carries no MTK tag, matching ffsw's untagged-CPU behavior. This
keeps `eth0` useful without a DSA tag driver.

---

## 10. DT binding proposal

### 10.1 Compatibles

| Node | Compatible | Purpose |
|---|---|---|
| Ethernet resource container | `"rb,eth-en7581-fp"` | New backend platform driver; deliberately not `"airoha,en7581-eth"` so the built-in upstream driver does not bind |
| Switch data node | `"rb,switch-mt7531ae"` | Frozen switch.ko match entry `{51,39}`; no driver binds it; referenced by phandle |
| GSW PHYs | `"ethernet-phy-ieee802.3-c22"` (+ `"en8801"` only if using phy_airoha_ops) | switch.ko PHY address/ops selection |
| EN8811H | `"en8811"`, `"ethernet-phy-id03a2.a411"` | phy_helper selector + standard PHY-ID match |
| GDM4 netdev | `"airoha,eth-port"` (reused as data) | Backend child parser; upstream driver never binds |
| PON (WP8) | existing `airoha,an7581-xpon-mac`, `pon_pcs` | unchanged |

### 10.2 Node layout

The base `an7581.dtsi` already defines labels `eth` and `switch`; the board
DTS overrides them. The switch node's old `ports { }` and `mdio { }`
containers must be removed with `/delete-node/`, then the direct port
children added, because frozen `switch.ko` requires every direct child to be
a port node with a `reg`.

```
soc {
    eth: ethernet@1fb50000 {
        compatible = "rb,eth-en7581-fp";
        reg = <0x0 0x1fb50000 0x0 0x2600>,
              <0x0 0x1fb54000 0x0 0x2000>,
              <0x0 0x1fb56000 0x0 0x2000>;
        reg-names = "fe", "qdma0", "qdma1";
        resets = ...;                    /* same 8 lines as PONWRT */
        reset-names = ...;
        interrupts = ...;                /* same 10 IRQs */
        memory-region = <&qdma0_buf>, <&qdma1_buf>;
        memory-region-names = "qdma0-buf", "qdma1-buf";
        pinctrl-names = "default";
        pinctrl-0 = <&mdio_pins>;        /* moved from the switch node */
        switch = <&switch>;              /* phandle to the data node */
        status = "okay";

        mdio {
            #address-cells = <1>;
            #size-cells = <0>;
            gsw_phy2: ethernet-phy@a { reg = <10>; #phy-cells = <0>; ... };
            gsw_phy3: ethernet-phy@b { reg = <11>; #phy-cells = <0>; ... };
            gsw_phy4: ethernet-phy@c { reg = <12>; #phy-cells = <0>; ... };
            en8811: ethernet-phy@f {
                compatible = "en8811", "ethernet-phy-id03a2.a411";
                reg = <15>;
                reset-gpios = <&en7581_pinctrl 31 GPIO_ACTIVE_LOW>;
                reset-assert-us = <10000>;
                reset-deassert-us = <20000>;
                #phy-cells = <0>;
            };
        };

        gdm1: ethernet@1 { compatible = "airoha,eth-mac"; reg = <1>; ... };
        gdm4: ethernet@4 {
            compatible = "airoha,eth-mac"; reg = <4>;
            pcs-handle = <&eth_pcs>;
            status = "okay";
            lan1: ethernet-port@0 {
                compatible = "airoha,eth-port"; reg = <0>;
                phy-handle = <&en8811>; phy-mode = "2500base-x";
                ros-name = "lan1";
                nvmem-cells = <&macaddr_factory_3e 2>;
                nvmem-cell-names = "mac-address";
                status = "okay";
            };
        };
    };

    &switch {
        compatible = "rb,switch-mt7531ae";
        /delete-node/ ports;
        /delete-node/ mdio;
        nvmem-cells = <&macaddr_factory_3e 2>;
        nvmem-cell-names = "mac-address";
        status = "okay";

        port@2 { reg = <2>; phy = <&gsw_phy2>; ros-name = "lan2"; };
        port@3 { reg = <3>; phy = <&gsw_phy3>; ros-name = "lan3"; };
        port@4 { reg = <4>; phy = <&gsw_phy4>; ros-name = "lan4"; };
        port@6 { reg = <6>; hidden; };
    };
};
```

The GSW node must not be a child of the ethernet node with a 1-cell parent:
keeping it under `soc` preserves the 2-cell addressing and lets the backend
ioremap it via the phandle.

### 10.3 Deltas against PONWRT's board DTS

1. `ethernet@1fb50000`: replace `"airoha,en7581-eth"` with
   `"rb,eth-en7581-fp"`; add `switch = <&gsw>`; move `mdio_pins` here.
2. `switch@1fb58000`: replace `"airoha,en7581-switch"` with
   `"rb,switch-mt7531ae"`; delete the `ports { }` and `mdio { }` containers;
   expose `port@2/3/4/6` as direct children; add `phy = <...>`,
   `#phy-cells = <0>` on PHY nodes, `hidden` on port 6, and `ros-name`.
3. MDIO PHY nodes move under the new `mdio` container of the ethernet node.
4. EN8811H gains `"en8811"` and `#phy-cells = <0>`.
5. `gdm4` stays as in PONWRT; the backend parses `ethernet-port@0` and adds
   eth1. `usb-sfp` variant is untouched but disabled in the phase-1 profile.
6. PON nodes remain in DT but their consumers are deferred; GDM2 is not
   registered by the phase-1 backend.
7. `ros-name` is added to every front-panel port; `openwrt,netdev-name` is
   kept for the PONWRT userspace build.

### 10.4 Why not add a new switch.ko compatible

`switch/switch_type.c` is frozen and has no extension hook. Reusing
`"rb,switch-mt7531ae"` is legitimate: the EN7581 GSW is an MT7531-family
register interface (`mt753x_table[ID_EN7581]` uses the MT7531 indirect PHY
accessors), the data `{51,39}` selects a type id the backend registers, and
no other backend in this build claims id 51.

---

## 11. Module layout

Directory: `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/en7581_fp/`

| File | Purpose |
|---|---|
| `Makefile`, `Kconfig` | external module, `KBUILD_EXTRA_SYMBOLS` for switch/packet_hook/phy_helper |
| `en7581_fp.h` | module state, GDM/switch/pcpu structs, shared prototypes |
| `en7581_regs.h` | FE/GDM/QDMA/GSW register map, descriptor and message fields, derived from `airoha_regs.h` and `mt7530.h` |
| `en7581_abi_check.c` | compile-time asserts for `struct switch_type` offsets and `struct switch_port`/`switch_mac` sizes |
| `en7581_main.c` | platform driver, probe/remove, resource acquisition, reset/clock, global state, module init/exit |
| `en7581_dts.c` | DT parse: gdm children, ports, mdio, MAC/NVMEM, switch phandle |
| `en7581_hw.c` | FE init, PSE reservations, GDM MAC config, frame sizes, resets |
| `en7581_qdma.c` | QDMA register access, IRQ banks, NAPI setup, global init |
| `en7581_ring.c` | TX/RX ring allocation, descriptor fill/refill, DMA map |
| `en7581_txrx.c` | TX enqueue/completion, RX completion, commit/doorbell, port latch |
| `en7581_dp.c` | switch0 master, eth0/eth1 netdevs, open/stop, ethtool, pcpu stats |
| `en7581_gsw.c` | GSW regmap, MDIO C22/C45, chip init/reset, CPU port SPTAG, PCR/VLAN/ATU/MFC/MIB primitives |
| `en7581_switch_ops.c` | static `switch_type` instance and all ops |
| `en7581_phy.c` | phy_helper glue, PMCR link programming, GDM4 phylink/PCS |
| `en7581_stats.c` | MIB -> switch_port stat-block mapping |
| `en7581_pon.c` | WP8 only: GDM2/QDMA1 + `airoha_eth_pon_*` compatibility |
| `dts/en7581-nokia-xg-040g-md-ros.dts` | board DTS from section 10 |
| `NOTES.md` | bring-up log, register dumps, acceptance results |

Do not create files outside this directory except the DTS and build-list
entries.

---

## 12. Work-package split

LOC are implementation estimates for phase 1 (no PON, no USB-PCS lan5, no
SFP, no LRO/QoS/mirror/MDB/bond).

| WP | Files | Est. LOC | Depends on | Deliverable / exit criterion |
|---|---|---:|---|---|
| WP0 | `en7581_fp.h`, `en7581_regs.h`, `en7581_abi_check.c`, Makefile/Kconfig, stub main | 900 | none | Module builds and loads; ABI asserts pass; no unresolved symbols; `modinfo depends=packet_hook,switch,phy_helper` |
| WP1 | `en7581_main.c`, `en7581_dts.c`, `en7581_hw.c` | 1500 | WP0 | Probe ioremaps FE/qdma0/qdma1/GSW, releases resets, runs FE init, parses GDM/switch DT; register readback matches PONWRT driver dump |
| WP2 | `en7581_qdma.c`, `en7581_ring.c` | 1600 | WP1 | QDMA0 IRQ banks + NAPI; all 32 RX rings and 4 TX rings allocated; descriptor publication/refill works in a loopback test |
| WP3 | `en7581_txrx.c`, `en7581_stats.c` | 1200 | WP2 | TX/RX movers compile and pass a synthetic descriptor test; skb_bin base bookkeeping verified |
| WP4 | `en7581_gsw.c`, `en7581_switch_ops.c` | 1800 | WP1 (headers stable) | `switch0` + eth2-4 enumerate; switch_type id 51 registered; GSW MDIO scan sees PHYs 10-12 and 15; PCR/VLAN/ATU ops exercised |
| WP5 | `en7581_dp.c`, `en7581_phy.c` | 1200 | WP3, WP4 | Master/eth0/eth1 open; PHY link decode; ping across lan2-lan4 and lan1; packet_hook counters move |
| WP6 | DTS, build_all/verify/module Makefile entries | 450 | WP5 contract stable | New DTB boots; all modules load in order; verify.sh PASS with the new module |
| WP7 | NOTES, test matrix, register-dump tools, acceptance | 400 | all | End-to-end acceptance on the real board (section 14) |
| WP8 | `en7581_pon.c`, qdma1/GDM2 | 1500 | WP5 | PON controller binds; `pon0` up; O5 and OMCI traffic; product decision required |

Parallelization: WP0 is the gate. After WP1's register headers stabilize,
WP2 (QDMA) and WP4 (GSW) can run in parallel; WP3 follows WP2; WP5 joins
WP3+WP4. WP6 can start as soon as the compatible/DT contract in section 10 is
accepted.

Order of merge: WP0 -> WP1 -> (WP2 || WP4) -> WP3 -> WP5 -> WP6 -> WP7;
WP8 only after the phase-1 acceptance.

---

## 13. Build and wiring

### 13.1 In-tree patch list

**None.** By directive, `kernel/apply_kernel_support.py` is not extended and no
`airoha_eth.c`/`airoha_ppe.c`/`airoha_npu.c` patch is authored. The only
kernel-tree addition is the board DTS file (and its one-line DTS `Makefile`
entry, or the project's existing DTS apply path). The previously proposed
`airoha_eth_register_ffsw`-style hook patch is explicitly withdrawn.

- External module pattern copied from `alder_eth/Makefile`; one `en7581_fp.ko`.
- `KBUILD_EXTRA_SYMBOLS`: `switch/Module.symvers`,
  `packet_hook/Module.symvers`, `phy_helper/Module.symvers`.
- `build_all.sh` / `verify.sh`: append `en7581_fp` to the module list and use
  the multi-symvers form already introduced for alder_eth. This is the only
  change outside the new directory, and it must be sequenced after the
  concurrent Stage-A agent finishes editing those scripts.
- Kernel config: **no change required** for phase 1. `CONFIG_NET_AIROHA=y`
  stays; its driver simply does not match the new DTS. `CONFIG_NET_DSA_MT7530_MMIO=y`
  stays; no node matches `"airoha,en7581-switch"` after the DTS delta.
  `CONFIG_AIR_EN8811H_PHY=m` must be enabled for eth1. The current
  `ros-kernel/.config` has it as `=m`, but the PONWRT target `config-6.18`
  dump does not list it, so the final integration config must be verified
  before the GDM4 PHY can bind.
- DTS wiring: add
  `arch/arm64/boot/dts/airoha/en7581-nokia-xg-040g-md-ros.dts` and one
  `dtb-$(CONFIG_ARCH_AIROHA) += ...` line, or install it through the project's
  DTS apply script. This is the only kernel-tree file addition permitted by
  the directive (its DTS).
- Module load order: `packet_hook` -> `switch` -> `phy_helper` ->
  `en7581_fp`. `modinfo depends` enforces it.

---

## 14. Validation plan

QEMU cannot model EN7581; all hardware validation is on the real board.
Static/compile checks come first.

1. **Build/ABI**: module builds with `W=1`, zero new warnings; only expected
   imports from the three frozen modules; `nm -S` shows the `switch_type`
   object at the expected size (0x200) and ops relocations; all ABI asserts
   pass.
2. **Register bring-up**: read FE/GDM/QDMA/GSW ID and config registers after
   probe; compare against a PONWRT stock-boot dump of the same board. GSW
   MDIO scan must find PHYs 10, 11, 12 and 15.
3. **Loopback**: use the GDM2/GDM4 loopback or an external loop plug to prove
   QDMA RX descriptor completion and TX doorbell before touching the switch.
4. **Switch port enumeration**: `switch0`, `eth2`, `eth3`, `eth4` appear;
   `ros-name` is present; ethtool reports link/speed on each.
5. **Data path**:
   - lan2 -> lan3 ping: ingress GSW port 2 -> GDM1 -> switch_rx_fast ->
     bridge/IP handler -> port 3 fast xmit -> GDM1 -> GSW port 3.
   - lan1 -> lan2 ping: GDM4 eth1 -> packet_hook -> GSW port fast xmit.
   - fast-path counters (`/sys/kernel/debug`/sysfs `fp_*`) increase; no
     `skb_bin_free_buffer` warnings; no kmemleak growth.
6. **Stress**: bidirectional line-rate for 10 minutes on lan2-lan4, then
   jumbo frames (l2mtu 9k), VLAN-tagged frames, and a bridge with
   `bridge2`/switchdev VLAN/FDB events.
7. **Negative**: module unload/reload, port down/up, MTU changes, cable
   plug/unplug; verify no stale doorbell, no stuck queue, no UAF.
8. **Userspace**: `/nova/bin/net` sees the ports; NETLINK 31 switch/port
   GET/SET echoes; known frozen limitation for object classes documented.

---

## 15. Risks and mitigations

| # | Risk | Impact | Mitigation |
|---|---|---|---|
| 1 | FE delivery without PPE: GDM forwarding to `CDM1` and CDM OQ mapping may not match the upstream driver's PPE-oriented configuration | RX never arrives | WP1 early experiment with a loopback frame; try `FE_PSE_PORT_CDM1` vs PPE ports; compare register dumps with stock boot; fall back to minimal PPE init only if proven necessary |
| 2 | QDMA reimplementation fidelity: descriptor formats, ring sizes, IRQ masks, DMA coherency | Packet loss, hangs | Copy exact descriptor/message field layouts from `airoha_regs.h`; initialize all RX rings; hardware loopback before connecting to the switch; add counters per drop reason |
| 3 | RX buffer ownership | kfree of an interior/page pointer -> panic | Every RX buffer from `skb_bin_alloc_buffer`; pass `base+0x3f`/`base+0x40`; store exact base for TX; never use page_pool; enable kmemleak/KASAN on the bring-up build if possible |
| 4 | Frozen `packet_hook` does not drain the commit list on the forwarding path | Forwarded frames never transmitted if deferred | Ring `TX_CPU_IDX` in `ndo_fast_path_xmit`; `ndo_xmit_commit` idempotent only (section 9.3) |
| 5 | GSW register programming (VLAN/ATU/PCR/PVID/SPTAG) | Bridge/VLAN traffic breaks | Port `mt7530_ffsw_*` sequences; validate against the DSA driver's `mt753x_setup`; readback after each op; start with VLAN-unaware bridging |
| 6 | DT restructuring breaks switch.ko's child walk or the DSA driver binds anyway | Switch0 fails to init, register conflict | Switch node has only port children; compatible `"rb,switch-mt7531ae"` only; remove `"airoha,en7581-switch"`; hidden CPU port; verify `switch_find_node()` finds exactly one node |
| 7 | `airoha_eth` stays built-in but unbound; PON/Xpon and eth5 disappear | Board loses PON; userspace expects eth5/pon0 | WP8 compatibility surface; explicitly scope phase 1 as Ethernet/switch fast path; product decision before shipping |
| 8 | GDM4 2.5G stack: phylink/PCS/EN8811H firmware | lan1 unusable | Use upstream `air_en8811h.ko` + `eth_pcs` as airoha_eth does; keep phy_helper fallback via `"en8811"`; validate MDIO 15 and reset GPIO31 early |
| 9 | switch.ko NETLINK 31 object classes return `-EOPNOTSUPP` | Some `/nova/bin/net` queries fail | Frozen-layer limitation; rely on bridge2/rtnetlink/switchdev for control; document; do not attempt a workaround |
| 10 | Build-script concurrency with Stage A | Merge conflicts, broken verify | Land WP6 wiring only after Stage A finishes; keep the module build independent (`make -C ... M=...`) until then |

Additional risks: 32-bit DMA mask and reserved-memory placement; module
unload lifetime vs. switch.ko workqueues; internal PHY ops choice
(default vs `phy_airoha_ops`); per-port stat-block layout vs RouterOS ethtool
expectations; thermal/power (GSW + QDMA always-on).

---

## 16. Open decisions

1. **PON scope**: phase 1 without PON is a functional regression for a PON
   router. Decide whether WP8 is required for the first ship.
2. **GDM4 PHY stack**: in-tree `air_en8811h` + phylink (recommended) vs
   frozen phy_helper `phy_en8811_ops`.
3. **Internal PHY ops**: `phy_default_ops` (recommended, genphy evidence) vs
   `phy_airoha_ops` (EN8801S PBUS); decide after MDIO ID read on hardware.
4. **NETLINK 31 object-class gap**: accept the frozen `-EOPNOTSUPP` behavior
   or raise it as an explicit product limitation.
5. **Port naming**: kernel names eth2-eth4 with `ros-name` lan2-lan4
   (recommended; matches upstream comment) vs forcing lan2/lan3/lan4 names.
6. **Queue count**: 4 TX queues (CPU-affine, alder model) vs 32; start with 4
   and revisit if forwarding throughput is CPU-bound.

---

## 17. References

Primary inputs (server paths):

- `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/drivers/net/ethernet/airoha/airoha_eth.c` (5161 lines)
- `.../airoha_eth.h`, `.../airoha_regs.h`, `.../airoha_ppe.c`, `.../airoha_npu.c`
- `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/drivers/net/dsa/mt7530.c`, `mt7530.h`, `mt7530-mmio.c`
- `/home/free/xg-040g-md/src/ponwrt/target/linux/airoha/dts/an7581.dtsi`
- `.../an7581-nokia_xg-040g-md-common.dtsi`, `.../an758x-nokia_xg-040g-common.dtsi`,
  `.../an758x-nokia_xg-040g-ubi-parts.dtsi`, `.../an7581-nokia_xg-040g-md-ubi.dts`,
  `.../an7581-nokia_xg-040g-md-ubi-usb-sfp.dts`
- `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/switch/switch.h`, `switch_type.c`,
  `switch_core.c`, `switch_port.c`, `switch_dev.c`, `switch_nl.c`
- `.../work/fwdfast_kmod/include/fwdfast.h`, `packet_hook/packet_hook.h`,
  `packet_hook/fastpath.c`, `packet_hook/skb_bin.c`
- `.../work/fwdfast_kmod/alder_eth/alder_switch_ops.c`, `alder_dp.c`,
  `alder_edma_txrx.c`, `NOTES_WP1.md`, `NOTES_WP5.md`, `NOTES_WP7.md`
- `.../work/fwdfast_kmod/phy_helper/phy_helper.h`, `phy_core.c`, `phy_airoha.c`,
  `NOTES_P2.md`, `NOTES_P3.md`
- `.../work/pseudocode_user/USERSPACE_ABI_PREFLIGHT.md`
- `.../work/pseudocode/alder_eth/INTEGRATION_NOTES_P0_FIX.md`
- ffsw backup: `/home/free/xg-040g-md/fwdfast_rea/backup_ffsw/ffsw_before_removal_20261126.tar.gz`
  (extracted to `/tmp/ffsw_survey`)
- ffsw hooks: git object `b2f0001`,
  `ports/xg-040g-md/patches-6.18/999-xg-040g-md-ffsw.patch`

Supporting evidence files in this directory:

- `EVIDENCE_AIROHA_ETH_INVENTORY.md`
- `EVIDENCE_FFSW_SALVAGE.md`
- `EVIDENCE_BOARD_DTS_FACTS.md`
