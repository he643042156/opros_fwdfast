# WP1 foundation notes - alder_eth on Linux 6.18.60

Status: **WP1 complete / partial module builds**.  The module directory
contains the shared headers, module skeleton, board detection, device-tree
parsing, util helpers and WIP link stubs.  WP2-WP7 implement their `.c`
files against these headers.  This file is the authoritative handoff for the
integration wave; read the "Open questions" section before touching the
provider modules.

Vendor target: `alder_eth.ko`, RouterOS 7.26beta7 arm64 (Linux 5.6.3), sha256
`9ce5de7adfa389c36573a41657ff688e79152a596c0688e4ee85a579beaa36b8`.
Host target: Linux 6.18.60 (patched tree), board XG-040G-MD (IPQ9574 Alder).

---

## 1. Files

| File | Purpose |
|---|---|
| `alder_eth.h` | master header: board bits, platform descriptor, per-port/global state, ioregs, DP queue, util/DT prototypes |
| `alder_compat.h` | 6.18 shims (log prefixes, WORK_CPU_UNBOUND queue helper, 1 ms delay helper, API drift notes) |
| `alder_edma.h` | EDMA ring info, 0x40-byte per-ring records, 0x23040-byte `edma_hw` skeleton, DT globals, entry points |
| `alder_ppe.h` | 0xa56-byte scheduler config layout, PPE register accessor/entry-point prototypes |
| `alder_phy.h` | MDIO/PHY entry points and PHY-ops table declarations (WP2/WP5 boundary) |
| `alder_uniphy.h` | UNIPHY/clock/reset entry points and vendor MAC-mode numeric values (WP3) |
| `alder_switch.h` | `struct switch_type` instance and switch-backend entry points (WP5 boundary) |
| `alder_main.c` | globals, platform descriptors, board table/detection, module init/exit, platform driver |
| `alder_dts.c` | `dts_of_*` wrappers, data-plane loader/work, scheduler-table parser, EDMA DT parser |
| `alder_util.c` | nine vendor `helper_*` functions |
| `alder_wip_stubs.c` | weak WIP definitions for WP2-WP7; **delete at integration** |
| `Makefile` | external-module Kbuild, lists WP1 objects only |
| `Kconfig` | reference Kconfig symbol (external-module build does not use it) |
| `NOTES_WP1.md` | this document |

The module builds with:

```
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export PATH=$T/bin:$PATH STAGING_DIR=$T
make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- \
     M=$W/alder_eth KBUILD_EXTRA_SYMBOLS=$W/switch/Module.symvers modules
```

Current result: rc=0, one expected modpost warning
(`missing MODULE_DESCRIPTION()`; the target kernel has
`CONFIG_MODULE_STRIPPED=y`, which strips author/description for every
external module - `switch.ko` builds with the same warning).  No unresolved
symbols: only `switch_find_node`, `switch_find_node_next` and
`switch_find_type` come from another module (resolved through
`switch/Module.symvers`); everything else is a 6.18 vmlinux export.

---

## 2. Function coverage

All 43 functions assigned by the survey's `RECOVERY_PLAN` are implemented.
Ghidra-only names are noted with the chosen source name.

### util (9/9)

| Ghidra | Source symbol | File |
|---|---|---|
| 0x100390 | `helper_vstrcat` | alder_util.c |
| 0x100418 | `helper_strcat` | alder_util.c |
| 0x100464 | `helper_switch_id_str` | alder_util.c |
| 0x1004e8 | `helper_port_config_str` | alder_util.c |
| 0x100568 | `helper_str_rtrim` | alder_util.c |
| 0x1005a8 | `helper_gpio_reset` | alder_util.c |
| 0x100658 | `helper_get_boottime_mks` | alder_util.c |
| 0x100674 | `helper_request_mem_region` | alder_util.c |
| 0x1006d0 | `helper_dump_regs` | alder_util.c |

### init_dt (34/34)

| Ghidra | Source symbol | File |
|---|---|---|
| 0x100950 | `ipq_get_alder` | alder_main.c |
| 0x100960 | `ipq_get_miami` | alder_main.c |
| 0x100970 | `nss_alder_module_dp_remove` | alder_main.c |
| 0x100978 | `nss_alder_module_dp_probe` | alder_main.c |
| 0x100990 | `alder_dp_load_schedule` (FUN_00100990) | alder_dts.c |
| 0x100a48 | `dp_load_work_fun` | alder_dts.c |
| 0x100ae0 | `dts_load_data_planes_delayed` | alder_dts.c |
| 0x100ce8 | `dts_get_data_plane_port_name` | alder_dts.c |
| 0x100d30 | `dts_get_data_plane_port` | alder_dts.c |
| 0x100d98 | `dts_node_name_or_null` (FUN_00100d98) | alder_dts.c |
| 0x100db8 | `dts_of_machine_is_compatible` | alder_dts.c |
| 0x100e30 | `dts_of_find_node_by_name` | alder_dts.c |
| 0x100e88 | `dts_of_find_node_by_name_ex` | alder_dts.c |
| 0x100ef8 | `dts_of_find_device_by_node` | alder_dts.c |
| 0x100f58 | `dts_of_find_property` | alder_dts.c |
| 0x101040 | `dts_of_get_property` | alder_dts.c |
| 0x101128 | `dts_of_clk_get_by_name` | alder_dts.c |
| 0x1011c0 | `dts_of_property_read_u8` | alder_dts.c |
| 0x101240 | `dts_of_property_read_u8_array` | alder_dts.c |
| 0x1012c0 | `dts_of_property_read_u32` | alder_dts.c |
| 0x101340 | `dts_of_property_read_u32_array` | alder_dts.c |
| 0x1013c0 | `dts_of_address_to_resource` | alder_dts.c |
| 0x101420 | `dts_of_read_property_value` | alder_dts.c |
| 0x1014f0 | `dts_of_read_property_bytes` | alder_dts.c |
| 0x101558 | `dts_of_iomap` | alder_dts.c |
| 0x1015b8 | `dts_get_value_from_handle` | alder_dts.c |
| 0x101670 | `alder_bswap32` (FUN_00101670) | alder_dts.c |
| 0x101678 | `ssdk_read_port_id` (FUN_00101678) | alder_dts.c |
| 0x1016e8 | `ssdk_dt_parse_l0_queue_cfg` (FUN_001016e8) | alder_dts.c |
| 0x1018d0 | `ssdk_bootup_shceduler_cfg_get` | alder_dts.c |
| 0x101da0 | `dts_edma_of_get_data` | alder_dts.c |
| 0x102060 | `alder_edma_dt_cleanup` (FUN_00102060) | alder_dts.c |
| 0x142390 | `nss_alder_module_init` | alder_main.c |
| 0x142648 | `nss_alder_module_exit` | alder_main.c |

