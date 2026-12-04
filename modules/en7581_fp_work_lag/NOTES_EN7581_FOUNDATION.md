# en7581_fp foundation notes - WP0 + WP1

Status: **WP0+WP1 implementation complete (2026-11-27).**  The partial module
builds cleanly against the C1-C4 kernel with the three frozen provider
modules' symvers, links `en7581_fp.ko`, and passes the ABI asserts.  The
data path is intentionally absent: every WP2..WP5 entry point is a loud
weak stub (section 8).

Authoritative design: `../airoha_binding/DESIGN_EN7581_BACKEND.md`
(sections 6-13).  This file records what was actually frozen in WP0 and
what the follow-up WPs must consume.

Module directory: `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/en7581_fp/`
Windows mirror: `E:/project/ipq_router/XG-040G-MD/fwdfast/fwdfast_kmod/en7581_fp/`

---

## 1. Files and line counts (WP0+WP1)

| File | LOC | Owner | Purpose |
|---|---:|---|---|
| `Makefile` | 20 | WP0 | external-module Kbuild; object list + include paths |
| `Kconfig` | 21 | WP0 | reference-only tristate entry |
| `en7581_regs.h` | 1073 | WP0 | FE/GDM/QDMA register map, descriptor/message fields, PSE/GDM enums |
| `en7581_gsw_regs.h` | 650 | WP0 | GSW (MT7531-family) registers, ATU/VTU/MIB/MDIO-IAC/tag encoding, setup/PLL blocks |
| `en7581_fp.h` | 437 | WP0 | internal ABI: resource container, GDM/DT objects, ring state, prototypes |
| `en7581_abi_check.c` | 228 | WP0 | compile-time switch/phy/port/mac/type offset gate |
| `en7581_main.c` | 556 | WP1 | platform driver, probe/remove, switch0 master, open/stop, module init/exit |
| `en7581_dts.c` | 420 | WP1 | DT parse: resources, resets (FE + GSW), switch phandle, GDM children, MDIO, reserved memory |
| `en7581_hw.c` | 616 | WP1 | FE/GSW reset sequencing, FE init (upstream sequence minus PPE), GDM helpers |
| `en7581_wip_stubs.c` | 253 | WP0 | weak WP2..WP5 stubs + weak switch_type skeleton |
| **total (sources)** | **4274** | | 1,723 of these are register-map boilerplate |

The design estimate was ~2,400 LOC for WP0+WP1; the overage is the complete
register map (the design asked for an exact mirror) and the 1:1 upstream FE
init sequence.

---

## 2. Frozen-contract binding (no edits outside this directory)

Imports from the three frozen modules, exactly as exported (verified with
`nm -u` + provider `Module.symvers`):

| Provider | Imported symbols |
|---|---|
| `switch.ko` | `alloc_switchdev`, `register_switch_type`, `unregister_switch_type`, `switch_find_node`, `switch_get_mac`, `switch_init_of`, `switch_start`, `switch_stop`, `switch_cleanup`, `switch_select_queue`, `switch_change_mtu`, `switch_change_l2mtu`, `switch_set_mac_address`, `switch_ioctl`, `switch_tx_timeout`, `switch_get_strings`, `switch_get_sset_count`, `switch_get_ethtool_stats` |
| `packet_hook.ko` | `skb_bin_request`, `skb_bin_release`, `skb_bin_free_buffer` (stub TX drop), `fast_path_update_stats`, `fast_path_get_stats64` |
| `phy_helper.ko` | `phy_default_ops` (strong data reference; the `switch_phy_ops` first-slot base chain) |

