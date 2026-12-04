# DTS_NOTES - `ipq9574-xg-040g-md.dts`

Integration-wave DTS draft for the recovered RouterOS `alder_eth` fast-path
stack on Qualcomm IPQ9574 (Alder), Linux 6.18.60.

Status: **DRAFT, staged only.** Nothing under the kernel tree was edited.
The kernel-config stage applies this file later.

| Item | Value |
|---|---|
| DTS | `work/fwdfast_kmod/kernel/dts/ipq9574-xg-040g-md.dts` |
| Lines / bytes | 919 / 26625 |
| sha256 | `aafcb699774d65190538292849f2e990914e57bda5950675d4553eb94bb35437` |
| TODO-board markers | 16 |
| Validation | dtc 1.8.1 rc=0 + binding checker + parser emulation (section 5) |

---

## 1. Sources used

Binding facts were read from every file requested by the task:

| Source | What was taken |
|---|---|
| `alder_eth/NOTES_WP1.md` | master node/property spec, register windows, ring counts, IRQ order, scheduler child grammar, board-name table |
| `alder_eth/NOTES_WP2.md` | mdio node + `phy@ADDR` children, plural `phy-reset-gpios`/`switch-reset-gpios`, `manhattan` |
| `alder_eth/NOTES_WP3.md` | raw `reg` parsing for ess-switch/ess-uniphy/nsscc, 12+14+28 clock names, resets are raw-register (not DT) |
| `alder_eth/NOTES_WP4.md` | scheduler tables are mandatory for `ppe_init`, `tm/bm_tick_mode`, board-bit branching |
| `alder_eth/NOTES_WP5.md` | `mikrotik,hw-config` board bits, port `sfp`/`sfp-plus` flags, `has-sfp` is IPQ5332-only |
| `alder_eth/NOTES_WP6.md` | EDMA 26-entry clock table, vendor IRQ order, of_dma_configure |
| `alder_eth/NOTES_WP7.md` | data-plane child grammar, `mac-address`/`mac-offset`, `parent-phy-port`, variant 0x29 |
| `phy_helper/NOTES_P2.md` | `rb,sfp`/`rb,qsfp`/`rb,qsfpdd` required GPIOs + `i2c-bus` |
| `INTEGRATION_TODO.md` items 13/14/23/28 | union of clock names, plural GPIO naming, board identity open question |
| 6.18 reference | `arch/arm64/boot/dts/qcom/ipq9574.dtsi`, `ipq9574-rdp-common.dtsi`, `include/dt-bindings/{clock,reset}/qcom,ipq9574-{gcc,nsscc}.h`, `drivers/clk/qcom/{gcc,nsscc}-ipq9574.c`, `Documentation/.../net/qcom,ipq9574-ppe.yaml`, `arch/arm64/boot/dts/qcom/Makefile` |
| Vendor DTB evidence | `vendor-ma53m-ipq5332.dts` was not reachable from this Windows session (ax3lab SSH/SMB unavailable). The PPE scheduler/uniphy/EDMA node style was instead taken from two local RouterOS vendor DTBs of the same QCA PPE family: MikroTik AX3 (IPQ6018) and AP8220 (IPQ807x), which carry **identical** scheduler tables. |

Driver source was used as the final authority for property names and defaults:
`alder_main.c`, `alder_dts.c`, `alder_uniphy.c`, `alder_clk.c`,
`alder_edma_ring.c`, `alder_dp.c`, `switch/switch_type.c`,
`switch/switch_port.c`, `phy_helper/phy_sfp.c`.

---

## 2. Node/property -> driver-consumer matrix

### 2.1 Root and board plumbing