---

## 3. Shared structs and headers (frozen by WP1)

All sizes/offsets below are enforced with `static_assert()` in the headers;
the build proves them on every compile.

### `struct alder_ipq_desc` - 0x28 bytes (`alder_eth.h`)

Vendor `.data` platform templates, selected after board detection through the
global `ipq` pointer.  Alder = 3 uniphys / 6 ports / 0x60e frame len / ring
maxima 24,8,32,32.  Miami = 2 / 2 / 0x168 / 16,8,24,24.  `field_08`,
`field_0c`, `field_10` are used only by `ppe_init()` and their exact SSDK
meaning was not recovered; names were intentionally left numeric.  Consumers:
WP3 (`uniphy_num`), all (`port_num`), WP4 (`field_*`, `frame_len`), WP6
(ring maxima via `dts_edma_of_get_data`).

### `struct alder_port_info` - 8 bytes (`alder_eth.h`)

Vendor per-port record: `{s32 link; u8 state; u8 phy_addr; u8 flags; u8 pad;}`.
`phy_addr == 0xff` means no PHY.  `flags` bit0 = trunk, bit1 = SFP,
bits4-5 = mux/mode.  Consumers: WP2 (MDIO port/addr maps), WP3
(`cfg_port_from_uniphy_mac_mode`), WP5 (`ppe_ops_init`).

### `struct alder_glb` - 0x48 bytes (`alder_eth.h`)

Vendor global `glb` (.bss+0x28).  Important vendor quirk: the header fields
`bm_tick_mode` (+0x10) and `acl_rfs` (+0x14) alias entry 0 of a seven-entry
per-port array; entries 1..6 are `port[0..5]` at +0x18 and are addressed by
`port_id - 1`.  The module-init loop initialises six 8-byte slots starting at
+0x10, matching the vendor; port 6 is configured later by `ppe_ops_init()`.
Consumers: WP3 (all header fields), WP2/WP5 (port array).

### `struct alder_ioregs` - 0x58 bytes (`alder_eth.h`)

Vendor global `g_ioregs` (.bss+0x78).  Register-window handles recovered from
`uniphy_init()`:
`{ppe_phys,ppe_size,ppe_base}` at +0x00/+0x08/+0x10,
`{uniphy_phys,uniphy_size,uniphy_base}` at +0x18/+0x20/+0x28,
`mdio_base` +0x30, `{nsscc_phys,nsscc_size,nsscc_base}` at
+0x38/+0x40/+0x48, `field_50 = 0x01800000` +0x50.
Consumers: WP2 (mdio_base), WP3 (uniphy/nsscc), WP4/WP5 (ppe_base).

### `struct alder_dp_entry` - 0x18 bytes (`alder_eth.h`)

`{platform_device *pdev; device_node *node; void *data;}` for the deferred
data-plane array.  `node == NULL` means consumed; `data` is the switch-core
match-data pointer passed to `nss_data_plane_init()`.  Consumers: WP7.

### `struct alder_edma_ring_info` - 12 bytes, `union alder_edma_ring_state` - 0x40 (`alder_edma.h`)

The four ring windows are stored `{count,start,end}` (vendor memory order) at
`edma_hw+0x226a0` (txdesc), +0x226ac (txcmpl), +0x226b8 (rxfill), +0x226c4
(rxdesc).  The per-ring 0x40-byte records have four different overlays:
txdesc (two descriptor arrays, entries +0x28), txcmpl (+0x18), rxfill
(+0x1c), rxdesc (+0x30, pairs with an rxfill record at +0x08).  Consumers:
WP6, WP7.

### `struct alder_edma_hw` - 0x23040 bytes (`alder_edma.h`)

Vendor global `edma_hw` (.bss+0x140).  Named fields: `pdev` +0x658,
`field_668`, the four kmalloc ring-array pointers +0x22680..+0x22698, the
four ring windows, the IRQ-number/name arrays (+0x226d0 txcmpl 32,
+0x22b50 rxfill 8, +0x22c70 rxdesc 24), `misc_irq` +0x22fd0, init fields,
`clean_tx/clean_rx` +0x22ff0/+0x22ff8, ring entry counts 0x800 at +0x23000,
flags +0x23008.  The leading 0x658 bytes and gaps are opaque padding:
**WP6 must map them while porting `edma_hw_init_res()` and propose header
additions at integration** (use `ALDER_EDMA_HW_PTR(hw, off, type)` meanwhile).
WP1 only needs the tail because `dts_edma_of_get_data()` writes the four
windows and `alder_edma_dt_cleanup()` operates on the EDMA globals.

### `struct alder_sched_cfg` - 0xa56 bytes (`alder_ppe.h`)

