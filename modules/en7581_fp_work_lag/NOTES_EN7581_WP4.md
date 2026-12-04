# en7581_fp WP4 - GSW lifecycle and switch_type ops

Status: **WP4 implementation complete (2026-11-27).**  Strong GSW/MDIO
implementations, the full design-section-7.2 `switch_type` instance, and the
two-half chip setup are in place; the throwaway-copy build is rc=0 with zero
compiler warnings.  Hardware validation (MDIO scan, PCR/VLAN/ATU exercise)
remains a real-board action.

Module directory: `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/en7581_fp/`
Windows mirror: `E:/project/ipq_router/XG-040G-MD/fwdfast/fwdfast_kmod/en7581_fp/`
Design: `../airoha_binding/DESIGN_EN7581_BACKEND.md` sections 7.2, 9.1, 11
and `NOTES_EN7581_FOUNDATION.md` section 11.11.

---

## 1. Files and line counts

| File | LOC | Purpose |
|---|---:|---|
| `en7581_gsw.h` | 267 | WP-private interface: trap registers the frozen header omits, chip IDs, stat-block/link overlays, per-port state, TX-tag latch API, all WP4 prototypes |
| `en7581_gsw.c` | 1746 | GSW register layer, MDIO-IAC C22/C45, both setup halves, PCR/MFC/VTU/ATU/AAC/GMACCR/MIB primitives, TX latch, stats block |
| `en7581_switch_ops.c` | 268 | Strong `en7581_switch_type` (id 51) and the 0x200-byte ops table |
| **total** | **2281** | design estimate was ~1,800 LOC for WP4 |

No file outside `en7581_fp/` was created or modified.  No frozen module, no
alder source, no kernel tree, no build script, no git commit.

---

## 2. Coverage against the design

| Design item | Implementation |
|---|---|
| GSW regmap (32-bit, 0x8000 window, bounded) | `en7581_gsw_reg_read/write`, `gsw_valid_off()` (0..0x7ffc, aligned, inside the ioremap) |
| MDIO C22 internal PHYs | `en7581_gsw_mdio_read/write` over `MT7531_PHY_IAC`, poll ACS_ST -> command -> poll -> data, `fp->mdio_lock`, 20 us/100 ms |
| MDIO C45 (gated MT7531 PLL/EEE only) | `gsw_mdio_c45_read/write`, same IAC engine, `MT7531_MDIO_CL45_{ADDR,READ,WRITE}` |
| Chip identity / `type->check` | `en7581_gsw_identify()` reads `MT7530_CREV` 0x7ffc and `MT7531_CREV` 0x781c; EN7581 = 0x7581, MT7531 family = 0x7531 |
| Chip init (both halves) | `en7581_gsw_init()`: identify -> TRAP poll -> PHY/SW reset -> gated MT7531 PLL/GPIO/EEE -> `en7581_gsw_apply_static()` (DSA common half then ffsw half) |
| GSW reset / static reconfig | `type->reset` -> `en7581_gsw_apply_static()`; WP1 owns the `EN7581_GSW_RST` pulse |
| CPU port special tag + matrix | `en7581_gsw_cpu_port_config()`, both halves |
| Port enable/disable | `en7581_gsw_port_set_enabled()`: PMCR link clear, PCR matrix, PSC SA_DIS, PVID/ACC_FRM, PMCR link replay |
| Link change | `en7581_gsw_port_link_changed()`: active settings block over `switch_phy` (+0x58 link, +0x64 speed, +0x68 duplex, +0xc8/+0xcc pause), PMCR force bits, carrier |
| VLAN (VTU) | `gsw_vlan_cmd()`, `gsw_vlan_update()`, `en7581_gsw_port_add_vlan/del_vlan`, VLAN 0 setup, CPU membership kept until teardown |
| PVID / acceptable frames / filtering | `en7581_gsw_port_set_vlan_opts()` (PPBV1/PVC/PCR/PSC), per-port state in `gsw_ports[]` |
| FDB (ATU) | `gsw_fdb_write/read/cmd`, `en7581_gsw_fdb_set()`, `en7581_gsw_port_flush()` (collect-then-erase walk) |
| STP | `en7581_gsw_set_stp()` -> `SSP_P`, FID_BRIDGED state |
| Ageing | `en7581_gsw_set_aging()` -> `AAC`, same closest (AGE_CNT+1)*(AGE_UNIT+1) search as DSA |
| L2 MTU | `en7581_gsw_set_l2mtu()` -> `GMACCR` + GDM1/GDM4 `REG_GDM_LEN_CFG` |
| MIB statistics | `en7581_gsw_update_stats()` -> each `switch_port+0x318` 0x3f0-byte block, 90-jiffy throttle |
| Fast RX tag pull | `en7581_gsw_rx_fast()`: byte at `fpb`, `fpb_pull(1)`, return `& 0x7` |
| Slow RX port byte | `en7581_gsw_rx()`: `skb->cb[0]` |
| Slow TX | `en7581_gsw_port_xmit()`: `skb_copy_bits` into an `skb_bin` buffer at +0x40, latch port/tpid, `en7581_tx_fast()` |
| Fast TX latch | `en7581_gsw_port_xmit_fast()`: `{port,tpid}` per-CPU; API `en7581_gsw_tx_tag_value/port/tpid()` for WP3 |
| Port info | `en7581_gsw_port_info()`: copper/no-SFP marker at `reserved2+4 = 0` |
| Matrix / isolation | `en7581_gsw_port_set_switched()`: PCR matrix = CPU + set[0] user bits, MFC BUM FFP = same set |
| Port options | `en7581_gsw_port_set_opts()`: opts bit0 learning, bits 2/3/4 unicast/multicast/broadcast flood |