| Node/property | Consumer | Notes |
|---|---|---|
| `/compatible` = `"fwdfast,xg-040g-md", "qcom,ipq9574"` | `alder_main.c` `dts_of_machine_is_compatible(0, "qcom,ipq9574")` | Machine string **must** contain `qcom,ipq9574` or module init fails (`Not a compatible machine found`). Board-specific string is a placeholder. |
| `/memory@40000000` | boot/kernel | 1 GiB working default; bootloader normally patches size. |
| `/aliases/serial0`, `/chosen/stdout-path` | console | BLSP1 UART2 (`&blsp1_uart2`), RDP convention. |
| `&rpm_requests/regulators` | CPU OPP table in `ipq9574.dtsi` | Supplies the `ipq9574_s1` label referenced by CPU `cpu-supply`; values copied from `ipq9574-rdp-common.dtsi`. |
| `&sleep_clk/clock-frequency` | timer | 32 kHz, RDP convention. |
| `&blsp1_uart2` | console | TODO-board: confirm debug UART. |

### 2.2 `ess-switch@3a000000` (15 properties + scheduler/data-plane children)

| Property | Cells | Driver consumer (source -> NOTES) |
|---|---|---|
| `compatible` | string | `alder_main.c` platform match `qcom,ess-switch-ipq95xx` (WP1 6.1) |
| `reg` | 2 (`phys size`) | `uniphy_init()` raw `be32` read -> `g_ioregs.ppe_phys/ppe_size/ppe_base` (WP3 3.1, WP1 6.2/6.9). **Must stay 2 cells on the 1/1 `&soc` bus.** |
| `switch_access_mode` | string | not read; vendor fidelity (WP1 6.3) |
| `clocks` | 54 phandles | `ssdk_clock_init()` + `glb.cmn_ahb_clk` (WP3 3.2) |
| `clock-names` | 54 strings | same; full union per INTEGRATION_TODO 23 |
| `switch_cpu_bmp` | u32 | `switch.ko` vendor binding (WP1 6.3) |
| `switch_lan_bmp` | u32 | same |
| `switch_wan_bmp` | u32 | same |
| `switch_mac_mode` | u32 | `uniphy_mac_mode(0)` -> `uniphy_mac_mode_init(0)` (WP3 3.1; WP1 6.3) |
| `switch_mac_mode1` | u32 | `uniphy1` |
| `switch_mac_mode2` | u32 | `uniphy2` |
| `bm_tick_mode` | u32 | `glb.bm_tick_mode`, `ppe_init()` validation (WP4 4) |
| `tm_tick_mode` | u32 | `glb.tm_tick_mode`, port-scheduler table select (WP4 4) |
| `mikrotik,hw-config` | string | `alder_board_hw_config()` (WP1 5) |
| `status` | string | OF platform-device creation |

Optional vendor properties not emitted: `trunk_ports` (WP3), `acl-rfs`
(WP3), `switch_inner_bmp` (not in the alder spec), `port_map` (the recovered
alder driver never reads it; switch.ko uses the data-plane children here).

### 2.3 `port_scheduler_resource` (8 `port@N`, 64 properties)

Each child: `port_id`, `ucast_queue`, `mcast_queue`, `l0sp`, `l0cdrr`,
`l0edrr`, `l1cdrr`, `l1edrr` - all 2-cell pairs except `port_id`.
Consumer: `ssdk_bootup_shceduler_cfg_get()` / `ssdk_read_port_id()` (WP1 6.4,
`alder_dts.c`). Parser limits: `port_id <= 7`; pair cells are truncated to
16 bits, no range check on resource pairs.

### 2.4 `port_scheduler_config` (8 `port@N`, 51 nodes / 84 properties)

Per port: `l1scheduler/group@X { sp, cfg(4), sp_loop_pri? }` and
`l0scheduler/group@Y { ucast_queue, mcast_queue, cfg(5),
ucast_max_pri?, ucast_loop_pri?, mcast_loop_pri? }`.
Consumer: WP1 6.5 (`ssdk_parse_l1_group`,
`ssdk_dt_parse_l0_queue_cfg`). Parser limits verified by emulation:
`port_id < 8`, `sp <= 63`, `sp + sp_loop_pri <= 64`, queue index `< 300`,
`q + loop_pri < 300`, exact `cfg` cell counts.