`modinfo en7581_fp.ko` => `depends: switch,packet_hook,phy_helper`.
Load order is therefore `packet_hook -> switch -> phy_helper -> en7581_fp`
(the design's order; the module loader enforces it).

Deliberate deviations from design section 6.3, forced by the frozen export
set:

1. **`ndo_eth_ioctl`/`ndo_siocdevprivate` are not installed on the master.**
   `switch/Module.symvers` exports only `switch_ioctl`; `switch_eth_ioctl`
   and `switch_siocdevprivate` are module-local.  The master uses
   `.ndo_do_ioctl = switch_ioctl` exactly like `alder_dp_switch_ops`.  The
   port netdevs created by frozen `switch_port_create()` receive the full
   internal split table, so private port ioctls are unaffected.  If a later
   switch.ko ever exports them, add the two slots here.
2. **`en7581_regs.h` is split into FE/QDMA (`en7581_regs.h`) and GSW
   (`en7581_gsw_regs.h`).**  WP2 includes only the former; WP4 includes both.
3. `switch.h` declares `phy_default_ops` nowhere; this module declares
   `extern struct switch_phy_ops phy_default_ops` because `phy_helper.h`
   cannot be included next to `switch.h` (type conflict, the same constraint
   recorded in NOTES_WP5.md section 4.5).  The 0x50-byte layout equivalence
   is asserted in phy_helper.h and relied on only for the `default_ops`
   base-chain slot.

No file outside `en7581_fp/` was created or modified in this wave.  No
kernel-tree edit, no `build_all.sh`/`verify.sh` wiring, no git commit.

---

## 3. Header inventory: what each following WP consumes

`en7581_fp.h` is the frozen internal ABI.  Ownership tags inside the file
(`[F]`, `[2]`, `[3]`, `[4]`, `[5]`) mark writers.

### WP2 (QDMA + rings)
- `struct en7581_qdma`, `en7581_tx_ring`, `en7581_rx_ring`,
  `en7581_tx_irq`, `en7581_tx_buf`, `en7581_rx_buf`.
- `EN7581_NUM_{TX,RX}_RING` (32), `EN7581_TX_DSCP_NUM` (1024),
  `EN7581_RX_DSCP_NUM(q)` (upstream table), `EN7581_IRQ_QUEUE_LEN`,
  `EN7581_NUM_TX_IRQ` (2), `EN7581_NUM_IRQ_BANKS` (4).
- `en7581_qdma_rr/wr/rmw`, `en7581_fe_rr/wr/rmw/get`.
- `fp->qdma_base[2]`, `fp->qdma_res[2]`, `fp->qdma_buf[2]` (reserved-memory
  base/size already parsed; `qdma0-buf` 32 MiB, `qdma1-buf` 16 MiB).
- All QDMA register/field macros in `en7581_regs.h` (verbatim upstream).
- Stub to replace: `en7581_qdma_{init,cleanup,start,stop}`.
- The design's RX buffer rule (DESIGN section 8): every descriptor owns one
  `skb_bin_alloc_buffer()` buffer, DMA map from `base + 0x40`; the 0x3f/0x40
  offsets are `EN7581_RX_TAG_OFFSET` / `EN7581_RX_DATA_OFFSET`.

### WP3 (TX/RX movers + stats)
- `struct en7581_tx_buf.fpb` stores the exact tagged `fp_buf` word for
  `skb_bin_free_buffer(fp_buf_addr(&fpb))` at completion.
- `struct en7581_rx_buf.base` is the allocation base; the port byte goes to
  `base + EN7581_RX_TAG_OFFSET` and `fp_buf_set(&fpb, base + 0x3f, len+1)`
  feeds `switch_rx_fast()`.
- `switch.h`'s `switch_tx(mac, queue, count)`, `switch_rx_fast`,
  `fast_path_rx_noinvalidate_nostats`, `fp_buf_set/fp_buf_addr/fpb_pull`.
- Master `ndo_fast_path_xmit` / `ndo_xmit_commit` already installed by WP1
  and route to `en7581_tx_fast()` / `en7581_tx_commit()`.
- Stubs to replace: `en7581_tx_{skb,fast,commit}`, `en7581_stats_update`.

### WP4 (GSW + switch ops)
- `en7581_gsw_regs.h` in full: PCR/PSC/PVC/PPBV1/SSP/PMCR, VTU
  (`VTCR/VAWD1/VAWD2`), ATU (`ATA1/ATA2/ATWD/ATC/TSRA1/TSRA2/ATRD`), MIB
  block and `MT7530_MIB_CCR`, `MT753X_MFC`, `MT7531_CFC`,
  `MT753X_CPORT_SPTAG_CFG`, `MT7531_PHY_IAC` (C22/C45), `MT7530_GMACCR`,
  ageing (`MT7530_AAC`), chip ID (`MT7530_CREV`).
- `en7581_gsw_rr/wr/rmw` raw accessors; `fp->sw.base` (0x8000 ioremapped),
  `fp->sw.res`, `fp->gsw_lock` (indirect register/MDIO sequences).
- `en7581_queue_map` (strong, five 16-byte records) and the weak
  `en7581_switch_type` skeleton to replace with the strong design-section
  7.2 instance.
- MDIO adapters already call `en7581_gsw_mdio_read/write(fp, phy, reg)`;
  WP4 implements them over IAC 0x701c with `fp->mdio_lock`.
- Stubs to replace: `en7581_gsw_{init,cleanup,mdio_read,mdio_write}` and the
  weak `en7581_switch_type`.

### WP5 (data plane + PHY)
- `fp->gdm[4]` with `id`, `np`, `mac[]`, `mac_valid`, `mode`, `phy.addr/np`;
  `fp->mdio_phys[]` (all DT PHYs, including 10/11/12 and 15), `fp->sw.mac`.
- `en7581_gdm_set_fwd_cfg/gdm_set_frame_size/gdm_set_mac`.
- `en7581_dp_ethtool` skeleton on the master; `en7581_init_port_stats` and
  `en7581_update_fp_stats` are strong helpers WP5 can reuse.
- `fp->eth_gdm[4]` slots for eth0 (GDM1), eth1 (GDM4), eth5 (GDM2/WP8).
- Stubs to replace: `en7581_dp_{init,cleanup,open,stop}`,
  `en7581_phy_{init,cleanup}`.

### WP8 (PON, later)
- GDM2 registers are in the map; `fp->gdm[1]` carries `airoha,pon-data-path`.
  `en7581_fe_init` already programs the shared FE/GDM2 registers.  QDMA1 is
  ioremapped but not initialised by WP2 phase 1.

---

## 4. ABI asserts (en7581_abi_check.c)

The file is a compile-time gate; it emits no code.  Asserted independently
of switch/switch_abi_check.c:

- `struct switch_type` size 0x200 and all 59 member offsets (list 0x00 ..
  phy_ops_store 0x1b0), matching design section 7.2.
- `struct switch_phy_ops` size 0x50 and every slot.
- `struct switch_phy` 0x2c0, `switch_phy_group` 0x20, key offsets
  (`status` 0x188, `state` 0x18c).
- `struct switch_port` 0x27c0 and the offsets used by the backend
  (`phy` 0x8, `cfg` 0x708, `id` 0x70a, `mac` 0x710, `tx_queues` 0x780,
  `opts` 0x2784, `of_node` 0x2798).
- `struct switch_mac` 0x5380 and every field the design references
  (`tx_buffer_count` 0x14, `l2mtu_limit` 0x18, `mii` 0x58, `type` 0xa0,
  `cpu_ids` 0x2e0, `ports_by_id` 0x528, `ports` 0x928, `tx_queues` 0xd40,
  `stat_region` 0x2d48, `stat_values` 0x3d08, `master_phy` 0x4f78,
  `wq` 0x52f0, `fdb_mutex` 0x52f8, `stopping` 0x5318).
- `struct fp_buf` 8 bytes; `struct en7581_qdma_desc` 32 bytes with field
  offsets 0x00/0x04/0x08/0x0c/0x10/0x14/0x18/0x1c.
- Register spot checks (`PSE_BASE`, GDM bases, MAC LMIN/LMAX, QDMA ring
  base formulas, MT7530_PCR_P/PMCR/PPBV1/MIB/CPORT_SPTAG_CFG/IAC/CREV).
- PSE port ids (CDM1=0, GDM1=1, GDM4=9, DROP=15), switch id 51/variant 39,
  `EN7581_SPTAG_PORT`, `EN7581_SP_TAG`, RX 0x3f/0x40 offsets.
- Ring-state sizing to the design: 32 TX rings, 32 RX rings, 2 TX-IRQ
  queues, 4 IRQ banks, 2 QDMAs, 4 GDMs, 1024 TX descriptors and the exact
  upstream `RX_DSCP_NUM()` table (1024/128/32) and `IRQ_QUEUE_LEN()`
  (2048/1024).

If a future `switch.h`/vendor-kernel change moves any field, the build
fails here before any hardware is touched.

---

## 5. Register-map provenance

| Region | Source | Notes |
|---|---|---|
| FE 0x1fb50000 (0x2600) | upstream `drivers/net/ethernet/airoha/airoha_regs.h` | offsets/masks copied 1:1; local enums from `airoha_eth.h` (PSE ports, GDM indices, ring counts) |
| QDMA 0x1fb54000/0x1fb56000 (0x2000 each) | upstream `airoha_regs.h` | ring/index/IRQ/descriptor/message fields; `struct en7581_qdma_desc` = upstream 8-word descriptor |
| GDM | upstream `airoha_regs.h` + `airoha_eth.c` 4961-5045 | FWD/INGRESS/LEN/SRC_PORT and SPORT decode values |
| GSW 0x1fb58000 (0x8000) | ffsw salvage: `/tmp/ffsw_survey/drivers/net/dsa/mt7530.h`, `mt7530-ffsw.c`, in-tree `mt7530.c` | MT7531-family register interface; MDIO IAC at 0x701c; EN7581 CPORT_SPTAG_CFG at 0x7c10; setup-sequence registers (SYS_CTRL/TOP_SIG/GPIO_MODE/PLLGP/CLKGEN/CORE_PLL groups) included for WP4's chip init |
| Tag encoding | ffsw `mt7530-ffsw.c` + `airoha_get_dsa_tag()` evidence | `(tpid<<8)|(1<<port)`, transported in QDMA SP_TAG, **not** inserted in the frame |

The upstream driver is register-level reference only: nothing from
`airoha_eth.c` is linked, patched or re-exported.  No in-tree mt7530 DSA
driver binds on this board because the DTS compatible changes in WP6.

Mechanical parity check of `en7581_regs.h` against upstream
`airoha_regs.h` (macro-name + expanded-value compare, multi-line defines
joined): **669 upstream defines, 669 present, zero value differences**, plus
27 local additions (PSE/GDM enums, ring-count constants, descriptor struct,
local MTU/tag constants); the only renamed symbol is the include guard.
The GSW header is the ffsw-salvage subset (262 of 452 `mt7530.h` defines
with identical values); the ~190 omitted defines are MT7530-only
TRGMII/RGMII clock tuning, LED, GPIO, BPDU/PAE trap, EEE, rate-limiter and
P5/P6 strapping blocks that the ffsw sequence never touches - plus the
setup/PLL block that WP4's bring-up may need, which IS included.

---

## 6. DT binding as implemented (WP6/DTS contract)

**Platform driver match table** (`en7581_main.c`):

```c
static const struct of_device_id en7581_fp_of_match[] = {
        { .compatible = "rb,eth-en7581-fp" },
        { }
};
```

This is the only compatible the backend matches.  It deliberately does not
match `"airoha,en7581-eth"`, so the built-in `airoha_eth` driver stays
unbound.  `MODULE_DEVICE_TABLE(of, ...)` emits
`of:N*T*Crb,eth-en7581-fp`.

**Ethernet resource container** (`ethernet@1fb50000`):

| Property | Required | Backend use |
|---|---|---|
| `compatible = "rb,eth-en7581-fp"` | yes | driver match |
| `reg-names = "fe","qdma0","qdma1"` + 3 `reg` entries | yes | `devm_platform_ioremap_resource_byname`; sizes 0x2600/0x2000/0x2000 |
| `resets` + `reset-names = "fe","pdma","qdma","xsi-mac","hsi0-mac","hsi1-mac","hsi-mac","xfp-mac"` | yes | first 3 -> `fp->rsts[3]`, last 4 -> `fp->xsi_rsts[4]`; exact reset sequence of upstream `airoha_hw_init()` (assert xsi, assert fe group, deassert xsi, 20 ms, deassert fe group, 20 ms) |
| `interrupts` (10, qdma0 4 + qdma1 4 + 2 shared) | yes (warn if <8) | WP2 requests banks in the upstream order `4*id+i` |
| `memory-region` + `memory-region-names = "qdma0-buf","qdma1-buf"` | optional | parsed to `fp->qdma_buf[i].base/size` for WP2's HW-forward queue |
| `switch = <&switch>` | recommended | switch data-node phandle; fallback is a whole-tree `switch_find_node()` search |
| `mdio { ... }` | yes for PHYs | PHY nodes parsed to `fp->mdio_phys[]`; if absent here, the parser falls back to the switch node's `mdio` container (interim PONWRT DT) |
| child `ethernet@N { compatible = "airoha,eth-mac"; reg = <N>; }` | GDM1 required for the CPU conduit | parsed to `fp->gdm[N-1]`: MAC via `of_get_mac_address` (nvmem), `phy-mode`, `airoha,pon-data-path`, optional `ethernet-port@0` child (`compatible = "airoha,eth-port"`) with `phy-handle`/`phy-mode` |

**Switch data node** (`switch@1fb58000`):

- Compatible **must** be `"rb,switch-mt7531ae"` (the frozen table entry with
  data `{51,39}`).  The backend asks frozen `switch_find_node()` to validate
  it and return the match data; a wrong compatible fails probe with a clear
  error because `switch_init_of()` could never resolve type 51.
- `reg = <0x0 0x1fb58000 0x0 0x8000>`; the backend `devm_ioremap`s the
  window through the phandle (no platform device is created, no driver
  binds).
- `resets = <&scuclk EN7581_GSW_RST>` is optional but expected.  WP1 gets
  it with `of_reset_control_get_exclusive()` and `en7581_hw_init()` pulses
  it (5 ms low, 10 ms settle) before `en7581_gsw_init()`.  A missing
  property is tolerated with a debug-only warning so the foundation runs on
  an interim DT.
- Children must be exactly `port@2`, `port@3`, `port@4`, `port@6` (the
  frozen `switch_init_add_overhead()` walks every direct child and requires
  `reg`).  `port@6` carries `hidden;`.  User ports carry `phy = <&gsw_phyN>`
  and `ros-name`.
- `nvmem-cells`/`mac-address` on this node seed the switch MAC and the
  generated port addresses; `switch_get_mac()` is called by the backend and
  again inside `switch_init_of()` (same node -> same seed).  If absent, each
  call generates an independent random address; WP6 must provide the nvmem
  cells (it does).

**MAC/PHY wiring contract for later WPs** (parse results only in WP1):

- `fp->mdio_phys[]` includes `gsw_phy2/3/4` at reg 10/11/12 and `en8811` at
  reg 15 with `phy_interface_t mode`.
- `fp->gdm[0]` (GDM1) = CPU conduit eth0; `fp->gdm[3]` (GDM4) = eth1 with
  `phy.addr = 15`, `phy.mode = 2500base-x`.
- GDM2 (`iroha,pon-data-path`) is parsed but not registered in phase 1.

The probe order is: DT parse -> resets+FE init -> WP2 QDMA init -> WP4 GSW
init -> `alloc_switchdev(0, sizeof(struct switch_mac), 4)` + register ->
`switch_init_of()` under RTNL -> LAN MAC high from the DT seed -> per-port
pcpu stats -> `fast_path_update_stats()` for master/ports -> WP5 dp/phy
init.

---

## 7. Master netdev (WP1 skeleton)

- `alloc_switchdev(0, sizeof(struct switch_mac) = 0x5380, 4)`, name
  `switch0`; `l2mtu = 0x640`, `watchdog_timeo = 500`,
  `pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS`.
- `mac->dev`, `tx_buffer_count = 0x800` (power of two, required by
  `switch_init_add_overhead`), `l2mtu_limit = 9198`, `flags |= 1`,
  `mii` wired to `en7581_gsw_mdio_*` (WP4) with 0x1f masks and
  `supports_gmii = 1`; the vendor `mac+0x28` and `master_phy.mii` shadows
  are copied like alder.
- `netdev_ops`: open/stop, start_xmit (weak WP3), fast_path_xmit/commit
  (weak WP3), select_queue/change_mtu/change_l2mtu/set_mac/validate/
  do_ioctl/tx_timeout/get_stats64 from the frozen switch/packet_hook
  exports.
- `ethtool_ops`: drvinfo + link + switch string/count/stats exports; WP5 may
  extend.
- `en7581_init_port_stats()` allocates `pcpu_sw_netstats` for every port
  netdev whose `pcpu_stat_type == NONE` (required because frozen
  `switch_rx_fast()`/`switch_port_xmit()` call `dev_sw_netstats_*_add()`).
- Open: `skb_bin_request(l2mtu + 0x52)` -> WP2 `qdma_start` -> WP5
  `dp_open` -> `switch_start()` (type->reset/check/set_l2mtu + port
  enable) -> `fast_path_update_stats()`.  Stop reverses it.

---

## 8. WIP weak stubs (en7581_wip_stubs.c)

Every symbol below is `__weak` and prints a one-shot
`en7581_fp: WIP STUB: <name> (<WP>) not implemented yet` when reached.

| WP | Symbol | Stub behavior |
|---|---|---|
| WP2 | `en7581_qdma_init` | warn, return 0 (probe continues) |
| WP2 | `en7581_qdma_cleanup` / `_start` / `_stop` | cleanup no-op; start warns+0; stop no-op |
| WP3 | `en7581_tx_skb` | warn, `kfree_skb`, return -EOPNOTSUPP |
| WP3 | `en7581_tx_fast` | warn, `skb_bin_free_buffer(fp_buf_addr(fpb))`, return -EOPNOTSUPP |
| WP3 | `en7581_tx_commit` | warn, return 0 |
| WP3 | `en7581_stats_update` | warn, no-op |
| WP4 | `en7581_gsw_init` | warn, return 0 |
| WP4 | `en7581_gsw_cleanup` | no-op |
| WP4 | `en7581_gsw_mdio_read` | warn, return 0xffff |
| WP4 | `en7581_gsw_mdio_write` | warn, no-op |
| WP4 | `en7581_switch_type` (data, size 0x200) | id 51; set_enabled/init/check/read/write/rx_fast minimal; all other ops NULL; phy_ops_store.default_ops = &phy_default_ops |
| WP5 | `en7581_dp_init` / `_open` / `en7581_phy_init` | warn, return 0 |
| WP5 | `en7581_dp_cleanup` / `_stop` / `en7581_phy_cleanup` | no-op |

Replacement rule: define the symbol **strong** in the owning WP's
translation unit; the linker silently prefers it.  Once every stub has a
strong owner, remove `en7581_wip_stubs.o` from `en7581_fp-y` (and the weak
`en7581_switch_type` copy disappears).  Do not add prototypes with `__weak`
to `en7581_fp.h`; it intentionally declares plain prototypes.

---

## 9. Build and validation evidence

Environment (same as `build_all.sh`):

```
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export PATH=$T/bin:$PATH STAGING_DIR=$T

make -C $K M=$W/en7581_fp ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- W=1 \
     KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers \
                          $W/phy_helper/Module.symvers \
                          $W/packet_hook/Module.symvers" modules
```

Result (2026-11-27, final clean rebuild, log `/tmp/en7581_build_final4.log`):

- **rc=0**; `en7581_fp.ko` 316,448 bytes.
- Zero compiler warnings from the seven object builds.
- One modpost line: `WARNING: modpost: missing MODULE_DESCRIPTION() in
  en7581_fp.o` - the known tree-wide `CONFIG_MODULE_STRIPPED=y` artefact
  (the source does carry `MODULE_DESCRIPTION`).
- `modinfo`: `license GPL`, `vermagic 6.18.60 SMP mod_unload aarch64`,
  `depends: switch,packet_hook,phy_helper`, two
  `of:N*T*Crb,eth-en7581-fp` aliases.
- Undefined symbols: 76 total; **all** resolve to (a) the three provider
  symvers sets or (b) the kernel's `vmlinux` exports (modpost would have
  failed otherwise).  No undefined symbol outside the expected set.

