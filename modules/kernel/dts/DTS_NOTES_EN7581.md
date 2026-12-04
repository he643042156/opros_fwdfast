# DTS_NOTES - `en7581-xg-040g-md-fp.dts`

Board DTS for the Nokia XG-040G-MD (Airoha AN7581 / EN7581) that binds the
landed RouterOS fast-path backend (`en7581_fp`) and the frozen `switch.ko`
data node, while keeping the in-tree `airoha_eth` and `mt7530-mmio` DSA
drivers unbound.

Status: **STAGED, not applied.** No file under the kernel tree was edited and
no kernel/module build was run. The kernel-config stage runs
`apply_dts.py` on the writable tree copy.

| Item | Value |
|---|---|
| Staged DTS | `work/fwdfast_kmod/kernel/dts/en7581-xg-040g-md-fp.dts` |
| Lines / bytes | 1681 / 39632 |
| sha256 | `dc88b65f835126ed941201c70960d85b73a5a65fcde8fe12d90404d88b43fd5f` |
| Apply script | `work/fwdfast_kmod/kernel/dts/apply_dts.py` |
| Apply script sha256 | `93f6b58535eb8a2692aa2015ce85817fe1a4407c16f2ebecb8aba3a4695200d6` |
| dtc result | rc=0, **0 errors**, 4 warnings (3 categories, all inherited from the PONWRT base) |

---

## 1. Environment and sources

The ax3lab server (`free@192.168.50.112`) was **not reachable from this
Windows session** (no SSH key/agent, password auth unavailable, no SMB
share, and only the GitLab HTTP front end answers). The server paths below
are therefore the *apply targets*, not the authoring source:

```
/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/airoha_binding/DESIGN_EN7581_BACKEND.md
/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/airoha_binding/EVIDENCE_BOARD_DTS_FACTS.md
/home/free/xg-040g-md/src/ponwrt/target/linux/airoha/dts/an7581-nokia_xg-040g-md-ubi.dts
/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
```

The exact base was recovered without the server:

| Source | Use |
|---|---|
| Public PONWRT tree, `pbs05/ponwrt` master (pushed 2026-11-16), `target/linux/airoha/dts/`: `an7581.dtsi`, `an7581-nokia_xg-040g-md-common.dtsi`, `an758x-nokia_xg-040g-common.dtsi`, `an758x-nokia_xg-040g-ubi-parts.dtsi`, `an7581-nokia_xg-040g-md-ubi.dts` | **base source text** (the staged file is a fold of these five files) |
| Local PONWRT firmware `ponwrt-airoha-an7581-nokia_xg-040g-md-ubi-squashfs-sysupgrade.itb` (FIT `fdt-1`, 0x5cd0 bytes at 0x5a0000), decompiled with dtc | independent cross-check of every property value (GSW 0x1fb58000, port 6 fixed-link, PHYs 10/11/12/15, qdma windows, PON/USB nodes) |
| `en7581_fp/*.c`, `en7581_fp/*.h`, `NOTES_EN7581_FOUNDATION/WP2/WP4/WP5.md`, `switch/switch_port.c`, `switch/switch_type.c`, `switch/switch_core.c` | authoritative consumer mapping |
| Linux 6.18.60 source tarball, unpacked under `/tmp` only | real `include/dt-bindings` for validation |
| PONWRT patch `609-01-dt-bindings-clock-airoha-Add-additional-reset-for-PC.patch` | confirms `EN7581_PCIC_PERSTOUT{0,1,2}_RST` = 53/54/55 |

One discrepancy was found between the PONWRT master source and the shipped
firmware DTB: the EN8811H reset delays are 10 ms/20 ms in the source but
1 s/100 ms in the firmware DTB. The staged file follows the source
(`reset-assert-us = <10000>`, `reset-deassert-us = <20000>`); see open
board-facts.

### Why not include the kernel tree's `en7581.dtsi`?

