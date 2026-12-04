# Evidence: ffsw prior-art salvage

Status: read-only survey, 2026-11-27.

## 1. Provenance and current state

- Backup tarball:
  `/home/free/xg-040g-md/fwdfast_rea/backup_ffsw/ffsw_before_removal_20261126.tar.gz`
  (332,291 bytes). Extracted **only** to `/tmp/ffsw_survey` on the server.
- Extracted tree: `/tmp/ffsw_survey/drivers/net/{ffsw,dsa}`:
  `ffsw_core.c`, `ffsw_switchdev.c`, `ffsw_fastpath.c`, `ffsw_mt7530.c`,
  `ffsw.h`, `ffsw_abi.h`, `ffsw_switch_hw_ops.h`, `ffsw_nl_proto.h`,
  `dsa/mt7530-ffsw.c`, `dsa/mt7530-mmio.c`, plus build artifacts.
- Removal script:
  `/home/free/xg-040g-md/fwdfast_rea/git/routeros-fwdfast/handoff/20261127_083453/kernel/patches/remove_ffsw.py`.
  It deletes `drivers/net/ffsw/`, removes the `mt7530-ffsw.c` include and the
  `"airoha,en7581-ffsw"` compatible/call sites from `mt7530-mmio.c`, and drops
  Kconfig/Makefile wiring. **It does not touch `airoha_eth.c`.**
- The current kernel source
  `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60/drivers/net/ethernet/airoha/airoha_eth.c`
  contains no `ffsw` symbol (verified by grep and `nm` on `airoha_eth.o`).
  `vmlinux.symvers` still lists `airoha_eth_register_ffsw` and
  `airoha_eth_unregister_ffsw`, but the built `vmlinux` does not contain them:
  the symvers is stale from an earlier build.
- The authoritative record of the hooks is the git object:
  `/home/free/xg-040g-md/fwdfast_rea/git/routeros-fwdfast` commit `b2f0001`,
  file `ports/xg-040g-md/patches-6.18/999-xg-040g-md-ffsw.patch`.
  A second variant, `1002-xg-040g-md-ffsw-m2-ppe.patch`, contains the same
  hooks plus a PPE-oriented redesign.

## 2. Exact hooks PONWRT added to `airoha_eth.c`

From `999-xg-040g-md-ffsw.patch`, hunk `@@ -21,6 +21,9 @@`:

```c
static struct net_device *airoha_ffsw_cpu_dev;
static int (*airoha_ffsw_rx_cb)(struct net_device *cpu_dev,
                                struct sk_buff *skb, u8 sptag);
```

Hunk `@@ -1121,6 +1124,14 @@` (in `airoha_qdma_rx_process()`, after the
frame is fully reassembled and before `napi_gro_receive()`):

```c
if (netdev == airoha_ffsw_cpu_dev && airoha_ffsw_rx_cb) {
        u32 sptag = FIELD_GET(QDMA_ETH_RXMSG_SPTAG, msg0);

        if (airoha_ffsw_rx_cb(netdev, q->skb, sptag) == 0) {
                q->skb = NULL;
                continue;
        }
}
```

Hunk `@@ -2751,7 +2762,9 @@` (`airoha_dev_select_queue()`):

```c
channel = (netdev_uses_dsa(netdev) ||
           netdev == airoha_ffsw_cpu_dev) ?
        skb_get_queue_mapping(skb) : port->id;
```

Hunk `@@ -2759,6 +2772,27 @@` adds the registration API:

```c
int airoha_eth_register_ffsw(struct net_device *cpu_dev,
                             int (*rx_cb)(struct net_device *, struct sk_buff *, u8))
{
        if (airoha_ffsw_cpu_dev)
                return -EBUSY;
        airoha_ffsw_cpu_dev = cpu_dev;
        airoha_ffsw_rx_cb = rx_cb;
        return 0;
}
EXPORT_SYMBOL_GPL(airoha_eth_register_ffsw);

void airoha_eth_unregister_ffsw(struct net_device *cpu_dev)
{
        if (airoha_ffsw_cpu_dev != cpu_dev)
                return;
        airoha_ffsw_cpu_dev = NULL;
        airoha_ffsw_rx_cb = NULL;
}
EXPORT_SYMBOL_GPL(airoha_eth_unregister_ffsw);
```

Hunk `@@ -2766,10 +2800,11 @@` (`airoha_get_dsa_tag()`): the CPU device
is treated as a DSA conduit, and raw CPU traffic with no MTK special tag is
flooded to front-panel ports 2, 3, 4:

