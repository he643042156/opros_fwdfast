# en7581_fp WP5 notes - data-plane netdevs and PHY wiring

Status: **WP5 implementation complete (2026-11-28).**  The six remaining weak
stubs are replaced by strong definitions; the full-module capstone (all
landed WP0..WP4 objects + WP5, no `en7581_wip_stubs.o`) builds rc=0 with zero
compiler warnings, zero unresolved symbols and an empty weak/`V` en7581 set.
Hardware validation (MDIO IDs, phylink link, lan1/lan2 ping) remains a
real-board action; QEMU cannot model EN7581.

Authoritative design: `../airoha_binding/DESIGN_EN7581_BACKEND.md` sections
6.2-6.5, 8.4, 9.5, 11 (WP5), 12 and 15 risks 4/8.
Contracts consumed: `NOTES_EN7581_FOUNDATION.md` (master/stats helpers),
`NOTES_EN7581_WP2.md` (rings/QDMA), `NOTES_EN7581_WP3.md` (movers, GDM4
hand-up, commit purge), `NOTES_EN7581_WP4.md` (GSW ops, tag latch, link
programming).

---

## 1. Files and line counts

| File | LOC | Purpose |
|---|---:|---|
| `en7581_dp.h` | 101 | WP5-private cross-file ABI: GDM netdev private data, phy_helper state bits, dp/phy helper prototypes |
| `en7581_dp.c` | 1085 | master netdev_ops table, eth0/eth1 netdevs, GDM1/GDM4 TX paths, GDM programming, dp_init/open/stop/cleanup |
| `en7581_phy.c` | 825 | GSW port phy_helper lifecycle, set_enabled wrapper, private EN8811H MDIO bus, GDM4 phylink/PCS, phy_init/cleanup |
| `NOTES_EN7581_WP5.md` | this file | handoff |

Only these four files were created.  No frozen module, kernel-tree file,
landed WP file, Makefile or build script was edited.  The module Makefile in
this directory is deliberately left for the integration wave (section 8).
Total new source LOC is 2,011 against the design estimate of ~1,200; the
overage is the private MDIO-bus/phylink plumbing and the GDM4 descriptor
builder that the WP3 file boundary requires WP5 to own.

---

## 2. Coverage against the six stubs and the design

Strong replacements (all `T` in the capstone `.ko`):