The server tree's `arch/arm64/boot/dts/airoha/en7581.dtsi` is stock 6.18.60
plus PONWRT patch `142-arm64-dts-airoha-add-EN7581-parallel-NAND-nodes.patch`
(it only adds the `pnand`/`pnand_ecc` nodes). It describes the upstream
`airoha,en7581-eth` node (3 regs, 8 resets, 10 IRQs, GDM1 only) and has
**no** switch node, MDIO container, PON/USB/NPU/thermal/OPP nodes, or
qdma reserved-memory wiring. The PONWRT board stack that this board
actually boots is `target/linux/airoha/dts/an7581.dtsi`, which is not
copied into the kernel tree. The staged file therefore folds that board
stack and carries the `pnand`/`pnand_ecc` nodes itself; it does not include
either dtsi, so it is independent of which `en7581.dtsi` revision the
server tree carries.

### Structural choice: self-contained fold

PONWRT compiles `an7581-nokia_xg-040g-md-ubi.dts` from
`target/linux/airoha/dts/` and relies on quoted includes next to it. That
directory is **not** part of the kernel tree, so a staged file installed at
`arch/arm64/boot/dts/airoha/` could not include the PONWRT dtsi chain. The
staged file therefore folds the five source files into one board DTS. It
needs only headers that exist in a stock 6.18 tree; the PONWRT-only binding
values (`PERSTOUT*`, SCU serdes ids, USB monitor-clock selects) are mirrored
locally behind `#ifndef` guards. This keeps `apply_dts.py` to the single
documented action: copy one file and add one Makefile line.

---

## 2. Property -> landed-code consumer matrix

### 2.1 Ethernet resource node `eth: ethernet@1fb50000`

| Property | Consumer / effect |
|---|---|
| `compatible = "rb,eth-en7581-fp"` | `en7581_main.c` `en7581_fp_of_match[]` - the **only** compatible the backend matches. `airoha_eth` matches `airoha,en7581-eth`/`airoha,an7583-eth`, so it stays unbound. |
| `reg` / `reg-names = "fe","qdma0","qdma1"` (0x2600 / 0x2000 / 0x2000) | `en7581_dts.c:en7581_parse_resources()` -> `devm_platform_ioremap_resource_byname("fe"/"qdma0"/"qdma1")`; `platform_get_resource_byname()` also caches the QDMA resources. |
| `resets` + `reset-names = "fe","pdma","qdma","xsi-mac","hsi0-mac","hsi1-mac","hsi-mac","xfp-mac"` | `en7581_parse_resources()` -> `devm_reset_control_bulk_get_exclusive()` for `rsts[fe,pdma,qdma]` and `xsi_rsts[hsi0-mac,hsi1-mac,hsi-mac,xfp-mac]`. `en7581_hw.c:en7581_hw_init()` runs the upstream sequence (assert xsi group, assert fe group, deassert xsi group, 20 ms, deassert fe group, 20 ms). `xsi-mac` is retained from the base/upstream but not claimed by this backend. |
| `interrupts` (10 entries, GIC SPI 37,55,56,57,38,58,59,60,49,64) | WP2 `en7581_qdma_init_irq_banks()` requests the banks in `4*id+i` order; `en7581_parse_resources()` warns if `platform_irq_count() < 8`. |
| `memory-region = <&qdma0_buf>, <&qdma1_buf>` + `memory-region-names` | `en7581_parse_memwin()` -> `of_property_match_string()` + `of_parse_phandle()` + `of_reserved_mem_lookup()` -> `fp->qdma_buf[0/1].base/size`. |
| `airoha,npu = <&npu>` | not read by `en7581_fp`; kept for the PON/NPU stack. |
| `switch = <&switch>` | `en7581_parse_switch()` -> `of_parse_phandle(eth_np, "switch", 0)`; then `switch_find_node()` validates the compatible against the frozen switch.ko table and returns `{51,39}`. Without the phandle the backend falls back to a whole-tree `switch_find_node()`. |
| `pinctrl-names = "default"`, `pinctrl-0 = <&mdio_pins>, <&gswp2_led0_pins>, <&gswp3_led0_pins>, <&gswp4_led0_pins>` | pinctrl core applies the states when the eth platform device probes. WP4 contract: "the ethernet resource node owns the MDIO/pinctrl nodes" (the base put `mdio_pins` on the switch node). The three LED muxes are added because WP5 keeps the internal PHYs off phylib (see delta 13). |
| `status = "okay"`, `#address-cells = <1>`, `#size-cells = <0>` | platform-device creation under `/soc` (`simple-bus`) and child-reg interpretation. |