```c
if (!netdev_uses_dsa(dev) && dev != airoha_ffsw_cpu_dev)
        return 0;

if (netdev_uses_dsa(dev) &&
    dev->dsa_ptr->tag_ops->proto != DSA_TAG_PROTO_MTK)
        return 0;

...

/* Raw CPU-port traffic (management, RouterOS stack) has no MTK
 * special tag.  Send it to all front-panel ports; the switch will
 * learn the source and forward the replies. */
if (xmit_tpid > MTK_HDR_XMIT_TAGGED_TPID_88A8)
        return BIT(2) | BIT(3) | BIT(4);
```

Call sites and semantics:

| Site | Purpose |
|---|---|
| `airoha_qdma_rx_process()` | Divert completed skb + 8-bit SPTAG to the switch provider. Return 0 means consumed; otherwise the skb goes to GRO as usual. |
| `airoha_dev_select_queue()` | CPU-port netdev uses `skb_get_queue_mapping()` (like DSA) instead of GDM port id for QoS channel selection. |
| `airoha_get_dsa_tag()` | Extracts the 4-byte MTK tag from the skb and returns the 16-bit value written to QDMA `SP_TAG`; untagged management frames return `BIT(2)|BIT(3)|BIT(4)` (DP bitmap). |
| `airoha_eth_register_ffsw()` / `_unregister_ffsw()` | Single-consumer registration, `-EBUSY` if already taken. |

## 3. How ffsw used the hooks

`ffsw_mt7530_attach()` (`/tmp/ffsw_survey/drivers/net/ffsw/ffsw_mt7530.c`
1470-1580):

1. Finds `cpu0` or `eth0` with `dev_get_by_name(&init_net, ...)`, defers if
   absent.
2. `mt7530_ffsw_setup(priv, FFSW_CPU_PORT=6, FFSW_USER_PMAP=BIT(2)|BIT(3)|BIT(4))`.
3. Opens the CPU netdev, registers a no-op `ffsw-port` platform driver.
4. Creates three front-panel netdevs `eth2`, `eth3`, `eth4` with
   `alloc_netdev_mqs`, one synthetic platform device each so
   `netdev->dev.of_node` points at the switch port node (RouterOS
   `sysfs .../of_node/ros-name` lookup), and a phylink with
   `PHY_INTERFACE_MODE_INTERNAL`.
5. Registers the ports with ffsw core (v3 mode) or fwdfast's switchdev
   shadow (legacy mode).
6. `airoha_eth_register_ffsw(sw->cpu, ffsw_mt7530_rx)`.
7. RX callback `ffsw_mt7530_rx(cpu_dev, skb, sptag)` maps
   `chip_port = sptag & 0x7` to a port netdev, then either
   `ffsw_fastpath_rx()` (v3) or `netif_receive_skb()` with
   `skb->offload_fwd_mark = 1` (legacy).
8. TX `ffsw_port_xmit()` inserts a 4-byte MTK tag at offset 12:
   `tag[0]=tpid` (0 untagged, 1 802.1Q, 2 802.1ad),
   `tag[1]=(1 << chip_port) & 0x3f`, `tag[2..3]=0` for untagged, then
   `dev_queue_xmit()` on the CPU netdev. `airoha_get_dsa_tag()` moves the tag
   into the QDMA descriptor.

## 4. ffsw module disposition

| ffsw file | Content | Disposition |
|---|---|---|
| `ffsw_core.c` | `switch_type` registry mirror, switch/port registry, switchN netdev, private ioctl 0x89F0.., NETLINK 31 framing, fastpath ownership | **Do not port.** Frozen `switch.ko` implements all of it natively (`register_switch_type`, `alloc_switchdev`, `switch_ioctl`, `switch_nl.c`, `switch_rx_fast`, `switch_tx`). |
| `ffsw_switchdev.c` | Bridge switchdev notifier, VLAN/FDB/STP/MDB dispatch | **Do not port.** `switch.ko` `switch_dev.c` owns switchdev and calls `switch_type` ops. |
| `ffsw_fastpath.c` | skb-based RX reinjection | **Do not port.** `switch_rx_fast()` + `packet_hook` are the fast path. |
| `ffsw_abi.h`, `ffsw_switch_hw_ops.h` | clean-room ABI mirror / fwdfast hw ops | **Superseded** by `switch/switch.h`. |
| `ffsw_mt7530.c` | GSW port provider, tag encode/decode, phylink, proc debugfs, PVID/VLAN/ATU helpers | **Salvage the register-level parts** (sections 5-6). |
| `mt7530-mmio.c` change | `"airoha,en7581-ffsw"` compatible + attach/detach | **Not needed**; the new stack must not bind the DSA driver. |
| `mt7530-ffsw.c` | Register-level GSW helpers compiled into `mt7530.c` | **Primary salvage source** for `en7581_gsw.c` (section 6). |

## 5. What switch.ko now does natively (do not duplicate)