The tables are copied verbatim from the MikroTik AX3 (IPQ6018) RouterOS DTB;
the AP8220 (IPQ807x) DTB has the same values. The MA53m sample quoted in WP1
(subset of ports, queue ranges `0x00-0x5f/0x60-0x8f/...`) could not be read;
these full 8-port tables are from the same vendor PPE family and are the
closest available vendor evidence. `ppe_init()` fails without them
("Could not read scheduler configuration").

### 2.5 `data_plane_1` (5 properties + 6 port children)

| Property | Consumer |
|---|---|
| `compatible = "rb,switch-alder-ppe"` | `switch_find_node()` match table data `{0x29,0x29}` (`switch_type.c`); `nss_data_plane_init()` variant 0x29 (WP7 5) |
| `#address-cells = <1>`, `#size-cells = <0>` | port child `reg` grammar |
| `mac-address` | `of_get_mac_address()` in `nss_data_plane_init()` step 3 (WP7 5); zero address is rejected |
| `parent-phy-port = <1>` | base port id stored at `mac+0x5340` as value-1 (WP7 OQ-6) |
| per port `ros-name` | `dts_get_data_plane_port_name()`; required for enumeration (WP1 6.6) |
| per port `reg` (1..6) | `dts_get_data_plane_port()` and `switch_init_of_port()` base id |
| per port `phy = <&mdio_phyX 0>` | `dts_get_value_from_handle()` (master, ignored for variant 0x29) and `switch_init_of_port()` `mii.phy_id = phy-node reg + lane` |
| per port `phy-mode` | not consumed by this driver; documentation only |

**Important:** `switch_init_of()` walks *every* child of the data-plane node
and passes it to `switch_init_of_port()`; any non-port child (for example an
SFP cage) placed here would fail with "cannot add port - no port number".
The SFP template is therefore a sibling of `ess-switch`, not a child of the
data plane.

### 2.6 `ess-uniphy@7a00000` (4 properties)

| Property | Consumer |
|---|---|
| `compatible = "qcom,ess-uniphy"` | not matched as a platform driver; node found by NAME in `uniphy_init()` (WP3 3.1) |
| `reg = <0x7a00000 0x30000>` | raw `be32` read -> `g_ioregs.uniphy_phys/size/base`; one merged node for all 3 PCS instances (WP1 6.9) |
| `uniphy_access_mode` | not read; vendor fidelity |
| `status` | OF |

### 2.7 `edma@3ab00000` (15 properties)

| Property | Consumer |
|---|---|
| `compatible = "qcom,edma"` | creates the platform device `dts_of_find_device_by_node()` needs; **do not** add `qcom,ipq9574-edma` unless the in-tree driver is disabled |
| `reg = <0x3ab00000 0xed000>`, `reg-names = "edma-reg-base"` | `dts_edma_of_get_data()` resource 0 -> `edma_module_init()` ioremap (WP1 6.7, WP6 5) |
| `qcom,{txdesc,txcmpl,rxfill,rxdesc}-ring-start` | 4/4/4/12 (vendor, not mainline) |
| `qcom,{...}-rings` | 4/4/4/4; validated against Alder maxima 32/32/8/24 (WP1 6.7) |
| `interrupts` (13) | `platform_get_irq()` in `edma_irq_init()`; vendor order txcmpl 0-3, rxdesc 0-3, rxfill 0-3, misc (WP6 5) |
| `clocks` / `clock-names` (29) | `edma_configure_clocks()`: 26-entry table + separately looked-up `nss-edma-clk`; union includes IPQ5332-only names and two vendor alias names (WP6 5/OQ-2, WP1 6.10) |
| `status` | OF |

`resets`/`reset-names` are **not** emitted: WP3 3.3 states every reset is a
raw NSSCC/GCC register toggle, not a DT reset. The vendor names for the
record are `edma_rst`, `edma_cfg_rst`.

### 2.8 `mdio@90000` (7 properties) and `phy@ADDR` children

The 6.18 dtsi node is reused through `&mdio`; the override sets
`status = "disabled"` deliberately (see risk R11) and adds the phy children.