### 2.2 GDM children (`airoha,eth-mac`)

| Property | Consumer / effect |
|---|---|
| `compatible = "airoha,eth-mac"` + `reg = <1/2/4>` | `en7581_dts.c:en7581_parse_gdms()/en7581_parse_gdm()` filters with `EN7581_DT_GDM_COMPATIBLE`; `reg` selects `fp->gdm[id-1]`. |
| `status = "okay"` | `gdm->present = of_device_is_available(np)`. |
| `phy-mode = "internal"` (GDM1) | `of_get_phy_mode(np)` -> `gdm->mode` (GDM1 has no PHY; the CPU conduit uses the fixed-link). |
| `fixed-link { speed = <10000>; full-duplex; pause; }` (GDM1) | DT documentation of the 10G CPU conduit; no landed consumer parses it. The frozen switch CPU port carries the matching fixed-link. |
| `nvmem-cell-names = "mac-address"` + `nvmem-cells = <&macaddr_factory_3e N>` (GDM1 N=1, GDM2 N=0, GDM4 N=0) | `of_get_mac_address(np)` in `en7581_parse_gdm()` -> `gdm->mac_valid`; `en7581_dp.c:en7581_dp_pick_addr()` and `en7581_dp_program_lan_macs()` use it. |
| `airoha,pon-data-path` (GDM2) | `of_property_read_bool(np, "airoha,pon-data-path")` -> `gdm->pon`; GDM2 is parsed but not registered in phase 1. |
| `pcs-handle = <&pon_pcs>` (GDM2) / `<&eth_pcs>` (GDM4) | **not** read by `en7581_dts.c`; WP5 `en7581_phy_pcs_node()` detects it on the port or GDM node and `phylink_create()` looks up `PCS_AIROHA_AN7581` from that fwnode. |
| GDM4 `ethernet-port@0 { compatible = "airoha,eth-port"; reg = <0>; phy-handle = <&en8811>; phy-mode = "2500base-x"; }` | `en7581_dts.c:en7581_parse_gdm()` walks children for `EN7581_DT_GDM_PORT_COMPATIBLE` and parses `phy-handle`/`phy-mode` via `en7581_parse_phy_handle()` -> `gdm->phy.addr = 15`, `mode = 2500base-x`. `en7581_dp.c:en7581_dp_pick_port_node()` returns this child and `nbq = reg = 0`; WP5 `en7581_phy_mac_link_up()` uses `nbq == 0` to select the GDM4 SGMII0 lane group. `en7581_phy_gdm4_open()` runs `phylink_of_phy_connect()` on this node. |
| GDM4 `ros-name = "lan1"`, `openwrt,netdev-name = "lan1"` | front-panel name contract (`openwrt,netdev-name` is PONWRT userland; `ros-name` is the RouterOS naming property - no landed module currently reads it, see open facts). |

### 2.3 MDIO container under `eth`

