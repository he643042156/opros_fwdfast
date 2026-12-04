# Integration TODO — accumulated by the main agent, 2026-11-27
Execute ALL of this in the integration wave, after the implementation agents finish.
Each section cites the authoritative NOTES file; read those for details.

## phy_helper (after P2 lands)
1. FIX P1 BUG (top link-tracking blocker): phy_core.c phy_refresh_settings()
   dispatches the wrong ops slot — vendor (FUN_00102a0c) calls ops+0x30
   (get_settings) BOTH in the early copper path (status bit 39 clear) and at the
   tail; P1 omitted the early path and calls +0x28 (set_settings) at the tail.
   Patch sketch: NOTES_P3.md section 7. Unfixed consequence: no hardware
   link/speed decode on this board's copper ports.
2. Makefile: add phy_airoha.o + phy_qca.o (NOTES_P3.md sec.6) and P2's files per
   NOTES_P2.md when it lands.
3. phy_stubs_wip.c: delete the 6 P3 data stubs + their EXPORT_SYMBOL
   (phy_airoha_ops, phy_en8811_ops, phy_mediatek_ops, phy_qca8081_ops,
   phy_atheros_ops, phy_atheros_led_ops) — modpost hard-fails "exported twice"
   if left in. Same removal for P2's 12 function stubs + 17 link helpers when
   P2 lands.
4. KEEP permanently (user directive: skip Marvell): the 8 Marvell ops-table
   stubs (phy_mv_88e1545/1548/1780/2110_ops, phy_mv_88x3310/3540/3610_ops,
   phy_marvel_ops) — alder imports phy_mv_88x3540_ops so they must stay
   exported. Rename phy_stubs_wip.c -> phy_marvell_stubs.c with a rationale
   comment.
5. Delete any marvell_mtd* leftover files from the cancelled P5a run (not in
   any Makefile; verify none are wired).
6. Accept P1's documented exits: module exit stops timer/work (vendor no-op);
   vendor BUG()s replaced with error returns (P1/P3 notes).

## alder_eth (after WP5/WP7 land)
7. Merge WP files into the Makefile per NOTES_WP2/WP3/WP4/WP6 (and later 5/7);
   remove the covered alder_wip_stubs.c entries; respect each NOTES_WPn overlap
   section for file-boundary overlaps.
8. Sequence per RECOVERY_PLAN: WP5 after WP4+WP2, WP7 after WP5+WP6.

## kernel .config (build-affecting: LAST, with no concurrent agent builds)
9. C1 CRITICAL: disable in-tree CONFIG_NETFILTER_XT_MATCH_IPRANGE + _LIMIT
   (name collision aborts xt_misc_init at xt_misc.c:940 -> FastTrack dead).
   After rebuild PROVE all 23 xt_misc objects register.
10. C2: CONFIG_NET_CLS_FW=n (in-tree cls_fw collides with the ported one).
11. C3/C4: enable CONFIG_BRIDGE_NETFILTER + EBTABLES(_LEGACY) preserving PONWRT
    patches 675-02/708 (official net writes /proc/sys/net/bridge/bridge-nf-*).
12. Full kernel rebuild + all module rebuilds after the config change.

## DTS
13. Author the XG-040G-MD alder .dts from: NOTES_WP1.md DT spec (9 node types,
    80+ properties, rings 4/4/4/4, IRQ order txcmpl/rxdesc/rxfill/misc, inferred
    SPIs 363-366/331-334/355-358/499, PPE 0x3a000000, EDMA 0x3ab00000,
    MDIO 0x90000, UNIPHY 0x7a00000+0x30000, NSSCC 0x39b00000) + P2 sfp DT
    properties (NOTES_P2.md) + WP3 clock/reset properties (NOTES_WP3.md) +
    WP2 mdio/phy properties (NOTES_WP2.md); compatible "rb,switch-alder-ppe"
    data {0x29,0x29} (already in switch_type.c).
