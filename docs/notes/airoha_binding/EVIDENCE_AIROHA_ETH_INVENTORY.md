# Evidence: PONWRT in-tree EN7581 `airoha_eth` inventory

Status: read-only survey, 2026-11-27. Source:
`/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/drivers/net/ethernet/airoha/`.

Files read end-to-end or by cluster:

| File | Lines | Role |
|---|---:|---|
| `airoha_eth.c` | 5161 | FE, QDMA, GDM netdevs, DSA tag, PON control, phylink, ethtool, QoS |
| `airoha_eth.c.orig` | 4504 | pre-PON/OMCI baseline (upstream) |
| `airoha_eth.h` | 875 | data structures and register-field helpers |
| `airoha_regs.h` | 1000+ | FE/GDM/QDMA register map, descriptor and message formats |
| `airoha_ppe.c` | 1881 | PPE flow offload (FOE, L2B, bridge flows) |
| `airoha_npu.c` | 905 | NPU firmware boot, BA memory, flow stats |
| `Kconfig` / `Makefile` | small | `CONFIG_NET_AIROHA=y`, `CONFIG_NET_AIROHA_NPU=y`, flow-stats off |

The PONWRT patch stack adds PON/OMCI/OAM control handling, PON flow tables,
multi-netdev GDM4 children, LRO and QDMA migration. Those additions are not
relevant to the switch fast path except that they explain which functions in
the current `.c` differ from upstream.

## 1. What the driver is

`airoha_eth` is a **MAC/DMA driver only**. It does not contain a switch
backend and does not register a `switch_type`. The integrated EN7581 GSW is
driven by the separate DSA driver
`drivers/net/dsa/mt7530-mmio.c` + `mt7530.c` with `ID_EN7581`, matched by
`"airoha,en7581-switch"`. The two drivers are independent; the DSA driver
uses `eth0`/GDM1 as its conduit.

## 2. Capability matrix

Legend: **Y** present in `airoha_eth`; **N** absent; **DSA** present only in
the separate DSA driver.

| Capability | Status | Details / source |
|---|---|---|
| Netdev model | Y | one netdev per GDM device, up to 2 devices per GDM port (`airoha_gdm_port.devs[2]`, `airoha_eth.h` 705-716); GDM4 multi-child `airoha,eth-port` support, `airoha_alloc_gdm_port()` 4672-4752 |
| TX model | Y | 32 TX rings/`AIROHA_NUM_TX_RING`, per-ring skb lists, BQL (`netdev_tx_sent_queue`), SG via `skb_frag_dma_map`, doorbell `REG_TX_CPU_IDX`, `airoha_dev_xmit_common()` 2909-3153 |
| RX model | Y | 32 RX rings, one NAPI per RX ring (`airoha_qdma_rx_napi_poll` 1146), page_pool buffers (2 KiB or 16 KiB LRO), fragments, GRO (`napi_gro_receive`) |
| TX completion | Y | 2 TX-IRQ NAPI queues (`airoha_qdma_tx_napi_poll` 1372), `netdev_tx_completed_queue`, unmap/free |
| IRQ model | Y | 4 IRQ banks per QDMA, RX/TX mask windows, shared IRQs; `airoha_qdma_hw_init()` 1805, `airoha_irq_handler()` 1869 |
| Integrated switch | N | separate `mt7530` DSA driver; `airoha_eth` only provides the conduit netdev |
| DSA support | Y | `netdev_uses_dsa()` path in RX (metadata dst) and TX (`airoha_get_dsa_tag`); `DSA_TAG_PROTO_MTK` only |
| MTK special tag | Y | TX: 4-byte tag after source MAC converted to QDMA `SP_TAG` (`QDMA_ETH_TXMSG_SP_TAG_MASK`); RX: `QDMA_ETH_RXMSG_SPTAG` (GENMASK 21:14) |
| GDM ingress STAG | Y | `GDM_STAG_EN_MASK` set for DSA or GDM3/GDM4, cleared otherwise, `airoha_dev_open()` 2408-2415 |
| GDM source-port decode | Y | `en7581` callback maps msg1 `SPORT` to GDM/dev: 0x10-0x14 GDM1, 0x2-0x4 GDM2, 0x16/17 GDM3, 0x18/19 GDM4 eth/usb (`airoha_eth.c` 4961-5045) |
| MDIO / PHY | Y (phylib) | `phylink_of_phy_connect()` per GDM netdev; no direct MDIO bus; GDM1 fixed 10G internal, GDM4 2500base-x via `eth_pcs` |
| PCS | Y (kernel PCS API) | `PCS_AIROHA_AN7581=y`; `eth_pcs`, `pon_pcs`, `usb_pcs`, `pcie_pcs` providers; phylink `fwnode_phylink_pcs_parse()` |
| SFP | N | no `sff,sfp` handling in the driver; phylink can attach an SFP only if DT supplies one (not this board) |
| PPE flow offload | Y | `airoha_ppe.c`: FOE table, L2B, bridge/IPv4/IPv6 flow entries, CPU reason, flow stats; `airoha_ppe_init()` from `airoha_hw_init()` |
| NPU | Y | `airoha_npu.c`, reserved firmware/BA/pkt memory in DT |
| PON data plane | Y | GDM2 + QDMA1; PON control/OAM RX/TX, flow table, exported `airoha_eth_pon_*` API for `airoha-xpon`. These exports exist in the built-in kernel image; a future backend PON shim must account for that symbol ownership (see design WP8). |
| QoS / rate limiting | Y | 4 channels x 8 queues, ETS/HTB offload, TRTCM, per-queue stats |
| LRO | Y | 8 LRO RX queues on EN7581; 16 KiB pages |
| ethtool | Y | stats, RMON, link ksettings, EEE/FEC partly |
| switch_type / NETLINK 31 | N | nothing |