| Property/child | Consumer |
|---|---|
| `reg = <0x90000 0x64>` (from dtsi) | `of_iomap(node, 0)` in `mdio_init()`; accesses +0x40..+0x50 (WP2 6) |
| `clocks`/`clock-names` (from dtsi) | not consumed by alder (WP2 6) |
| `status = "disabled"` | not consumed; keeps the in-tree mdio bus driver from claiming the same registers |
| child `phy@ADDR` `reg` | MDIO address; `manhattan` child scan copies it to `mdio_mahattan_phy_addr` only on AL6011/AL660 (WP2 6) |
| child `#phy-cells = <1>` | `dts_get_value_from_handle()` and `switch_init_of_port()` |
| child `port-count = <1>` | `switch_init_of_port()` lane-group allocation (only >1 allocates) |
| commented `manhattan;` | enable only for `al6011`/`al6011_rm`/`al660` |

`phy-reset-gpios` / `switch-reset-gpios` are **not** emitted: they are only
requested when board bit 11 (MA53/MA53M) is set, and this draft uses
`"any"`. They must be plural if added (WP2 6/9, INTEGRATION_TODO 28).

### 2.9 `nsscc` driver-facing alias (2 properties)

| Property | Consumer |
|---|---|
| `reg = <0x39b00000 0x80000>` | `uniphy_init()` does `of_find_node_by_name(NULL, "nsscc")` and raw-reads reg -> `g_ioregs.nsscc_*` (WP3 3.1) |
| `status = "disabled"` | avoids an orphan platform device; the name lookup and raw reg read ignore status |

The **clock provider** remains the dtsi node `clock-controller@39b00000`
(label `&nsscc`, compatible `qcom,ipq9574-nsscc`), which all `clocks`
phandles reference. Only its node *name* differs from what the vendor driver
looks up - hence the alias. This is a real gap found during validation, not a
vendor quirk.

### 2.10 `sfp` template (2 properties, disabled)

`compatible = "rb,sfp"`, `status = "disabled"`. The required property list is
in the comment next to it (phy_helper NOTES_P2 4): `module-present-gpios`,
`tx-disable-gpios`, `tx-fault-gpios`, `rx-lose-gpios`, optional
`rate-select-gpios`, required `i2c-bus`. A port becomes SFP-aware through the
empty `sfp`/`sfp-plus`/`qsfp-*` properties consumed by `switch_init_of_port()`
(WP5 5); `sfp_of_get()` then searches the global node list *after* the port
node, so keep the cage node later in the tree than the port nodes.

---

## 3. Unknown board facts (TODO-board table)

All defaults are structurally complete. Hardware confirmation is intended to
be a small local edit, not a rewrite.