`nm -S en7581_fp.ko` weak/strong split (proof):

```
T en7581_dts_parse / en7581_dts_cleanup
T en7581_fe_init / en7581_hw_init / en7581_hw_reset / en7581_hw_cleanup
T en7581_gdm_set_fwd_cfg / en7581_gdm_set_frame_size / en7581_gdm_set_mac
T en7581_master_open / en7581_master_stop / en7581_master_change_l2mtu
T en7581_init_port_stats / en7581_update_fp_stats
R en7581_queue_map                       (0x50 bytes)
B en7581_fp
W en7581_qdma_{init,cleanup,start,stop}
W en7581_tx_{skb,fast,commit} / en7581_stats_update
W en7581_gsw_{init,cleanup,mdio_read,mdio_write}
W en7581_dp_{init,cleanup,open,stop} / en7581_phy_{init,cleanup}
V en7581_switch_type                      (0x200 bytes, weak data skeleton)
```

---

## 10. Integration instructions

1. **Build scripts** (final validation WP): add `en7581_fp` to the module
   list in `build_all.sh`/`verify.sh` and give it the same
   `KBUILD_EXTRA_SYMBOLS` form as `alder_eth`:
   `$W/switch/Module.symvers $W/phy_helper/Module.symvers
   $W/packet_hook/Module.symvers`.