Vendor scheduler object filled by `ssdk_bootup_shceduler_cfg_get()`:
8 x `alder_sched_resource` (0x12) at +0x00, 300 x 7-byte L0 records at +0x90,
64 x 6-byte L1 records at +0x8c4, reserved resource at +0xa44.  L0/L1 byte
semantics are documented in the header from the instruction-level parser
reconstruction.  Consumers: WP4 (`ppe_init` programs the PPE scheduler from
it).

### `struct switch_type` and PHY ops

`../switch/switch.h` is the authoritative consumer ABI (0x200 bytes, id
0x29, max_l2mtu 9198).  WP1 declares `extern struct switch_type
alder_switch_type`; the weak placeholder lives in `alder_wip_stubs.c` and WP5
must provide the strong instance.  Do not re-declare `switch_type`.

---

## 4. Recovered global map (vendor .bss)

| Address (Ghidra) | Symbol | Notes |
|---|---|---|
| 0x11ab40 | scratch[32] | `helper_switch_id_str` "Unknown ..." |
| 0x11ab60 | `ipq` | 8-byte pointer to selected platform descriptor |
| 0x11ab68 | `glb` | 0x48 bytes |
| 0x11abb0 | `g_board_info` | u32 board bits |
| 0x11abb4 | `alder_init_flags` | u32 init-progress bits: bit20 platform, bit24 edma, bit28 mdio |
| 0x11abb8 | `g_ioregs` | 0x58 bytes |
| 0x11ac10 | `netinstall` | module parameter |
| 0x11ac18 | `alder_dp_entries` | deferred data-plane array |
| 0x11ac20 | `alder_dp_load_work` | delayed_work (work at +0x00, timer +0x20) |
| 0x11ac80 | `edma_hw` | 0x23040 bytes |
| 0x11b2d0 | `alder_edma_node` | EDMA device_node |
| 0x11b2d8 | `alder_edma_pdev` | EDMA platform_device |
| 0x11b2e0 | `alder_edma_phys` | EDMA physical base |
| 0x11b2e8 | `alder_edma_base` | EDMA ioremap VA (also used by WP6 registers) |
| 0x11b2f0 | `alder_edma_region` | requested `struct resource *` |
| 0x13dd40 | (WP2-private) | 32-entry MDIO phy-id table |
| 0x13ddc0 | (WP2-private) | mdio fixup/scan flags |

Vendor `.data` objects reproduced in source: platform descriptors at
`.data+0x08/+0x30`; board table (8 x 16 bytes) at `.rodata+0x350`; switch-id
table (36 x 16) at `.rodata+0x0`; port-config string table (12 x 16) at
`.rodata+0x240`; platform driver `probe/remove/name/of_match_table`.

---

## 5. Board detection design (replaces `get_hcfg`)

Vendor `nss_alder_module_init` calls `get_hcfg(0x17, 0)` from `flash.ko` to get
a hardware-config name, then matches it against eight `.rodata` rows.  That
symbol does not exist anywhere in the 6.18 tree, so WP1 implements:

```
alder_board_hw_config():
  1. module parameter hw_config (charp, 0644)
  2. ess-switch DT string "mikrotik,hw-config"
  3. ess-switch DT string "routeros,hw-config"     (RouterOS-native spelling)
  4. machine default: qcom,ipq9574 -> "any"
                      qcom,ipq5332 -> "ma53m"
```

The eight accepted names are unchanged from the vendor table:

| name | board bits | mdio phy addr |
|---|---:|---:|
| al6006 | 0x0001 | 0xff |
| al6011 | 0x0002 | 3 |
| al6011_rm | 0x0002 | 3 |
| al660 | 0x0004 | 1 |
| crs830 | 0x0008 | 0xff |
| ma53 | 0x0400 | 0xff |
| ma53m | 0x0800 | 0xff |
| any | 0x8000 | 0xff |

Machine compatible is still detected with
`dts_of_machine_is_compatible(0, "qcom,ipq5332"/"qcom,ipq9574")`, which sets
0x20000000/0x10000000.  Runtime bit 0x01000000 is set when MDIO reports PHY
id 0x4dd180 (Manhattan port).  For XG-040G-MD the default is `any` (bit
0x8000, phy addr -1); the integration DTS should set the real name once
known.  If the name is missing from the table, WP1 warns and uses no board
bits / phy address -1 instead of reading past the table like the vendor did
(deliberate safety divergence; see section 8).

---

## 6. Device-tree binding spec

This is the complete binding recovered from the vendor MA53m/ipq5332 DTB plus
the IPQ9574 addresses in the 6.18 reference patches.  It is a **spec, not a
DTS**: the integration wave authors the target board DTS (do not add a .dts
now).

### 6.1 Nodes and compatibles

| Node name | Compatible | Driver binding |
|---|---|---|
| `ess-switch@3a000000` | `qcom,ess-switch-ipq95xx` (Alder) or `qcom,ess-switch-ipq53xx` (Miami) | platform driver `alder_eth`; probe = data-plane loader |
| child `port_scheduler_resource` | none (node name) | WP1 scheduler parser |
| child `port_scheduler_config` | none (node name) | WP1 scheduler parser |
| children `data_plane_*` | `rb,switch` (generic, match data NULL) or `rb,switch-alder-ppe` (data `{0x29,0x29}`) or `rb,switch-atheros8327` (data `{0x33,0x27}`) | matched by switch.ko's `switch_find_node()`; each child becomes a data-plane netdev |
| `edma@3ab00000` | `qcom,edma` | found by node name `edma` in WP1 |
| `mdio@90000` | `qcom,qca-mdio` / `qcom,ipq40xx-mdio` | found by node name `mdio` in WP2 |
| `ess-uniphy@7a00000` | `qcom,ess-uniphy` | found by node name `ess-uniphy` in WP3 |
| `nsscc@39b00000` | `qcom,ipq9574-nsscc` / `qcom,nsscc-ipq5332` | found by node name `nsscc` in WP3 (clock provider) |
| `nss-ppe` | `qcom,nss-ppe` | not referenced by alder pseudocode; optional |