## 3. Hardware facts the backend must reproduce (reference-only)

### FE (`0x1fb50000`)

`airoha_fe_init()` (lines 588-687) performs, in order:

1. MAC control registers (`airoha_fe_maccr_init`, 189).
2. PSE input-queue reservations (`REG_PSE_IQ_REV1/2`).
3. PCE copy-engine enable for KA/DPI.
4. CDM VIP queue selection (`REG_CDM_FWD_CFG(1/2)`).
5. GDM4 source-port offset = 8 (`REG_GDM_SRC_PORT_SET(4)`).
6. Page size 128 B and L2 space (`REG_FE_DMA_GLO_CFG`).
7. FE core/GDM3/GDM4 MBI reset (`REG_FE_RST_GLO_CFG`), 1-2 ms delay.
8. CDM1 output-queue map (`REG_FE_CDM1_OQ_MAP0..3`).
9. VIP table (`airoha_fe_vip_setup`, 209).
10. PSE per-port/per-queue reservations (`airoha_fe_pse_ports_init`, 336-419).
11. GDM2 RDM/CHN mode, OAM queue select.
12. IP fragment/assemble force ports.
13. GDM3/GDM4 pad + strip CRC, split MIB.
14. CRSN queue selection (`airoha_fe_crsn_qsel_init`, 460).
15. CPORT config, GDM2 MBI aging, IFC disable, MC VLAN enable.

PSE port IDs (`airoha_eth.h` 134-147): CDM1=0, GDM1=1, GDM2=2, GDM3=3,
PPE1=4, CDM2=5, CDM3=6, CDM4=7, PPE2=8, GDM4=9, CDM5=10, DROP=15.

### QDMA (`0x1fb54000` / `0x1fb56000`)

- QDMA0 is used for LAN (GDM1/GDM4), QDMA1 for WAN/PON (`airoha_dev_set_qdma`,
  2638-2682).
- 8-word descriptor `struct airoha_qdma_desc` (`airoha_regs.h` 931-940):
  `tcp_ts_reply, ctrl, addr, data, msg0, msg1, msg2, msg3`.