| Property | Consumer / effect |
|---|---|
| `mdio { #address-cells = <1>; #size-cells = <0>; ... }` | `en7581_dts.c:en7581_parse_mdio_phys()` prefers `of_get_child_by_name(eth_np, "mdio")`; the switch-node fallback is now unused. WP5 `en7581_phy_mdio_register()` also looks it up. |
| PHY `@a/@b/@c` (`ethernet-phy-ieee802.3-c22`, `reg = <10/11/12>`, `phy-mode = "internal"`) | `en7581_parse_mdio()` -> `fp->mdio_phys[]` (addr + mode). WP5 `en7581_phy_log_mdio()` reads IDs over the GSW IAC engine; `phy_helper` drives them through `mac->mii` (`en7581_phy_select_ops()`/`phy_setup()`), not through phylib. |
| PHY `@f` (`compatible = "ethernet-phy-id03a2.a411", "en8811"`, `reg = <15>`, reset GPIO31 active-low, 10 ms/20 ms) | `en7581_parse_mdio()` adds addr 15; WP5 `en7581_phy_find_en8811()`/`en7581_phy_mdio_register()` -> `fwnode_mdiobus_register_phy()` on the private GSW-IAC `mii_bus` with `phy_mask = ~0`. **The PHY-ID string must be the first compatible**: `fwnode_get_phy_id()` reads only the first string of the `compatible` list (`fwnode_property_read_string()`), so this makes phylib create the device with DT ID `03a2.a411` instead of depending on an MDIO read at registration; `air_en8811h.ko` then binds by PHY ID. `en8811` is an inert human-readable tag. |
| `#phy-cells = <0>` on every MDIO PHY | frozen `switch_init_of_port()` runs `of_parse_phandle_with_args(port->of_node, "phy", "#phy-cells", 0, &args)`; with 0 cells the lane argument is 0 and `mii.phy_id = phy reg + 0`. |
| `status = "okay"` / LED children | `for_each_available_child_of_node()` in `en7581_parse_mdio()`; LED nodes are inert DT data for the GSW/PHY LED blocks. |

### 2.4 GSW data node `switch: switch@1fb58000`

| Property | Consumer / effect |
|---|---|
| `compatible = "rb,switch-mt7531ae"` | `en7581_parse_switch()` -> `switch_find_node()` returns the frozen table's `{51,39}` match data; `switch_init_of()` resolves type 51. No in-tree driver matches this string, so neither `airoha_eth`'s DSA glue nor `mt7530-mmio` binds. |
| `reg = <0 0x1fb58000 0 0x8000>` | `of_address_to_resource()` + `devm_ioremap()` in `en7581_parse_switch()`; the GSW window must be >= 0x8000. |
| `resets = <&scuclk EN7581_GSW_RST>` | `of_reset_control_get_exclusive(sw_np, NULL)` in `en7581_parse_switch()`; `en7581_hw.c:en7581_gsw_reset()` pulses it (5 ms low, 10 ms settle) before `en7581_gsw_init()`. |
| `nvmem-cell-names = "mac-address"` + `nvmem-cells = <&macaddr_factory_3e 1>` | `switch_get_mac(sw_np, ...)` from `en7581_parse_switch()` and again inside `switch_init_of()`; seeds `switch0` and the generated per-port addresses. |
| direct `port@2/3/4` (user) | frozen `switch_init_add_overhead()` walks **direct** children and requires `reg`; `switch_init_of_port()` creates each port. `phy = <&gsw_phyN>` + `#phy-cells = <0>` sets `port->phy.mii.phy_id = 10/11/12`. |
| `port@6 { hidden; fixed-link {...}; ethernet = <&gdm1>; }` | `switch_port_create()` sees `hidden` (cfg bit 8): allocates the CPU `switch_port` with no netdev and records CPU id 6. `ethernet`/`fixed-link` document the GSW6 <-> GDM1 10G conduit. |
| port `ros-name = "lan2/3/4"`, `label = "lan2/3/4"` | front-panel naming contract; `label` is PONWRT userland, `ros-name` is the RouterOS property (no landed reader yet). |
| `status = "okay"` | the node is referenced by phandle; the stray platform device created by `simple-bus` stays unbound. |

---

## 3. Deltas vs. PONWRT's `an7581-nokia_xg-040g-md-ubi.dts`

The base is the five-file include chain listed in section 1. "Consumer"
names the landed function that relies on the change.