### 6.2 IPQ9574 register windows (target)

| Block | Address | Size | Source |
|---|---|---|---|
| PPE/ess-switch | 0x3a000000 | 0x1000000 (vendor binding; mainline uses 0xbef800) | vendor MA53m / mainline 0343 |
| EDMA | 0x3ab00000 | 0xed000 | vendor MA53m / mainline 0344 |
| MDIO | 0x90000 | 0x64 | mainline 0345 (vendor MA53m additionally lists 0x9b000 0x800; driver iomaps only index 0 and touches +0x40..0x50) |
| UNIPHY | 0x7a00000 | 0x30000 | mainline 0324 has three 0x10000 blocks at 0x7a00000/0x7a10000/0x7a20000; the vendor driver expects **one** `ess-uniphy` node, so describe the union |
| NSSCC | 0x39b00000 | 0x80000 | kernel ipq9574.dtsi / mainline 0353 |

### 6.3 ess-switch properties

| Property | Type | Consumer | Notes |
|---|---|---|---|
| `compatible` | string | platform match | `qcom,ess-switch-ipq95xx` for XG-040G-MD |
| `reg` | 2 cells | WP3 `uniphy_init` raw parse | physical base/size of the PPE window, mapped into `g_ioregs.ppe_*` |
| `switch_access_mode` | string | not read by alder (vendor binding) | keep for fidelity |
| `bm_tick_mode` | u32 | WP3 | default 0 |
| `tm_tick_mode` | u32 | WP3 | default 0 |
| `clocks` / `clock-names` | phandles/strings | WP3 `ssdk_clock_init` | see list below |
| `resets` / `reset-names` | phandles/strings | WP3 `misc_resets`/reset code | see list below |
| `switch_cpu_bmp` | u32 | switch.ko (vendor binding) | 0x01 example |
| `switch_lan_bmp` | u32 | switch.ko | 0x3e example |
| `switch_wan_bmp` | u32 | switch.ko | 0x40 example |
| `switch_mac_mode` | u32 | WP3 | vendor value 0x0c in MA53m |
| `switch_mac_mode1` | u32 | WP3 | 0x0c |
| `switch_mac_mode2` | u32 | WP3 | 0xff |
| `trunk_ports` | u32 array | WP3 | optional, max 6 entries, ids 1..port_num |
| `acl-rfs` | empty | WP3 | presence sets `glb.acl_rfs` |
| `mikrotik,hw-config` | string | WP1 | **port extension**, board table name |

### 6.4 port_scheduler_resource children

Each available child is a `port@N` or the special `reserved` node.  Property
names are exactly: `port_id`, `ucast_queue`, `mcast_queue`, `l0sp`,
`l0cdrr`, `l0edrr`, `l1cdrr`, `l1edrr`.  Every property is a 2-cell
(first,last) array; the parser takes the low 16 bits of each cell into the
0x12-byte record.  `port_id` must be 0..7.  The `reserved` child is stored at
record offset 0xa44.

Vendor MA53m example (three resource children used; queues
0x00-0x5f/0x60-0x8f/0x90-0x9f/0xa0-0xaf) is in
`ref-6.18-ipq9574/vendor-ma53m-ipq5332.dts` lines 444-490.  The target DTS
must provide resource children for every used port id (0..N).

### 6.5 port_scheduler_config

```
port@N {
    port_id = <N>;
    l1scheduler {
        group@X {
            sp = <SP...>;                 /* raw big-endian cells, bswapped by parser */
            cfg = <C0 C1 C2 C3>;          /* 4 cells */
            sp_loop_pri = <COUNT>;        /* optional; requires exactly one sp */
        };
    };
    l0scheduler {
        group@Y {
            ucast_queue = <Q...>;         /* raw cells, bswapped */
            mcast_queue = <Q...>;
            cfg = <C0 C1 C2 C3 C4>;      /* 5 cells */
            ucast_max_pri = <N>;          /* optional, default 8 */
            ucast_loop_pri = <COUNT>;     /* optional; requires one queue */
            mcast_loop_pri = <COUNT>;
        };
    };
};
```

Limits enforced by WP1: port_id < 8; queue index < 300; L1 sp <= 63;
L1 sp+loop_pri < 64 (safety bound).  Malformed scheduler data makes `ppe_init`
fail with "Could not read scheduler configuration", so the integration DTS
must reproduce the vendor tables from the MA53m DTB (or the Alder board DTB)
verbatim.

### 6.6 data-plane children

```
data_plane_<name> {
    #address-cells = <1>;
    #size-cells = <0>;
    compatible = "rb,switch";            /* or rb,switch-alder-ppe */
    mac-offset = <0>;
    standalone;                          /* optional */
    parent-phy-port = <1>;               /* optional */
    has-sfp;                             /* optional */
    overhead = <...>;                    /* switch.ko, not alder */
    etherN@M {
        ros-name = "etherN";
        reg = <M>;                       /* port index */
        phy = <&mdio_phy INDEX>;         /* phandle + #phy-cells index */
    };
};
```

`dts_get_data_plane_port()` iterates children of the data-plane node and
returns the first with a non-empty `ros-name`; `reg` defaults to -1.
`dts_get_value_from_handle()` decodes `phy` as
`phandle_node reg + index` (the `#phy-cells` value).  `nss_data_plane_init`
(WP7) consumes all of this.

