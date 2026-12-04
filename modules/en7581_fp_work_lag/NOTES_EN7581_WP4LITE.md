# NOTES — en7581_fp WP8-lite: eth5 (GDM2 PON netdev)

Date: 2026-11-28 (server ax3lab)
Scope: WP4 of the real-device merge — implement the WP8-lite `eth5` netdev in
`en7581_fp` exactly as specified in `realdevice_merge/MERGE_DESIGN.md` §3.3.
Chip-backend scope only: the four edited files are all under `en7581_fp/`.
No frozen module, kernel-tree file (WP2's realdev DTS), build script or board
was touched; no git.

## 1. What was implemented

`MERGE_DESIGN` §3.3 defines eth5 as a name-only GDM2 backend: a netdev literally
named `eth5` with a real `ethtool_ops`/`get_drvinfo`, carrier permanently off,
and **no** QDMA1 ring, GDM2 MAC/forwarding programming, PON PCS or phylink.  It
exists solely so the driver-agnostic RouterOS `portinfo` shim can create
`PON@pon1` in the honest `waiting-for-link-up` state (no fake states, R6).

Files changed (`en7581_fp/` only):

| File | Change |
|---|---|
| `en7581_fp.h` | new `struct net_device *pon_dev` in `struct en7581_fp`; prototype `int en7581_dp_create_pon(struct en7581_fp *fp)` |
| `en7581_dp.h` | `EN7581_PON_GDM_NAME "eth5"`; eth5/`gdm_id = 2` documentation for the reused `en7581_gdm_priv` |
| `en7581_dp.c` | WP8-lite section: dedicated PON `net_device_ops` + `ethtool_ops`, creation/registration, cleanup; header comments updated |
| `en7581_main.c` | probe call site inside the post-`switch_init_of()` RTNL block (after `en7581_init_port_stats()`), probe-order comment |
| `NOTES_EN7581_WP4LITE.md` | this file |

`pon_dev` is deliberately **not** stored in `fp->eth_gdm[]` (§3.3 item 1):
`en7581_update_fp_stats()` walks that array and would bind packet_hook
fast-path stats to a port that has no data path.  `eth_gdm[]` therefore stays
`{GDM1, NULL, NULL, GDM4}`.

### 1.1 Netdev setup (all design items)

- `alloc_etherdev_mqs(sizeof(struct en7581_gdm_priv), EN7581_NUM_SWITCH_QUEUES, 1)`.
- `priv->gdm_id = EN7581_GDM2_IDX (2)`; `phylink`, `master_held`, `port_np`,
  `pcs_np` stay zero/NULL, so no GDM1/GDM4 path can be entered from eth5.
- Dedicated static const tables (portinfo copies the table, so it must be real,
  not NULL):
  - `en7581_dp_pon_netdev_ops`: `ndo_open`, `ndo_stop`, `ndo_start_xmit`,
    `ndo_change_mtu`, `ndo_change_l2mtu`, `ndo_set_mac_address`,
    `ndo_validate_addr`, `ndo_get_stats64`.  No `ndo_fast_path_xmit`, no
    `ndo_xmit_commit`, no `ndo_tx_timeout`.
  - `en7581_dp_pon_ethtool_ops`: `get_drvinfo` (driver `en7581_fp`, bus
    `gdm2` via the shared `en7581_dp_gdm_get_drvinfo`), `get_link`
    (`ethtool_op_get_link`, carrier = 0), `get_link_ksettings`
    (`-EOPNOTSUPP`, no PON PCS attached).
- MAC: `en7581_dp_pick_addr(fp, EN7581_GDM2_IDX, addr)` — uses the GDM2 DT
  node `local-mac-address` parsed by the landed `of_get_mac_address()` path
  (WP2 supplies `02:dd:57:d4:b6:f7`); if absent it falls back to the switch
  node seed (same MSBs, warning + prefix fixup) and finally to a random
  address.
- `dev->dev.of_node = fp->gdm[EN7581_GDM2_IDX - 1].np` (the GDM2 node) so
  RouterOS reads `default-name`/`ros-name = "pon1"`; the node reference stays
  owned by `fp->gdm[]` until `en7581_dts_cleanup()`, which always runs after
  eth5 has been unregistered.
- `dev->l2mtu` from the master (fallback `EN7581_DEFAULT_L2MTU`),
  `dev->max_mtu = dev->l2mtu`.
- Stats: `pcpu_stat_type = NETDEV_PCPU_STAT_NONE`; `dev->stats` +
  `netdev_stats_to_stats64()` (the design's explicitly allowed option, so
  `ndo_get_stats64` never dereferences unallocated tstats).
- `IFF_NO_QUEUE`, `tx_queue_len = 0`, `needs_free_netdev = true`,
  `SET_NETDEV_DEV(dev, fp->dev)`; name set with `strscpy(..., IFNAMSIZ)`.

### 1.2 Ops semantics (honest, no data path)

| ndo | Behaviour |
|---|---|
| `open` | `netif_carrier_off(); netif_tx_start_all_queues(); return 0` — no master hold, no GDM2 register, no QDMA1, no phylink |
| `stop` | `netif_tx_stop_all_queues(); netif_carrier_off()` |
| `start_xmit` | `dev->stats.tx_dropped++`, `dev_kfree_skb_any(skb)`, `NETDEV_TX_OK` — truthful drop, no fake offload |
| `change_mtu` | validates 68..`EN7581_L2MTU_MAX`, stores `dev->mtu` (core does not store it when the ndo exists) |
| `change_l2mtu` | validates and stores `l2mtu`/`max_mtu`, clamps `mtu`; **no** GDM2 register is written (unlike eth0/eth1) |
| `set_mac_address` | `eth_prepare_mac_addr_change()` + `eth_commit_mac_addr_change()`, no HW |
| `get_stats64` | `netdev_stats_to_stats64(stats, &dev->stats)` |

Carrier: `netif_carrier_off()` is called before `register_netdevice()` (on an
uninitialised netdev this only sets `__LINK_STATE_NOCARRIER`; no linkwatch
event), again by `ndo_open`/`ndo_stop`, and no link polling exists anywhere.
`ethtool eth5` therefore reports "Link detected: no" and `dev_watchdog` cannot
reach its timeout branch (`netif_carrier_ok()` gate).

### 1.3 Conditions, naming and errors

- Creation condition: `fp->gdm[EN7581_GDM2_IDX - 1].present && gdm->pon`
  (`airoha,pon-data-path`).  If absent: one `dev_warn`, return 0, Ethernet
  fast path continues without eth5.
- Placement: inside `en7581_probe()`'s existing RTNL block, after
  `switch_init_of()` succeeded and after `en7581_init_port_stats()` — by then
  eth0/eth1 exist and the frozen switch port constructor owns eth2..eth4.
- Name handling per risk R2: `__dev_get_by_name(&init_net, "eth5")` is checked
  while RTNL is held; a collision is a loud `dev_err` + `-EEXIST`, **never** an
  `eth%d` fallback (portinfo matches the literal name).  Probe logs a warning
  and continues; the Ethernet data path must still come up.
- Allocation/registration failure: error logged, `dev->dev.of_node` cleared,
  `free_netdev()`; probe continues with a warning.

## 2. Lifecycle integration (code review; no x86 insmod possible)

### 2.1 Probe success (landed order)

```
en7581_dts_parse          -> gdm2 present/pon/loc-mac parsed, np ref held
en7581_hw_init
en7581_master_create      -> switch0 registered
en7581_dp_init            -> RTNL: master ops swap, eth0 (GDM1), eth1 (GDM4)
switch_init_of()          -> ports eth2..eth4 created (RTNL held)
                          -> set EN7581_STATE_SWITCH_INIT
                          -> init_port_stats
                          -> en7581_dp_create_pon()  <-- eth5 registered,
                             carrier off, no data path
                          -> update_fp_stats (eth5 intentionally not visited)
rtnl_unlock
en7581_phy_init
```

Registration order is unchanged for eth0/eth1/switch0/eth2..eth4; eth5 is the
last netdev added and keeps its literal name.  The WP5 note section 9.2 call
move is already landed in `en7581_main.c` (`dp_init` before `switch_init_of`).

### 2.2 Teardown paths (eth5 included)

`en7581_dp_cleanup_locked()` now tears down eth5 **first**, before the
eth1/GDM4 and eth0/GDM1 blocks:

```
if (fp->pon_dev) {
        fp->pon_dev = NULL;
        if (netif_running(pon)) dev_close(pon);   /* ndo_stop: queues off */
        pon->dev.of_node = NULL;                  /* borrow, no of_node_put */
        unregister_netdevice(pon);                /* needs_free_netdev */
}
```

- No `en7581_tx_commit_purge()` for eth5: it never enters packet_hook's
  commit list (no fast-path xmit, no `en7581_tx_skb()`).
- Probe unwind (`err_dp`, e.g. `en7581_phy_init()` returns `-EPROBE_DEFER`):
  `EN7581_STATE_SWITCH_INIT` is still set, so `en7581_dp_cleanup()` takes RTNL
  itself; eth5 is closed/unregistered there, before `switch_cleanup()` and
  `en7581_dts_cleanup()` (the DT node outlives the netdev).
- `switch_init_of()` failure: eth5 was never created; `en7581_dp_cleanup()`
  runs inside the probe's RTNL block (state bit clear) and only unwinds
  eth1/eth0.
- `->remove`: RTNL held, `EN7581_STATE_SWITCH_INIT` cleared before
  `switch_cleanup()`; eth5 is closed/unregistered while the DT node is still
  valid; netdev memory is freed at `rtnl_unlock()` before `en7581_dts_cleanup()`
  drops the GDM2 node reference.
- `en7581_dp_init()` internal failure: its own rollback calls
  `en7581_dp_cleanup_locked()`; `pon_dev` is NULL at that point.

### 2.3 Open/stop vs module state bits

eth5 does not read or modify `EN7581_STATE_OPEN`, `EN7581_STATE_SWITCH_INIT`
or the master `open_count`; it is independent of the Ethernet data path by
design.  Its safe stubs are valid only while the module is loaded, and the
module's teardown always `dev_close()`es it under RTNL before freeing, so the
state bits remain consistent with the master lifecycle.  No ASIC or link state
is faked: no GDM2/QDMA1 register is written and carrier never goes up.

### 2.4 Accepted review findings / residual risks

- If `eth5` were already taken by another driver, no PON netdev is created and
  `portinfo` cannot hook it; this is R2's intended loud failure and does not
  fail the board Ethernet probe.
- portinfo copies the ethtool table by value, so it only requires the table to
  exist at NETDEV_REGISTER time; load order (`en7581_fp` before `portinfo` in
  `ros.insmod`) plus portinfo's init-time scan over existing netdevs covers
  both orders.
- No PON data path: transmitted frames are dropped and counted, never queued.

## 3. What official portinfo will do to eth5

`portinfo_eth5.ko` (`PORTINFO_DEFAULT_IFNAME "eth5"`, board variant) matches
the netdev by exact name (`ros_match()`), requires only
`dev->ethtool_ops != NULL`, copies the whole const `ethtool_ops` table and
replaces `get_drvinfo` (`ros_hook_dev()`).  On NETDEV_REGISTER and at module
init it hooks every existing netdev, so eth5 is hooked whether it registers
before or after portinfo loads.  `ros_get_drvinfo()` then fills
`reserved2[0] = 0xafaf4554`, `reserved2[4] = flags (0x1)` and
`reserved2[8] = extra`; official `net` uses that magic plus `hasPackage("pon")`
and the node `ros-name = "pon1"` to create `PON@pon1`.  Because the carrier is
off, the official monitor state is `waiting-for-link-up` (state 1, link down,
timer not scheduled), exactly as on the reference board without fibre.  The
PON serial shown by RouterOS is derived from `dev->dev_addr`
(`02:dd:57:d4:b6:f7` -> `57D4B6F7` after WP2's D3 delta).

## 4. DT properties consumed

No new required properties were added; the existing landed parser supplies
everything:

| Node / property | Use in WP8-lite |
|---|---|
| ethernet node `compatible = "rb,eth-en7581-fp"` | platform driver match |
| child `gdm2: ethernet@2 { compatible = "airoha,eth-mac"; reg = <2>; status = "okay"; airoha,pon-data-path; }` | `fp->gdm[1]` present + `pon` -> eth5 created |
| GDM2 `local-mac-address` (WP2 D3: `[02 dd 57 d4 b6 f7]`) | eth5 MAC via `of_get_mac_address()` -> `en7581_dp_pick_addr()` |
| GDM2 `default-name` / `ros-name = "pon1"` (WP2 D3) | published through `dev->dev.of_node` for official net naming |
| GDM2 `pcs-handle = <&pon_pcs>`, `airoha,pon-data-path` | parsed (PON marker); the PCS is **not** attached in WP8-lite |
| ethernet `switch`, `reg`/`reset`, `memory-region` set | unchanged foundation requirements |

At validation time the realdev DTS already carries WP2's D3 delta:
`gdm2` has `default-name`/`ros-name = "pon1"`,
`local-mac-address = [02 dd 57 d4 b6 f7]`, `airoha,pon-data-path` and
`status = "okay"`, so the landed parser populates `fp->gdm[1]` exactly as the
WP8-lite code expects.

Base-DTS compatibility: before WP2's D3 the GDM2 node still used
`nvmem-cells`; if `of_get_mac_address()` cannot resolve it at probe time the
safe fallback (switch-node seed or random) keeps eth5 creatable.  The
`eth5` name/`pon1` naming contract only needs D3 for the exact F7 MAC/serial.

## 5. WP8 (real PON data path) hooks left for the future

`en7581_dp_create_pon()` is the single extension point.  A later WP8 can,
without changing the WP8-lite netdev name/lifecycle contract:

1. attach the PON PCS/phylink (`pcs-handle = <&pon_pcs>`) and drive
   `netif_carrier_on/off` from the PON link state instead of the fixed
   `netif_carrier_off`;
2. program GDM2 (`en7581_dp_program_gdm(fp, EN7581_GDM2_IDX, ...)`) and the
   PON tag/flows — intentionally **not** called today;
3. start QDMA1 (`fp->qdma[EN7581_QDMA1]` is ioremapped by the foundation but
   not initialised by WP2 phase 1) and add PON RX/TX movers, replacing the
   drop-only `ndo_start_xmit`/adding `ndo_fast_path_xmit`;
4. integrate the PON controller compatibility surface (A's `airoha-xpon`
   binds to the built-in `airoha_eth` controller, which does not probe under
   the merged DTS) or rebuild that stack against the unified tree;
5. wire `ndo_change_l2mtu` to a hardware register and EN7572/BOSA control.

Until then eth5 stays a truthful carrier-off placeholder; no WP8 work is
pre-empted here.

## 6. Build validation (realdev tree)

Environment (WP1 recipe):

```
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
make -C $K M=$W/en7581_fp \
     KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers $W/phy_helper/Module.symvers $W/packet_hook/Module.symvers" \
     ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```

Symvers inputs snapshotted before the build to avoid the concurrent WP3
rebuild window (identical content):

| Snapshot | sha256 |
|---|---|
| `/tmp/wp4lite_symvers/switch.symvers` | `abe3496c9e93b3a3a8616bcc733ff518b5055de9134edfae15d1764f0cae6bbe` |
| `/tmp/wp4lite_symvers/phy_helper.symvers` | `2e4c718bc9b1cda8a192cf46d3a6f1f89a779026bdb3e8627227bc6d6e15de6d` |
| `/tmp/wp4lite_symvers/packet_hook.symvers` | `b748102f77df57261ba5b2d817723718a8129ce038daed31766b57fb06bcef52` |

Results:

- `MAKE_RC=0`, full 12-object rebuild against the realdev tree; log
  `/tmp/wp4lite_build.log` (22 lines).
- Exactly one warning, byte-for-byte the same benign baseline warning as the
  01:28 build of the same module:
  `WARNING: modpost: missing MODULE_DESCRIPTION() in en7581_fp.o`.  Zero new
  compiler warnings, zero errors.
- New symbols in `en7581_fp.ko` (`nm`):
  `T en7581_dp_create_pon` (strong global) plus local `t` functions
  (`en7581_dp_pon_open/stop/start_xmit/change_mtu/change_l2mtu/
  set_mac_address/get_stats64`) and `r` const tables
  (`en7581_dp_pon_netdev_ops`, `en7581_dp_pon_ethtool_ops`).
- Zero unresolved: the 153 unique undefined symbols all exist in the realdev
  `Module.symvers` or the three dependency symvers (`comm -23` empty);
  modpost reported no unresolved/undefined errors.
- No `fwdfast`/`fastpath_register_hw` symbol references (verify.sh rule).
- `modinfo`: `depends: switch,packet_hook,phy_helper`;
  `vermagic: 6.18.60 SMP mod_unload aarch64`.

### 6.1 Final artifact record (for the WP5 manifest)

```
file:      /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/en7581_fp/en7581_fp.ko
size:      1174888 bytes
sha256:    932d8fb9cf88b08642f5becfb44507c6c4c4331e7d5eabb15abd82e259af3097
vermagic:  6.18.60 SMP mod_unload aarch64
depends:   switch,packet_hook,phy_helper
```

The module now includes eth5.  WP3 must not rebuild `en7581_fp` from a
different source path (DWARF paths would change the hash); use this artifact
or rebuild from this directory with the command above.

## 7. Changed-source hashes and mirror state

| File (server `$W/en7581_fp/`) | sha256 |
|---|---|
| `en7581_dp.c` | `dfcc7b7584bbaad7b8baea3af57c5c042f841ce44342b0d2740135e0a7cd941e` |
| `en7581_dp.h` | `b7453c91011364f06e05ce8a8b78b5a49d09ed48c686fd0c2705501560d93194` |
| `en7581_fp.h` | `e0981baf281871683e73e3b162f0b6c81020d1781c1317466afa0bf666c49af5` |
| `en7581_main.c` | `a941c71f9e68d55c09f35d09f7eeb901a0d666d80ef93756a65c12cb78878c82` |

All four files plus this note are mirrored byte-identically to
`E:/project/ipq_router/XG-040G-MD/fwdfast/fwdfast_kmod/en7581_fp/`
(sha256 compared on both sides).  No frozen module, `switch/`, `phy_helper/`,
`packet_hook/`, kernel tree, DTS, build script, initrd/TFTP file or board was
modified; no git commit.