2. **Makefile object append** per WP (comment block in the Makefile):
   WP2 `en7581_qdma.o en7581_ring.o`; WP3 `en7581_txrx.o en7581_stats.o`;
   WP4 `en7581_gsw.o en7581_switch_ops.o`; WP5 `en7581_dp.o
   en7581_phy.o`; WP8 `en7581_pon.o`.  Delete `en7581_wip_stubs.o` when
   every weak symbol has a strong owner.
3. **Load order**: `packet_hook -> switch -> phy_helper -> en7581_fp`.
4. **DT**: WP6 authors the DTS from section 6 above.  The backend binds
   before any port exists; `switch0`/`eth2..4` enumeration is available as
   soon as the module probes.
5. **Do not** add `"airoha,en7581-eth"`/`"airoha,en7581-switch"` back to
   the DTS; that would rebind the in-tree drivers and break ownership.

---

## 11. Open questions / risks for WP2/WP4/WP5

1. **FE delivery hypothesis (design risk 1).**  WP1 programs GDM forwarding
   only through `en7581_gdm_set_fwd_cfg()`; the actual GDM1/GDM4 -> CDM1
   OCFQ/MCFQ/BCFQ/UCFQ writes are WP5's job.  If RX never arrives with
   `FE_PSE_PORT_CDM1`, compare a stock PONWRT boot dump of
   `REG_GDM_FWD_CFG(1/4)` before adding any PPE init.