14. Confirm board identity on hardware: get_sgmii_cfg()=0x9140,
    get_polarity_cfg()=2 on XG-040G-MD (NOTES_P3.md); hw-config board name for
    this model TBD on the real device.

## Wiring + acceptance
15. Add phy_helper + alder_eth to build_all.sh + verify.sh; verify 14 modules
    rc=0 overall PASS.
16. Necessary-union exactness (acceptance per user doctrine): alder's 15
    phy_helper + 27 switch_* + 11 packet_hook imports; switch's 20 phy_helper
    imports (see pseudocode/phy_helper/ABI_NOTES.md).
17. Re-check the userspace preflight gaps: NETLINK29 / fp_allowed / 8 sysfs
    (fixed by the packet_hook-ABI agent — verify the addendum in
    pseudocode/alder_eth/INTEGRATION_NOTES_P0_FIX.md); NETLINK 31 classes after
    WP5; optional l2tp compat_ioctl.
18. Update README.md, SHA256SUMS, write the new handoff doc; git commit on
    branch fwdfast-restore-20261126.

## Deferred / not in scope (user doctrine: necessary modules only)
- l2tp compat_ioctl (works via do_vfs_ioctl fallback) — optional.
- /dev/btest + btest.ko — skip.
- Other-board drivers and vendor dead code per
  pseudocode_user/USERSPACE_ABI_PREFLIGHT.md NOT-BOARD-RELEVANT list.
- Silicon-dependent handshakes need real-board validation: EN8801S PBUS phase
  constants (NOTES_P3.md), edma_hw 0x658 region (NOTES_WP6.md), IRQ SPIs
  (NOTES_WP1.md), fast-path NAT semantics (HANDOFF section 7).

## cross-WP symbol reconciliation (added after WP3, 2026-11-27)
19. WP3 references Ghidra-only symbols from other WPs' clusters by name:
    WP2 MHT clock-DB FUN_00109f88/09c50/0a080/0a178 and WP4 XPCS helpers
    FUN_00107b58/7b7c/7bbc/7bf8. At integration, do a FULL-module link of all
    WP files and alias any name drift (each NOTES_WPn lists its descriptive
    renames — e.g. WP3 renamed FUN_00112ff0 etc.; check WP2/WP4/WP6 notes for
    their renames and add aliases or fix call sites).
20. mdio_section_lock/unlock: keep the vendor lock-token first argument
    (WP3 declared locally); reconcile WP1 alder_phy.h's narrower "int bus"
    prototype at integration.

## additions after WP6, 2026-11-27
21. WP1 frozen-struct defect found by WP6: alder_edma_rxfill_ring.entries at
    +0x1a but vendor uses +0x1c. WP6 added accessor
    alder_edma_rxfill_entries() — WP7 must use it; after all WPs land,
    consider fixing the frozen struct itself and dropping the accessor.
22. Full-module link extern expectations (NOTES_WP6.md): WP3 misc_resets +
    ssdk_clock_rate_set_and_enable; WP4 adpt_hppe_ucast_priority_class_set
    (u32,u32,u32) + adpt_hppe_ucast_hash_map_set(u32,u32,u8) +
    ppe_release_sfp; WP7 edma_clean_tx/rx. At integration verify the landed
    WP3/WP4/WP7 signatures match these exactly.
23. DTS clock names: the vendor clock table carries 9 names beyond WP1's
    20-name DTS list — the target DTS must provide all of them
    (union of NOTES_WP1.md sec DT + NOTES_WP3.md sec 3.2 + NOTES_WP6.md).

## additions after WP4, 2026-11-27
24. WP5 naming aliases required by WP4: FUN_00111648 is named
    ppe_apply_port_opts and FUN_0011085c is __ppe_flush_qid in WP4 — if WP5
    names them differently, add aliases at integration. WP4 also exported
    vendor-address aliases FUN_001110e4/FUN_001111c0/FUN_0010f928 for WP5
    compatibility.