| # | Node / item | PONWRT base | Staged fast-path DTS | Why | Consumer |
|---|---|---|---|---|---|
| 1 | File layout | board `.dts` + 4 `.dtsi` includes from `target/linux/airoha/dts` | single self-contained `.dts` | the staged file is installed alone into `arch/arm64/boot/dts/airoha/`; the PONWRT dtsi dir is not in the kernel tree | build (cpp/dtc) |
| 2 | `eth` compatible | `"airoha,en7581-eth"` | `"rb,eth-en7581-fp"` only | bind the backend; **prevent the in-tree `airoha_eth` driver from binding** | `en7581_main.c` `en7581_fp_of_match` |
| 3 | `eth` `switch` phandle | absent | `switch = <&switch>` | resolve and validate the GSW data node without a whole-tree search | `en7581_dts.c:en7581_parse_switch()` |
| 4 | `eth` regs/resets/interrupts/memory-region | present in base | unchanged (8 reset names, 10 IRQs, qdma0 32 MiB + qdma1 16 MiB) | backend contract | `en7581_parse_resources()`, `en7581_parse_memwin()`, WP2 LMGR (`size / 2048` = 16384 descriptors) |
| 5 | MDIO location | `switch/mdio` (DSA style) | `eth/mdio` | parser's preferred location; the switch node must have only port children | `en7581_parse_mdio_phys()`, `en7581_phy_mdio_register()` |
| 6 | MDIO children | PHY 9 (disabled) + 10/11/12 + 15 | PHY 10/11/12 + 15; port@1/PHY9 dropped | design enumerates exactly ports 2/3/4/6 and PHYs 10/11/12/15; PHY 9 was DSA-only and disabled | `en7581_parse_mdio()` |
| 7 | MDIO PHY `#phy-cells` / `interrupts` | none / `<2>,<3>,<4>` (switch IRQ controller) | `#phy-cells = <0>` / interrupts removed | frozen `switch_init_of_port()` needs `#phy-cells`; the switch interrupt controller existed only for the DSA PHY IRQs, and the internal PHYs are polled by `phy_helper` | `switch_init_of_port()`, WP5 `phy_setup()` |
| 8 | `switch` compatible | `"airoha,en7581-switch"` | `"rb,switch-mt7531ae"` only | frozen switch.ko table entry `{51,39}`; **prevent `mt7530-mmio` DSA from binding** | `switch_find_node()`, `en7581_parse_switch()`, `switch_init_of()` |
| 9 | `switch` children | `ports { port@1..4,6 }` + `mdio` | direct `port@2/3/4/6`; no `ports`, no `mdio` | `switch_init_add_overhead()` walks direct children and requires `reg`; the design says exactly these four | `switch_init_add_overhead()`, `switch_init_of_port()` |
| 10 | user ports | `phy-handle = <&gsw_phyN>`, `label` | `phy = <&gsw_phyN>` + `ros-name` + `label` | frozen parser reads `"phy"` (not `phy-handle`) with `#phy-cells`; `ros-name` is the RouterOS front-panel name | `switch_init_of_port()` |
| 11 | CPU port | `port@6` with `ethernet`, `fixed-link` | unchanged + explicit `hidden;` | frozen `switch_port_create()` creates a hidden CPU port only when `hidden` is present | `switch_port_create()` |
| 12 | `switch` interrupt controller / pinctrl | `interrupt-controller`, `#interrupt-cells`, `interrupts`, `pinctrl-0 = <&mdio_pins>` | interrupt properties removed; pinctrl moved to `eth` (plus the three LED muxes) | DSA-only interrupt controller; WP4 contract puts MDIO/pinctrl on the ethernet resource node | pinctrl core; no IRQ consumer in the fast path |
| 13 | GSW PHY LED mux | applied by `mtk-ge-soc` (`"gbe-led"` state) when phylib probed the internal PHYs | `eth` default state also selects `gswp2/3/4_led0_pins`; per-PHY states kept | WP5 keeps PHYs 10/11/12 off phylib, so no driver would select `"gbe-led"` anymore | pinctrl core |
| 14 | `switch` MAC seed | none (DSA used the master MAC) | `nvmem-cell-names = "mac-address"`, `nvmem-cells = <&macaddr_factory_3e 1>` | `switch_get_mac()` needs a seed for `switch0` and the per-port addresses; WP6 contract | `switch_get_mac()` |
| 15 | GDM4 PHY wiring | `phy-handle`/`phy-mode` directly on `ethernet@4` | `pcs-handle` on `ethernet@4`; `ethernet-port@0` child with `phy-handle`/`phy-mode` | design layout; both layouts are accepted, the child wins in the parser and is the phylink node | `en7581_parse_gdm()`, `en7581_dp_pick_port_node()`, `en7581_phy_gdm4_open()` |
| 16 | GDM4 name | `openwrt,netdev-name = "lan1"` | adds `ros-name = "lan1"` | every front-panel node carries `ros-name = "lanN"` | naming contract (no landed reader yet) |
| 17 | root `model`/`compatible` | `"Nokia XG-040G-MD (UBI)"`, `nokia,xg-040g-md-ubi`, `airoha,an7581`, `airoha,en7581` | unchanged | board detection/boot compatibility | kernel machine match, PONWRT userland |
| 18 | Everything else (PON, USB, NAND/UBI, NPU, PCIe, thermal, OPP, LEDs, keys, regulators) | base | unchanged, folded into one file | preserve the board outside the Ethernet/switch deltas | unchanged drivers |