| # | Item | Draft default | Candidates / evidence | Confirm how |
|---|---|---|---|---|
| B1 | `mikrotik,hw-config` board name | `"any"` | `al6006` (bit0, MV88X3540 port6), `al6011`/`al6011_rm` (bit1, Manhattan scan, MDIO addr 3), `al660` (bit2, QCA81xx port6, MDIO addr 1), `crs830` (bit3, Airoha PHYs ports1-4), `ma53`/`ma53m` (bits10/11, IPQ5332/Napa), `any` (bit15) | RouterOS `get_hcfg(0x17,0)` value from the real device/factory partition, or `hw_config=` module param experiment |
| B2 | Data-plane topology / port count | 1 data plane, 6 ports | 4 copper only; 4 copper + 2 SFP+; 4x10G; two `data_plane_N` nodes | front-panel count, PHY part numbers, stock bootloader DTB |
| B3 | PHY addresses | 0,1,2,3 for ports1-4; 0x18 port5; 0x1c port6 | QCA8075-class 0..4; 10G PHYs 0x18/0x1c (IPQ9574 reference); board-table addr 3/1 for AL6011/AL660 | alder MDIO scan log, `mii-tool`/`ethtool`, stock DTB |
| B4 | UNIPHY MAC modes | `0x0c,0x0c,0xff` (vendor MA53m SGMII+ template) | `9` QSGMII (ports1-4) + `0xd` USXGMII (5/6) per IPQ9574 reference; `0xe` 10G-R; `0x15..0x17` UQXGMII; `0xff` off | PHY interface type / schematic / stock DTB |
| B5 | EDMA IRQ SPIs | 363-366 (txcmpl), 331-334 (rxdesc), 355-358 (rxfill), 499 (misc) | ring-index-shifted alternates: txcmpl 367-370, rxdesc 343-346, rxfill 359-362 | `/proc/interrupts` after insmod; compare counts |
| B6 | SFP/QSFP cages | none active; disabled `rb,sfp` template | ports5/6 SFP+/SFP28/QSFP+; QSFP/QSFP-DD; direct i2c vs pca954x mux | cage marking, i2c bus, GPIO wiring, stock DTB |
| B7 | MDIO reset GPIOs / Manhattan | none / commented | `phy-reset-gpios`, `switch-reset-gpios` (MA53M only); `manhattan;` child (AL6011/AL660) | schematic + stock DTB |
| B8 | Base MAC address | `02:00:00:00:00:01` placeholder | factory MAC from flash/UBI, bootloader DT `mac-address`, nvmem cell | stock firmware env/partition; U-Boot log |
| B9 | Memory size / console | 1 GiB / BLSP1 UART2 | actual DRAM; debug UART header | U-Boot `bdinfo`, schematic |
| B10 | Board identity | IPQ9574 Alder per the work package | Public PONWRT support for "Nokia XG-040G-MD" targets **Airoha AN7581/EN7581** (U-Boot patch `401-add-nokia-xg-040g-md.patch`); local stock backup strings `XG-040G-240701`, `XG040GMC2P5G` also match that model | Physical SoC marking, `/proc/device-tree/compatible`, stock DTB. **See contradiction C1.** |
| B11 | MDIO AHB clock | mdio node disabled; bootloader must leave `GCC_MDIO_AHB_CLK` on | explicitly `clk_prepare_enable()` it in `alder_mdio.c` if MDIO times out | MDIO read/write behaviour after insmod |
| B12 | NSSCC uniphy parent clocks | dtsi supplies `<0>` for `uniphy{0,1,2}_{rx,tx}` | stage 6.18-series UNIPHY/PCS driver or fill parents if the nsscc driver rejects them | `clk_summary`, nsscc probe log |
| B13 | Clock ID map vs target tree | GCC/NSSCC IDs from the v6.18 headers (verified against the driver tables) | target 6.18.60-patched tree may carry a different NSSCC binding revision | diff `include/dt-bindings/clock/qcom,ipq9574-nsscc.h` in the target tree; only the ess-switch/edma clock blocks change |

---

## 4. Contradictions found between sources (reported, not silently resolved)

**C1 (major, board identity).** Every work-package note names the target
"XG-040G-MD (Qualcomm IPQ9574 Alder)". Public PONWRT/OpenWrt support for a
board named **Nokia XG-040G-MD** is for **Airoha AN7581/EN7581**
(`configs/an7581_nokia_xg-040g-md_defconfig`,
`dts/.../airoha/an7581-nokia-xg-040g-md.dts`, U-Boot patch 401). The local
stock-flash backup contains matching strings (`XG-040G-240701`,
`XG040GMC2P5G`) and UBI/NAND layout. If the unit under test is that Nokia
board, this DTS and the entire alder_eth IPQ9574 premise do not match the
hardware; confirm the SoC before applying. This draft follows the task
mandate (IPQ9574) and is internally consistent, but it cannot boot an
AN7581.

**C2 (nsscc node name).** WP1/WP3 say the driver finds `nsscc` **by node
name**, but the 6.18 `ipq9574.dtsi` provider is named
`clock-controller@39b00000` (label `nsscc`). `of_find_node_by_name` matches
`node->name`, so the lookup would fail. The draft adds a disabled,
compatible-less alias node named `nsscc` with the same raw `reg`. The clock
provider stays the dtsi node, referenced through `&nsscc`.

**C3 (ess-switch clock list size).** WP1 6.10 lists 29 vendor clock names;
WP3 3.2 says the driver looks up 12 + 14 + 28 = **54** names.
INTEGRATION_TODO 23 confirms the union. The draft emits all 54.