25. WP4 proposed frozen-header additions (NOTES_WP4.md sec 7.2): ucast/rfdb
    structs, phy link-state overlay, peer prototypes — review and apply at
    integration (or move into a WP-owned internal header).
26. Move the switch_phy +0x58/+0x64/+0x68/+0xc8/+0xcc field definitions into
    switch/switch.h at integration (currently documented-only, NOTES_WP4.md).
27. ppe_ndo_set_l2mtu (0x110c30) was deferred by WP4 to WP5 per RECOVERY_PLAN
    boundary (INVENTORY disagrees) — ensure WP5 lands it; if not, integrator
    moves it into WP4 files.

## additions after WP2, 2026-11-27
28. DTS GPIO naming (WP2): the 6.18 fwnode lookup REQUIRES plural names
    phy-reset-gpios / switch-reset-gpios (vendor uses singular); also add the
    mdio child nodes (phy@ADDR with "manhattan" and reg) per NOTES_WP2.md to
    the DTS sources list of item 13.
29. phy_default_ops is consumed by alder as nominally switch_phy_ops vs
    phy_helper's struct phy_ops — layout-compatible, harmless with MODVERSIONS
    off (NOTES_WP2.md); integration should still unify the typedef when
    touching those files.
30. AL6011 mdio scan-correction sequence (reg0=0x9823, poll bit15, reg1) is
    blind vendor sequencing — real-board validation item.

## Windows mirror (added 2026-11-27, user directive)
31. At the END of the integration wave, re-sync the Windows mirror
    E:/project/ipq_router/XG-040G-MD/fwdfast/fwdfast_kmod from this tree
    (sources + NOTES + scripts only; exclude *.o *.ko .*.cmd .*.d
    .tmp_versions *.mod *.mod.c modules.order Module.symvers *.tar.gz).
    Tar-pipe command is in the user's memory file fwdfast-kmod-windows-mirror.
    The 2026-11-27 13:1x snapshot is already in place but reflects in-flight
    state (P2/WP5/packet_hook-ABI unfinished) — the final sync must overwrite.

## additions after packet_hook-ABI completion, 2026-11-27
32. When fixing C1 (kernel config) and rebuilding xt_misc: ALSO flip the
    addrlist match broadcast flag to vendor semantics (vendor passes true to
    addrlist_put_in_list; ported xt_misc.c currently passes 0, so dynamic
    addrlist adds are not echoed to NETLINK 29 group 1). See the addendum at
    the end of pseudocode/alder_eth/INTEGRATION_NOTES_P0_FIX.md.
33. Load order on the board: packet_hook must load before net(8) opens
    NETLINK 29 (6.18 returns -EPROTONOSUPPORT otherwise) — same ordering as
    vendor; document in the final handoff insmod sequence.

## additions after WP7, 2026-11-27
34. CRITICAL pre-RX fix (WP7 finding 1): vendor skb_bin pool tolerates freeing
    a pointer at allocation+0x40 (RX frames are handed up with the PPE port
    byte prepended / tag pull) via its pointer-keyed pool + mask rounding;
    the reconstruction's skb_bin_free_buffer is plain kfree -> invalid free on
    the first real RX. Implement the vendor-faithful base-recovery (tracked
    allocations or mask rounding per vendor skb_bin_state semantics) in
    packet_hook/skb_bin.c (+ alder_edma_txrx.c if the convention changes);
    rebuild packet_hook + alder_eth; re-verify 14 modules PASS.
35. Bring-up watch-list (NOTES_WP7 sec risks): switch.ko port-netdev
    pcpu_stat_type NONE workaround (alder_dp_init_port_stats), TX descriptor
    +0x10 encoding (0x20000000 | port<<16), 4th xmit arg isolation latch,
    doorbell/commit timing with the 16-entry cap, parent-phy-port-1 quirk.