| Symbol | Behaviour |
|---|---|
| `en7581_dp_init()` | Replaces the WP1 master ops table with the complete WP5 table; programs GDM1/GDM4 forwarding to CDM1, GDM4 ingress STAG and the FE LAN MAC min/max range; creates and registers eth0 (GDM1) and eth1 (GDM4) under RTNL; calls the foundation's `en7581_init_port_stats()` and `en7581_update_fp_stats()`.  Rolls back created netdevs if its own error path is reached (the foundation's `err_switch` skips `dp_cleanup`). |
| `en7581_dp_cleanup()` | Removes eth1 (stops phylink, destroys it), then eth0; purges the per-CPU packet_hook commit lists (including the GDM devices, which WP3's purge does not cover); releases the deferred MDIO bus; safe with RTNL held (`->remove`) and without (probe unwind). |
| `en7581_dp_open()` | Runs between `qdma_start()` and `switch_start()` in `en7581_master_open()`: re-programs GDM1/GDM4 (l2mtu can change while down) and LAN MACs, then `phy_setup()` for every port after an ifdown/ifup cycle. |
| `en7581_dp_stop()` | Runs between `switch_stop()` and `qdma_stop()`: `en7581_tx_commit_purge()` then `phy_disable()+phy_cleanup()` for every live switch port. |
| `en7581_phy_init()` | Registers the private EN8811H MDIO bus over the GSW IAC engine, installs the `switch_type->set_enabled` wrapper (recording the type for `->remove` restore), sets up/enables only ports already IFF_UP in the probe window, creates the GDM4 phylink instance and logs MDIO IDs.  Non-open port PHYs are set up lazily under RTNL by `dp_open()` / the wrapper. |
| `en7581_phy_cleanup()` | Port PHY teardown while the switch_port objects are still alive (probe unwind), restores `set_enabled`, and destroys phylink/MDIO when eth1 is down; defers both to `dp_cleanup` when eth1 is still up during module removal. |

Additional strong helpers added beyond the stub list:

| Helper | Purpose |
|---|---|
| `en7581_dp_program_gdm()` | FE GDM OCFQ/MCFQ/BCFQ/UCFQ -> CDM1, long-frame limit, GDM4 STAG enable (foundation left these to WP5). |
| `en7581_dp_program_lan_macs()` | `REG_FE_LAN_MAC_H` plus LMIN..LMAX over the switch seed, GDM1/GDM4 and the generated port MACs (upstream `airoha_set_macaddr()` semantics). |
| `en7581_dp_gdm4_tx_enqueue()` | GDM4-direct QDMA TX descriptor builder (FPORT=GDM4, no SP_TAG), exact-base bookkeeping, immediate doorbell. |
| `en7581_phy_set_enabled()` | Wrapper over WP4's `type->set_enabled`; drives phy_setup/phy_enable/phy_disable per port. |

---

## 3. netdev_ops assembly table

### 3.1 switch0 master - new table in `en7581_dp.c`

`en7581_dp_init()` assigns `fp->master->netdev_ops =
&en7581_dp_master_netdev_ops` after the foundation registered the master and
ran `switch_init_of()`.  This is safe: the table is static const, no ndo runs
before the first `dev_open()`, and `switch_port_create()` had already picked
the fast port-ndo variant because the WP1 skeleton also exposed
`ndo_fast_path_xmit`/`ndo_xmit_commit`.

| 6.18 slot | Function | Notes |
|---|---|---|
| `ndo_open` | `en7581_master_open` | foundation: `skb_bin_request` -> `qdma_start` -> `dp_open` -> `switch_start` -> stats |
| `ndo_stop` | `en7581_master_stop` | foundation: `switch_stop` -> `dp_stop` -> `qdma_stop` -> `skb_bin_release` |
| `ndo_start_xmit` | `en7581_dp_master_start_xmit` | wrapper around packet_hook's `fast_path_start_xmit()` - the vendor contract; returns `NETDEV_TX_OK` |
| `ndo_fast_path_xmit` | `en7581_tx_fast` | WP3; GDM1 descriptor + WP4 per-CPU GSW tag latch |
| `ndo_xmit_commit` | `en7581_tx_commit` | idempotent no-op; doorbell is rung in the fast xmit |
| `ndo_select_queue` | `switch_select_queue` | frozen export |
| `ndo_change_mtu` | `switch_change_mtu` | frozen export |
| `ndo_change_l2mtu` | `en7581_master_change_l2mtu` | foundation: GDM1 long length + `switch_change_l2mtu()` -> WP4 `set_l2mtu` (GMACCR + GDM1/GDM4) |
| `ndo_do_ioctl` | `switch_ioctl` | frozen export (`switch_eth_ioctl`/`siocdevprivate` are not exported) |
| `ndo_set_mac_address` | `switch_set_mac_address` | frozen export |
| `ndo_validate_addr` | `eth_validate_addr` | kernel |
| `ndo_tx_timeout` | `switch_tx_timeout` | frozen export |
| `ndo_get_stats64` | `fast_path_get_stats64` | packet_hook export |

### 3.2 Front-panel ports eth2..eth4 - frozen, not assembled by WP5

`switch_port_create()` installs `switch_port_fast_path_start_xmit()` as
`ndo_start_xmit`, `switch_port_xmit_fast()` as `ndo_fast_path_xmit`, and the
switch_port ethtool/ioctl/queue/MTU set.  WP5 only supplies the PHY lifecycle
(section 4) and the master table those ndos depend on.

### 3.3 eth0 (GDM1 CPU conduit / management)

| Slot | Function |
|---|---|
| `ndo_open` / `ndo_stop` | `en7581_dp_gdm_open` / `en7581_dp_gdm_stop` (takes/releases one `mac->open_count` ref, programs GDM1, carrier on/off) |
| `ndo_start_xmit` | `en7581_dp_gdm1_start_xmit` -> WP3 `en7581_tx_skb()` (copy to skb_bin, management flood tag `BIT(2)|BIT(3)|BIT(4)`, FPORT=GDM1) |
| `ndo_fast_path_xmit` | `en7581_tx_fast` (GDM1 + WP4 latch/flood fallback) |
| `ndo_xmit_commit` | `en7581_tx_commit` |
| `ndo_change_l2mtu` | `en7581_dp_gdm_change_l2mtu` (GDM1 length + `skb_bin_request`) |
| `ndo_set_mac_address` | `en7581_dp_gdm_set_mac_address` (enforces the shared LAN MSBs, re-programs the range) |
| `ndo_validate_addr` | `eth_validate_addr` |
| `ndo_get_stats64` | `fast_path_get_stats64` |
| ethtool | get_drvinfo, get_link (carrier) |

### 3.4 eth1 (GDM4 / EN8811H direct 2.5G)

| Slot | Function |
|---|---|
| `ndo_open` / `ndo_stop` | `en7581_dp_gdm_open` / `en7581_dp_gdm_stop`: master ref, GDM4 forwarding, `phylink_of_phy_connect()+phylink_start()` / `phylink_stop()+phylink_disconnect_phy()`, forwarding to DROP on stop |
| `ndo_start_xmit` | `en7581_dp_gdm4_start_xmit` -> WP5 GDM4 slow copy path |
| `ndo_fast_path_xmit` | `en7581_dp_gdm4_xmit_fast` -> WP5 GDM4 descriptor builder |
| `ndo_xmit_commit` | `en7581_tx_commit` |
| `ndo_change_l2mtu` | `en7581_dp_gdm_change_l2mtu` |
| `ndo_set_mac_address` | `en7581_dp_gdm_set_mac_address` |
| `ndo_validate_addr` | `eth_validate_addr` |
| `ndo_get_stats64` | `fast_path_get_stats64` |
| ethtool | get_drvinfo, get_link, `phylink_ethtool_ksettings_get/set` |

Both GDM netdevs use `alloc_etherdev_mqs(..., 4, 1)`, `IFF_NO_QUEUE`,
`NETDEV_PCPU_STAT_TSTATS` (the WP3 GDM4 RX path calls
`dev_sw_netstats_rx_add()`), `needs_free_netdev`, and the GDM DT node as
`dev->dev.of_node`.  They take a `switch_mac.open_count` reference exactly
like `switch_port_open()/stop()` so the shared QDMA/GSW path stays up while
eth0 or eth1 is up even with no front-panel port open.

---

## 4. GDM4-direct transmit design

WP3's `en7581_tx_fast()`/`en7581_tx_skb()` are GDM1-only: both hard-code
`FPORT = FE_PSE_PORT_GDM1` and the GSW `SP_TAG`.  WP5 therefore implements its
own builder in `en7581_dp.c`:

- `msg0`: `CHAN=qid/8`, `QUEUE=qid%8`, `SP_TAG=0`.  GDM4 is outside the GSW;
  the design and NOTES_EN7581_WP3.md 4.3 require *no* GSW tag.  (The task
  brief's "GDM4 SP_TAG" is interpreted as the SP_TAG field of the QDMA
  message, which is encoded as zero here.)
- `msg1`: `FPORT=EN7581_PSE_PORT_GDM4` (9), `NBOQ=EN7581_GDM4_NBOQ` (0 for
  lan1), `METER=0x7f`.
- `qid = raw_smp_processor_id() & (EN7581_ACTIVE_TX_RINGS-1)` (0..3), same
  CPU-affine rings as WP3.
- The DMA address is `fp_buf_addr(fpb)` (may be interior); the exact skb_bin
  base is recovered with WP2's `en7581_fp_buf_base()` 0x800 rule and stored
  in `tx->bufs[idx].base`, so completion frees the base, never an interior
  pointer.
- `port = EN7581_TX_PORT_UNACCOUNTED (0xff)`: the shared WP3 completion
  walker then does not call `switch_tx()` (no switch.ko ring slot was
  pushed).
- Short frames are padded to `ETH_ZLEN` in place before mapping.
- The doorbell is rung inside the producer lock for every frame; the device
  is deliberately *not* appended to packet_hook's per-CPU commit list
  (the forwarding path never drains it, and `ndo_xmit_commit` is a no-op).
- On success `st->tx_packets/tx_bytes` and `dev_sw_netstats_tx_add(eth1)`
  are updated; every error path frees the exact base and counts a drop.
- The slow `ndo_start_xmit` path copies the skb into a fresh skb_bin buffer
  at `base+0x40`, pads, and uses the same builder.  It rejects a length
  larger than the global `skb_bin_state.max_len` *before* copying (the
  frozen packet_hook `skb_to_fp_buf()` does not have that guard), and both
  GDM netdevs keep `dev->max_mtu == dev->l2mtu` so the stack cannot hand
  down a frame larger than the requested bin class.

The 4-byte MTK/DSA tag is never inserted into GDM4 frames; WP3's RX side
already hands GDM4 frames up at `base+0x40` with no tag byte.

---

## 5. PHY wiring

### 5.1 Why WP5 drives phy_helper itself

The frozen switch.ko is loaded before phy_helper (design load order
`packet_hook -> switch -> phy_helper -> en7581_fp`).  Its references to
`phy_setup()/phy_enable()/phy_disable()/phy_cleanup()/phy_group_alloc()` are
declared `__weak`, so the module loader resolves them to NULL before
phy_helper exists and the frozen call sites (all guarded) remain no-ops
forever.  WP5 imports the strong phy_helper exports and performs the
lifecycle explicitly:

- `phy_get_ops_from_dt(port "phy" node)` selects the per-port ops table:
  the default chain (`phy_default_ops`) for the internal 10/11/12 PHYs, or
  `phy_airoha_ops` when the DT PHY node carries `"en8801"`.  The returned
  `struct phy_ops *` is layout-compatible with `struct switch_phy_ops` and
  is installed on `port->phy.ops` only when it is not the default (the
  switch_type store already chains to `phy_default_ops`).
- `phy_setup()` runs under RTNL when the master opens (`en7581_dp_open`) or
  when a port opens through the wrapper below, and at probe only for ports
  that userspace already opened in the probe window.  Every setup therefore
  has a paired teardown in `dp_stop()`/`phy_cleanup()`; setting up
  never-opened ports at probe would leave no legal cleanup point, because
  `switch_cleanup()` frees the switch_port objects before phy_cleanup().
- `phy_enable()/phy_disable()` run from a wrapper installed over
  `switch_type->set_enabled`: the frozen core calls it on port open
  (`state=1`), port close (`0`), master post-start for already-IFF_UP ports
  (`2`) and master stop (`0`).  This restores the per-port PHY power state
  that the frozen weak calls cannot.  The wrapper also selects the DT ops
  table before the first setup.  The install records the `switch_type *`
  itself, so the callback is restored even in `->remove` where the frozen
  `switch_cleanup()` already set `mac->type = NULL`; this keeps a driver
  unbind/rebind (without module reload) from losing WP4's `set_enabled`.
- `phy_disable()+phy_cleanup()` run from `en7581_dp_stop()` while the
  switch_port objects are still alive.  `en7581_phy_cleanup()` repeats the
  port teardown only in the probe-unwind path, where
  `EN7581_STATE_SWITCH_INIT` is still set; the foundation's `->remove`
  clears that bit before `switch_cleanup()` frees the ports, so the late
  call cannot dereference freed `switch_port` memory.

`en7581_gsw_port_link_changed()` (WP4) then reads the phy_helper settings
overlay and reprograms PMCR/carrier as designed.

### 5.2 EN8811H MDIO bus

The EN8811H sits behind the GSW indirect MDIO engine (same path phy_helper
uses through `mac->mii`).  `en7581_phy_init()` finds the mdio container
(ethernet node first, then the switch node for the interim PONWRT DT),
allocates a private `mii_bus` whose read/write callbacks call WP4's
`en7581_gsw_mdio_read/write`, sets `phy_mask = ~0` (no auto scan) and
registers exactly the DT EN8811H node via
`fwnode_mdiobus_register_phy(bus, node, addr)`.  `of_mdiobus_register()`
is deliberately not used: it would also register the internal 10/11/12 PHYs,
which belong to phy_helper's own `mac->mii` path.

`fwnode_mdiobus_register_phy()` performs the DT reset-gpio sequence
(`reset-assert-us`/`reset-deassert-us`) and reads the PHY ID from the
`ethernet-phy-id03a2.a411` compatible (or via MDIO C22 if absent).
`air_en8811h.ko` (CONFIG_AIR_EN8811H_PHY=m) binds to that phy_device.

### 5.3 GDM4 phylink / PCS

`en7581_phy_gdm4_setup()` creates a `PHYLINK_NETDEV` instance:

- supported interfaces: SGMII, 1000BASE-X, 2500BASE-X, 10GBASE-R, USXGMII;
  MAC capabilities: 10/100/1000/2500/5000/10000 full, symmetric/asymmetric
  pause (same as upstream `airoha_setup_phylink()` for GDM4);
- PCS: `pcs-handle(s)` is looked up on the ethernet-port child first, then
  on the GDM node (the design puts it on the GDM node, the interim PONWRT DT
  puts it there too).  `fwnode_phylink_pcs_count()/parse()` run against the
  node carrying the handle, so `PCS_AIROHA_AN7581` (built-in, `eth_pcs`)
  binds through the normal provider.  For the duration of `phylink_create()`
  the netdev fwnode is temporarily pointed at that node and restored
  immediately afterwards; phylink keeps its own fwnode reference.
- MAC ops: `mac_config`/`mac_link_down` are no-ops; `mac_link_up` programs
  `REG_FE_GDM4_TMBI_FRAG`/`RMBI_FRAG` per negotiated speed exactly like
  upstream (SGMII0 group for lan1, SGMII1 when the port reg is 1).
- `en7581_phy_gdm4_open()` calls `phylink_of_phy_connect()` with the
  phy-handle-bearing node and then `phylink_start()`; stop reverses both.
  A missing PHY driver/PCS can make connect/create return `-EPROBE_DEFER`,
  which surfaces from eth1 `ndo_open` (and from probe for the PCS create).

GDM1 (eth0) has no phylink: it is the internal 10G switch conduit, so its
carrier is simply on while the netdev is administratively up.

---

## 6. dp_stop / cleanup ordering

The foundation's master lifecycle is fixed:

```
open :  skb_bin_request -> qdma_start -> dp_open -> switch_start -> stats
stop :  switch_stop -> dp_stop -> qdma_stop -> skb_bin_release
```

`en7581_dp_stop()` therefore runs **before** `qdma_stop()`:

1. `en7581_tx_commit_purge()` removes the master from every CPU's frozen
   `per_cpu_fp_state.xmit_switched[]`.  No new frame can be appended at this
   point: `switch_stop()` has stopped every port and `dev_close()` stopped
   the master TX queues.  WP3's contract note asks for the purge after
   `qdma_stop()`; because the foundation order cannot be changed from WP5,
   `en7581_dp_cleanup()` calls it **again** after `qdma_stop()` (it is
   idempotent and sleeps via `on_each_cpu`).
2. `en7581_phy_ports_stop()` disables and cleans up every port PHY while the
   switch_port objects are still valid.

`en7581_dp_cleanup()` (probe unwind or `->remove`):

0. decide the RTNL context from `EN7581_STATE_SWITCH_INIT`: the probe
   unwind still has the bit set and holds no RTNL, while `->remove` clears
   the bit before `switch_cleanup()` and holds RTNL for the whole teardown.
   (`rtnl_is_locked()` cannot be used for this: it reports *any* owner, not
   the current task, and lockdep is disabled in this kernel.)
1. the real work runs in `en7581_dp_cleanup_locked()` with RTNL held.  As a
   probe-unwind safety net it first closes a still-running master **while
   `mac->type` and the ports are still valid** (userspace may have opened
   switch0 in the probe window; the foundation's `err_switch` would
   otherwise call `switch_cleanup()` first and unregister a running master
   afterwards).  In `->remove` the foundation already closed the master and
   `mac->type` is NULL, so the guard makes this a no-op;
2. eth1 first: `dev_close()` if running (phylink stop/disconnect), destroy
   the phylink instance while the private data is alive, clear
   `dev->dev.of_node`, unregister the netdev, purge eth1 from the commit
   lists, release the saved DT-node refs.  The purge must run *after*
   `unregister_netdevice()`: it has already run `synchronize_net()` and
   unlisted the device, so no in-flight `fast_path_tx()` can append it
   again, while the netdev memory stays allocated until the enclosing RTNL
   section is unlocked (freed by `netdev_run_todo()` inside
   `rtnl_unlock()`), making the pointer comparison valid;
3. eth0 the same way (without phylink);
4. release the private MDIO bus (deferred from `en7581_phy_cleanup()` when
   eth1 was still up);
5. final `en7581_tx_commit_purge()` after `qdma_stop()`.

---

## 7. 6.18 substitutions and deliberate deviations

| Item | Vendor / earlier WP | WP5 implementation | Why |
|---|---|---|---|
| master `ndo_start_xmit` | packet_hook `fast_path_start_xmit()` installed directly | one-line wrapper returning `NETDEV_TX_OK` | reconstructed export returns `int`, 6.18 slot returns `netdev_tx_t`; no cast warning |
| master ops table | WP1 skeleton | complete WP5 table assigned in `dp_init` | adds the vendor fast-xmit contract and keeps every frozen export wired |
| GDM netdev stats | RouterOS patched net_device fields | `NETDEV_PCPU_STAT_TSTATS` + `dev_sw_netstats_*` | 6.18 API; WP3 already uses it for GDM4 RX |
| l2mtu | vendor patched field | named `dev->l2mtu` (kernel support patch) | same accessor as alder_switch_ops |
| phy_helper weak calls | resolved at switch.ko load | WP5 calls the strong exports itself | switch.ko loads before phy_helper, so its weak pointers are NULL |
| GDM4 link stack | phy_helper `en8811` fallback | phylink + `PCS_AIROHA_AN7581` + `air_en8811h.ko` | design 6.5 recommendation |
| internal PHYs | genphy via DSA | `phy_default_ops` chain through `mac->mii` | no DSA owner in the standalone backend |
| MDIO bus | DSA `ds->slave_mii_bus` | private GSW-IAC `mii_bus`, only EN8811H registered | DSA driver no longer binds; internal PHYs stay on phy_helper |
| mii_bus write callback | `void` in older kernels | returns `int` in this 6.18 tree | API change; returns 0 |
| netdev naming | eth0/eth1 before switch ports | explicit names when free, `eth%d` fallback + warning | foundation currently calls `dp_init` after `switch_init_of`; see 9.1 |
| GDM4 TX tag | design "no SP_TAG" | `SP_TAG = 0`, FPORT=GDM4, port=0xff | GDM4 is outside the GSW; WP3 notes 4.3 |
| commit list | WP3 appends master | eth0/eth1 appended by WP3 helpers | WP5 purges the GDM devices itself after unregister (WP3 purge covers master only) |
| master ops swap | before register_netdevice (vendor) | under RTNL after the foundation registered master0, `WRITE_ONCE` | both tables are static/valid; RTNL serialises dev_open/close |
| phylink publication | n/a | local `phylink_create` result, `priv->phylink` assigned only on success | eth1 is registered before `phy_init`; no ERR_PTR can reach ndo_open |

No kernel-tree file, frozen module, landed WP file, Makefile or build script
was edited.  No git commit.

---

## 8. Build evidence (throwaway capstone, 2026-11-28)

Environment (same as `build_all.sh`):

```
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export PATH=$T/bin:$PATH STAGING_DIR=$T
make -C $K M=/tmp/en7581_wp5 ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- W=1 \
     KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers \
                          $W/phy_helper/Module.symvers \
                          $W/packet_hook/Module.symvers" modules
```

Throwaway Makefile object list (no `en7581_wip_stubs.o`):

```
en7581_fp-y := en7581_main.o en7581_dts.o en7581_hw.o \
               en7581_abi_check.o \
               en7581_qdma.o en7581_ring.o \
               en7581_txrx.o en7581_stats.o \
               en7581_gsw.o en7581_switch_ops.o \
               en7581_dp.o en7581_phy.o
```

Result, clean rebuild from scratch (`/tmp/wp5_capstone_final5.log`):

- **rc=0**, `en7581_fp.ko` **1,165,736 bytes**, sha256
  `60b406374db3151cd591c6086d1fed4a3d7a554902d0a7a1b72f12c1f16718d1`.
- 12 module source objects + `en7581_fp.mod.o` + `.module-common.o`
  compiled; **zero compiler
  warnings/errors**.  The only modpost line is the known tree-wide
  `CONFIG_MODULE_STRIPPED=y` artefact
  `WARNING: modpost: missing MODULE_DESCRIPTION() in en7581_fp.o` (the
  source carries `MODULE_DESCRIPTION`).
- `nm`: the six stubs are strong `T`
  (`en7581_dp_{init,cleanup,open,stop}`, `en7581_phy_{init,cleanup}`);
  **no `W`/`V` en7581 symbol remains** (the weak switch_type copy vanished
  with `en7581_wip_stubs.o`; WP4's strong `D en7581_switch_type` is used).
- Undefined symbols: **152, all resolved** by modpost against the three
  provider `Module.symvers` sets plus the kernel's `vmlinux` exports;
  `comm` against the union of those files reports **0 unaccounted**.
  No `undefined!` modpost line; `nm -u` has **0 `en7581_*`**.
- New WP5 imports: `phy_setup`, `phy_enable`, `phy_disable`, `phy_cleanup`,
  `phy_get_ops_from_dt`, `phy_default_ops` (phy_helper); `phylink_create/
  destroy/start/stop/of_phy_connect/disconnect_phy`,
  `phylink_ethtool_ksettings_get/set`, `fwnode_phylink_pcs_count/parse`,
  `fwnode_mdiobus_register_phy`, `mdiobus_alloc_size/__mdiobus_register/
  unregister/free` (vmlinux); the previously used switch/packet_hook
  exports.
- `modinfo`: `license GPL`, `vermagic 6.18.60 SMP mod_unload aarch64`,
  `depends: switch,packet_hook,phy_helper`.
- `checkpatch.pl --no-tree --file`: 0 errors; the same
  "filename in the file" warning every foundation file triggers, plus the
  unavoidable extern/const notes for the phy_helper ABI subset in
  `en7581_phy.c`.

The throwaway capstone lives only in `/tmp/en7581_wp5`; the real module
directory was not built and its Makefile was not edited.

---

## 9. Integration instructions

### 9.1 Final Makefile object list

```
obj-m := en7581_fp.o
en7581_fp-y := en7581_main.o en7581_dts.o en7581_hw.o \
               en7581_abi_check.o \
               en7581_qdma.o en7581_ring.o \
               en7581_txrx.o en7581_stats.o \
               en7581_gsw.o en7581_switch_ops.o \
               en7581_dp.o en7581_phy.o
ccflags-y := -I$(src) -I$(src)/../switch -I$(src)/../include
```

`en7581_wip_stubs.c` is now **fully obsolete**; delete it from the Makefile
and from disk.  Its six WP5 entries are exactly:

1. `en7581_dp_init()` -> `en7581_dp.c`
2. `en7581_dp_cleanup()` -> `en7581_dp.c`
3. `en7581_dp_open()` -> `en7581_dp.c`
4. `en7581_dp_stop()` -> `en7581_dp.c`
5. `en7581_phy_init()` -> `en7581_phy.c`
6. `en7581_phy_cleanup()` -> `en7581_phy.c`

(The WP2/WP3/WP4 stubs and the weak `en7581_switch_type` copy are already
dead; dropping the file removes all of them.)

### 9.2 Required foundation call-site move for netdev naming

The design requires eth0/eth1 to exist **before** `switch_init_of()` so the
frozen port constructor allocates eth2..eth4.  The landed `en7581_probe()`
calls `en7581_dp_init()` after `switch_init_of()`.  The integration wave
must move that call between `en7581_master_create()` and the
`rtnl_lock(); switch_init_of(...); rtnl_unlock();` block, and add
`en7581_dp_cleanup(fp)` to the `switch_init_of()` failure path **while RTNL
is still held** (the current `err_master` label assumes no WP5 netdevs
exist).  On that failure path `EN7581_STATE_SWITCH_INIT` is clear, which
`en7581_dp_cleanup()` interprets as "caller owns RTNL"; calling it after
`rtnl_unlock()` would be wrong.  Suggested shape:

```
rtnl_lock();
ret = switch_init_of(fp->mac, fp->sw.np, fp->sw.data);
if (ret)
        en7581_dp_cleanup(fp);          /* RTNL held, bit clear */
else { set_bit(...); ... }
rtnl_unlock();
```

With that move:

- eth0/eth1 reserve the names, switch ports become eth2..eth4;
- the post-`switch_init_of()` `en7581_init_port_stats()`/`en7581_update_fp_stats()`
  calls still wire the ports (the earlier `dp_init` calls are no-ops for
  ports that do not exist yet);
- `en7581_dp_open()` re-programs the LAN MAC range including the port MACs
  when master opens.

Until the move, `en7581_dp_init()` detects the taken names and falls back to
the next free `eth%d` with a loud warning; the data path still works, but the
documented names are wrong.

### 9.3 Build, load order, prerequisites

- `KBUILD_EXTRA_SYMBOLS`: `switch/Module.symvers`,
  `phy_helper/Module.symvers`, `packet_hook/Module.symvers` (same as
  alder_eth).
- Load order: `packet_hook -> switch -> phy_helper -> en7581_fp`; modinfo
  enforces it.
- `CONFIG_AIR_EN8811H_PHY=m` must be available for eth1.  Preferred load
  order is `packet_hook -> switch -> phy_helper -> air_en8811h -> en7581_fp`:
  our MDIO bus registers the EN8811H phy_device during `en7581_phy_init()`,
  and while udev/modprobe should bind `air_en8811h.ko` from the PHY modalias,
  pre-loading it guarantees the right driver is selected at probe time
  (otherwise phylib may bind genphy).  If the PHY stays unbound or its
  driver needs firmware that is not installed, `phylink_of_phy_connect()`
  returns `-EPROBE_DEFER`/`-ENODEV` when eth1 opens (lan2-lan4 are
  unaffected).
- `CONFIG_PHYLINK=y`, `CONFIG_PCS_AIROHA=y`,
  `CONFIG_PCS_AIROHA_AN7581=y` are already set in the C1-C4 kernel.

### 9.4 DTS contract consumed by WP5

- Ethernet node `mdio` container (fallback: switch node) with the EN8811H at
  `reg = <15>`, `compatible = "en8811", "ethernet-phy-id03a2.a411"`
  (the PHY-ID compatible alone is enough for fwnode registration), reset
  GPIO/delays.
- GDM4 node: `pcs-handle = <&eth_pcs>`; child `ethernet-port@0` with
  `reg = <0>`, `phy-handle = <&en8811>`, `phy-mode = "2500base-x"`
  (the interim layout with phy-handle/phy-mode directly on the GDM4 node is
  also accepted).
- GSW port children `port@2/3/4` with `phy = <&gsw_phyN>`, `port@6` hidden;
  internal PHY nodes at 10/11/12 (phy_helper uses `mac->mii`, phylink does
  not see them).
- `switch` and ethernet MAC nvmem cells must share the first three MAC
  bytes (enforced with a warning and prefix fixup).

---

## 10. Open questions / board bring-up risks

1. **Netdev naming order** (section 9.2).  Until the foundation call is
   moved, GDM1/GDM4 take eth3/eth4 and the switch ports stay eth0..eth2.
   This is the first integration fix.
2. **phylink/PCS timing.**  `phylink_create()` can return `-EPROBE_DEFER`
   if `eth_pcs` has not bound; `phylink_of_phy_connect()` can defer until
   `air_en8811h.ko` is loaded.  Probe retries for the former; eth1 open
   returns the error for the latter.  Validate on the board that
   `/sys/class/net/eth1/phydev` appears and that `ethtool eth1` reports
   2500base-X.
3. **MDIO path for PHY 15.**  WP5 assumes EN8811H is reachable through the
   GSW IAC engine (the PONWRT DT places it under the switch node's mdio
   container).  If the board wires it to a separate MDIO controller (the
   `CONFIG_MDIO_AIROHA` AN7583 driver is disabled), the private bus must be
   replaced.  The probe log prints every DT PHY ID read over the GSW IAC;
   a 0xffff on 15 is the signal.
4. **dp_stop purge before qdma_stop.**  WP3's note asks for the purge after
   `qdma_stop()`; the foundation order is the opposite.  The purge is safe
   at that point (all TX queues and ports stopped) and is repeated in
   `dp_cleanup()` after `qdma_stop()`.  Validate no `xmit_switched[]`
   entries survive under an ifdown/ifup stress loop.
5. **Master `ndo_start_xmit` = packet_hook fast path.**  This is the task's
   vendor contract, but a master-originated skb reuses the per-CPU GSW tag
   latch (WP3 risk 4).  eth0 deliberately uses the `en7581_tx_skb()` copy
   path with the management flood tag instead.  If RouterOS ever transmits
   management traffic through switch0 itself, verify the egress port.
6. **GDM4 SP_TAG.**  The builder encodes `SP_TAG = 0`.  If the FE/QDMA
   requires a non-zero source tag for GDM4 in this board revision, only
   `en7581_dp_gdm4_tx_enqueue()` changes.
7. **Port PHY lifecycle is open-driven.**  `phy_init()` no longer runs
   `phy_setup()` for ports that are down; setup happens under RTNL in
   `dp_open()` (master open) or in the `set_enabled` wrapper (port open),
   and teardown happens in `dp_stop()`/`phy_cleanup()`.  This guarantees
   every setup has a legal cleanup point even if switch0 is never opened;
   the `err_switch` path (dp_init failure, before phy_init) has no PHY
   state to clean.  If SFP ports are added later, keep this invariant.
8. **E1 unchanged.**  The frozen `skb_bin_free_buffer()` interior-pointer
   `kfree()` escalation from WP3 still applies to every locally delivered
   or handler-pulled RX frame.  WP5 hands GDM4 frames at `base+0x40` and
   GDM1 frames at `base+0x3f`, exactly like WP3; the fix remains in
   packet_hook, not here.
9. **l2mtu growth while up** (WP2 risk 2).  `en7581_dp_gdm_change_l2mtu()`
   and the master ndo re-request the skb_bin class, but existing RX slots
   keep their mapped capacity; oversized frames are dropped and counted.
10. **eth1 before master.**  eth0/eth1 take the same `open_count` reference
    as a front-panel port, so opening either starts QDMA0/switch0.  The
    foundation force-closes the master in `->remove` while eth1 may still
    be up; `dp_cleanup()` stops/unregisters eth1 afterwards, and the
    phylink instance is destroyed only after that stop.  Do not reorder
    `phy_cleanup()`/`dp_cleanup()` in `en7581_main.c`.
11. **Probe-window open race.**  eth0/eth1 are registered before
    `en7581_phy_init()` (and, after the 9.2 move, before
    `switch_init_of()`).  `en7581_dp_master_hold()` refuses to start the
    master until `switch_init_of()` has succeeded, and `priv->phylink` is
    published only after a successful `phylink_create()`, so an open in
    that window fails with `-ENODEV` instead of touching a half-built
    path.  Normal uevent ordering makes this a non-issue; watch it on the
    first boot.
12. **MAC range.**  `en7581_dp_program_lan_macs()` reproduces upstream's
    min/max computation over all LAN devices.  If the board's stock boot
    programs a different `REG_FE_LAN_MAC_H`/LMIN/LMAX scheme, compare the
    register dump; the function is intentionally the only place that
    touches those registers.