2. **`en7581_fe_init` omits the PPE2 PSE reservation block** because this
   backend never enables PPE (design section 6.6).  If a later WP enables
   PPE, restore the `PSE_RSV_PAGES * 4` all-RSV adjustment and the PPE2
   loop from the upstream driver.
3. **`switch_type` skeleton is deliberately minimal.**  WP4 must supply the
   full design-section 7.2 instance, including `set_switched`,
   `set_enabled`, `port_xmit`, `port_xmit_fast`, `port_add_vlan`,
   `port_del_vlan`, `port_set_vlan_opts`, `fdb_set`, `init/cleanup/reset/
   check/stop/rx/rx_fast/set_l2mtu/read/write/update_stats` and the
   `phy_ops_store`.  `check` must return 0 only for the EN7581 GSW chip id
   (`MT7530_CREV`, chip name 0x7581 expected); `switch_pre_start()` aborts
   on a non-zero return.
4. **MDIO timing.**  `en7581_master_mdio_read/write` are called from
   phy_helper with the port net_device as the first argument; WP4's
   implementation must ignore that argument and use `fp->sw.base` +
   `MT7531_PHY_IAC`, serialised by `fp->mdio_lock`.  The C22 sequence is
   poll-ACS_ST -> write command|ACS_ST -> poll-ACS_ST -> read DATA.