---

## 3. Ops slot map (design section 7.2)

The strong instance lives in `en7581_switch_ops.c`; `.rela.data` proves every
filled slot.  Offsets are from the instance base; NULL slots have no
relocation and stay zero.

| Offset | Member | Value |
|---|---|---|
| +0x10 | id | 51 |
| +0x14 | tx_reserve | 1 |
| +0x18 | overhead | 0 |
| +0x1c | flags | 1 (`supports_gmii`) |
| +0x20 | max_l2mtu | 9198 |
| +0x24 | fdb_size | 0 (no core FDB hash; ATU is in the chip) |
| +0x28 | bond_count | 0 |
| +0x2c | vlan_bitmap_size | 0 |
| +0x30 | flags2 | 0 |
| +0x38 | queue_map | `en7581_queue_map` (4 x {0,q} + 0xffff sentinel) |
| +0x40 | phy_ops | `&en7581_switch_type.phy_ops_store` |
| +0x48 | set_bandwidth | **NULL** |
| +0x50 | set_switched | `en7581_ops_set_switched` |
| +0x58 | set_isolation | **NULL** |
| +0x60 | set_enabled | `en7581_ops_set_enabled` |
| +0x68 | set_mac_address | **NULL** |
| +0x70 | port_xmit | `en7581_ops_port_xmit` |
| +0x78 | port_xmit_fast | `en7581_ops_port_xmit_fast` |
| +0x80 | link_changed | `en7581_ops_link_changed` |
| +0x88 | info | `en7581_ops_info` |
| +0x90 | set_stp | `en7581_ops_set_stp` |
| +0x98 | set_bridge | **NULL** (design phase 1; membership via PCR/PVID) |
| +0xa0 | set_aging | `en7581_ops_set_aging` |
| +0xa8 | set_opts | `en7581_ops_set_opts` |
| +0xb0 | port_flush | `en7581_ops_port_flush` |
| +0xb8 | port_add_vlan | `en7581_ops_port_add_vlan` |
| +0xc0 | port_del_vlan | `en7581_ops_port_del_vlan` |
| +0xc8 | port_set_vlan_opts | `en7581_ops_port_set_vlan_opts` |
| +0xd0 | flush_vlan | **NULL** |
| +0xd8 | mdb_set | **NULL** |
| +0xe0 | mdb_update | **NULL** |
| +0xe8 | update_mc_flooding | **NULL** |
| +0xf0 | bond_flush | **NULL** |
| +0xf8 | bond_add | **NULL** |
| +0x100 | bond_set_state | **NULL** |
| +0x108 | fdb_set | `en7581_ops_fdb_set` |
| +0x110 | fdb_get | **NULL** |
| +0x118 | init | `en7581_ops_init` |
| +0x120 | cleanup | `en7581_ops_cleanup` |
| +0x128 | reset | `en7581_ops_reset` |
| +0x130 | check | `en7581_ops_check` |
| +0x138 | stop | `en7581_ops_stop` |
| +0x140 | rx | `en7581_ops_rx` |
| +0x148 | rx_fast | `en7581_ops_rx_fast` |
| +0x150 | set_l2mtu | `en7581_ops_set_l2mtu` |
| +0x158 | set_mirror | **NULL** |
| +0x160 | set_mirror_port | **NULL** |
| +0x168 | read | `en7581_ops_read` |
| +0x170 | write | `en7581_ops_write` |
| +0x178 | update_stats | `en7581_ops_update_stats` |
| +0x180 | dump | **NULL** |
| +0x188 | dump2 | **NULL** |
| +0x190 | self_test | **NULL** |
| +0x198 | ioctl | **NULL** |
| +0x1a0 | reserved_1a0 | **NULL** |
| +0x1a8 | reserved_1a8 | **NULL** |
| +0x1b0 | phy_ops_store.default_ops | `&phy_default_ops` |