### 6.7 edma node

Required properties read by WP1:

| Property | Cells | Meaning |
|---|---|---|
| `compatible` | string | `qcom,edma` (lookup is by node name `edma`) |
| `reg` / `reg-names` | 2 / string | `"edma-reg-base"`; WP6 ioremaps resource 0 |
| `qcom,txdesc-ring-start` | 1 | **4** (vendor) |
| `qcom,txdesc-rings` | 1 | **4** (vendor; mainline uses 24 - do not copy mainline) |
| `qcom,txcmpl-ring-start` | 1 | **4** |
| `qcom,txcmpl-rings` | 1 | **4** |
| `qcom,rxfill-ring-start` | 1 | **4** |
| `qcom,rxfill-rings` | 1 | **4** |
| `qcom,rxdesc-ring-start` | 1 | **12** |
| `qcom,rxdesc-rings` | 1 | **4** |
| `interrupts` | 13 | order: txcmpl0-3, rxdesc0-3, rxfill0-3, misc |

Additional **vendor** EDMA properties consumed by WP6's session/queue-map
code (keep the MA53m values as the template until the target board DTB is
available): `qcom,rx-page-mode`, `qcom,tx-map-priority-level`,
`qcom,rx-map-priority-level`, `qcom,ppeds-num`, `qcom,ppeds-map`,
`qcom,txdesc-map`, `qcom,txdesc-fc-grp-map`, `qcom,rxfill-map`,
`qcom,rxdesc-map`, `qcom,rx-queue-start`, `qcom,rx-ring-queue-map`, plus
`clocks`/`clock-names` and `resets`/`reset-names`.

Validation in `dts_edma_of_get_data()`: start < platform max; ring count <=
4 and <= max; start+count <= max.  The maxima come from the Alder descriptor
(24,8,32,32).  The vendor's 4/4/4/4 counts with starts 4/4/4/12 pass:
txdesc end 8 <= 32, txcmpl end 8 <= 32, rxfill end 8 <= 8, rxdesc end 16 <= 24.

**IRQ order is vendor-critical.**  `edma_irq_init()` takes interrupts by
index: first `txcmpl_rings` entries, then `rxdesc_rings`, then
`rxfill_rings`, then one misc.  The mainline IPQ9574 DTS lists them
txcmpl/rxfill/rxdesc/misc, which is the wrong order for this driver.  IPQ9574
numbers inferred from the mainline names:

```
interrupts = <GIC_SPI 363 ...>, <364>, <365>, <366>,   /* txcmpl 0..3 */
             <GIC_SPI 331 ...>, <332>, <333>, <334>,   /* rxdesc 0..3 */
             <GIC_SPI 355 ...>, <356>, <357>, <358>,   /* rxfill 0..3 */
             <GIC_SPI 499 ...>;                        /* misc */
```

Vendor MA53m reference order/numbers: 163..166 (txcmpl), 139..142 (rxdesc),
155..158 (rxfill), 191 (misc) - same grouping, different SPI base.

### 6.8 mdio node

Required: node name `mdio`; `reg` index 0 covering at least 0x54 bytes
(0x90000/0x64 on IPQ9574); optional `clocks`/`clock-names`.  Optional
`phy-reset-gpio` and `switch-reset-gpio` are consumed only when board bit 11
(MA53/MA53M) is set; 6.18 has no `gpiod_get_from_of_node`, so WP2 must use
`fwnode_gpiod_get_index(of_fwnode_handle(np), ...)` (see WP2 handoff).
Children are `phy@ADDR { #phy-cells = <N>; reg = <ADDR>; port-count = <N>;
manhattan; }`.  When board bits 1 or 2 are set, `mdio_init()` scans children
for the `manhattan` boolean and copies the selected child's `reg` into
`mdio_mahattan_phy_addr`.

### 6.9 ess-uniphy / nsscc

`ess-uniphy` needs `reg = <0x7a00000 0x30000>` on IPQ9574 (one node for all
three UNIPHYs; individual mainline nodes are 0x10000 each) and
`uniphy_access_mode` for binding fidelity.  `uniphy_init()` reads the raw
`reg` property and finds the **`nsscc` node by name**, reading its raw `reg`
as well; both nodes are mandatory for WP3.  `nsscc` must be a clock provider
(`#clock-cells`, `#reset-cells`) so the `clocks`/`resets` phandles in the
ess-switch and edma nodes resolve.

### 6.10 Clock/reset names

ess-switch `clock-names` from the vendor DTS (29 names):
`cmn_ahb_clk`, `cmn_sys_clk`, `uniphy0_ahb_clk`, `uniphy0_sys_clk`,
`uniphy1_ahb_clk`, `uniphy1_sys_clk`, `gcc_nssnoc_nsscc_clk`, `gcc_nsscc_clk`,
`gcc_nssnoc_snoc_1_clk`, `gcc_nssnoc_snoc_clk`, `gcc_im_sleep_clk`,
`port1_mac_clk`, `port2_mac_clk`, `nss_ppe_clk`, `nss_ppe_cfg_clk`,
`nssnoc_ppe_clk`, `nssnoc_ppe_cfg_clk`, `nss_edma_clk`, `nss_edma_cfg_clk`,
`nss_ppe_ipe_clk`, `nss_ppe_btq_clk`, `nss_port1_rx_clk`,
`nss_port1_tx_clk`, `nss_port2_rx_clk`, `nss_port2_tx_clk`,
`uniphy0_port1_rx_clk`, `uniphy0_port1_tx_clk`, `uniphy1_port5_rx_clk`,
`uniphy1_port5_tx_clk`.