- `switch_type` registry, lookup, 22-entry OF match table (`switch_type.c`).
- `switch_mac`/`switch_port` allocation, per-port netdevs, ndo/ethtool ops,
  queue/stat bitmaps, sysfs/ethtool naming (`switch_port.c`).
- Switchdev notify handling for VLAN/FDB/MDB/STP/attributes and bonding
  (`switch_dev.c`, exported `switch_bond_*`).
- Master/port ioctls 0x89F0.. and MII ioctls (`switch_ioctl`,
  `switch_port_ioctl`, SIOCGMIIPHY/REG).
- NETLINK 31 framing and exported unicast/multicast builders
  (`switch_nl.c`).
- Fast RX dispatch: `switch_rx_fast()` -> `type->rx_fast` -> port lookup ->
  `dev_sw_netstats_tx_add` -> `fast_path_rx_noinvalidate_nostats`.
- TX ring accounting: `switch_port_xmit_fast()` -> `type->port_xmit_fast` ->
  master `ndo_fast_path_xmit` -> `switch_port_ring_push` ->
  `switch_tx()` wakeups.
- Lifecycle: `switch_init_of`, `switch_start`, `switch_stop`,
  `switch_cleanup`.

The backend must supply only: the `switch_type` instance and ops, the GSW
register layer, the master netdev + hardware TX/RX movers, PHY/MDIO glue, and
the port tag encoding. It must not reimplement any of the above.

## 6. Register-level salvage from `mt7530-ffsw.c`

Source: `/tmp/ffsw_survey/drivers/net/dsa/mt7530-ffsw.c`.

| Helper / function | What it does | Reuse in backend |
|---|---|---|
| `mt7530_ffsw_setup(priv, cpu_port, user_pmap)` | Full GSW init: trap frames, MIB reset, per-port PMCR/PCR/PSC/DBG, CPU port special tag + CPU PMAP + matrix + 10G force, user-port matrix/PVID, egress tag, AGC local, EN7581 `CPORT_SPTAG_CFG`, FDB flush, VLAN 0, IRQ, MDIO | `en7581_gsw_init()` / `type->reset()` |
| `mt7530_ffsw_port_enable/disable` | Per-port PCR matrix + enable state | `type->set_enabled()` |
| `mt7530_ffsw_link_up/down` | PMCR force bits, carrier | `type->link_changed()` |
| `mt7530_ffsw_set_port_matrix` | PCR matrix membership | `type->set_switched()` |
| `mt7530_ffsw_vlan_add/del/filtering` | VTU entries, port VLAN mode | `type->port_add_vlan/del_vlan/port_set_vlan_opts` |
| `mt7530_ffsw_fdb_add/del/add_static` | ATU writes | `type->fdb_set`, `type->port_flush` |
| `mt7530_ffsw_stp_set` | STP state | `type->set_stp` |
| `mt7530_ffsw_bridge_flags` | learning/flood/isolate bits | `type->set_switched` / opts |
| `mt7530_ffsw_set_ageing_time` | AAC aging | `type->set_aging` |
| `mt7530_ffsw_change_mtu` | GSW max frame | `type->set_l2mtu` |
| `mt7530_ffsw_get_stats64/get_ethtool_stats/get_strings/get_sset_count` | MIB block | `type->update_stats` |
| `mt7530_ffsw_set_pvid`, `set_frame_types`, `set_ingress_filtering`, `set_learning` | Port VLAN/security knobs | `type->port_set_vlan_opts` |
| `mt7530_ffsw_dump` | procfs register dump | optional debug |

`mt7530_read/write/rmw/set/clear` are static inline in the DSA driver; the
backend needs its own 32-bit MMIO accessors over the GSW `0x8000` window
(registers are 32-bit and naturally aligned).

## 7. Tag format recovered by ffsw

- TX special tag: 4 bytes inserted after the source MAC (offset 12):
  byte0 = `xmit_tpid` (0 = untagged, 1 = 0x8100, 2 = 0x88a8),
  byte1 = DP bitmap `(1 << port) & 0x3f`, bytes 2-3 = 0 for untagged.
  `airoha_get_dsa_tag()` reads the first two bytes as big-endian and writes
  `(tpid << 8) | dp_bitmap` into QDMA `SP_TAG`.
- RX: `SPTAG & 0x7` is the source chip port; `0x10..0x14` in msg1 `SPORT`
  identifies GDM1, `0x18/0x19` GDM4 eth/usb, `0x2..0x4` GDM2.
- CPU port 6 is configured with `PORT_SPEC_TAG` and
  `CPORT_SW2FE_STAG_EN | CPORT_FE2SW_STAG_EN`.

The new backend does not need the 4-byte in-frame tag at all: it can write the
same 16-bit value directly into the QDMA TX descriptor `SP_TAG` field and read
it from the RX descriptor `SPTAG` field. The frame bytes stay untouched.