**C4 (EDMA clock list).** WP1 lists 20 names; WP6 says the vendor table has
26 entries plus the separately looked-up `nss-edma-clk` (27 consumed on
IPQ9574), and nine extra names exist. The draft emits a 29-name union,
including the IPQ5332-only spellings and the two `nss-snoc-nssnoc*` names
that are not in the 26-entry table (mapped to the equivalent GCC NSSNOC
SNOC clocks; never looked up on IPQ9574).

**C5 (resets).** WP1 6.3 lists `resets`/`reset-names` as consumed by WP3;
WP3 3.3 explicitly says the driver consumes no reset framework properties
and toggles raw NSSCC/GCC registers. The draft omits `resets`; the vendor
names are recorded in comments only.

**C6 (GPIO spelling).** WP1 6.8 uses singular `phy-reset-gpio` /
`switch-reset-gpio`; WP2 6/9 and INTEGRATION_TODO 28 prove 6.18
`fwnode_gpiod_get_index()` requires the plural `-gpios`. The template
comments use plural.

**C7 (EDMA IRQ flags, driver not DT).** WP1 9 (WP6 handoff) says threaded
IRQs with `IRQF_ONESHOT`; WP6 6 says the vendor disassembly uses
`IRQF_SHARED` with a NULL thread function and explicitly contradicts the
survey note. Not a DT property, but relevant to the bring-up log.

**C8 (IRQ order).** WP1 says the mainline IPQ9574 DTS lists
txcmpl/rxfill/rxdesc/misc, which is the wrong order for this driver. The
v6.18 binding example confirms the mainline order. The draft uses the vendor
order txcmpl/rxdesc/rxfill/misc. The inferred SPIs are corroborated as the
first four entries of each mainline group, but the vendor ring starts
(4/4/4/12) leave a ring-index mapping question - see B5.

**C9 (scheduler table source).** WP1 quotes a MA53m vendor example (queues
0x00-0x5f/0x60-0x8f/0x90-0x9f/0xa0-0xaf). That DTB was not reachable in
this session. The draft uses the full 8-port AX3/AP8220 RouterOS vendor
tables (mcast queues 0x100-0x12b), which are from the same PPE family and
pass the recovered parser verbatim. Treat as vendor-family evidence, not
Alder-board evidence.

**C10 (WP2 wildcard note).** WP1 9 says phy ids 0, -1 and -2 are wildcards;
WP2 3/9 says the vendor check is `(u32)(phy_id - 1) > 0xfffffffd`, so only
0 and -1 are. Driver behaviour only; no DTS impact.

---

## 5. Syntax / structure validation

The ax3lab server was not reachable from this Windows session (no SSH key,
no SMB share), so validation used a synthetic copy of the **v6.18 mainline**
include tree fetched over HTTPS plus a native dtc:

- dtc `1.8.1` (MSYS2 mingw-w64 package, with `libyaml-0-2.dll`).
- include tree: `ipq9574.dtsi`, `ipq9574-rdp-common.dtsi` (for the RPM
  regulator block), and the `dt-bindings` clock/reset/interconnect/thermal/
  gpio/arm-gic headers.
- preprocessing: `gcc -E -P -x assembler-with-cpp -D__DTS__`
  (`#address-cells` property lines survive this mode).

Commands (scratch directory, not staged):

```sh
gcc -E -P -x assembler-with-cpp -D__DTS__ \
    -I inc -I inc/dt-bindings ipq9574-xg-040g-md.dts -o pre.dts
dtc -I dts -O dtb -o out.dtb \
    -Wno-unit_address_vs_reg -Wno-simple_bus_reg -Wno-unique_unit_address pre.dts
```

Result: **rc=0**, 32 KiB DTB, 232 nodes / 985 properties.

Warnings are the expected vendor-binding categories:

- `unit_address_vs_reg` on the PPE scheduler `port@N`/`group@N` nodes: they
  deliberately have unit names but no `reg` (vendor grammar).
- `simple_bus_reg` on `/soc@0/sfp`: the disabled cage template is not an MMIO
  device.