`set_bridge` is NULL per design section 7.2 ("NULL in phase 1; bridge
membership is applied through PCR/PVID ops").  The task brief's NULL list
omits it, but the design is explicit; the slot is intentionally zero.

### Relocation proof

`.data` layout of the linked `en7581_fp.ko`:

- `.data+0x2d0` = `en7581_switch_type` (nm: `D`, size 0x200).
- `.data+0xc8` = the WP0 weak skeleton still linked from
  `en7581_wip_stubs.o`; it is dead data (the symbol the registry uses is the
  strong 0x2d0 object).  It disappears when the integration build drops
  `en7581_wip_stubs.o`.
- `.rela.data` entries (absolute `.data` offsets; the instance base is
  0x2d0, so subtract 0x2d0 for the member offset):
  0x308 queue_map, 0x310 phy_ops(+0x1b0), 0x320 set_switched,
  0x330 set_enabled, 0x340 port_xmit, 0x348 port_xmit_fast,
  0x350 link_changed, 0x358 info, 0x360 set_stp, 0x370 set_aging,
  0x378 set_opts, 0x380 port_flush, 0x388 port_add_vlan,
  0x390 port_del_vlan, 0x398 port_set_vlan_opts, 0x3d8 fdb_set,
  0x3e8 init, 0x3f0 cleanup, 0x3f8 reset, 0x400 check, 0x408 stop,
  0x410 rx, 0x418 rx_fast, 0x420 set_l2mtu, 0x438 read, 0x440 write,
  0x448 update_stats, 0x480 phy_default_ops.
  Every other slot has no relocation and is zero.

Reproduce with:

```
readelf -rW en7581_fp.ko | grep -A45 "rela.data"
nm -S en7581_fp.ko | grep en7581_switch_type
```

---

## 4. Two setup halves: provenance and order

### 4.1 What actually ran on this board

The design and the foundation note describe the first half as
`mt7531_setup()` (TRAP poll, CREV == 0x7531, `SYS_CTRL` SW/REG reset,
GPIO/PLL, EEE).  The in-tree 6.18.60 table does **not** use it for this SoC:

```
drivers/net/dsa/mt7530.c: mt753x_table[ID_EN7581].sw_setup = mt7988_setup;
```

The same is true in the ffsw-era backup tree
(`/tmp/ffsw_survey/drivers/net/dsa/mt7530.c`, line 3467).  On PONWRT's
EN7581 the DSA driver therefore ran `mt7988_setup()` (reset + PHY reset +
`mt7531_setup_common()`), and only then did ffsw's `mt7530_ffsw_setup()`
run.  WP4 reproduces that real order and additionally implements the
MT7531-only steps, gated on the CREV name actually reporting 0x7531.  On
the target (EN7581) they are dormant; executing them would write
`MT7531_GPIO_MODE1` at 0x7c10, which the frozen header documents as
`CPORT_SPTAG_CFG` on EN7581, and would corrupt the CPU-port special-tag
path.

### 4.2 Half 1 - in-tree DSA (EN7581 path)

1. WP1 `en7581_gsw_reset()` already pulsed `EN7581_GSW_RST` (5 ms low,
   10 ms settle) before `en7581_gsw_init()`; the DSA `reset_control` pulse
   (20-50 us) is therefore not repeated.
2. `en7581_gsw_identify()`: CREV at 0x7ffc and 0x781c.
3. `MT753X_TRAP` non-zero poll (20 us x 100 ms).  Best effort: a timeout
   logs and continues because `mt7988_setup()` does not consult TRAP.
4. `MT7530_SYS_CTRL = SYS_CTRL_PHY_RST` (`mt7988_setup`), 1-2 ms settle.
5. `mt7531_setup_common()` equivalent (`gsw_dsa_common_half()`):
   - `mt753x_trap_frames()`: BPC/RGAC1/RGAC2 BPDU/PAE to CPU, EG tag
     disabled;
   - MIB reset (`MIB_CCR = CCR_MIB_FLUSH`, then `CCR_MIB_ACTIVATE`);
   - clear BC/UNM/UNU FFP;
   - per port 0..6: PMCR
     `PMCR_LINK_SETTINGS_MASK | MT7530_FORCE_MODE` (the EN7581 table uses
     the MT7530 force bit, not the MT7531 bits 31..25), PCR matrix clear,
     PSC `SA_DIS`, `MT7531_DBG_CNT = MT7531_DIS_CLR`;
   - CPU port 6: PVC `PORT_SPEC_TAG`, MFC BC/UNM/UNU(bit 6),
     `MT7531_CFC = MT7531_CPU_PMAP(BIT(6))`, PCR matrix = user pmap
     (ports 2/3/4), PCR fallback mode;
   - other ports: PCR matrix clear, PPBV1 = 0;
   - every port: PVC egress tag "consistent";
   - `AGC = LOCAL_EN`;
   - EN7581: `CPORT_SPTAG_CFG = CPORT_SW2FE_STAG_EN | CPORT_FE2SW_STAG_EN`;
   - FDB flush; VLAN 0 entry (IVL_MAC | EG_CON | all members | bridged |
     valid).
6. Gated MT7531-only extras (never on EN7581): force-link-down all PMCR,
   `SYS_CTRL = SW_RST | REG_RST`, `TOP_SIG_SR` PAD_DUAL_SGMII_EN branch
   (`GPIO_MODE1` MDC/MDIO mux` or full COREPLL programming), `GPIO_MODE0`
   interrupt mux, C45 `CORE_PLL_GROUP4` tweak at the control PHY, EEE
   advertisement off for 5 internal PHYs.

### 4.3 Half 2 - ffsw `mt7530_ffsw_setup()`

`gsw_ffsw_half()` reproduces the register sequence from
`/tmp/ffsw_survey/drivers/net/dsa/mt7530-ffsw.c` (identical to the
real-hardware Phase-3 copy `ros-compat/switch/mt7530-ffsw.c`):

- trap frames, MIB reset, clear MFC floods;
- per port 0..6: PMCR force mode, PCR matrix clear, PSC `SA_DIS`,
  `DBG_CNT = DIS_CLR`;
- CPU port 6: PVC `PORT_SPEC_TAG`, MFC floods to bit 6, CFC CPU_PMAP
  bit 6, PCR matrix = user pmap, PCR fallback, PMCR force
  `RX_EN|TX_EN|FORCE_LNK|SPEED_1000|FDX|TX_FC|RX_FC` (the fixed 10G CPU
  link, exactly the ffsw value);
- user ports 2/3/4: PCR matrix = `BIT(6)` (standalone until a membership
  event), PPBV1 = 0;
- other ports: matrix clear, PPBV1 = 0;
- every port: PVC egress tag "consistent";
- `AGC = LOCAL_EN`; `CPORT_SPTAG_CFG` both-stag enable; FDB flush;
  VLAN 0.

Not ported from ffsw (by design): its IRQ setup, MDIO bus registration,
stats delayed work and `ffsw_vtu` kthread.  Those belong to WP2/WP5 or are
superseded by the frozen framework.  The ffsw VLAN/PVID refcount tricks
are represented by the simpler "CPU membership stays until teardown"
rule, matching ffsw's final Phase-3 behaviour.

---

## 5. Register-level decisions

### 5.1 MDIO

`en7581_gsw_mdio_read/write` ignore the net_device argument, use
`fp->sw.base + MT7531_PHY_IAC`, and serialise on `fp->mdio_lock` with
`readl_poll_timeout_atomic` (udelay).  Sequence: wait ACS_ST clear, write
`CL22_{READ,WRITE} | PHY_ADDR | REG_ADDR | data | ACS_ST`, wait, read the
low 16 bits.  Timeout returns 0xffff for reads and logs once.  C45 uses
the address/read/write phases of the same register and is used only by the
gated MT7531 PLL/EEE path.

### 5.2 Statistics block

`switch_port+0x318` is the 0x3f0-byte vendor block; `switch.h` names only
its first 16 bytes `queue_bitmap`.  The core uses the first two u64 words
as a 124-bit name-validity bitmap and `value[i]` (= block[2+i]) as stat i;
`switch_port_get_ethtool_stats()` pre-fills value[61..64] with the four
fast-path counters and marks bits 61..64 valid.  WP4 therefore ORs bits,
never clears them, and fills:

- 0,1,2,3,4,5,6,7..12,14 (RX counters), 16 rx byte (64-bit),
  17,18,19,21..26 (TX counters), 29 tx byte (value only, no valid bit),
  30..33,35,36 (collisions), 50 rx jabber, 51 rx drop, 55 tx drop,
  57 tx fcs err;
- 44 = rx uni+multi+broadcast; 52 = tx uni+multi+broadcast, with their
  validity bits set so the frozen `switch_port_get_stats64()` direct
  branches publish sane rtnl counters;
- 16 is also re-read as a 64-bit RX byte counter and its validity bit is
  set, enabling the `rx_bytes` direct branch.

The frozen core treats flags bit 29 as the tx-dropped indicator but reads
the value at stat index 29, which the vendor name table labels "tx byte".
WP4 deliberately leaves bit 29 invalid and fills value[29] for diagnostics
only, so a byte count can never be published as drops.  tx drop is exposed
under its real name (index 55) but `switch_port_get_stats64()` does not
read it; tx_dropped stays 0 at the rtnl layer until the frozen core is
ever revised (not permitted).

Refresh is throttled to 90 jiffies (vendor interval).

### 5.3 VLAN / ATU / ageing / MTU

- VTU add reads the entry, ORs the port bit, sets IVL_MAC/VTAG_EN/bridged
  FID/valid, writes VAWD1/VAWD2 and issues `VTCR_WR_VID`; the CPU port is
  added with the same tagged/untagged egress attribute (ffsw m18u) and is
  never removed on a user-port delete.  PVID is programmed into PPBV1 only
  while the port is VLAN-filtering, matching ffsw.
- Port flush walks START/NEXT, collects matching entries, then rewrites
  each entry with the port bit cleared (erase when the mask becomes 0);
  a table-wide FLUSH is the fallback if the 24 KB scratch allocation
  fails.  This is an ioctl-only path in the frozen core.
- ATU writes use `STATIC_ENT`, aging 0xff; `fdb_set` programs a direct
  port event (flags bit 0) as a static entry.  The frozen core does not
  pass the add/delete event type, so deletes are not distinguishable;
  port flush and the global flush clean up.
- Ageing uses the DSA closest-pair search for
  `(AGE_CNT+1)*(AGE_UNIT+1)` seconds.
- L2 MTU programs `GMACCR` with `l2mtu + ETH_HLEN + 4-byte MTK tag +
  FCS`, then `REG_GDM_LEN_CFG` for GDM1 and GDM4 (frame limit is on-wire
  length).

### 5.4 Tag latch for WP3

`DEFINE_PER_CPU(struct en7581_tx_tag, en7581_gsw_tx_tag)` plus:

```c
void en7581_gsw_latch_tx_tag(u8 port, u8 tpid);
u32  en7581_gsw_tx_tag_value(void);  /* (tpid<<8)|(1<<port) */
u8   en7581_gsw_tx_tag_port(void);
u8   en7581_gsw_tx_tag_tpid(void);
```

`tpid` is 0 untagged, 1 for 0x8100, 2 for 0x88a8, selected from the
EtherType at frame offset 12.  WP3's fast mover should read
`en7581_gsw_tx_tag_value()` when it builds the QDMA TX descriptor
`SP_TAG`, and must not insert any bytes into the frame.

---

## 6. 6.18 substitutions and adaptations

1. **No regmap / no DSA structs.**  All accesses are raw `readl/writel`
   over `fp->sw.base`; DSA's `mt7530_read/write/rmw/set/clear`,
   `mt7530_fdb_*`, `mt7530_vlan_cmd`, `mt7531_ind_*_phy_*` were
   re-expressed locally.
2. **Polling.**  `readx_poll_timeout` became
   `readl_poll_timeout_atomic` because several sequences run under
   `fp->gsw_lock`.
3. **Trap registers.**  The frozen `en7581_gsw_regs.h` omits the
   BPC/RGAC1/RGAC2 block; it is defined in `en7581_gsw.h` under the
   upstream names with `#ifndef MT753X_BPC` guards.
4. **Broken convenience macros.**  The frozen header's
   `MT7531_MDIO_CL22_READ/WRITE` and `MT7531_MDIO_CL45_*` macros expand
   undeclared `MT7531_MDIO_{ADDR,READ,WRITE,ST_*}` names.  WP4 does not
   use them; `en7581_gsw.h` re-derives the five command words from the
   exported field macros and the `EN7581_GSW_MDIO_*` enum.
5. **Port ids.**  Type id 51 is outside the DSA families 4..8/0x16 that
   offset port ids, so `switch_init_of_port()` registers ports by their DT
   `reg` values (2/3/4/6) and `ports_by_id[]` matches the hardware ids.
6. **CPU-centric forwarding.**  User-port PCR matrices point at the CPU
   port only and hardware learning stays disabled (`SA_DIS`) until
   `set_opts`/`port_set_vlan_opts` asks otherwise.  This matches the
   RouterOS fast-path model: every frame is delivered to the CPU and
   packet_hook/bridge2 decides the egress port, which travels in the QDMA
   `SP_TAG`.  BUM FFP defaults to the CPU port; `set_switched` may widen
   it.
7. **Deliberate NULLs** as listed in section 3 (including `set_bridge`).
8. **Weak skeleton.**  The WP0 weak `en7581_switch_type` is still linked
   from `en7581_wip_stubs.o`; the strong 0x2d0 object is the symbol used
   by `register_switch_type()`.  See integration.

---

## 7. Integration instructions

1. **Makefile** (integration wave; WP4 must not edit the foundation file):

   ```
   en7581_fp-y += en7581_gsw.o en7581_switch_ops.o
   ```

   Keep `en7581_wip_stubs.o` until WP2/WP3/WP5 have strong definitions for
   their symbols.  When every weak symbol is replaced, drop that object:
   the weak `en7581_switch_type` copy and the WIP warnings then disappear.
2. **Build command** (same provider arrangement as the foundation):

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
3. **Load order** unchanged: `packet_hook -> switch -> phy_helper ->
   en7581_fp` (modinfo `depends: switch,packet_hook,phy_helper`).
4. **WP3 interface:** include `en7581_gsw.h` in `en7581_txrx.c` and use
   `en7581_gsw_tx_tag_value()` for the descriptor `SP_TAG`.  Ownership
   contract for the slow path: `en7581_gsw_port_xmit()` allocates the
   `skb_bin` buffer, copies the frame to `base+0x40`, sets the latch and
   calls `en7581_tx_fast()`; **WP3 must consume (transmit or free) that
   buffer on both success and error**, exactly like the frozen weak stub
   does.  `en7581_gsw_port_xmit()` returns 1 to switch.ko only when
   `en7581_tx_fast()` returns > 0.
5. **WP5 interface:** `type->init` leaves `port->phy.ops =
   &en7581_switch_type.phy_ops_store` (default chain ->
   `phy_default_ops`).  `fp->mdio_phys[]` entries at 10/11/12/15 are
   reachable through the master `mac->mii` callbacks, which the
   foundation wired to `en7581_gsw_mdio_read/write`.  No C45 PHY access
   is exported; only the gated MT7531 bring-up uses C45.
6. **DTS contract:** the switch node keeps only `port@2/3/4` (with `phy`
   phandles and `ros-name`) and `port@6` (`hidden;`); the CPU port is GSW6.
   The ethernet resource node owns the MDIO/pinctrl nodes.
7. **No `flush_vlan`/bond/MDB handlers** are installed; the frozen core
   guards every one of those call sites with a NULL check (or skips the
   feature when `bond_count`/`vlan_bitmap_size` are 0).

---

## 8. Build and validation evidence

Throwaway copy `/tmp/en7581_wp4` (foundation + WP4 objects + stubs),
2026-11-27; build logs `/tmp/en7581_wp4_build4.log` (WP4-only) and
`/tmp/en7581_wp4_combined_final.log` (foundation + WP2 + WP4):

- clean build with `W=1`: **rc=0**; `grep -c "warning:\|error:"` = **0**;
  the only modpost line is the known tree-wide
  `missing MODULE_DESCRIPTION() in en7581_fp.o` artefact
  (`CONFIG_MODULE_STRIPPED=y`; the source carries the description).
- `nm -S`: `D en7581_switch_type` size **0x200** at `.data+0x2d0`;
  all `en7581_gsw_*` entry points are strong `T`; the per-CPU latch is
  `D en7581_gsw_tx_tag` (4 bytes).
- `.rela.data` proves the slot map in section 3 (every filled slot is a
  relocation to its wrapper/function, every deliberate NULL slot has no
  relocation).
- Undefined symbols: 85, all resolved by modpost from the three provider
  `Module.symvers` or the kernel's `vmlinux` exports.  New WP4 imports:
  `skb_bin_alloc_buffer`, `skb_bin_free_buffer` (packet_hook) and
  `phy_default_ops` (phy_helper).
- `modinfo`: GPL, vermagic 6.18.60 SMP mod_unload aarch64, depends
  switch,packet_hook,phy_helper.

The first combined build is foundation + WP4 + all WP2/WP3/WP5 weak stubs.
WP2's `en7581_qdma.c`/`en7581_ring.c` landed while WP4 was finishing, so a
second combined throwaway build (`/tmp/en7581_wp4_wp2`) was also run with
foundation + WP2 + WP4 + stubs: **rc=0, zero warnings**, WP2's
`en7581_qdma_{init,start,stop,cleanup}` are strong `T`, WP3/WP5 still weak
`W`, `en7581_switch_type` strong `D` 0x200, 110 undefined symbols all
resolved by modpost.  Re-run the same command when WP3/WP5 land; expected
unresolved set is empty.

---

## 9. Open questions

1. **CREV value.**  `type->check` accepts both 0x7581 (EN7581, expected)
   and 0x7531 (MT7531 family) so an unexpected-but-family CREV does not
   abort `switch_pre_start()` on the real board.  If the foundation wants
   the strict "0x7581 only" contract, delete the second acceptance branch
   in `en7581_gsw_identify()`.  The raw CREV values are logged at every
   check.
2. **DSA half identity.**  As documented in section 4.1, this 6.18 tree
   routes EN7581 to `mt7988_setup()`, not `mt7531_setup()`.  The MT7531
   PLL/GPIO/EEE steps are implemented but gated; on EN7581 they must stay
   dormant (0x7c10 is CPORT_SPTAG_CFG).
3. **FDB add vs delete.**  The frozen `switch_fdb_event_work()` passes
   only the "direct port" flag, not the netlink event type, so WP4 can
   only program static adds.  Hardware learning is off in the CPU-centric
   model, so stale entries are only a table-capacity concern; port flush
   and the ioctl flush clean them.  If RouterOS needs exact FDB delete
   offload, the frozen layer must expose the event (not permitted).
4. **Ageing units.**  `set_aging` treats the ioctl argument as seconds
   (ffsw's switchdev path received USER_HZ ticks and divided by 100).
   Validate against `/interface ethernet switch` on the board.
5. **Statistics bit 29.**  The frozen `switch_port_get_stats64()` reads
   `st[31]` (stat 29, "tx byte") when flags bit 29 is set.  WP4 leaves it
   invalid to avoid publishing bytes as drops; rtnl `tx_dropped` stays 0.
   The per-port ethtool block still exposes tx drop under index 55.
6. **set_opts mapping.**  The four option bytes are inferred from the
   alder option-byte order and the ffsw bridge_flags semantics
   (bit0 learning, bit2/3/4 unicast/multicast/broadcast flood).
   NETLINK-31 preflight found no userspace caller of the private ioctls,
   so this is low-risk.
7. **PHY ops choice.**  Internal GSW PHYs use the default chain
   (`phy_default_ops`).  If the MDIO scan shows an EN8801S PBUS PHY, a
   per-port DT override to `phy_airoha_ops` would be a WP5 follow-up
   import.
8. **Master ethtool stats.**  `type->update_stats` fills only the
   per-port 0x3f0 blocks; `mac->stat_region`/`stat_values` remain
   untouched.  RouterOS port-level counters are correct; master-level
   ethtool stats show the software fast-path counters only.
9. **Real-board bring-up.**  MDIO scan (10/11/12/15), PCR/VLAN readback,
   link_up PMCR values and the PHY reset at probe are the first hardware
   checks.  QEMU cannot model EN7581.