ess-switch `reset-names` (19): `ppe_rst`, `uniphy0_soft_rst`,
`uniphy1_soft_rst`, `uniphy0_ahb_rst`, `uniphy1_ahb_rst`,
`uniphy0_sys_rst`, `uniphy1_sys_rst`, `uniphy0_xpcs_rst`,
`uniphy1_xpcs_rst`, `uniphy_port1_rx_rst`, `uniphy_port1_tx_rst`,
`uniphy_port2_rx_rst`, `uniphy_port2_tx_rst`, `nss_port1_rx_rst`,
`nss_port1_tx_rst`, `nss_port2_rx_rst`, `nss_port2_tx_rst`,
`nss_port1_mac_rst`, `nss_port2_mac_rst`.

edma `clock-names` (20): `nss-csr-clk`, `nss-nssnoc-csr-clk`,
`nss-ce-ahb-clk`, `nss-ce-axi-clk`, `nss-nssnoc-ce-ahb-clk`,
`nss-nssnoc-ce-axi-clk`, `nss-edma-clk`, `nss-ts-clk`, `nss-nsscc-clk`,
`nss-nsscfg-clk`, `nss-nssnoc-atb-clk`, `nss-nssnoc-nsscc-clk`,
`nss-nssnoc-pcnoc-1-clk`, `nss-nssnoc-qosgen-ref-clk`,
`nss-nssnoc-snoc-1-clk`, `nss-nssnoc-snoc-clk`,
`nss-nssnoc-timeout-ref-clk`, `nss-nssnoc-xo-dcd-clk`,
`nss-snoc-nssnoc-clk`, `nss-snoc-nssnoc-1-clk`.
`edma_configure_clocks()` looks up `nss-edma-clk` explicitly for the
mitigation timer rate and configures the other names via
`ssdk_clock_rate_set_and_enable()`; every name must exist in `clock-names`
even if the target uses a different provider.

edma `reset-names`: `edma_rst`, `edma_cfg_rst` (vendor MA53m).

---

## 7. WIP stubs (remove at integration)

`alder_wip_stubs.c` defines weak placeholders so the WP1 partial module links
before WP2-WP7 land:

* WP2: `mdio_init`, `mdio_cleanup`, `mdio_addr_fixup`, `mdio_scan_devices`,
  `mdio_get_phy_id_by_index`
* WP3: `uniphy_init`
* WP4: `ppe_init`
* WP5: `ppe_ops_init`, weak `struct switch_type alder_switch_type`
* WP6: `edma_module_init`, `edma_module_cleanup`, `edma_hw_init_res`, weak
  `struct alder_edma_hw edma_hw`
* WP7: `nss_data_plane_init`

At integration: delete `alder_wip_stubs.o` from the Makefile and the file
itself.  A strong definition in any later WP overrides a weak stub, but the
file must not survive because it would mask an accidentally missing
implementation.

---

## 8. Decisions and deliberate divergences

1. **Board detection** (section 5): parameter > DT > machine default; unknown
   name is a warning with no board bits instead of an out-of-bounds table read.
2. **DP array zeroing**: `kcalloc` instead of the vendor's bare `__kmalloc`.
   The work function walks `port_num` slots; vendor leaves unused slots
   uninitialised, which can crash when a board has fewer data-plane nodes than
   ports.  No behavioural change when the counts match.
3. **Exit safety**: `cancel_delayed_work_sync()` (guarded by
   `alder_dp_work_initialized`) and `kfree(alder_dp_entries)` before backend
   cleanup.  Vendor exit did neither.  Vendor cleanup/unregister order is
   otherwise preserved (platform driver unregisters last).
4. **of_find_node_by_name reference ownership**: the wrapper takes an extra
   `of_node_get(from)` before calling the kernel function, because
   `of_find_node_by_name()` drops the caller's reference.  Vendor callers keep
   using the parent after the call; this keeps them safe.
5. **Safety bounds**: L1 `sp + loop_pri <= 64`, L0 `q + loop_pri <= 300`.
   Vendor trusts the DT.
6. **Helper GPIO delay**: vendor `__const_udelay(0x418958)` is exactly 1 ms;
   the port uses `mdelay(1)` x10 to preserve the busy-wait.
7. **Strict scheduler parsing** follows the instruction-level reconstruction:
   most malformed properties make `ssdk_bootup_shceduler_cfg_get()` return -1
   (matching the vendor disassembly), while the inner L1 group parser skips to
   the L0 parser on malformed groups.
8. **Vendor log prefixes** are preserved textually where practical
   (`alder_eth: ...`), using pr_err/pr_info levels instead of embedded control
   bytes.

---

## 9. Handoff notes per work package

### WP2 - MDIO/PHY (`alder_mdio.c`, `alder_phy_qca808x.c`, `alder_phy_qca81xx.c`)

* Include `alder_phy.h`; `switch.h` is included there for `switch_phy_ops`.
* Implement the five `mdio_*` entry points declared in `alder_phy.h`; the
  module init order is already wired.
* DT: `mdio_init()` finds the node by name `mdio`, iomaps resource 0, scans
  children with `manhattan`, and reads `phy-reset-gpio`/`switch-reset-gpio`
  only under board bit 11.  `gpiod_get_from_of_node` is gone in 6.18; use
  `fwnode_gpiod_get_index(of_fwnode_handle(np), "phy-reset", 0, ...)`.
* Keep the 32-entry phy-id table and the hrtimer/waitqueue section lock.
  The 6.18 API substitutions: `hrtimer_setup`, `timer_setup`, no
  `netif_rx_ni`, no legacy `of_gpio`.
* `mdio_get_phy_id_by_index(index, phy_id)`: ids 0, -1 and -2 act as
  wildcards in the vendor code (the `phy_id - 1U` bound plus the carry check
  in the disassembly), id 0x4dd180 is the Manhattan port.