## PIVOT 2026-11-27: board SoC is Airoha EN7581 (user-confirmed)
36. alder_eth.ko is now REFERENCE-ONLY (IPQ9574 image recovery, not this
    board's backend): keep it building and in verify as the architecture
    reference; README/handoff must reclassify it. The in-flight assembly
    agent's work is still valid (module links + RX ownership fix is
    SoC-agnostic and REQUIRED).
37. Superseded by pivot: items 13/14/23/28 (the ipq9574-xg-040g-md.dts and
    its TODO-board items). Do NOT apply that DTS. Keep it staged as
    wrong-SoC reference. The EN7581 DTS comes from the new backend design
    (PONWRT upstream likely already carries EN7581/Nokia XG-040G-MD DTs).
38. NEW backend work package: bind PONWRT airoha_eth.c (EN7581, NPU/PPE/SPTAG)
    to switch.ko register_switch_type + packet_hook fp contracts, modeled on
    alder_eth's structure (WP5 switch_type instance, WP7 data-plane netdev +
    RX/TX movers). Prior art: fwdfast_rea/backup_ffsw/ffsw_before_removal_
    20261126.tar.gz (the removed PONWRT substitute did exactly this binding
    for airoha_eth via airoha_ffsw_cpu_dev/airoha_ffsw_rx_cb).
39. phy_helper re-prioritization: Airoha EN8801S/EN8811 ops + SFP framework
    are first-class for this board; QCA8084/QCA81xx/Marvell parts reference.
40. Kernel-config stage C1-C4 unchanged (SoC-agnostic); Stage B drops the
    ipq9574 DTS apply step; confirm airoha_eth/PONWRT EN7581 kernel config
    is already enabled (native PONWRT target).

## FREEZE directive 2026-11-27: generic architecture modules are FROZEN
41. User: "不要动通用架构模块，只移植芯片后端模块". Consequences:
    - DROPPED (would edit generic modules): item 21 frozen-struct fix,
      item 26 switch_phy field move, item 29 typedef unification, item 32
      xt_misc broadcast=1 flip (document the divergence instead; revisit
      only if the user asks).
    - Item 34 RX ownership fix: SOLVED BACKEND-SIDE in the EN7581 backend
      design (backend propagates the exact allocation base through the
      fp_buf/tag so skb_bin_free_buffer always receives the base pointer;
      packet_hook stays as recovered). The in-flight Stage-A agent has been
      told to CANCEL its packet_hook Task B and revert any edits, proving
      packet_hook.ko byte-identical to 1309368/7a606085….
    - phy_helper's item 1 bug fix already LANDED before the directive — keep
      (it is already part of the green 13-module state).
42. EN7581 backend constraints (design survey agent briefed): standalone
    vendor-layer module, alder_eth architecture, upstream airoha_eth.c as
    register-level reference ONLY (no linking/patching/in-tree hooks); binds
    through the EXISTING switch.ko/packet_hook/phy_helper contracts; no
    work-package may edit files outside the backend module dir + its DTS +
    minimal build-script wiring. Kernel .config (C1-C4) and additive
    build_all/verify wiring remain allowed (platform actions, not module
    edits).

## 2026-11-27 kernel-config stage: items 9-12 DONE at build level
C1-C4 applied to ros-kernel/linux-6.18.60 (iprange/limit and NET_CLS_FW
off; BRIDGE_NETFILTER=y; EBTABLES/LEGACY plus the vendor ebt_* set =m).
Kernel rebuild rc=0; build_all/verify 14/14 PASS; module hashes unchanged
(CONFIG_MODVERSIONS=n). Remaining: board-bring-up proofs (xt_misc 23
registrations, ebtables legacy sockopt, cls_fw semantics, FastTrack). See
INTEGRATION_NOTES_P0_FIX.md "2026-11-27 addendum: kernel-config stage (C1-C4)".