- TX: 32 rings x 1024 descriptors (`TX_DSCP_NUM`); ring base/CPU/DMA index
  registers at `REG_TX_RING_BASE/REG_TX_CPU_IDX/REG_TX_DMA_IDX`; TX IRQ
  arrays at `REG_TX_IRQ_BASE/CFG`; per-ring blocking config.
- RX: 32 rings, descriptor counts 1024 (q0) / 128 (q2,4,11,15) / 32 (others),
  ring size/threshold/CPU/DMA index registers, SG enable.
- Message fields:
  - TX msg0: SP_TAG bits 29:14, checksum/TSO bits, OAM bit, CHAN bits 7:3,
    QUEUE bits 2:0.
  - TX msg1: DROP, METER bits 30:24 (0x7f = no meter), FPORT bits 23:20,
    NBOQ bits 19:15, accounting bits.
  - RX msg0: CHANNEL bits 7:3, OAM bit 8, CRC/runt/long bits 11-13,
    SPTAG bits 21:14, GEM bits 29:14, no-MIC bit 30.
  - RX msg1: SPORT bits 25:21, CPU reason bits 20:16, PPE entry bits 15:0.

### GDM MAC

- `airoha_set_macaddr()` 86-156: LAN/WAN MAC high register, per-GDM low
  range; all LAN/WAN netdevs must share the same upper 3 bytes.
- `REG_GDM_FWD_CFG(n)` has UCFQ/MCFQ/BCFQ/OCFQ fields selecting the PSE
  destination port; `airoha_dev_open()` sets all four to the GDM's PSE port
  (or a PPE port when PPE is enabled), 2417-2439.
- `REG_GDM_INGRESS_CFG(n)` `GDM_STAG_EN_MASK` must be set for GDM1 in the new
  backend (the upstream condition is DSA or port > 2).
- `airoha_dev_set_xmit_frame_size()` 2346-2355 programs short/long frame
  limits from the netdev l2mtu.

## 4. What the switch.ko contract has that `airoha_eth` lacks

| Contract element | `airoha_eth` | Consequence for the backend |
|---|---|---|
| `register_switch_type()` + `struct switch_type` instance | absent | backend declares and registers its own type |
| master netdev whose private data is `switch_mac` | absent (GDM netdev private is `airoha_gdm_dev`) | backend creates one with `alloc_switchdev(0, 0x5380, 4)` |
| front-panel netdevs created by `switch_port_create` | absent | `switch_init_of()` does it |
| `ndo_fast_path_xmit(dev, fp_buf)` | absent | backend master + GDM4 netdev ops |
| `ndo_xmit_commit(dev)` + per-CPU commit list | absent | backend TX doorbell |
| `switch_rx_fast(mac, fp_buf)` producer | absent | backend RX mover (port byte at buf+0x3f) |
| `type->port_xmit_fast` tag encoder | partially (skb/DSA tag) | backend encodes 16-bit SP_TAG in QDMA msg0 |
| GSW register read/write, VLAN, FDB, STP, MIB | absent (DSA driver) | backend GSW register layer |
| `phy_ops` / `phy_setup` provider | absent (phylib) | backend calls frozen phy_helper |
| NETLINK 31 class replies | absent | frozen switch.ko limitation, see design section 1.4 |

## 5. Why this driver cannot be linked or patched

- It is built into `vmlinux` (`CONFIG_NET_AIROHA=y`); its internal helpers are
  not exported and cannot be called from a module.
- The user directive freezes the generic recovered layer **and** forbids
  in-tree patches to `airoha_eth.c` (no hooks, no exports, no ops swap).
- Its netdev private data and static `net_device_ops` cannot be reused by
  switch.ko, whose master must have `netdev_priv(dev) == struct switch_mac`.

Therefore the backend reimplements the EN7581 FE/QDMA/GDM subset needed for
the fast path, using this source strictly as a register/sequence reference.