* Declare the real `phy_qca8084_ops`, `phy_qca81xx_ops` and
  `alder_switch_ppe_sfp_ops` in `alder_phy.h`; the SFP `+0x40` slot is the
  EEPROM callback named `reserved_40` in switch.h.

### WP3 - UNIPHY/clocks (`alder_uniphy.c`, `alder_clk.c`, `alder_ssdk_mht.c`)

* Include `alder_uniphy.h`.  `uniphy_init()` must set `g_ioregs` exactly as
  described in section 3; WP4/WP5 depend on `ppe_base`, and WP2 on
  `mdio_base`.
* Find `ess-uniphy` and `nsscc` by node name; read their raw `reg` property
  (the vendor bswaps the two cells).  IPQ9574: uniphy union 0x7a00000/0x30000,
  nsscc 0x39b00000/0x80000.
* `glb.switch_mac_mode[0..2]` comes from `switch_mac_mode%c` properties
  (0..2); `tm_tick_mode`, `bm_tick_mode`, `trunk_ports`, `acl-rfs` are read
  from the ess-switch node.  `glb.cmn_ahb_clk` is the `cmn_ahb_clk` clock.
* `uniphy_mac_mode()` returns the vendor numeric mode (8,9,10,12,13,14,15,
  16,17,20,21,22; 0xff = none).  `port_id_to_uniphy_index()` maps port 6 to
  uniphy 2 and ports 1..5 as recovered.
* Vendor `ssdk_clock_init` walks a 24-byte-stride table at `.rodata+0x600`
  (name, rate, mask) and `ssdk_clock_rate_set_and_enable(node,name,rate)`;
  keep the name-based lookups so the DTS drives the clock tree.

### WP4 - PPE core (`alder_ppe_core.c`, `alder_port_mac.c`, `alder_adpt_hppe.c`)

* Include `alder_ppe.h`.  `ppe_init()` must finish with
  `switch_alder_ppe_init()` (vendor does); `ppe_ops_init()` is registered as
  the switch_type init callback.
* The scheduler object is `struct alder_sched_cfg` (0xa56).  The vendor
  allocates it from a kmem_cache and calls
  `ssdk_bootup_shceduler_cfg_get(cfg)`; WP1 already implements the parser.
* PPE register accessors are declared in `alder_ppe.h`; use
  `g_ioregs.ppe_base` and the vendor dsb()/readl/writel sequence.  Do not use
  the vendor raw base arithmetic.
* `ipq->field_08/0c/10/frame_len` are used by `ppe_init()`; semantics are
  documented as unrecovered in `alder_eth.h`.  `ipq->frame_len` is written to
  offset 0x600290 (masked 0x7ff).
* Scheduler L0/L1 record field meanings are documented in `alder_ppe.h`; the
  loop-form increments follow the disassembly (cfg[1]/cfg[3] add the
  within-priority offset, cfg[2]/cfg[4] add the loop index, cfg[0] adds the
  SP group).

### WP5 - switch ops/SFP/Miami (`alder_switch_ops.c`, `alder_sfp.c`, `alder_miami.c`)

* Include `alder_switch.h` + `switch.h`.  Provide the strong
  `struct switch_type alder_switch_type` (id 0x29, tx_reserve 1, flags 1,
  max_l2mtu 9198, 0x200 bytes) and fill the ops table per ABI_NOTES 5.1.
* `switch_alder_ppe_init()` is called from `ppe_init()`; it registers the
  static type.  `ppe_ops_cleanup()` in vendor has no argument; the switch.h
  member expects `void (*)(struct switch_mac *)`, so implement it taking the
  mac pointer and ignoring it.  `ppe_ops_init()` returns int and takes the
  mac pointer.
* PHY ops tables are declared in `alder_phy.h`; declare them non-static so
  the switch_type and SFP code can reference them.
* `struct switch_phy_ops` +0x40 is the SFP EEPROM callback (`reserved_40` in
  the recovered header).

### WP6 - EDMA rings/IRQ/NAPI (`alder_edma_ring.c`)

* Include `alder_edma.h`.  Provide the strong `struct alder_edma_hw edma_hw`
  (0x23040) and map the opaque leading region while porting
  `edma_hw_init_res()`; propose header additions to WP1/integration rather
  than re-declaring structs.
* Implement `edma_module_init()` exactly as the vendor: `dts_edma_of_get_data`
  -> `helper_request_mem_region` -> `__ioremap` (use `ioremap` or
  `devm_ioremap`; preserve the device coherency attribute if
  `arm_noncoherent_io` is set) -> `of_dma_configure`/`platform_set_drvdata`
  -> `edma_configure_clocks`.  On failure call `alder_edma_dt_cleanup()`.
* Ring windows are populated by WP1.  The DMA descriptor arrays must use
  `dma_alloc_attrs`/`dma_free_attrs` (vendor does); never the manual
  VA->PA path.
* IRQ order: txcmpl[0..count-1], rxdesc[0..count-1], rxfill[0..count-1],
  misc.  Request threaded IRQs with `IRQF_ONESHOT`, names
  `edma_eth_txcmpl_%d`, `edma_eth_rxdesc_%d`, `edma_eth_rxfill_%d`,
  `edma_eth_misc`.  Use `irq_set_affinity()` instead of
  `__irq_set_affinity`.
* `edma_hw.tx_ring_entries` and `rx_ring_entries` are 0x800 in the vendor
  init; keep them DT-independent unless the target hardware requires 0x400.
* `edma_hw.pdev` must be set for `platform_get_irq()`; `alder_edma_base`
  holds the mapped EDMA window and is used by the reset/IRQ register code.

### WP7 - RX/TX fast path, data-plane netdev, ethtool