5. **GDM4 EN8811H.**  WP5 should prefer the in-tree `air_en8811h.ko` +
   phylink/PCS for eth1 (design section 6.5); `phy_helper`'s `en8811` ops
   are a fallback.  `fp->gdm[3].phy.addr` is already 15 and the reset GPIO
   is handled by phylib from DT.
6. **Master `ndo_change_l2mtu` foundation behaviour** programs only GDM1's
   long-length register (`new + 4`) and calls frozen
   `switch_change_l2mtu()`.  WP4's `type->set_l2mtu` must also program the
   GSW `MT7530_GMACCR`; WP5 should extend the master ndo to include
   GDM4/eth1.
7. **Random-seed corner case.**  If the switch node lacks a MAC property,
   the master and `switch_init_of()` draw independent random addresses.
   WP6's DTS keeps `nvmem-cells` on the switch node, so this cannot happen
   on the target board; do not "fix" it by patching the frozen layer.
8. **Port `pcpu_sw_netstats`.**  `en7581_init_port_stats()` runs once after
   `switch_init_of()`; if a later WP re-creates port devices (restart
   paths), it must re-run or keep the existing blocks.
9. **Module unload** calls `dev_close(master)` -> `switch_stop()` ->
   `switch_cleanup()` -> WP5 dp/phy cleanup -> `unregister_netdevice()`.
   WP5's cleanup must tolerate being called after `switch_cleanup()`
   (frozen switch teardown calls `phy_cleanup` on the port PHYs itself).
