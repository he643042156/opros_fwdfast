# Evidence: EN7581 board facts for XG-040G-MD

Status: read-only survey, 2026-11-27. All paths absolute. Sources were read on
the lab server (`ssh -F C:/Users/hwb/.ssh/config ax3lab`).

## 1. Where the board device tree actually lives

The PONWRT kernel copy shipped in `ros-kernel/linux-6.18.60` contains only the
upstream EVB description:

- `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/arch/arm64/boot/dts/airoha/en7581.dtsi`
- `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/arch/arm64/boot/dts/airoha/en7581-evb.dts`

The real board DTS is in the PONWRT source tree:

- `/home/free/xg-040g-md/src/ponwrt/target/linux/airoha/dts/an7581.dtsi` (SoC dtsi, 26 KB)
- `.../an7581-nokia_xg-040g-md-common.dtsi` (board common)
- `.../an758x-nokia_xg-040g-common.dtsi` (family common: GDM2 PON, GDM1, PON front end)
- `.../an758x-nokia_xg-040g-ubi-parts.dtsi` (UBI partitions, calibration NVMEM)
- `.../an7581-nokia_xg-040g-md-ubi.dts` (built profile: model "Nokia XG-040G-MD (UBI)")
- `.../an7581-nokia_xg-040g-md-ubi-usb-sfp.dts` (supported alternate variant)
- `.../an7581-nokia-valyrian.dts` (sibling with a real `sff,sfp` cage; not this board)

The built image manifest
`/home/free/xg-040g-md/src/ponwrt/bin/targets/airoha/an7581/profiles.json`
names profile `nokia_xg-040g-md-ubi` and lists
`nokia,xg-040g-md-ubi`, `nokia,xg-040g-md-ubi-usb-sfp` as supported devices.

## 2. Board topology (XG-040G-MD)

| Item | Fact | Evidence |
|---|---|---|
| SoC | Airoha EN7581 (marketed AN7581), 4x Cortex-A53, 512 MiB DRAM | `an7581.dtsi`, `an758x-nokia_xg-040g-common.dtsi` |
| Ethernet engine | `ethernet@1fb50000`: FE `0x1fb50000`, QDMA0 `0x1fb54000`, QDMA1 `0x1fb56000` | `an7581.dtsi` lines 948-1016 |
| Integrated switch | `switch@1fb58000`, `airoha,en7581-switch`, 0x8000 regs, GSW reset, GIC SPI 31 | `an7581.dtsi` lines 1018-1170 |
| CPU port | GSW port 6, internal, fixed-link 10G to GDM1 | `an7581.dtsi` lines 1065-1075, 988-999 |
| Switch user ports | ports 2, 3, 4 enabled = lan2, lan3, lan4; port 1 disabled (not populated/used) | `an7581-nokia_xg-040g-md-common.dtsi` lines 198-272 |
| Internal GSW PHYs | MDIO addresses 10, 11, 12 for ports 2, 3, 4 (port 1 at 9, disabled); generic C22 compatible | `an7581.dtsi` lines 1082-1168 |
| 2.5G port | GDM4 + EN8811H at MDIO address 15, `ethernet-phy-id03a2.a411`, reset GPIO31, `phy-mode = "2500base-x"`, netdev lan1 | `an7581-nokia_xg-040g-md-common.dtsi` lines 166-189, 274-284 |
| GDM4 PCS | `eth_pcs` at `0x1fa09000`, `airoha,an7581-pcs-eth` | `an7581.dtsi` lines 495-516 |
| USB 2.5G alternate | `usb_pcs` at `0x1fa07000`; the `usb-sfp` variant adds GDM4 logical port 1 using it, netdev lan5 | `an7581-nokia_xg-040g-md-ubi-usb-sfp.dts` lines 13-47; `an7581.dtsi` 550-569 |
| PON | GDM2 data path, `pon_pcs` `0x1fa08000`, `xpon_mac` `0x1fb64000`, EN7572 BOSA on i2c0 `0x50`, GPIO38 TX-disable | `an758x-nokia_xg-040g-common.dtsi` lines 42-64; `an7581-nokia_xg-040g-md-common.dtsi` 151-164 |
| Ethernet SFP cage | **None described**. No `sff,sfp` node on this board. "usb-sfp" is the USB3-PCS variant name, not an I2C SFP cage. The sibling Valyrian has `sfp: sfp { compatible = "sff,sfp"; i2c-bus = <&i2c0>; }` | `an7581-nokia-valyrian.dts` lines 125-145; absence in XG-040G DTS |
| MDIO bus | GSW's own MDIO block, exposed through pinmux group `mdio` (gpio2 output-high). Both internal PHYs and the external EN8811H sit on it | board common lines 117-127, 166-196 |
| QDMA IRQs | 4 banks per QDMA: 37,55,56,57 (qdma0); 38,58,59,60 (qdma1); plus 49,64 | `an7581.dtsi` lines 967-976 |
| Resets | `fe`, `pdma`, `qdma`, `xsi-mac`, `hsi0-mac`, `hsi1-mac`, `hsi-mac`, `xfp-mac`; GSW has `EN7581_GSW_RST` | `an7581.dtsi` lines 955-965, 1021 |
| Reserved memory | NPU binary/flag/pkt/phyaddr/rxdesc at `0x84000000..0x87dfffff`; QDMA0 buf `0x87000000` 32 MiB; QDMA1 buf `0x89000000` 16 MiB | `an7581.dtsi` lines 28-46; board common `memory-region-names` |
| MAC NVMEM | RI offset `0x3e`: GDM2 +0, GDM1 +1, GDM4 port0 +2, GDM4 port1 +3 | `an758x-nokia_xg-040g-common.dtsi`; `an758x-nokia_xg-040g-ubi-parts.dtsi` |

