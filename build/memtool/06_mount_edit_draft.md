# 06  Draft patch scripts to mount the Music (S2/S3) submenus
#     DRAFT ONLY -- NOT APPLIED.  Requires rule S-8 approval before any run.
#     REVISED 2026-12-02: the class-swap plan is withdrawn.  See "why" below.

memtool invocation shape:
    python3 -I memtool.py patch <.mem> 06_music_mount.json \
        --out /ram/console/1073741824.mem --i-have-s8-approval

S-8 conditions this draft satisfies:
  (a) field-level structure analysis -> wp12t_console_mem_structure.md + 01..05
  (b) lossless tool                  -> board2x_tools/memtool.py (verify passes)
  (c) per-field diff + reason        -> memtool patch writes a manifest with
                                        old/new/reason/evidence per field
  (d) original preserved + SHA-256   -> 77810ccc...f7e2 recorded, never edited
  (e) RAM-only deployment            -> --out must point under /ram

## Why the earlier class-swap draft is withdrawn
The first draft rewrote S3 class from 0x40200cec to 0x40201244 on the theory
that tag 56 carried a matcher tag 45 lacked.  File 03 now shows slot +0x4c is
0x88568 in both tags, and the runtime evidence shows the selection is made by
vector ORDER, long before any class method matters.  Re-classing S3 would have
changed nothing: S3 sits at vector slot 23 and can never be reached while S1
occupies slot 21.  The edit would have been a no-op with a real risk of
corrupting S3's descriptor tail.

## What the data actually permits
Two independent, individually sufficient levers, both pure data:

  Lever A (minimal, reversible): reorder the sibling vector so a Music-carrying
      record is first.  One 8-byte swap.  S1 and S2 exchange slots 21 and 22.
      Result: /interface/ethernet/switch resolves to S2 (31 children, of which
      18 are Music-only).
      Downside: the 6 currently working S1 menus (host/port/port-isolation/
      rule/vlan/reset-counters) are lost, because S2 does not carry them.
      This is what the measured cluster shows: S2's own set differs.

  Lever B (additive, preferred): widen S1 child vector to S1's 19 plus the 18
      Music-only children of S3.  S1 stays first, so its working menus survive,
      and the Music menus become reachable in the same record.  S2's 19th
      child, "stats", is deliberately EXCLUDED: it points inside the S2 record
      body (0x4002287c = S2+0x3c) and is not a real record.  See file 04.
      This needs a new vector because the existing one is 0x4c bytes and is
      followed immediately by other data.  There is a verified free run.

## Free space (verified)
  last non-zero byte below vtoff : file 0x1f80b3
  vtoff                          : file 0x200000
  free run                       : file 0x1f80b4 .. 0x200000  = 32588 bytes
  records whose VA falls in it   : none (full walk of 5967 records)
  proposed vector site           : file 0x1f9000 (VA 0x401f9000), 4-aligned,
                                   zero-filled in the original
  new vector size                : 37 entries = 0x94 bytes
  The vtable region 0x200000..0x210000 must stay zero; 0x1f9000 is below it.

## 06b_music_mount.json -- Lever B, the recommended edit
Widens S1 to carry all 18 Music-only pages in addition to its own 19.
The 13 name collisions (debug/edit/export/find/get/port/port-isolation/print/
recursive-print/reset/reset-counters/set/vlan) are NOT duplicated: first-match
would shadow them anyway, and duplicating would only bloat the vector.

{
  "edits": [
    {
      "file_offset": "0x1f9000",
      "record": "/interface/ethernet/switch[S1] new child vector",
      "field": "vector body",
      "value": "<37 u32le VAs: S1's 19 children in their original order, then
                 the 18 Music-only VAs listed below, in S3 order>",
      "reason": "give S1 the Music submenus without disturbing its existing 19",
      "evidence": "mem_evidence/05 (first-match + mark gate), 04 (child sets)"
    },
    {
      "file_offset": "0x0227c0",
      "record": "/interface/ethernet/switch[S1]",
      "field": "+0x10 child vector pointer",
      "value": "0x401f9000",
      "reason": "point S1 at the widened vector",
      "evidence": "mem_evidence/01 (vector field semantics)"
    },
    {
      "file_offset": "0x0227c4",
      "record": "/interface/ethernet/switch[S1]",
      "field": "+0x14 child vector byte length",
      "value": "0x00000094",
      "reason": "37 entries x 4 bytes; loader walks base..base+len by 4",
      "evidence": "mem_evidence/01 (klen is a byte length, verified /4 exact)"
    }
  ]
}

## The 18 Music-only child VAs to append (all class 0x40200cec, tag 45)
  0x40024c30  acl
  0x400247f0  dscp-qos-map
  0x40024768  dscp-to-dscp
  0x40024080  egress-vlan-tag
  0x400242a0  egress-vlan-translation
  0x40024e58  ingress-port-policer
  0x40024190  ingress-vlan-translation
  0x400243b0  mac-based-vlan
  0x40023d40  multicast-fdb
  0x400244c0  one2one-vlan-switching
  0x40024f68  policer-qos-map
  0x40024b20  port-leakage
  0x400245d0  protocol-based-vlan
  0x40023c30  qos-group
  0x40023e50  reserved-fdb
  0x40024900  shaper
  0x40023b20  trunk
  0x40023a10  unicast-fdb