- `unique_unit_address` on the dtsi's i2c/spi aliases at 0x78b6000 etc.:
  pre-existing mainline nodes, unrelated to this board file.

Binding-level checks (custom FDT parser, all passed):

| Check | Result |
|---|---|
| node names found by driver lookups: `ess-switch`, `edma`, `mdio`, `ess-uniphy`, `nsscc` | pass |
| raw `reg` of ess-switch / ess-uniphy / nsscc is exactly 2 cells | 0x3a000000/0x1000000, 0x7a00000/0x30000, 0x39b00000/0x80000 |
| EDMA ring starts/counts 4/4/4/12 x 4/4/4/4 | pass against Alder maxima 32/32/8/24 |
| EDMA 13 interrupts in vendor order | 363-366, 331-334, 355-358, 499 |
| ess-switch clocks/clock-names 1:1 | 54 / 54 |
| ESS clock phandles resolve to GCC/NSSCC providers | yes (not the disabled alias) |
| EDMA clocks/clock-names 1:1 | 29 / 29 |
| scheduler resource ports | 8, all 8 required props |
| scheduler config ports | 8, l1/l0 groups |
| data-plane ports | 6 (reg 1..6), ros-name + reg + 2-cell phy |
| mdio phy children | 6 (addr 0,1,2,3,0x18,0x1c), #phy-cells=1, port-count=1 |
| mdio status | disabled (intentional) |

Parser emulation (re-implements the actual limits from `alder_dts.c`):
`port_id < 8`, `sp <= 63`, `sp + sp_loop_pri <= 64`, queue `< 300`,
`q + loop_pri < 300`, `cfg` cell counts, data-plane `reg` in 1..6, mdio
address `<= 31`, EDMA ring windows - **all pass**.

Limitation: this is mainline v6.18, not the exact `linux-6.18.60` patched
tree on ax3lab. The apply stage must rebuild against the real tree. If the
target tree's `qcom,ipq9574-nsscc.h` IDs differ, only the two clock blocks
change; dtc will name any unresolved macro.

---

## 6. Apply strategy (for the kernel-config stage)

Files:

```sh
# 1) install the board DTS
cp work/fwdfast_kmod/kernel/dts/ipq9574-xg-040g-md.dts \
   /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/arch/arm64/boot/dts/qcom/

# 2) add it to the qcom DTS Makefile (one line, after the last ipq9574-rdp entry)
echo 'dtb-$(CONFIG_ARCH_QCOM)	+= ipq9574-xg-040g-md.dtb' \
  >> /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/arch/arm64/boot/dts/qcom/Makefile
```

Exact Makefile hunk against v6.18:

```diff
--- a/arch/arm64/boot/dts/qcom/Makefile
+++ b/arch/arm64/boot/dts/qcom/Makefile
@@ -29,6 +29,7 @@
 dtb-$(CONFIG_ARCH_QCOM)	+= ipq9574-rdp433.dtb
 dtb-$(CONFIG_ARCH_QCOM)	+= ipq9574-rdp449.dtb
 dtb-$(CONFIG_ARCH_QCOM)	+= ipq9574-rdp453.dtb
 dtb-$(CONFIG_ARCH_QCOM)	+= ipq9574-rdp454.dtb
+dtb-$(CONFIG_ARCH_QCOM)	+= ipq9574-xg-040g-md.dtb
```

`apply_dts.py` (staged in this directory) performs both steps idempotently:
it refuses to overwrite a *different* existing DTS, only appends the Makefile
line if absent, and never touches anything else. Sketch usage:

```sh
python3 work/fwdfast_kmod/kernel/dts/apply_dts.py \
        --tree /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
```

Build prerequisites to check in the kernel-config stage:

- `CONFIG_ARCH_QCOM=y` and normal DTB build (`make dtbs`).
- The in-tree **NSSCC** clock driver (`nsscc-ipq9574.c`) and GCC/CMN-PLL
  drivers must be enabled, or every `&nsscc`/`&gcc` clock lookup fails.