One ordering detail matters. WP5's notes write the EN8811H compatible as
`"en8811", "ethernet-phy-id03a2.a411"`, but `fwnode_get_phy_id()` (6.18.60,
`drivers/net/phy/phy_device.c`) parses only the **first** string of the
`compatible` list with `fwnode_property_read_string()`. With `"en8811"`
first, that parse fails and `fwnode_mdiobus_register_phy()` falls back to an
MDIO ID read at registration. The staged DTS therefore puts
`"ethernet-phy-id03a2.a411"` first (the PONWRT base used the ID string
alone); phylib then creates the phy_device from the DT ID and `air_en8811h`
binds even before the GSW-IAC engine reliably answers. `"en8811"` is kept
second as a human-readable tag.

Deliberately **not** changed: `xsi-mac` in `reset-names` (base/upstream parity,
no backend consumer), the qdma reserved-memory sizes, the PON `pcs-handle`
wiring, and the USB/PCIe/MMC statuses.

---

## 4. Validation

Validation was done against a **pristine Linux 6.18.60 source tree under
`/tmp` only**; no file under `ros-kernel/linux-6.18.60` was touched. dtc
1.7.2 was built in `/tmp` from `dtc-1.7.2.tar.xz` with `win_flex`/`win_bison`
and mingw32 gcc (the kernel's `scripts/dtc` was not built).

Commands (OpenWrt's `Image/BuildDTB` shape, quoted include dir first):

```sh
gcc -E -nostdinc -x assembler-with-cpp -undef -D__DTS__ \
    -I /tmp/linux-6.18.60/include \
    -I work/fwdfast_kmod/kernel/dts \
    -o /tmp/fp.pre.dts work/fwdfast_kmod/kernel/dts/en7581-xg-040g-md-fp.dts

/tmp/dtc-1.7.2/dtc.exe -I dts -O dtb -o /tmp/fp.dtb /tmp/fp.pre.dts
```

Result: **cpp rc=0, dtc rc=0, 0 errors, 4 warnings**. The same run was
repeated with an overlay include dir containing the PONWRT-patched
`airoha,en7581-reset.h` (patch 609-01, PERSTOUT 53/54/55): identical result,
so the `#ifndef` guards do not conflict with the patched server tree.

Warnings by category (all pre-existing in the PONWRT base, none introduced by
the fast-path deltas):

| # | Category | Node | Explanation |
|---|---|---|---|
| 1, 2 | `unit_address_vs_reg` | `/soc/i2cclock@0`; `.../ethernet-phy@f/leds/led-0` | PONWRT names: a fixed clock with a unit address but no `reg`, and an LED node with `reg` but no `@0` suffix. Cosmetic; kept for base parity. |
| 3 | `simple_bus_reg` | `/soc/i2cclock@0` | same fixed clock, missing `reg`/`ranges`. Cosmetic. |
| 4 | `sound_dai_property` | `/sound/platform` | `afe@1fbe2200` has no `#sound-dai-cells`; the sound node is `status = "disabled"`. Pre-existing base warning. |

The compiled DTB was re-read with `dtc -I dtb -O dts` and checked:

* exactly one `rb,eth-en7581-fp` and one `rb,switch-mt7531ae`; zero
  `airoha,en7581-eth` / `airoha,en7581-switch` strings;
* `switch = <&switch>` present on the ethernet node;
* four MDIO PHYs under `eth/mdio` (reg 10/11/12/15), each `#phy-cells = <0>`;
* no `ports` container and no `mdio` under the switch node; direct
  `port@2/3/4/6`; `port@6` has `hidden` and a 10G fixed-link;
* GDM4 `ethernet-port@0` has `phy-handle = <&en8811>` and
  `phy-mode = "2500base-x"`;
* `ros-name = "lan1"/"lan2"/"lan3"/"lan4"`.

---

## 5. Apply mechanism

`apply_dts.py` is staged only and was tested against a throw-away copy of the
kernel DTS directory under `/tmp` (never against the ros-kernel tree):

```sh
python3 apply_dts.py --tree /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60 --dry-run
python3 apply_dts.py --tree /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
```

It performs exactly two idempotent actions:

1. copies `en7581-xg-040g-md-fp.dts` into
   `arch/arm64/boot/dts/airoha/` (skipped when the sha256 already matches);
2. adds
   `dtb-$(CONFIG_ARCH_AIROHA) += en7581-xg-040g-md-fp.dtb`
   after the last `dtb-$(CONFIG_ARCH_AIROHA)` line (whitespace-insensitive
   idempotency check; appends if no such line exists).

Safety: an existing target DTS with different contents is **refused**
(`rc=1`) unless `--force` is given; no other path is modified; make/git are
never invoked. Tested transitions: install -> up-to-date -> clobber refused
-> `--force` replace -> Makefile line present once.

Manual equivalent:

```sh
cp work/fwdfast_kmod/kernel/dts/en7581-xg-040g-md-fp.dts \
   /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/arch/arm64/boot/dts/airoha/
printf 'dtb-$(CONFIG_ARCH_AIROHA) += en7581-xg-040g-md-fp.dtb\n' \
   >> /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/arch/arm64/boot/dts/airoha/Makefile
```

Then rebuild only the DTB, e.g.:

```sh
make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- \
     arch/arm64/boot/dts/airoha/en7581-xg-040g-md-fp.dtb
```

The staged DTS is self-contained, so no `target/linux/airoha/dts/*` file
needs to be copied into the kernel tree.

---

## 6. Load order

`packet_hook -> switch -> phy_helper -> air_en8811h -> en7581_fp`

(`en7581_fp` registers switch type 51 before its platform driver; WP5's
private GSW-IAC MDIO bus creates the EN8811H phy_device during
`en7581_phy_init()`, so pre-loading `air_en8811h.ko` avoids a genphy bind.)

---

## 7. Open board-facts to confirm on hardware

1. **Switch MAC seed / nvmem cell.** The base DSA DT had no MAC on the switch
   node (DSA took the master MAC). The staged file seeds
   `switch_get_mac()` from `macaddr_factory_3e` cell 1 (the LAN base, same
   source as GDM1). Confirm which RI offset/cell RouterOS expects for the
   GSW ports, and whether the generated port addresses (seed, seed+1, ...)
   collide with GDM1 (`eth0`, also cell 1) on this board. If collision is
   real, move the switch cell (e.g. cell 2) or add `mac-offset`.
2. **nvmem provider probe ordering.** `of_get_mac_address()` on the switch
   and GDM nodes depends on the UBI volume nvmem layout. `en7581_fp` does
   **not** defer probe on `-EPROBE_DEFER`; if the UBI nvmem is not ready at
   platform-probe time, the switch/GDM MACs fall back to random and only a
   warning is logged. Confirm the boot order (or add deferred-probe handling
   in a later WP).
3. **EN8811H MDIO path.** WP5 assumes PHY 15 is reachable through the GSW
   IAC engine (base DTS placed it under the switch's MDIO). Check the probe
   log for `MDIO 15: id 03a2:a411`; `ffff` means the board wires PHY 15 to a
   different MDIO controller.
4. **EN8811H reset polarity/delays.** GPIO31 active-low. PONWRT master uses
   10 ms assert / 20 ms deassert; the shipped firmware DTB says 1 s /
   100 ms. Confirm the PHY reliably comes out of reset with the source
   values (or restore the firmware values).
5. **GSW PHY LED mux.** The base relied on `mtk-ge-soc` selecting the
   `"gbe-led"` pinctrl state. With the internal PHYs off phylib, the staged
   eth node applies `gswp2/3/4_led0_pins` in its default state instead.
   Confirm the LAN LEDs work and that RouterOS does not drive them through
   GSW registers with a conflicting mux.
6. **`ros-name` consumer.** No landed module reads `ros-name` (grep of
   `en7581_fp`, `switch`, `phy_helper`); the design requires it on every
   front-panel node. Confirm the RouterOS userland name expectation
   (`lanN` vs `ethN`) and whether the frozen switch.ko names ports from
   `ros-name` in the vendor build.
7. **Netdev naming order.** `en7581_dp_init()` currently runs after
   `switch_init_of()`, so `eth0`/`eth1` (GDM1/GDM4) may take `eth3`/`eth4`
   and the switch ports stay `eth0..eth2`. This is a module ordering issue,
   not a DTS one (WP5 notes section 10.1).
8. **GSW reset ownership.** `EN7581_GSW_RST` is claimed exclusively by
   `en7581_parse_switch()`; confirm no other DT node (or bootloader state)
   owns/uses it and that the 5 ms/10 ms pulse is applied before the first
   GSW register access.
9. **CPU-port link.** GDM1 fixed-link and GSW port 6 fixed-link are both
   10G full-duplex/pause. Confirm the actual GSW6 <-> GDM1 rate and pause
   behaviour on the board.
10. **No Ethernet SFP cage.** This is the `nokia_xg-040g-md-ubi` variant
    (no `sfp`/`qsfp` nodes, no `eth-sfp` overlay). The PONWRT tree also has
    a `-ubi-usb-sfp` variant; it is deliberately out of scope.
11. **QDMA1 buffer.** `qdma1-buf` is 16 MiB (base value). WP8's QDMA1 LMGR
    payload (1 KiB) is expected to derive its descriptor count from it;
    confirm the size is sufficient when WP8 lands.
12. **MAC base.** All `macaddr_factory_3e` users assume the RI `0x3e`
    6-byte base is programmed on this unit; verify against the factory
    partition and the RouterOS `label-mac-device` (GDM1) expectation.

---

## 8. Staged file set / mirror state

| File | State |
|---|---|
| `work/fwdfast_kmod/kernel/dts/en7581-xg-040g-md-fp.dts` | new, staged |
| `work/fwdfast_kmod/kernel/dts/apply_dts.py` | replaced (was the superseded ipq9574 installer), staged |
| `work/fwdfast_kmod/kernel/dts/DTS_NOTES_EN7581.md` | new |
| `work/fwdfast_kmod/kernel/dts/ipq9574-xg-040g-md.dts` + `DTS_NOTES.md` | untouched, archived reference only |

The new/changed files are mirrored byte-identically to
`E:/project/ipq_router/XG-040G-MD/fwdfast/fwdfast_kmod/kernel/dts/`.
No file was deleted. The server copy of the three files could not be written
because `ax3lab` was unreachable from this session; run `apply_dts.py` on the
server at the kernel-config stage.

No kernel-tree edit, kernel build, module edit, or git commit was performed.
`packet_hook/` was not touched and `build_all.sh`/`verify.sh` were not run
(the E1-fix agent owns those).