## S1's 19 children, to be copied verbatim into the new vector
  In the original vector order at file 0x3a158:
  0x40093dd4 0x40093e30 0x40019a60 0x40093e58 0x40093e8c 0x400232b8
  0x4002256c 0x4002308c 0x40023118 0x4002322c 0x4003a1a4 0x4003eca4
  0x40019a8c 0x40093ec0 0x40093ee8 0x400233d8 0x4003a220 0x40093f40
  0x40023344

## 06a_leverA_swap.json -- the minimal reversible alternative
Only if lever B fails validation.  Swaps the two vector slots in place; no new
allocation and no length change, so the trailer and every other record are
untouched.

{
  "edits": [
    { "file_offset": "0x030dfc", "field": "ethernet child vector slot 21",
      "value": "0x40022840", "reason": "put S2 (Music) first",
      "evidence": "mem_evidence/05" },
    { "file_offset": "0x030e00", "field": "ethernet child vector slot 22",
      "value": "0x400227b0", "reason": "S1 takes slot 22, now shadowed",
      "evidence": "mem_evidence/05" }
  ]
}

## Do the 18 appended records satisfy the mount test?  YES, all 18
The predicate in file 05 layer 3 is (flags & 0x8000) AND (mark>>16)==0xffff.
Measured on the 18 Music records Lever B appends:

  18 of 18 have flags = 0x20008200 (0x8000 set) and mark = 0xffff<hh>14.

  acl 20008200 ffff5014   dscp-qos-map 20008200 ffff4b14
  dscp-to-dscp 20008200 ffff4b14   egress-vlan-tag 20008200 ffff4414
  egress-vlan-translation 20008200 ffff4614
  ingress-port-policer 20008200 ffff5314
  ingress-vlan-translation 20008200 ffff4514
  mac-based-vlan 20008200 ffff4714   multicast-fdb 20008200 ffff4114
  one2one-vlan-switching 20008200 ffff4814
  policer-qos-map 20008200 ffff5414   port-leakage 20008200 ffff4f14
  protocol-based-vlan 20008200 ffff4914   qos-group 20008200 ffff4c14
  reserved-fdb 20008200 ffff4214   shaper 20008200 ffff4d14
  trunk 20008200 ffff5114   unicast-fdb 20008200 ffff4014

So Lever B needs no other change: appending them to S1's vector is sufficient
for the console layer to treat them as enterable submenus.  Whether the handler
behind mark 0xffff4x14 is REGISTERED is a separate question - see risk 1.

## Simulated effect (memtool in-memory, no file written)
Lever A, measured: /interface/ethernet/switch -> 0x40022840, 31 children,
19 submenus resolvable that S1 lacks, S1's host/rule lost.
Lever B, measured: S1 keeps 19, gains 18 = 37 children; acl/shaper/trunk/
unicast-fdb/qos-group all resolve; host/port/vlan/rule/reset-counters still
resolve.  This is the only plan that adds without removing.

## Risks
1. The 18 Music records carry marks 0xffff4014..0xffff5414 (handlers
   0x40..0x54).  Net registers handlers 0x40..0x54 in FUN_00084c80 - but that
   function is only called when the Ops object is a MusicSwitchOps (net
   0x927ec).  On variant 39 the backend is MediatekSwitchOps, so those handlers
   are NOT registered.  Whether an unbound handler yields "menu exists but no
   data", an empty submenu, or "bad command name" is NOT yet measured - this is
   the central unknown of the whole plan.  Either way, the observable win is
   that the menus appear; the data plane stays Mediatek.
2. Lever B moves S1 child vector out of the descriptor blob.  DISCHARGED: a
   whole-file scan for the literal 0x4003a158 finds exactly ONE reference, at
   file 0x227c0 - the S1 +0x10 field that this plan rewrites.  No other record,
   descriptor or table points at the old vector.  The proposed new site
   0x401f9000 has zero references in the original file.
3. The free run 0x1f80b4..0x1f9000 is used only by this plan.  If a later edit
   needs it, the two allocations collide silently.  memtool should refuse
   overlapping patches; verify before composing.
4. Trailer untouched -> vtoff/vtsize checks still pass.  The vtable region
   stays zero -> synthesis unaffected.
5. Do not run this on the board.  Per S-5 the first execution must be the
   QEMU/chroot probe in file 07, ram-only.

## Order of work
  1. QEMU probe: apply 06b to a copy under /ram, boot parser, enter
     /interface/ethernet/switch, confirm 37 children and that host still works.
  2. If 06b destabilises parser, fall back to 06a and re-measure.
  3. Only after a clean probe, consider a board trial with explicit approval.