## 3. Netdev naming already implied by the upstream driver

`airoha_alloc_gdm_device()` in
`/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/drivers/net/ethernet/airoha/airoha_eth.c`
contains an explicit comment for the PON netdev:

> `eth5 is unused: eth0=GDM1, eth1=2.5G, eth2..4=switch ports.`

That matches the RouterOS/ffsw naming and must be preserved by the new backend:
eth0 (GDM1 CPU conduit), eth1 (GDM4 2.5G/lan1), eth2-eth4 (GSW lan2-lan4),
eth5 (PON GDM2, deferred).

## 4. PHY identity vs phy_helper

- phy_helper's DT selector
  (`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/phy_helper/phy_core.c`
  lines 153-171) matches only these compatible strings:
  `"en8801" -> phy_airoha_ops`, `"en8811" -> phy_en8811_ops`,
  `"atheros" -> phy_atheros_ops`, `"qca8081" -> phy_qca8081_ops`.
  It does **not** match `"ethernet-phy-id03a2.a411"`.
- The board's EN8811H node therefore needs an additional `"en8811"`
  compatible if phy_helper is to drive it. The stock kernel also has an
  upstream PHY driver, `CONFIG_AIR_EN8811H_PHY=m`,
  `drivers/net/phy/air_en8811h.c`, which matches the PHY ID directly.
- The internal GSW PHYs are described only with
  `"ethernet-phy-ieee802.3-c22"`; the DSA mt7530 driver handles them as
  genphy-style devices. There is no DT evidence that they are EN8801S
  PBUS devices, so `phy_default_ops` is the safe default for switch ports,
  with a per-port DT override to `phy_airoha_ops` only if a PHY node is
  explicitly marked `"en8801"`.
- phy_helper's SFP framework is not exercised by this board: there is no
  Ethernet SFP cage. PON optical calibration is a separate EN7572/BOSA path.

## 5. Gaps in the PONWRT DT relative to the frozen switch.ko contract

1. The switch node is matched by the in-tree DSA driver
   (`"airoha,en7581-switch"` in `mt7530-mmio.c`). It must not remain on the
   node used for the recovered stack, or the DSA driver will bind and fight
   for the same registers. The node must also carry a compatible that is in
   frozen `switch.ko`'s 22-entry table; `"rb,switch-mt7531ae"` (`{51,39}`)
   is the only MediaTek-family entry with an id below the `0x34` cutoff and
   no port-id offset (see `switch/switch_type.c`).
2. `switch_init_add_overhead()` walks **every direct child** of the matched
   switch node and requires each to have a `reg`. PONWRT's switch node has
   `ports { }` and `mdio { }` containers; those would make
   `switch_init_of_port()` fail. The data node must expose port@2/3/4/6 as
   direct children and nothing else.
3. switch.ko expects `phy = <&phynode>` with `#phy-cells` on the PHY node,
   not `phy-handle`. The PHY node's `reg` is used as the MDIO address.
4. The CPU port must be a hidden port node (`hidden;`, `reg = <6>`) so
   switch.ko creates it without a net_device.
5. The ethernet node must not carry `"airoha,en7581-eth"` if the in-tree
   `airoha_eth` driver is left built-in: `of_match_node()` matches any
   compatible in the list. Use a new compatible for the backend's resource
   container.
6. MDIO pinmux must move to the backend-bound ethernet node, because the
   switch data node has no bound driver to apply `pinctrl-0`.
7. RouterOS userspace reads `/sys/class/net/<if>/of_node/ros-name`; the
   PONWRT `openwrt,netdev-name` property is not that. Port nodes need
   `ros-name = "lan2" ...`.