* Include `alder_edma.h` + `alder_eth.h`.  Implement
  `nss_data_plane_init(pdev,node,data)` with the vendor sequence: find
  data-plane children with `dts_get_data_plane_port()`, decode `phy` with
  `dts_get_value_from_handle()`, `alloc_switchdev()` (see open question about
  its return type), fill mac fields, `switch_init_of()`, register netdev,
  install per-port stats.
* `dts_load_data_planes_delayed()` already consumes the same data pointer the
  vendor passes; for generic `rb,switch` nodes `data == NULL` and init must
  still run.
* Use `netdev_priv()`, `dev->mtu`, `dev->tstats`; never the vendor offsets
  0x880/0x22c/0x720.
* The fast-path TX buffer is still `struct fp_buf`; RX prepends the one-byte
  PPE port tag and `len++`.  See the packet_hook P0 contract note in section
  10.

---

## 10. Open questions and cross-package findings

1. **switch.ko match table is incomplete for Alder data planes (P0 for WP7).**
   The recovered `switch/switch_type.c` `switch_of_match[]` currently has only
   `rb,switch-98dx226s` and `rb,switch-98dx8525`.  The vendor switch.ko table
   (`.rodata+0x628`, 0xc8-byte of_device_id entries) also contains:
   `rb,switch` with **NULL match data** (so `nss_data_plane_init()` runs
   unconditionally), `rb,switch-alder-ppe` with data `{0x29,0x29}`, and
   `rb,switch-atheros8327` with data `{0x33,0x27}`, plus the other vendor
   switches.  Without the `rb,switch`/`rb,switch-alder-ppe` entries,
   `dts_load_data_planes_delayed()` finds no data planes on Alder and the
   driver creates no port netdevs.  The switch provider agent must extend the
   table (the data pointer for `rb,switch` must be NULL).
2. **`switch_find_type()` data layout.**  Vendor reads the first u32 of the
   switch-core match data; generic `rb,switch` passes NULL and is handled by
   the `data == NULL` shortcut.  Alder-ppe data is `{0x29,0x29}`.  If the
   provider keeps its current `{16,27}` payload for the 98dx entries that is
   harmless, but the Alder entries must carry id 0x29.
3. **`alloc_switchdev()` return type (P0 for WP7).**  Vendor returns
   `struct net_device *`; the recovered switch.ko declaration returns
   `struct switch_mac *` and returns `netdev_priv()`.  WP7 must not pass that
   to `register_netdevice()`; the provider needs the ABI_NOTES 6.1 fix.
4. **packet_hook `fast_path_start_xmit()` contract (P0 for WP7).**  Vendor
   `ndo_start_xmit = fast_path_start_xmit(skb, dev)` does `skb_to_fp_buf`,
   calls `ndo_fast_path_xmit`, then flushes per-CPU `ndo_xmit_commit`.  The
   recovered packet_hook export is `(dev, fpb)` and does neither.  WP7 must
   either wait for the provider fix or install an alder-local adapter.
5. **Target board DTS is absent.**  The vendor MA53m/ipq5332 DTB is the only
   complete binding sample; the XG-040G-MD Alder DTS is bootloader/flash
   supplied and was not in the RouterOS image.  Section 6 gives the spec and
   the IPQ9574 addresses from the 6.18 reference series, but board-specific
   data planes, PHY selection, board name, and possibly the exact IRQ SPI
   numbers must be confirmed from the target bootloader DTB or hardware
   documentation before the integration DTS is authored.
6. **IPQ9574 IRQ numbers** in 6.3 are inferred from the mainline interrupt
   names; the vendor order differs from the mainline DTS order.  Verify on
   hardware.
7. **UNIPHY node shape.**  The vendor driver expects one `ess-uniphy` node;
   mainline describes three separate blocks.  The spec merges them into a
   0x30000 window.  If the target hardware has holes or a different mapping,
   adjust `reg` and re-check `qca_uniphy_reg_*` offsets.
8. **`edma_hw` leading layout.**  Only the tail used by WP1/WP6-IRQ is
   reconstructed; WP6 must map the per-queue/per-CPU state while porting
   `edma_hw_init_res()` and extend `alder_edma.h` at integration.
9. **`ipq->field_08/0c/10` semantics** are not fully recovered.  They are
   used only inside `ppe_init()`; WP4 should name them once the PPE loop
   semantics are clear.
10. **`get_hcfg` replacement default.**  XG-040G-MD's real RouterOS
    hardware-config name is unknown.  The module defaults to `any` (no special
    PHY path); if the board needs AL6006/AL6011/AL660 bits (MV88X3540,
    QCA81xx, Airoha), set `mikrotik,hw-config` in the DTS or pass
    `hw_config=...` at load.
11. **`mdio_mahattan_phy_addr` sign.**  Vendor stores a signed byte from the
    table; `any` 0xff becomes -1.  WP2 must treat -1 as "not present".
12. **`dts_of_read_property_bytes()` deliberately returns 0 even when the
    property read fails** (vendor behavior); callers must validate the buffer
    themselves if that matters.

---

## 11. Verification and next steps

* Re-run the WP1 build command in section 1 after every header change; the
  static asserts catch struct drift immediately.
* For integration: append WP2-WP7 objects to `alder_eth-y`, delete
  `alder_wip_stubs.o`, add the provider `Module.symvers` files
  (`switch`, `phy_helper`, `packet_hook`) to `KBUILD_EXTRA_SYMBOLS`, and
  re-run the build.
* Load order remains `phy_helper -> switch -> packet_hook -> alder_eth`.
* The WP1 skeleton currently loads with `switch` only (phy_helper/packet_hook
  symbols are stubbed); that is expected until integration.