## ESCALATION E1 (from WP3 free-site trace, 2026-11-27) — needs user decision
43. E1 frozen-layer defect, BLOCKING for board bring-up: 16 reachable skb_bin
    free call sites in the frozen tree (skb_bin.c:94/99, fastpath.c:180/198/
    252/357, switch_port.c:318, rps.c:299/513/522, vlan.c:215, pppoefp.c:200/
    218, mpls_fp.c:335, dot1x.c:128, romon.c:264) all free the INTERIOR
    fp_buf pointer (base+0x40+N) while the frozen skb_bin_free_buffer is
    plain kfree with mask=0. No backend-side convention can fix it (the GSW
    tag pull alone forces +0x40; fp_buf has no second base field). The vendor
    binary's skb_bin_state.mask (0x7ff) + address rounding exists exactly for
    this. Proposed minimal vendor-faithful restoration in packet_hook/
    skb_bin.c (mask=0x7ff + kfree(addr & ~mask) + alloc alignment 0x800 +
    request clamps) — NOT applied, freeze respected. Backend-owned frees
    (RX drops, TX completion) are already base-exact, so the fix only
    hardens the frozen consumers' paths. Status: awaiting user authorization.
    Status 2026-11-28: DONE, user-authorized. packet_hook/skb_bin.c restored
    the vendor mask semantics (mask=0x7ff, kfree(addr & ~mask), init
    request 0x800, request clamp 0..0xffff). build_all 14/14 rc=0; verify
    14/14 PASS; new packet_hook.ko 1310008 /
    e29489a6929fd96f198d82cbe400c8116dc6a12b97341d7b1f7e9acb172fac58; the
    other 13 modules are byte-identical. See INTEGRATION_NOTES_P0_FIX.md
    "addendum: E1 skb_bin mask restoration (user-authorized)".

## en7581_fp assembly complete — 15-module final state (2026-11-28)

- Item 7 DONE for en7581_fp (not alder_eth): final Makefile object list
  (12 objects) merged from WP2..WP5; `en7581_wip_stubs.c` deleted from the
  Makefile and disk (every weak WIP symbol has a strong owner); the two
  WP2-only weak movers were removed from `en7581_qdma.c`.
- Item 8 DONE for en7581_fp: the WP0 -> WP2 -> WP3/WP4 -> WP5 order was
  already satisfied by the landed files; canonical assembly now builds and
  verifies as one module.
- Integration edits applied: WP5 9.2 dp_init call-site move (before
  switch_init_of) + switch_init_of-failure dp_cleanup inside RTNL; WP3 8.3
  stats wiring in `en7581_ops_update_stats()`; build_all.sh / verify.sh
  wiring with the switch+phy_helper+packet_hook symvers; README table
  update (en7581_fp row, alder_eth reclassified as the IPQ9574 reference
  backend).
- `build_all.sh`: 15/15 rc=0.  `verify.sh`: 15/15 build rc=0,
  **overall: PASS**
  (`work/fwdfast_kmod/verify_en7581_final15_20261128.txt`).
- `en7581_fp.ko`: 1,164,312 bytes, sha256
  `ec12556616b4e6c5161bbe2343ac2eb9bc2c36db43d1a6871960d1789a0b856c`;
  zero W/V en7581 symbols, zero unresolved en7581, no exports, depends
  switch,packet_hook,phy_helper.
- The other 14 modules (packet_hook at the E1 hash plus the other 13) are
  byte-identical to the E1-fix baseline.
- Windows mirror re-synced byte-identically (en7581_fp/ + README.md +
  build_all.sh + verify.sh + INTEGRATION_TODO.md).
- Remaining: handoff-documentation wave (load order, DT contract, board
  bring-up/validation lists).  See the new addendum in
  pseudocode/alder_eth/INTEGRATION_NOTES_P0_FIX.md.