10. **`switch_eth_ioctl`/`switch_siocdevprivate` are not exported**; see
    section 2.  Do not re-add the ndo slots without checking
    `switch/Module.symvers`.
11. **WP4 must reproduce TWO setup halves, not just ffsw's.**  In PONWRT the
    DSA `mt7531_setup()` ran first (GPIO/GLB reset pulse, poll `MT753X_TRAP`
    non-zero, `MT7531_CREV >> 16 == 0x7531`, `MT7530_SYS_CTRL =
    SYS_CTRL_SW_RST | SYS_CTRL_REG_RST`, GPIO0 interrupt mux, C45
    `CORE_PLL_GROUP4` PLL tweak, EEE advertisement off), and only then did
    ffsw's `mt7530_ffsw_setup()` run.  The standalone backend owns both:
    WP1 pulses `EN7581_GSW_RST`, and WP4's `en7581_gsw_init()` must add the
    trap poll + chip-id check + SYS_CTRL reset + PLL/GPIO steps (reference:
    `drivers/net/dsa/mt7530.c` `mt7531_setup()` / `mt7531_setup_common()`,
    and the ffsw `mt7530_ffsw_setup()` sequence).  The needed register
    definitions (including the C45 CORE_PLL_GROUP* constants) are already
    in `en7581_gsw_regs.h`.  If the chip-id check fails, return a non-zero
    value from `type->check()` so `switch_pre_start()` aborts cleanly.