- Do **not** enable the mainline `qcom,ipq9574-ppe` / qcom EDMA / qcom MDIO
  platform drivers on this node set: they would claim the same register
  windows the vendor-style driver pokes. The DTS avoids their compatibles
  and keeps `mdio` disabled, but `CONFIG_MDIO_IPQ4019` binding to `&mdio`
  is prevented only by the disabled status - do not flip it.
- `CONFIG_IPQ_GCC_9574` / the CMN PLL driver provide the parent clocks the
  NSSCC driver needs.

Pre-apply checks in the real tree (the mainline v6.18 tree did not have
these nodes, but the staged IPQ9574 series might):

- If `ipq9574.dtsi` already defines an `ess-switch@3a000000`,
  `ess-uniphy@7a00000` or `edma@3ab00000` node, merge into it (or disable the
  other node) instead of adding a duplicate path - dtc fails on a duplicate
  node path. Nodes at the same address with a different name (for example a
  mainline `ethernet-switch@3a000000`) do not fail dtc but must be kept
  `disabled` so the in-tree driver does not claim the vendor registers.
- Confirm the `&nsscc` label still points at the `qcom,ipq9574-nsscc` clock
  provider. The disabled alias node named `nsscc` is required by the
  driver's `of_find_node_by_name()` and is not a clock provider.
- The expected `dtc` warnings (`unit_address_vs_reg` on the vendor scheduler
  nodes, `simple_bus_reg` on `/soc@0/sfp`, dtsi-internal
  `unique_unit_address` on i2c/spi aliases) are non-fatal. If the tree sets
  `DTC_FLAGS += -Werror`, add
  `-Wno-unit_address_vs_reg -Wno-simple_bus_reg -Wno-unique_unit_address`
  for this target only.

No kernel-tree edit was made by this agent.

---

## 7. Module load-order reminder

```
phy_helper -> switch -> packet_hook -> alder_eth
```

- `alder_eth` imports `switch_*`, `phy_helper` (`phy_default_ops`,
  `phy_default_set_adv`, `phy_resolve_pause2`) and `packet_hook`
  (`skb_bin_*`, `per_cpu_fp_state`, `per_cpu_skb_bin`). Loading alder_eth
  before its providers fails with unresolved symbols.
- Load all four **before** bringing any interface up (`net(8)` / netifd /
  `ifup`): packet_hook installs the fast-path hooks and per-CPU state that
  `ndo_fast_path_xmit` and `edma_napi` use; starting an interface first can
  transmit through a half-initialised fast path.
- `modinfo alder_eth` must report `depends: packet_hook,phy_helper,switch`.
- The DTS creates platform devices at boot; module init binds the ess-switch
  driver and initialises MDIO -> UNIPHY -> PPE -> EDMA synchronously. Load
  order above is still required because those APIs come from the other
  modules.

---

## 8. Hardware-confirmation checklist (5-minute edits)

1. Set the real `mikrotik,hw-config` value (B1) - line 314.
2. Delete/adjust `port@N` nodes to the real front-panel count (B2) - line
   629; keep at least one port and `reg` 1..6.
3. Fix PHY addresses in `&mdio` and the port `phy` phandles (B3) - lines
   850-886.
4. Set the three MAC modes (B4) - line 292.
5. Verify the 13 EDMA SPIs (B5) - line 732.
6. If SFP exists: enable the cage template, fill GPIOs + `i2c-bus`, add
   `sfp`/`sfp-plus` to the port node (B6) - lines 658, 911.
7. Set the base MAC (B8) - line 619.
8. Set memory size / console UART (B9) - lines 59, 102.
9. Confirm SoC identity before all of the above (B10/C1).

Each item is isolated in a `TODO-board:` comment.

---

## 9. What was intentionally not done

- No kernel-tree edit, no kernel build, no module-source edit, no git
  commit.
- No SFP cage wiring was invented: the node is a disabled template.
- No reset framework properties: the driver does not consume them.
- No mainline PPE/EDMA/MDIO compatibles: they would bind in-tree drivers to
  the vendor-owned registers.
- The board's LEDs/buttons/NAND/PCIe are out of scope for the fast-path DTS
  draft.
