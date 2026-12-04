# NOTES_WP7 — real-board bring-up and acceptance (fp-p0) — BLOCKED by console-link fault

Date: 2026-11-28 (server ax3lab, `free@192.168.50.112`)
Scope: WP7 of the real-device merge (MERGE_DESIGN.md §7). Power-cycle the real
XG-040G-MD and boot `/srv/tftp/xg-md/xg-md-fwdfast-p0.itb` via the lab
relay/serial infrastructure, capture serial evidence, run the acceptance
checklist.

**Verdict: acceptance NOT achieved. The board itself is alive and repeatedly
boots U-Boot 2025.01 to the `AN758X>` prompt, but the CH347 USB console link is
in a self-sustaining echo/backspace feedback state: host->board bytes are
corrupted and U-Boot's own output is fed back into its line editor. Commands
execute only sporadically, the WP6 boot script could not be delivered
reliably, and no FIT TFTP request ever reached the lab TFTP server. This needs
physical intervention on the console adapter/cable (or host-root USB
reconditioning) before WP7 acceptance can be completed. The board's flash and
official RouterOS content were never written (R2/R1 honoured).**

## 0. TL;DR

1. **Board is alive.** Multiple 30-second power cycles produced clean U-Boot
   banner/DRAM init and `AN758X>` prompts (`U-Boot 2025.01`, `Hit any key to
   stop autoboot: 3 ... 0`, `AN758X>`), including the final state capture
   `xg-md-fp-p0-finalstate.log`.
2. **Console link is broken.** Captures are dominated by 0x08 (BS) bytes and
   amplified repetitions of our own command text (e.g. 300-900 `loadx`
   substrings from tens of sends). U-Boot's autoboot countdown backspaces are
   evidently fed back into its own RX/line editor (echo loop through the
   console path), erasing/garbling command lines. Short commands (`echo`,
   `printenv`) occasionally execute readably; long commands (`setenv ...`,
   `source 81800000`) almost never do.
3. **No image boot.** No `Bytes transferred` for the FIT, no `Loading kernel
   from FIT`, no `Linux version 6.18.60`, no `compat: insmod`, no PON/en7581_fp
   probe lines. The TFTP server's ITB/DTB atimes (deliberately set to 2020 for
   detection) never changed: **the board never issued a TFTP request for the
   FIT or DTB**.
4. **Attempted recovery:** DTR/RTS assertion, raw termios, quiet-window
   synchronisation, delayed-CR command delivery, semicolon-wrapped commands,
   U-Boot script images, XMODEM (`loadx`) with CRC/checksum, chained
   `loadx;source`, USBDEVFS_RESET, full `authorized 0/1` re-enumeration via a
   temporary LXD sysfs bind mount, and 30 s power cycles. None restored
   reliable bidirectional console.
5. **Iteration budget:** attempt 1 (WP6 `pon_powerboot_fp.py`) and the
   subsequent fully-instrumented boot attempts 2-3 exhausted the 3-attempt
   budget without reaching the FIT TFTP. Stopped per the task rule and
   reported with full evidence.
6. **No credentials were available** (`$ROS_USER`/`$ROS_PASSWORD` unset in both
   the agent environment and the server session), so REST/CLI acceptance was
   credential-gated in any case. Exact commands for the user are in §8.
7. **Environment restored:** temporary LXD devices removed; `xgser` device
   config back to the original four entries. Originals and WP6 inputs
   byte-identical (hashes in §7).

## 1. Boot attempt table

All times UTC, server ax3lab.

| # | When | Action | Result |
|---|---|---|---|
| 1 | 08:16-08:26 | Stopped old console holder PID 220; launched WP6 `pon_powerboot_fp.py` exactly (PON_CONSOLE=/dev/ttyACM1, PON_POWER_OFF=15, PON_ITB/PON_DTB as WP6). 15 s off -> on. | U-Boot prompt caught (`PROMPT True`), but the five `setenv` lines and `tftpboot` were corrupted on the wire; U-Boot printed `Unknown command` / `syntax error`; console entered a self-sustaining echo/backspace storm. No `Bytes transferred`, no boot. Attempt abandoned; reader killed. |
| 2 | 08:30-10:20 | Diagnosis + recovery attempts (not a clean boot): USBDEVFS_RESET; full `authorized 0/1` re-enumeration (temporary LXD `usbsys22` bind of `/sys/bus/usb/devices/2-2`); 30 s power cycles; U-Boot script-image experiments; XMODEM `loadx` retries; chained `loadx;source 81800000`. | Board revived only after a **30 s** power-off (6 s/20 s cycles did not revive it after the re-enumeration). U-Boot banner/prompt captured. Interactive `echo WP7Z` and `printenv loadaddr` occasionally executed readably (`loadaddr=0x81800000`). XMODEM reported ACK/EOT but the script image text subsequently appeared as console input (`tftpboot...`/`bootm` strings, Unknown command), proving false ACKs from line noise and a non-functional receiver path. No TFTP request reached the server. |
| 3 | 10:20-10:27 | Final 30 s power cycle with 2-block boot script attempt, then final clean power cycle. | No FIT TFTP, no kernel boot, no network bring-up (`192.168.50.136` unreachable, ARP FAILED/INCOMPLETE). Board left **powered ON, at the U-Boot `AN758X>` prompt**; no console reader running. |

## 2. Serial evidence highlights

Key captures (all under `/home/free/real/`, full list and hashes in §7):

- `xg-md-fp-p0-finalstate.log` — final 30 s power cycle at the end of the
  session. Contains one `U-Boot 2025.01` banner and two `AN758X` prompts in
  240,435 bytes; the remainder is the echo/backspace noise.
- `xg-md-fp-p0-console.attempt3boot.log` — attempt-3 boot: `U-Boot 2025.01`
  (corrupted but present), DRAM init, `Hit any key to stop autoboot`,
  `AN758X>`.
- `xg-md-fp-p0-console.attempt2a.log` / `.attempt2b.log` — attempt-1/2
  console evidence: `Unknown command`, `syntax error`, repeated `env
  serverip ...`, 0x08-dominated noise.
- `xg-md-fp-p0-console.echo-tests.log`, `.pre-v2.log`, `xg-md-fp-p0-console.log`
  — XMODEM/script experiments.

Representative fragments (printable rendering, `.` = non-printable):

```
Hit any key to stop autoboot:  3 ... 0..AN758X> ...........
```

```
;printenv loadaddr;..Unknown command '..>.....' - try 'help'..loadaddr=0x81800000..AN758X>
```

```
;echo WP7Z;..Unknown command '(...' - try 'help'..WP7Z..AN758X>
```

```
## Ready for binary (xmodem) download to 0x81800000 at 115200 bps...C...
```
(the only readable Ready message observed; confirms `loadx` can run and the
default load address is 0x81800000)

```
...pcoot 0x88000000 xg-md/xg-md-fwdfast-p0.itb..Unknown command 'HHZ.@' ...
```
(script-image text leaking into the console: the XMODEM receiver was not
consuming the transfer)

```
## Executing script at ... (corrupted)   [appeared 2-9 times depending on run]
```
U-Boot accepted some uImage header at the sourced address, but the script's
output/TFTP never materialised.

No occurrence of: `Bytes transferred` (FIT), `Loading kernel from FIT`,
`Working FDT`, `Linux version 6.18.60`, `compat: insmod`, `packet_hook`,
`en7581_fp`, `waiting-for-link-up`. No TFTP request in the server's view: the
ITB/DTB atimes, set to 2020-01-01 before the attempts, remained unchanged.

## 3. Acceptance checklist

Expected values per the wave notes. Status codes: PASS / FAIL / BLOCKED (not
reachable) / NOT TESTED.

| # | Item | Status | Evidence |
|---:|---|---|---|
| 1 | U-Boot TFTP completes, `bootm 0x88000000`, FIT loads kernel+fdt+ramdisk, `Working FDT set to 8f000000` | **FAIL/BLOCKED** | No `Bytes transferred`; TFTP server ITB atime unchanged (2020). U-Boot banner/prompt only. |
| 2 | Kernel boots, `Linux 6.18.60` banner, no panic, initrd mounts, `/init` starts | **NOT TESTED** | Not reached (no FIT TFTP). |
| 3 | roscompat + all 11 `compat: insmod` lines; xt_misc without -EEXIST (C1 runtime proof) | **NOT TESTED** | Not reached. |
| 4 | `en7581_fp` probe lines (GSW init, QDMA rings, eth0/eth1, switch0 + eth2-4, eth5/pon1 carrier-off), no `NPU fw version` | **NOT TESTED** | Not reached. |
| 5 | RouterOS userspace; PON state `waiting-for-link-up`; no EN8811H hang | **NOT TESTED** | Not reached. |
| 6 | `ros.ip 192.168.50.136` configured; ping from server | **FAIL** | `ping 192.168.50.136`: 100% loss; `ip neigh`: FAILED/INCOMPLETE; no board ARP with the current U-Boot MAC. |
| 7 | REST `/rest/interface/ethernet`, `/rest/interface/ethernet/pon`; ssh CLI; PON serial 57D4B6F7 waiting-for-link-up | **BLOCKED** | No boot; additionally `$ROS_USER`/`$ROS_PASSWORD` not present in agent or server environment (R10). Exact commands in §8. |
| 8 | Write-sect discipline: 0 since reboot; no flash writes | **BLOCKED (not accessible); discipline honoured** | No RouterOS access. WP7 never sent `saveenv`; all `setenv` are RAM-only; U-Boot banner consistently shows `*** Warning - bad CRC, using default environment`; no flash tool was used. Board flash untouched. |

## 4. Console fault — diagnosis summary

- **Symptom class:** U-Boot's console often appears to work for very short
  commands (`echo`, `printenv`) and becomes unusable for anything longer; the
  input line is polluted by echoed backspaces (0x08) and amplified copies of
  our text. Byte histograms are dominated by 0x08, matching U-Boot's autoboot
  countdown erasures (`3\b \b2...`) being looped back into its own line
  editor through the console path.
- **Direction:** the board's TX is readable (banner, prompt, `printenv`
  output). The host->board/console-editor direction is unreliable to the point
  that long command lines are almost never executed.
- **USB level:** CH347 `1a86:55db` (bus 2 port 2, `2-2:1.0`/`1:1` cdc_acm,
  `1:2` vendor). `USBDEVFS_RESET` succeeded; full `authorized 0/1`
  re-enumeration succeeded (cdc_acm re-registered as `ttyACM1`), but the echo
  behaviour persisted. After the full re-enumeration the console went silent
  until a **30 s** power-off cycle; short cycles (6 s/20 s) did not revive it.
- **XMODEM:** `loadx` can enter XMODEM mode (Ready message captured once), but
  with the echo noise our ACK/EOT detection is spoofed; script text then
  appears as console input. No XMODEM transfer can be trusted on this link.
- **Ruled out:** board UART internal loopback (U-Boot TX is received on the
  host); a simple adapter TX-RX short (with the board off, host writes were not
  echoed back as data); competing tty holders (no process/fd held the port
  during captures); ModemManager probing (no such log entries; `mmcli -L`: no
  modems).
- **Most likely:** CH347 UART/adapter firmware or the console wiring is in a
  marginal/echoing state (the CH347 supports RS485/TNOW modes; generic
  cdc_acm does not configure them; a full re-enumeration does not fix it).
  Physical reseat/replacement or a vendor-mode reconfiguration by the host
  owner is required.

## 5. Fixes made to OUR artifacts

No project-A or WP6 artifact was modified. Originals verified unchanged
(§7). WP7 created:

| Artifact | Path | Size (B) | sha256 |
|---|---|---:|---|
| Serial helper (raw termios/XMODEM aid) | `/home/free/real/xg-md-fp-p0-serial.py` | 3,488 | `46509224d3330a8f310117fb36bd8f5e8602e2e64c74e641fffefe102d3bcb9c` |
| Retry/setenv wrapper (v1) | `/home/free/real/xg-md-fp-p0-bootctl.py` | - | `2e35bb37cd49be78b66bd08e21cf0fab3bba69012a22a8e5f94b83821018c012` |
| `loadx` + XMODEM + source wrapper | `/home/free/real/xg-md-fp-p0-loadxctl.py` | - | `d7e5314b72c607087390e177262cfd1435ac270479d8cf681a0950dabc1018cc` |
| Strict chain wrapper (`Ready`-gated) | `/home/free/real/xg-md-fp-p0-strictchain.py` | - | `d7a38901c68f5f71ddaef54d397c1a23b1855b580057aec49478b6cd39b36206` |
| Chain boot wrapper | `/home/free/real/xg-md-fp-p0-bootchain.py` | - | `3ff81c13f5974fd1399cfe2916bf1320b39131bfab29bb73b7823c40cf09b2b1` |
| Chained loadx+source probe | `/home/free/real/xg-md-fp-p0-chain.py` | - | see staging copy |
| U-Boot script image v1 (big bootargs) | `/srv/tftp/xg-md/wp7-fp-p0.scr.v1.uimg` | 1,093 | `682cc09fbdd9efa45f78ed6f464d7a61d96abc974ea942f365f8c00e45d36516` |
| U-Boot script image v2 (simplified, 360 B) | `/srv/tftp/xg-md/wp7-fp-p0.scr.v2.uimg` | 360 | `7ee41a92b44c77ec4a6d200a7e71bc0d25dc44264da110e7eedb38963138a25c` |
| U-Boot script image v3 (2-block, 237 B) | `/srv/tftp/xg-md/wp7-fp-p0.scr.uimg` | 237 | `bc7c84ded102a705f7a07fa90ca0c7166e33ff4cfd2ab9aef31ab5e87cec4454` |
| v3 script text | `/srv/tftp/xg-md/wp7-fp-p0.scr.txt` | 165 | `e8eeb05be61bf3ad6c3496e96a79cd5f60a191d14f2349732011a847411fcbe4` |

v3 script text (141 bytes of commands + newlines; 237-byte uImage; the FIT's
embedded DTB is used, so the separate DTB TFTP of WP6's flow is omitted; the
U-Boot `bootargs` env is deleted so `bootm` uses the FIT DTB's `/chosen/
bootargs`, the WP6-verified 599-byte merged string):

```
setenv serverip 192.168.50.112
setenv ipaddr 192.168.50.135
setenv netmask 255.255.255.0
setenv bootargs
tftp 0x88000000 xg-md/xg-md-fwdfast-p0.itb
bootm 0x88000000
```

(The chain protocol `loadx;source 81800000` was validated as a delivery
mechanism only with the 2-block echo script; the boot script could not be
delivered reliably before the console fault defeated the attempts.)

## 6. Board final state

- Powered **ON**, at the U-Boot `AN758X>` prompt (final 30 s power cycle at
  ~10:27 UTC, captured in `xg-md-fp-p0-finalstate.log`).
- No RouterOS, no WP7 image running; `192.168.50.136` unreachable (ARP
  FAILED/INCOMPLETE). No console reader process left running.
- No flash writes, no `saveenv`, no change to official RouterOS content.

## 7. Integrity verification (originals untouched)

| File | sha256 |
|---|---|
| `/srv/tftp/xg-md/xg-md-fwdfast-p0.itb` (WP6) | `cac45c087b2134c87e08a711691e4a551a170cfc4d1878dbf5f477b294cf9937` |
| `/srv/tftp/xg-md/xg-md-fp-p0.dtb` (WP6) | `5945c2a18ae269b94ea85e90bd679a8d8be9c4e2912d6927d95a4a38b5ba6307` |
| `/srv/tftp/xg-md/Image-fp-p0.gz` (WP6) | `d7fd983d2ac404fe3839579fbdce0874276e0cd903c0acbb73ef3384505b6cc5` |
| `/home/free/real/pon_powerboot.py` (project A original) | `3f5b2394f8a61b1c3ac0fd2263481af8e14d83ca9119efdd134a3682d5e7f719` |
| `/home/free/real/pon_powerboot_fp.py` (WP6 copy) | `665e5b4d426c179fde713f100cdc9167d9edaae6148daf0f5ee2ec3847904f2c` |
| `/home/free/real/pon_boot.py` | `12a58d4e413a4d5b89ea35fc9d108bad9e30d4409a40a552cd8e7ddb72b5ffd6` |
| `/srv/tftp/m22.itb` (rollback boot path) | `a7e1c6172689252bac7a760fca24beda87fb88b495367038d2bb0ad8dceea3aa` |

Console logs / evidence (all under `/home/free/real/`):

| File | Size (B) | sha256 |
|---|---:|---|
| `xg-md-fp-p0-finalstate.log` | 240,435 | `288eaa2dbdfa16bffdfec02487c93deb6e45b10c9a00552ef178655627786ed2` |
| `xg-md-fp-p0-console.log` (final strict-chain session) | 1,076,244 | `ded52a6fa04602f119308ac735fab5b344d1b9404a2644157d167897b61e4761` |
| `xg-md-fp-p0-console.attempt2a.log` | 1,215,359 | `6a9e7816f44c332b0dc4714f1d293286be5a014bdb6fd0c52cce01a99defefcf` |
| `xg-md-fp-p0-console.attempt2b.log` | 420,336 | `7dbaa4cbd5de2baa2ba1143b0f1ad10e52e0c2f3e0ce667cddac4e973a051a36` |
| `xg-md-fp-p0-console.attempt2c.log` | 59,702 | `e4c6d5d88627bb71e67e4561c263ab8a9cab80a53fec676370b1f6bf82ae82f2` |
| `xg-md-fp-p0-console.attempt3boot.log` | 270,327 | `1ea72f014f32721025d4a240a912ea7d7535d8cb4d3afaf16928b0d889af8b32` |
| `xg-md-fp-p0-console.echo-tests.log` | 828,101 | `f6dd115c794ef3cd78998c501d51187bb5edd94fac07299702b33141400206da` |
| `xg-md-fp-p0-console.pre-v2.log` | 988,477 | `45ae494ed111bfdcaad3881da762ee9a4c77dc79e40fcf2cc7047f2fb3e45214` |

## 8. What remains for the user (recovery runbook)

1. **Physical check (recommended).** Reseat/replace the CH347 USB console
   adapter (`1a86:55db`, USB path `2-2`) and the console cable/connector.
   Verify with a clean U-Boot capture: banner and `AN758X>` with no 0x08 flood
   and no amplified command echo.
2. **Host-root USB reconditioning (if physical access is not possible).**
   As root on the host (sudo or the lab's docker chroot):
   ```
   echo 0 > /sys/bus/usb/devices/2-2/authorized; sleep 1
   echo 1 > /sys/bus/usb/devices/2-2/authorized
   ```
   Then **power-cycle the board with at least a 30 s off period** (short
   cycles did not revive it after re-enumeration).
3. **Boot the WP6 image with the WP6 script** (unchanged; credentials are not
   involved):
   ```
   lxc exec xgser -- env \
     PON_CONSOLE=/dev/ttyACM1 PON_POWER_OFF=15 \
     PYTHONHOME=/opt/py3/usr \
     PYTHONPATH=/opt/py3/usr/lib/python3/dist-packages \
     PON_ITB=xg-md/xg-md-fwdfast-p0.itb PON_DTB=xg-md/xg-md-fp-p0.dtb \
     /opt/py3/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2 \
     --library-path /opt/py3/lib/x86_64-linux-gnu \
     /opt/py3/usr/bin/python3.12 /home/free/real/pon_powerboot_fp.py
   ```
   Use `PON_POWER_OFF=30` if the board does not revive with 15.
4. **Acceptance checks** (as in §3): serial (FIT load, `Linux 6.18.60`, 11
   `compat: insmod`, `en7581_fp` probe, `waiting-for-link-up`), then REST/CLI
   (credentials via `$ROS_USER`/`$ROS_PASSWORD`, never hardcoded):
   ```
   curl -s -u "$ROS_USER:$ROS_PASSWORD" http://192.168.50.136/rest/interface/ethernet
   curl -s -u "$ROS_USER:$ROS_PASSWORD" http://192.168.50.136/rest/interface/ethernet/pon
   ```
   Expected: eth0/eth1(lan1)/lan2-4 + `pon1`; PON vendor QCOM serial
   57D4B6F7, status `waiting-for-link-up` (no fiber); `write-sect` 0 since
   reboot.
5. Optionally inspect the staged U-Boot-script artefacts in §5; they are an
   alternative delivery mechanism but were **not** validated end-to-end on
   this faulted console. Do not rely on them.

## 9. Open risks / notes

1. **1.89 MiB ITB headroom** (WP6 §10.3) was not exercised; re-check
   `0x8F000000 - (0x88000000 + itb_size)` if the ITB grows.
2. **Console hardware** is the blocking fault; a replacement CH347/cable is
   the most reliable fix. The board UART itself appears healthy.
3. **U-Boot defaults observed:** `loadaddr=0x81800000` (printenv, readable);
   `source` with no argument uses `CONFIG_SYS_LOAD_ADDR` (U-Boot 2025.01
   `cmd/source.c`), which may or may not equal `loadaddr` on this vendor
   build; always pass the address explicitly once the console is healthy.
4. **U-Boot `bootargs` default state** on this board is unverified (readable
   printenv queries failed in the noisy periods). The staged v3 script deletes
   `bootargs` so `bootm` preserves the FIT DTB's WP6-verified `/chosen/
   bootargs` (599 B, `5945c2a1` DTB).
5. **Relay semantics:** `D0 01` = all relays engaged = board power OFF;
   `D0 00` = released = board ON (verified via `C0 01` query, state byte
   `0x10` for channel 1 when off). A **30 s** off dwell was required to revive
   the board after the full USB re-enumeration; 6 s/20 s cycles were not
   enough.
6. **Environment changes made during diagnosis (all restored):**
   - LXD `xgser` temporary devices `usbreset-ch347` (/dev/bus/usb/002/003),
     `console2-ch340` (/dev/ttyUSB1), `usbsys22` (bind of
     `/sys/bus/usb/devices/2-2`) were added and **removed**; `lxc config show
     xgser` is back to the original `console`/`eth0`/`hostreal`/`relay` set.
   - `pypdf` was installed to the host user site for PDF text extraction (no
     service changes).
   - The atime of the ITB and DTB was set to 2020-01-01 (metadata only, for
     TFTP-read detection; content/mtime unchanged).
   - No board flash/RAM-discipline rules were violated; no `saveenv` was ever
     sent.

---

## WP7B — console-health retry after physical CH347 reseat (2026-11-28 12:48-12:53 UTC)

**Verdict: console STILL FAULTY. The health criteria failed; no boot attempt was
made and no further power cycles were spent (task stop rule). Board left powered
ON at the U-Boot `AN758X>` prompt. No flash write, no `saveenv`.**

### 1. Enumeration / mapping checks (Phase 0 step 1)

- After the reseat the CH347 `1a86:55db` (`wch.cn` `USB To UART+SPI+I2C`,
  serial `0123456789`) re-enumerated at **12:45:43** as **`/dev/ttyACM1`**
  (USB path 2-2; `/dev/serial/by-id/usb-wch.cn_USB_To_UART+SPI+I2C_0123456789-if00`
  -> ttyACM1; by-path `pci-0000:02:1b.0-usb-0:2:1.0` -> ttyACM1).
- **No `ttyACM0` exists**, i.e. the warned ACM0/ACM1 swap did not happen.
- LXD `xgser` `console` device is `unix-char path=/dev/ttyACM1`. The container
  node's rdev `a6:1` (166:1) equals the current host CH347 node's rdev, so the
  fixed container path tracks the **current** CH347. **No LXD change was needed
  and none was made** (device set remains `console`/`eth0`/`hostreal`/`relay`).
- Relay `/dev/ttyUSB0` rdev `bc:0` (188:0) matches host; unchanged.
- dmesg (`journalctl -k`; user `free` is in `adm`): at 12:45:38-39 the CH347
  (2-2) and a CH340 (`1a86:7523`, 2-3 -> ttyUSB1) both disconnected and
  re-appeared; the CH347 returned at 12:45:43. No cdc_acm/USB errors (no
  overrun/reset) were logged during or after the health test. The CH340's
  wiring was **not** verified this session.
- No console holder was running (container `ps`/`pgrep` clean) before the test.

### 2. Health power cycle and interactive probe

- New capture `/home/free/real/wp7b-health-p0.log` (2,730 B, sha256
  `d70049ff76d8ea6572c276d756c6447db9bbf48e1de7f294b89abc21190db315`);
  markers `/home/free/real/wp7b-health-p0.out` (213 B, sha256
  `a24abf85dee16d3ee175385ba97941fedf553a8495ec85a1d481b2bac065f08c`).
- One relay cycle `D0 01` -> 30 s off -> `D0 00` (PON_POWER_OFF=30). Board
  booted and `AN758X>` was caught (`PROMPT True`).
- Health criteria: **FAIL**.

Marker output:

```
LOG /home/free/real/wp7b-health-p0.log
CONSOLE /dev/ttyACM1
POWER_CYCLE off=30s
POWER_ON
PROMPT True
SENT probes
CLEAN_PRINTENV False
CLEAN_VERSION False
CLEAN_ECHO True
BS_BYTES_AFTER_PROMPT 766
BADSTR True
DONE
```

Evidence from the log (byte-exact rendering; `<XX>` = non-printable byte,
`<BS>` = 0x08):

```
U-Boot 2025.01 (Oct 01 2025 -<90>s<DA>47:1N<F6>)
CPU:  0Airoha AN7581
DRAM: 0512 MiB
...
Warning: ethernet@1fb50000 ,eth0) using r<D6><AB><8D><AD><81>Reset button status
Hit any key to stop autoboot:  3 <BS><BS><BS> 0
AN758X>  <E0>X<D7><BE>@P@g<F8><DF> <BC>@  $Z<9E> @<BS><BS>... (backspace/echo storm)
```

- Banner itself corrupted (high-bit bytes in the version date, `CPU:`/`DRAM:`
  lines, and the MAC warning) — corruption is now visible in the **board->host**
  direction as well.
- `printenv loadaddr`: **0 occurrences in the log** — the command text was lost;
  it never reached U-Boot.
- `version`: arrived garbled; U-Boot answered `Unknown command '<E1>' - try
  'help'` (and two further garbage-token `Unknown command` lines).
- `echo WP7B_HEALTH_OK`: executed, but preceded by `Unknown command
  '<DA><DF><80><9E>' - try 'help'`.
- Statistics: 769 bytes 0x08 (28.2% of 2,730), 648 bytes >=0x80 (23.7%);
  `AN758X>` seen 4 times; `Bytes transferred` 0.

This is the same fault class as WP7 (echo/backspace feedback plus byte
corruption). Per the task rule, stopped after this single power cycle; the boot
was **not** attempted (0 of 3 boot attempts used).

### 3. Boot attempt table (WP7B)

| # | When (UTC) | Action | Result |
|---|---|---|---|
| 1 | 12:49-12:50 | Health check: relay 30 s off -> on; capture + `printenv loadaddr`, `version`, `echo` | `AN758X>` caught but banner/commands corrupted; echo/BS storm. STOP per rule; boot not attempted. |

### 4. Acceptance checklist (WP7B)

| # | Item | Status | Evidence |
|---:|---|---|---|
| 1 | U-Boot TFTP for both files, FIT loads kernel+fdt+ramdisk, `Working FDT set to 8f000000` | **NOT TESTED** | Boot not attempted (console fault). |
| 2 | `Linux 6.18.60`, no panic, initrd mount, `/init` | **NOT TESTED** | Boot not attempted (console fault). |
| 3 | All 11 `compat: insmod`; xt_misc without -EEXIST (23 registrations) | **NOT TESTED** | Boot not attempted (console fault). |
| 4 | `en7581_fp` probe (GSW/QDMA/eth0-1/switch0+eth2-4/eth5-pon1 carrier-off); no `NPU fw version` | **NOT TESTED** | Boot not attempted (console fault). |
| 5 | RouterOS userspace; PON `waiting-for-link-up`; no EN8811H hang | **NOT TESTED** | Boot not attempted (console fault). |
| 6 | `ping 192.168.50.136` from server | **NOT TESTED** | Board never left U-Boot; no network bring-up. |
| 7 | REST `/rest/interface/ethernet` and `/rest/interface/ethernet/pon`; PON serial 57D4B6F7 | **BLOCKED** | No boot; also `$ROS_USER`/`$ROS_PASSWORD` not available (R10). |
| 8 | Write-sect discipline; no flash writes | **PASS (discipline)** | Only `printenv loadaddr`, `version`, `echo` and CRs were sent; no `setenv`/`saveenv`; no flash tool; one relay power cycle; board flash untouched. |

### 5. Board final state

- Powered **ON**, at the U-Boot `AN758X>` prompt (last output of the health
  capture); console still noisy.
- No reader process left running; the health script exited normally.
- No flash writes, no `saveenv`, no environment change (the probe commands were
  read-only).

### 6. Artifacts and integrity

- New WP7B files (only additions; no original modified):
  - `/home/free/real/wp7b_health.py` (2,687 B, sha256
    `c3c8e0c1e19c328f51cf9dd04ea7c3b445e5bdb0229504012521e74cb433e9f8`)
  - `/home/free/real/wp7b-health-p0.log` (sha256 `d70049ff...`)
  - `/home/free/real/wp7b-health-p0.out` (sha256 `a24abf85...`)
  - copies under `realdevice_merge/staging/wp7b/`.
- WP6/WP7 artifacts re-hashed and unchanged: ITB `cac45c08...`, DTB
  `5945c2a1...`, `pon_powerboot_fp.py` `665e5b4d...`, v3 script image
  `bc7c84de...`.
- No LXD config change; no Project A file modified; no git.

### 7. What remains

- The console chain still needs physical intervention. Both directions now show
  corruption, so the adapter, the cable, and the board-side header/ground
  should all be checked; a replacement USB-UART console adapter is the quickest
  path. (WCH vendor tools could reconfigure the CH347's UART mode from the host,
  but host root access is needed and no sudo password is available to us.)
- Once a clean health check passes (clean banner, `printenv loadaddr` and
  `version` echo cleanly), run WP6's `pon_powerboot_fp.py` exactly as in §6 of
  NOTES_WP6 and execute the P0 acceptance checklist.
- Credential-gated REST/CLI checks remain for the user (`$ROS_USER`/
  `$ROS_PASSWORD`; R10: never guess).

---

## WP7C — real-board retry with CHANGED serial topology (2026-11-28 13:10-14:05 UTC)

**Verdict: console link is HEALTHY; the image now boots U-Boot TFTP -> Linux
6.18.60 #128 -> initrd -> all 11 modules -> en7581_fp probe. The RouterOS
userspace loader starts (config stores load, `creating loader.`, `getHardwareID`)
but then stops: no `scheduling service startup`, no `static(net)`, no console
login prompt, no network. Therefore acceptance items 5-7 are FAIL/BLOCKED.
All 3 boot attempts are now used (stop rule). Board left powered ON at the
U-Boot `AN758X>` prompt. No `saveenv`, no NAND write. The WP6 artifacts remain
byte-preserved in `wp7c/backup/`; the deployed set is the WP7C-fixed set below.**

### 1. Device identification (behavioral; before any power action)

The host is the ax3lab QEMU VM (kernel 6.8.0-151). At VM boot 12:59:36 the xHCI
bus re-enumerated everything; the user's rewiring then showed as: CH347 2-2
unplugged at 13:09:00, CH340 on USB port 2-1 re-enumerated at 13:12:24
(`failed to send control message: -71/-110`, then fresh attach). Both remaining
adapters are CH340 `1a86:7523` with **no USB serial number**, so by-id cannot
distinguish them (only one by-id link exists).

| USB path (by-path) | Kernel node | Identity | Role (verified) | Behavioral evidence |
|---|---|---|---|---|
| `pci-0000:02:1b.0-usb-0:1:1.0-port0` | `/dev/ttyUSB0` | CH340 1a86:7523, no serial | **XG-040G-MD console** | 115200 8N1: clean `U-Boot 2025.01` banner, `version` and `printenv loadaddr` echo cleanly (`loadaddr=0x81800000`), 0 BS / 0 high-bit bytes; 9600 `C0 01` query: **no reply** |
| `pci-0000:02:1b.0-usb-0:3:1.0-port0` | `/dev/ttyUSB1` | CH340 1a86:7523, no serial | **8-channel relay** | 9600 8N1 `C0 01` query -> `C1 00 00 00 00 01 00 ...` on 3/3 tries; state bytes 0x00 = all released = powered; after `D0 01`: `C1 10 ...` = relay 1 engaged = power OFF |
| `pci-0000:02:1b.0-usb-0:2:*` | (none) | CH347 `1a86:55db` wch.cn serial 0123456789 | previously the console; **unplugged 13:09** | `journalctl -k`: disconnect at 13:09:00; no `/dev/ttyACM*` exists |

Cross-check that closed the relay-identity question: during the Phase-1 health
cycle the console produced **0 bytes** for the whole 30 s off window
(`off_window_bytes=0`), then a full DRAM-init/U-Boot rebirth on `D0 00`. A wrong
relay/console guess would not produce that pairing.

The relay protocol was used exactly as handed over: 9600 8N1, `D0 01` = all-on =
power OFF, `D0 00` = all-off = power ON, `C0 01` = read-only state query.
No power-changing frame was sent before the relay answered `C1`.

### 2. LXD `xgser` mapping change

Original config (saved at `/home/free/real/wp7c/backup/wp7c-lxd-orig.yaml`,
sha256 `e0b10f46...`): `console` = `unix-char path=/dev/ttyACM1` (no source),
`relay` = `unix-char path=/dev/ttyUSB0` (no source), plus `eth0`/`hostreal`.
With `/dev/ttyACM1` gone the container would not start:
`Failed to start device "console": The required device path doesn't exist`.

Final mapping (container RUNNING; verified by rdev):

| Device | source (host) | path (container) | rdev check |
|---|---|---|---|
| `console` | `/dev/ttyUSB0` (host console) | `/dev/ttyACM1` | container `ttyACM1` bc:0 == host ttyUSB0 bc:0 |
| `relay` | `/dev/ttyUSB1` (host relay) | `/dev/ttyUSB0` | container `ttyUSB0` bc:1 == host ttyUSB1 bc:1 |

Rationale: `pon_powerboot_fp.py` hardcodes `RELAY = "/dev/ttyUSB0"`, so the
relay must be presented at container `/dev/ttyUSB0`; the console keeps its
historical in-container name `/dev/ttyACM1` and is passed as
`PON_CONSOLE=/dev/ttyACM1`. Both directions were re-probed after the remap.

### 3. Console health (Phase 1) — PASS

- Pre-health probe (container `/dev/ttyACM1`, 115200): 204 B, 0 x 0x08,
  0 high-bit; clean banner; `version` + `printenv loadaddr` clean.
  Log `console-probe-prehealth.log` (f92d474f...; identical to post-remap).
- Health cycle: `D0 01` -> 30 s -> `D0 00`; console captured continuously.
  `off_window_bytes=0`; rebirth banner + DRAM init; prompt caught at t=36.5 s;
  `version` and `printenv loadaddr` clean; 3 x 0x08 (autoboot countdown),
  0 high-bit. Log `wp7c-health-p0.log` (ab920e2b...), marker `.out`
  (cce88d16...). **Verdict: CLEAN; boot phase allowed.**

### 4. Boot attempts (3 of 3 used)

All attempts used the WP6 script flow, `PON_CONSOLE=/dev/ttyACM1`,
`PON_POWER_OFF=30`, `PON_ITB=xg-md/xg-md-fwdfast-p0.itb`,
`PON_DTB=xg-md/xg-md-fp-p0.dtb`; TFTP root `/srv/tftp`; RAM-only `setenv`.

| # | Time (UTC) | Image set | Result / diagnosis |
|---|---|---|---|
| 1 | 13:23-13:27 | WP6 set: kernel #127 (r8192), WP6 initrd/switch/bootargs; ITB `cac45c08` | TFTP both files OK (`Bytes transferred` 115,545,623 and 24,217), FIT kernel+fdt+ramdisk, `Working FDT set to 8f000000`, `Linux version 6.18.60 #127`, `/init` ran. **First module failed:** `percpu: Embedded 20 pages/cpu s43544 r8192 ...`; `packet_hook: Could not allocate 21400 bytes percpu data` -> `finit_module(/ros/packet_hook.ko) failed: Cannot allocate memory`; cascade `switch`/`en7581_fp`/`xt_misc` Unknown symbols. Loader later stopped (no net). Log `wp7c-boot-p0.log` (b170e707...). |
| 2 | 13:42-13:46 | kernel #128 with `PERCPU_MODULE_RESERVE=128 KiB` (patch 996), ITB `30295b83` | `percpu: Embedded 50 pages/cpu ... r131072`; `packet_hook` loads (tunnel fast path, IPv4/IPv6 FastTrack, framework). **`switch.ko` fails:** `Modules: module switch: unsupported RELA relocation: 312` — 35 pairs of `R_AARCH64_ADR_GOT_PAGE`/`LD64_GOT_LO12_NC` against 18 weak-undefined `phy_*`/`sfp_*` helpers; cascade `en7581_fp`. Loader later stopped. Log `wp7c-boot2-p0.log` (66cd36e5...). |
| 3 | 13:51-13:54 | WP7C set: same kernel #128; switch rebuilt with strong refs; initrd `54a0ad33`; bootargs order `packet_hook,phy_helper,switch,...`; ITB `b345f0fc` | All 11 `compat: insmod` lines; `en7581_fp` probe complete (see §6). **RouterOS userspace stops:** stores load, `creating loader.`, `getHardwareID: could not get disk /dev/mtdblock2 info.`, then no `scheduling service startup`, no `static(...)`, no `login:`. Serial CRs echo only (`0d0a`), no login prompt; ping fails. Log `wp7c-boot3-p0.log` (d708b8e8...). Stop rule: budget exhausted. |

Non-fatal warnings seen in attempt 3 (recorded, did not abort load):
- `roscompat: sysfs fp_bridge_active failed: -17` (duplicate registration on a
  second roscompat load attempt).
- `packet_hook`: `WARNING ... at dev_add_pack+0x104` during
  `packet_hook_init` (duplicate packet-type registration); module continued and
  printed `fast path framework loaded`.
- No `NPU fw version` line (NPU gate from the merged DTS works); no panic/Oops.

### 5. Fixes made to OUR artifacts (all originals backed up, hashes in §7)

1. **Kernel percpu reserve (root cause of attempt 1).** The realdev tree was
   using the upstream `PERCPU_MODULE_RESERVE = 8 KiB`
   (`include/linux/percpu.h`), while `packet_hook.ko` needs a 21,400-byte static
   percpu area. Applied A-tree patch `/home/free/xg-ros/patches/996-...percpu-
   reserve.patch` (8 -> 128 KiB) to
   `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`,
   rebuilt `Image.gz` with the WP1 recipe (toolchain gcc 14.4.0, `-j12`,
   `make ... Image.gz`), and verified the constant in the new vmlinux:
   `mov x0, #0x20000` (131072) immediately before the
   `bl pcpu_embed_first_chunk` in `setup_per_cpu_areas`. New banner:
   `Linux version 6.18.60 ... #128 SMP Sat Nov 28 13:39:54 UTC 2026`.
2. **switch.ko GOT relocations (root cause of attempt 2).** GCC 14 emits
   GOT-relative code for the 18 `__weak`-undefined PHY helper declarations in
   `switch.h` (reproduced with both gcc 14.4 and gcc 13; not fixable by
   `-fno-pic`). Reverted the WP3 adaptation to the vendor-faithful strong
   references (removed all 19 `__weak` markers, lines 653-681), and rebuilt
   `switch.ko` with `KBUILD_EXTRA_SYMBOLS` including both `packet_hook` and
   `phy_helper` (`modinfo depends: phy_helper,packet_hook`). New ko has
   **0 GOT relocations** and only kernel-supported relocation types.
3. **Module load order.** Because switch now strongly requires phy_helper, the
   `ros.insmod` order was changed from
   `packet_hook,switch,phy_helper,...` to
   `packet_hook,phy_helper,switch,air_en8811h,en7581_fp,...`. The 599-byte
   bootargs string remains byte-identical between the merged DTB `/chosen/
   bootargs` and `FP_BOOTARGS` in `pon_powerboot_fp.py` (verified by `fdtget` +
   Python AST literal compare; still 599 bytes, same characters reordered).
4. **Initrd.** Replaced both copies
   (`/ros/switch.ko` and `/ros/lib/modules/6.18.60/drivers/net/switch.ko`)
   and repacked with the WP5 convention (`find ... -exec touch -h -d @0`,
   `find . -print0 | LC_ALL=C sort -z | cpio --null -o -H newc --owner=0:0
   --reproducible --renumber-inodes`). Entry count unchanged (1,509);
   `/ros/nova/bin/loader` anchor hash unchanged; switch.ko in the archive is
   byte-identical to the new build.
5. **FIT.** Rebuilt from the unchanged WP6 ITS (`mkimage -f
   /home/free/xg-ros/build/xg-md-fwdfast-p0.its`); members verified byte-equal to
   the new kernel/DTB/initrd. Extent end 0x8EE3042F, margin to 0x8F000000 =
   0x1CFBD1 (~1.9 MiB).

The A-tree build itself was NOT modified: only the B/realdev tree's
`include/linux/percpu.h` (patch 996), our `switch.h`/`switch.ko`, the WP5/WP6
initrd/FIT/script artifacts. `/srv/tftp/m22.itb` and all Project A TFTP/module
content untouched.

### 6. Acceptance checklist (WP7C)

Statuses: PASS / FAIL / BLOCKED / UNVERIFIED (not observable).

| # | Item | Status | Evidence (one line) |
|---:|---|---|---|
| 1 | TFTP both files; FIT loads kernel+fdt+ramdisk; `Working FDT set to 8f000000` | **PASS** | `Bytes transferred = 115545647` + `24217`; `## Loading kernel from FIT Image`, `## Loading fdt from FIT Image`, `Working FDT set to 8f000000`; ramdisk 98,746,368 -> 0x90000000, DTB -> 0x98c76000. |
| 2 | `Linux 6.18.60`, no panic, initrd mounts, `/init` | **PASS** | `Linux version 6.18.60 ... #128 SMP`; `Freeing initrd memory: 96436K`; `Run /init as init process`; no panic/Oops/BUG. |
| 3 | All 11 `compat: insmod`; xt_misc without `-EEXIST` (23 registrations) | **PASS (load) / UNVERIFIED (registrations)** | `compat: insmod` for packet_hook, phy_helper, switch, air_en8811h, en7581_fp, xt_misc, cls_fw, ebtables, ebtable_filter, ebtable_nat, portinfo; no `finit_module ... failed` for xt_misc; the 23-registration runtime proof needs a userland `/proc` query. |
| 4 | en7581_fp probe: GSW init, QDMA rings, eth0/eth1, switch0+eth2-4, eth5/pon1 carrier-off; no `NPU fw version` | **PASS** | `dp ready: eth0=eth0 eth1=eth1 master=switch0`; `switch0 ... port_count=3`; `eth5 ready: GDM2 PON netdev MAC 02:dd:57:d4:b6:f7, carrier off`; `QDMA0 started: 32 RX rings, 4 TX rings`; `en7581_fp ready: switch0 id=51 variant=39 ports=3 CPU port GSW6 -> GDM1`; uevents eth0-eth5; **no** `NPU fw version`. |
| 5 | RouterOS userspace: loader -> net(8); PON state `waiting-for-link-up`; no EN8811H hang | **FAIL** | Loader/config stores run, `creating loader.` + `getHardwareID: could not get disk /dev/mtdblock2 info`, then silence: no `scheduling service startup`, no `static(net)`, no login; serial CR only echoes `0d0a`. EN8811H MD32 25062302 did load. |
| 6 | `ping 192.168.50.136` from server | **FAIL** | 3/4 + 4/4 attempts 100% loss; `ip neigh` = `INCOMPLETE`; RouterOS ports 22/80/8291 closed. |
| 7 | REST `/rest/interface/ethernet` + `/pon`; PON serial 57D4B6F7 `waiting-for-link-up`; ssh CLI | **BLOCKED** | Board not reachable (item 6); `$ROS_USER`/`$ROS_PASSWORD` also absent in agent and server env (R10: not guessed). Exact commands in §8. |
| 8 | No-saveenv / flash untouched | **PASS (discipline)** | Only RAM `setenv` in U-Boot; no `saveenv` ever sent; mtdram only; U-Boot still prints `*** Warning - bad CRC, using default environment`; no NAND tool used. |

### 7. Artifact and evidence hashes (WP7C)

Deployed (WP7C-fixed) set:

| Item | Path | Size (B) | sha256 |
|---|---|---:|---|
| Kernel | `/srv/tftp/xg-md/Image-fp-p0.gz` | 16,768,667 | `647a5dc9204b48526d86e2295283091157b50ce8bcd789199839cde9ca8322a5` |
| DTB | `/srv/tftp/xg-md/xg-md-fp-p0.dtb` | 24,217 | `202d488a6f02f8e3d0c81ddb3f2b13428b49faec08a14c6129b1f350b687f420` |
| Initrd | `/home/free/xg-ros/build/initrd-fp-p0.cpio` | 98,746,368 | `54a0ad33ec82fa963eeb77344b8d72b450fa1d1671b06e22f06d27c1142f0776` |
| FIT/ITB | `/srv/tftp/xg-md/xg-md-fwdfast-p0.itb` | 115,541,039 | `b345f0fc51a0dcbfbddd0d73d979f6721144621740a6731bc8a3d2bd2346ac70` |
| Boot script | `/home/free/real/pon_powerboot_fp.py` | - | `dd12b982d6e26401d6c9ed590fdc6c3f16599cebc0d368534fbf6d987690fb7b` |
| switch.ko | `.../fwdfast_kmod/switch/switch.ko` | 557,792 | `11327874df93bee7542963b6d982690d8b8d635e007cbead6ffaf8d6f133b9e1` |

Backups of the previously deployed originals (all byte-identical to their
pre-WP7C hashes):

| Backup | sha256 |
|---|---|
| `wp7c/backup/Image-fp-p0.gz.wp6-orig` | `d7fd983d...` (WP6 kernel #127) |
| `wp7c/backup/xg-md-fwdfast-p0.itb.wp6-orig` | `cac45c08...` (WP6 ITB) |
| `wp7c/backup/xg-md-fwdfast-p0.itb.stage2-percpu` | `30295b83...` (attempt-2 ITB) |
| `wp7c/backup/xg-md-fp-p0.dtb.wp2-orig` | `5945c2a1...` |
| `wp7c/backup/pon_powerboot_fp.py.wp6-orig` | `665e5b4d...` |
| `wp7c/backup/initrd-fp-p0.cpio.wp5-orig` | `71ceaee5...` |
| `wp7c/backup/switch.h.wp3-orig` | `226ba968...` |
| `wp7c/backup/switch.ko.wp3-orig` | `360c0511...` |
| `wp7c/percpu.h.orig` | `44209431...` |
| `wp7c/backup/wp7c-lxd-orig.yaml` | `e0b10f46...` |

Logs / markers (all under `/home/free/real/wp7c/`, copied to
`realdevice_merge/staging/wp7c/` with `SHA256SUMS.wp7c`):

| File | sha256 |
|---|---|
| `wp7c-health-p0.log` (Phase-1 health cycle) | `ab920e2b905a765362b28830b2ee7eaf63bad0c771f8fbcf19b946416d6b0fbc` |
| `wp7c-health-p0.out` | `cce88d16d0894a119e7cb86fcc9e520299fd2d35464c130b3b8861078c7bee4f` |
| `wp7c-boot-p0.log` (attempt 1) | `b170e7072a74e4b9c6ad01edce82a1d95b2c1d90621f8dc807f554bff5d9f2ee` |
| `wp7c-boot2-p0.log` (attempt 2) | `66cd36e51746cc7e5188a8b4b0f7cb5724784b78f9499a64722fe7ba575af74e` |
| `wp7c-boot3-p0.log` (attempt 3) | `d708b8e868425de65679bdc349e11041eade9308079cbdc08ab46ae5ea52ec53` |
| `wp7c-finalstate-p0.log` (board returned to U-Boot) | `17747d7a8a89787de7aa0acd8d3c04fb4fbacb0c7bb2b255efce95ba55f6d1d8` |
| `wp7c-finalstate-p0.out` | `f07b43c785f9ccdfda683fe1b5a6e6a32d68280bd39ca26adce2319c83439e5f` |
| `console-probe-prehealth.log` / `console-probe-postmap.log` | `f92d474f8cd14b0f70acfccd1158902a09746067e3425f3c1d3020a9b0fceb8d` |
| `wp7c-console-touch.log` | `9c8d0d8dc8633ab1a8324bcd19679616729360171fde33812b12c335938f45dc` |
| `wp7c-sysrq.log` | `5b1d6289acaa4347446d5741229312054989d1ecc4150252a8b614bd6fc8dd62` |

Scripts (same dir): `identify.py` 44d345ef..., `probe.py` 230c5cc1...,
`health.py` 97e92ed0..., `health_final.py` 57030eb2..., `relayoff.py`
da0d0458..., `console_touch.py` 08579c56..., `sysrq_dump.py` 4d312b15...,
`update_bootargs.py` e6586456....

### 8. Board final state and what remains

- **Final state: powered ON at the U-Boot `AN758X>` prompt** (monitored final
  30 s cycle: `off_window_bytes=0`, banner + prompt, `version`/`printenv`
  clean, 0 high-bit bytes; log `wp7c-finalstate-p0.log`). U-Boot still reports
  `bad CRC, using default environment`; no environment save was performed.
- No console reader process is running; LXD `xgser` is RUNNING with the final
  verified mapping (§2).
- No NAND/flash write occurred. The RouterOS loader's `/dev/mtdblock2` is the
  RAM-backed mtdram device created by the compat init, not the SPI NAND.
- **Remaining / next steps:**
  1. Diagnose why the RouterOS loader stops after `creating loader.` /
     `getHardwareID: could not get disk /dev/mtdblock2 info.` (no service
     startup, no `static(net)`, no login). Compare the A-stack working boots
     (which used A's PON insmod list and reached `scheduling service startup`)
     against this unified initrd/config path. The serial console echoes CR/LF,
     so the tty is open, but no userspace prompt is served. Serial SysRq is not
     available (`CONFIG_MAGIC_SYSRQ_SERIAL` not set).
  2. Credential-gated REST/CLI acceptance remains blocked until the board is
     reachable and `$ROS_USER`/`$ROS_PASSWORD` are supplied (R10: never guess):
     `curl -s -u "$ROS_USER:$ROS_PASSWORD" http://192.168.50.136/rest/interface/ethernet`
     and `.../rest/interface/ethernet/pon` (expect pon1, QCOM, serial 57D4B6F7,
     `waiting-for-link-up`). The management port is lan4/eth4 per
     `CLI_ACCEPTANCE_PLAN_726.md`.
  3. A further image boot requires a fresh 3-attempt budget from the user; the
     WP7C boot budget is exhausted.

## WP7D — root cause of the getHardwareID loader stop (2026-11-28 ~14:35 UTC)

**Verdict: our initrd's `roscompat.ko` fails to load because our built-in bridge2 fast
path (`net/bridge/fast_path.c`) registers `/sys/kernel/fp_bridge_active` and
`fp_bridge_counter` at boot, before `/init` loads `roscompat.ko`. `roscompat`'s
`rs_fastpath_init()` then hits `-EEXIST`, `roscompat_init()` aborts, and `compat_init`'s
`load_roscompat()` falls back to the plain "probe" files (`/dev/flash` becomes an empty
regular file). The RouterOS loader's `getHardwareID()` opens `/dev/flash` O_RDWR and
issues the RouterOS flash ioctls `0x80044604` (`RS_FLASH_GET_HW_ID`) and `0x8014460d`
(`RS_FLASH_READ_INFO`); on a plain file they return `-1/ENOTTY`, so the loader falls back
to the `/dev/mtdblock2` disk-info path, which also fails, prints
`getHardwareID: could not get disk /dev/mtdblock2 info` and halts before service startup.**

### Evidence

1. **Same init, same loader, same MBR image.** A's original initrd
   (`/home/free/xg-ros/build/initrd-pon-board-p1.cpio`): `/init` sha256
   `7ea51b7a0d38220dad8e909f249ec13940f09c6f0678d96a3ae7375e9501347a`, `/nova/bin/loader`
   `50089c18cb8b32bf9ba8dcf43bf0cdfa319197e2a886321ad2a2a56944b81660`, `mtd2.img`
   `a3fbd2b80d778420f44a491c8e7e30c65f122c0c640109f2e3c2f8714e160b15` — all byte-identical
   to the copies in our WP7C initrd. init/loader/mtd2.img are not the divergence.
2. **Same mtd layout in our failing boot and A's successful boots.** `wp7c-boot3-p0.log`:
   `/proc/mtd` = `mtd0: 00800000 "mtdram test device"`, `mtd1 all_flash`,
   `mtd2 00020000 bl2`, `mtd3 ubi`; then `compat: MBR image written to /dev/mtd2` and
   `compat: mtdblock2 size 131072`. A's successful PON boots show the identical four MTD
   devices and the same two compat lines (the host `/dev/mtdblock2` is devtmpfs 31:2 =
   bl2 in both; the chroot node the loader uses is `/ros/dev/mtdblock2` = 31:0 = mtdram,
   created by the same init).
3. **A's console log contains both outcomes on this board.** Successful PON boots:
   `compat: roscompat.ko loaded`, `roscompat: flash(10:248) jiffies(10:61) ... ready`,
   then `creating loader` -> `sigusr1` -> `scheduling service startup...`. Our #127/#128
   boots: `sysfs: cannot create duplicate filename '/kernel/fp_bridge_active'`,
   `roscompat: sysfs fp_bridge_active failed: -17`,
   `compat: finit_module(/roscompat.ko) failed: File exists`, then
   `compat: /dev/flash probe file created` and
   `getHardwareID: could not get disk /dev/mtdblock2 info`. Correlation is 1:1: every
   roscompat-loaded boot reaches service startup; every roscompat-probe boot stops at
   getHardwareID.
4. **Who owns the duplicate name.** Our realdev `net/bridge/fast_path.c` declares
   `__ATTR(fp_bridge_active, ...)` (line 556) and `br_fast_path_init()` calls
   `sysfs_create_group(kernel_kobj, ...)`; `CONFIG_BRIDGE=y`, so this runs at boot before
   the initramfs. `drivers/misc/roscompat/roscompat_fastpath.c` also declares
   `__ATTR(fp_bridge_active, ...)` (line 262) and creates it during module init. A's PON
   kernel tree (`/home/free/xg-ros/kernel-work`) has no `fp_bridge_active` in
   `net/bridge`, which is why A's boots never collided.
5. **Loader/roscompat ABI match proven by disassembly.** `/nova/bin/loader` (ELF32 ARM,
   e_machine=40): at `0x1ab74` it opens the literal at `0x21c59` = `/dev/flash` O_RDWR;
   `0x1ab88` ioctl `0x80044604`; `0x1abd4` ioctl `0x8014460d`; `0x1abf4` ioctl `0x462b`.
   On any failure it falls to the disk path and at `0x1b5f0` prints
   `getHardwareID: could not get disk %s info` (the `%s` is the disk path). Our
   `roscompat_flash.c` implements exactly these three commands (`RS_FLASH_GET_HW_ID`,
   `RS_FLASH_READ_INFO`, `RS_FLASH_CTL_2B`) and gets `board_name=xg-040g-md` from
   `ros.boardname`.

### Hypotheses (ranked in the task)

- **H1 (missing mtd/mtdram module): KILLED.** The MTD config sections of A's tree and our
  realdev tree are identical: `CONFIG_MTD=y`, `CONFIG_MTD_MTDRAM=y`,
  `CONFIG_MTDRAM_TOTAL_SIZE=8192`, `CONFIG_MTDRAM_ERASE_SIZE=128`, `CONFIG_MTD_BLOCK=y`,
  `CONFIG_MTD_BLKDEVS=y`, `CONFIG_MTD_CMDLINE_PARTS=y`, `CONFIG_MTD_RAM` not set. A's
  original insmod list has no MTD module either; mtdram is registered from the cmdline
  and the init writes the MBR image to it in both logs.
- **H2 (init populates mtdblock2): PARTIALLY.** The init's mtdram MBR write and
  `/ros/dev/mtdblock2` (31:0) creation succeed identically in both stacks. The failing
  dependency is the `/dev/flash` device provided by roscompat, not mtdblock2 itself; the
  loader only falls back to mtdblock2 after the flash ioctls fail.
- **H3 (bootargs lost a loader-relevant token): KILLED.** Our D8 bootargs keep every
  mtd/ros token A used (`mtdram.total_size=8192`,
  `mtdparts=mtdram0:64k(boot),64k(p1),-(p2)`, `ros.elf`, `ros.boardname`, ...); only the
  `ros.insmod` list intentionally differs. The same D8 mtd tokens appear in the failing
  #127/#128 boots and the roscompat failure is independent of them.
- **H4 (MTD config/ABI divergence): KILLED for MTD; real divergence found outside MTD.**
  The MTD sections are identical (above). The actual regression is the built-in
  bridge2 fast-path sysfs registration colliding with roscompat.ko's clean-room packet_hook
  ABI files.

### Fix (our artifacts only)

1. `drivers/misc/roscompat/roscompat_fastpath.c` (realdev tree): in the merged fwdfast
   stack roscompat now creates only `fp_openflow_counter` and `fp_mpls_counter`; it skips
   the `fp_allowed`/`fp_dump`/`fp_ipv4_*`/`fp_ipv6_*` files owned by `packet_hook.ko` and
   the `fp_bridge_active`/`fp_bridge_counter` files owned by the built-in bridge, and no
   longer registers `/dev/fast_path_rps` (packet_hook's `rps.c` does).
2. `drivers/misc/roscompat/roscompat_misc.c`: no longer registers `/dev/util`
   (packet_hook's `util.c` does); `/dev/rb` and `/dev/ticker` remain.
3. Rebuilt `roscompat.ko` against the realdev `.config` (vermagic
   `6.18.60 SMP mod_unload aarch64`), replaced the top-level `/roscompat.ko` in our initrd
   (entry count 1509 unchanged; `/init`, `/nova/bin/loader`, `/mtd2.img` and both
   `switch.ko` copies unchanged), repacked with the WP5 convention (verified deterministic:
   the unchanged tree repacks byte-identically to the deployed `54a0ad33...`), and rebuilt
   the FIT from the unchanged ITS.
4. Artifact hashes: kernel `647a5dc9...` (unchanged), DTB `202d488a...` (unchanged),
   initrd `54a0ad33... -> fb92952004b7231f949d23c87b6638622881f37b87a9b450251a1301762601ab`,
   FIT `b345f0fc... -> d53ef702fc26c84ffc098591d089b6c2f126139f7069d45f0998275f97658916`,
   `roscompat.ko` `409e7665... -> c21fe9c296d363617bb84196f2a019b22ed18da2f2165080dca58da9a1b23c4e`,
   sources `cdb0d997... -> 6f7eb883...` (fastpath) and `c6573762... -> 7ea77375...` (misc).
   Previous artifacts are backed up under `/home/free/real/wp7d/backup/`.


### WP7D addendum — boot results, second root cause, and the newly exposed GSW open hang

**Status: the assigned loader blocker is FIXED and verified twice; full acceptance
(login/ping) is still BLOCKED by a newly exposed GSW switch-port open hang, which is
driver/ABI work (WP8), not the loader path. Two RouterOS acceptance boots and three
diagnostic shell boots were used; the board is back at the U-Boot prompt.**

Two fixes were made in this session (both only in our artifacts; A's originals untouched):

1. **roscompat.ko load (the original WP7D blocker).** Covered above in the main WP7D
   section. Verified in boot attempt 1: `compat: roscompat.ko loaded`, real
   `/dev/{flash,jiffies,rb,ticker,watchdog,fast_path_rps,log244}`, and the loader goes
   `creating loader` -> `sigusr1` -> `scheduling service startup...` with NO
   `getHardwareID` error. `static(net)` starts and reaches RUNNING.
2. **GSW identity / switch start (new second root cause).** `switch_pre_start()` calls
   `type->check()` = `en7581_ops_check()` -> `en7581_gsw_identify()`. The XG-040G-MD GSW
   reports CREV name `0x7530` at 0x7ffc and `0xdeadbeef` at 0x781c; identify accepted
   only `0x7581` (EN7581) and `0x7531` (MT7531), so `switch_init_of()` failed and
   `EN7581_STATE_SWITCH_INIT` was never set. `en7581_dp_master_hold()` returns `-ENODEV`
   while that bit is clear, so every Ethernet open failed (probe log even warns
   `GSW chip id not in the EN7581/MT7531 family; type->check() will fail switch start`;
   shell test: `ip link set eth4 up` -> `ip: SIOCSIFFLAGS: No such device`). RouterOS'
   net service could therefore never configure eth4, the loader's startup gate never
   completed, `user/parser/mepty` (the serial login services) never spawned, and ping
   could not work. Fix: accept the MT7530 family name in `en7581_gsw_identify()` (new
   `EN7581_GSW_CHIP_MT7530 0x7530` define; keep `gsw_chip_is_mt7531` clear so the
   EN7581/mt7988 setup half is still used), rebuilt `en7581_fp.ko` with the
   `build_all.sh` recipe against the realdev tree and the switch/phy_helper/packet_hook
   `KBUILD_EXTRA_SYMBOLS`, and replaced only `/ros/en7581_fp.ko` in the initrd.
   Boot attempt 2 confirms it: `GSW id: ... -> MT7530`, `GSW MT7530 static setup
   applied`, no check-failure warning, switch0 created.

**New blocker exposed by the fix.** In the patched diagnostic shell
(`wp7d-diag2-shell.log`), `ip link set eth4 up` now passes the ENODEV gate but never
returns: the kernel prints `skb_bin: max frame length 2112`, `QDMA0 started`,
`GSW MT7530 static setup applied`, `GSW id ... -> MT7530`, then silence; PID 1 (busybox
sh) is stuck in the syscall (later command text only tty-echoes). The RouterOS boot
shows the same effect from the other side: `net` never reaches RUNNING, no
`net/devices` store writes, services stop at `portman`, `user/parser/mepty` never
start, and the ~32 s TERM burst leaves the loader waiting. Because
`CONFIG_DETECT_HUNG_TASK` and `CONFIG_SOFTLOCKUP_DETECTOR` are not set in the realdev
config, no stack was captured.

**Next hypotheses (WP8), in order:**
- H-A: the frozen `switch.ko` start/port-enable path waits on a `phy_helper` link
  notification or completion that the en7581 backend never signals once the start code
  runs past `type->check`. Instrument every `en7581_switch_ops.c` slot with
  entry/exit `dev_info` and enable `CONFIG_DETECT_HUNG_TASK`,
  `CONFIG_SOFTLOCKUP_DETECTOR`, and `CONFIG_MAGIC_SYSRQ_SERIAL` to get a stack on the
  next boot.
- H-B: lock inversion between `gsw_lock`/`mdio_lock` and the frozen switch mac/fdb
  mutex, now reachable because `switch_pre_start()` no longer aborts at `check`.
- H-C: `switch_init_of()`/`switch_pre_start()` running inside the first `ndo_open`
  under RTNL, versus A's ffsw init at probe; compare with A's ordering and move the
  start to probe/deferred work if required.

**WP7D acceptance state:**

| Item | Result |
|---|---|
| Loader passes getHardwareID | PASS (boot 1 and boot 2) |
| `scheduling service startup...` / net(8) starts | PASS in boot 1 (net RUNNING); boot 2 stalls earlier in net |
| `user/parser/mepty`, serial login prompt | FAIL (never spawn) |
| ping 192.168.50.136 | FAIL (100% loss, neigh FAILED) |
| No saveenv / flash untouched | PASS (RAM-only; board returned to `AN758X>`) |

**Artifact hashes (WP7D):**

| Item | Hash / change |
|---|---|
| Kernel `Image-fp-p0.gz` | `647a5dc9...` (unchanged, #128) |
| DTB `xg-md-fp-p0.dtb` | `202d488a...` (unchanged) |
| Initrd `/home/free/xg-ros/build/initrd-fp-p0.cpio` | `54a0ad33...` -> `fb92952004b7231f949d23c87b6638622881f37b87a9b450251a1301762601ab` (roscompat) -> `3c8c1cfd95ee892b7551d005f412d1ac04deaa0e97faa6c7c4d77b74bec73503` (en7581, deployed) |
| FIT `/srv/tftp/xg-md/xg-md-fwdfast-p0.itb` | `b345f0fc...` -> `d53ef702fc26c84ffc098591d089b6c2f126139f7069d45f0998275f97658916` -> `4c95d018236dd858efc5f349f7d9837c11c777ae655cb13089bc0b870218d1cf` (deployed) |
| `roscompat.ko` | `409e7665...` -> `c21fe9c296d363617bb84196f2a019b22ed18da2f2165080dca58da9a1b23c4e` |
| `roscompat_fastpath.c` / `roscompat_misc.c` | `cdb0d997...` -> `6f7eb883...` / `c6573762...` -> `7ea77375...` |
| `en7581_fp.ko` | `932d8fb9...` -> `859c7e401c9c54d72dde9360c4bc712177ab694b2beee818712ac36fd01b4a4d` (1,175,184 B) |
| `en7581_gsw.c` / `en7581_gsw.h` | `dc6ea6a6...` -> `2c1d1ce5abc78cb3892c92f497cc277a1104f13a24240b85cd3d791916777812` / `85371be1...` -> `887202b91427801f36c0b6dd3587be78cce6bae37598eb586612fc6c7b857f96` |
| Diagnostic FIT | `xg-md-fwdfast-p0-diag.itb` `4554123f...` (not an acceptance image; `/dev` overlay + same kernel/DTB) |
| Boot script `pon_powerboot_fp.py` | `dd12b982...` (unchanged) |

Backups of every replaced artifact and source are in `/home/free/real/wp7d/backup/`.
Logs and the diagnostic scripts are preserved in
`realdevice_merge/staging/wp7d/` with `SHA256SUMS.wp7d` (`wp7d-boot1.log`,
`wp7d-boot2.log`, `wp7d-diag*.log`, `wp7d-diag*-shell.log`, `wp7d-finalstate.log`,
`diag_drive*.py`, `mk_dev_cpio.py`, `parse_states.py`, `probe*.py`). Final board state:
powered ON at `AN758X>`; `version` and `printenv loadaddr` clean; no `saveenv`.

---

## WP7E — RTNL self-deadlock in the switch-port open path: capture, root cause, fix, verification (2026-11-28 15:25-16:20 UTC)

**Verdict: the assigned open hang is ROOT-CAUSED and FIXED in our en7581_fp
backend and verified on the real board. `ip link set eth4 up` now returns
(`SET_RC=0`), the PHY links at 1000/full, and the kernel data path pings the
lab host 3/3 from the diagnostic shell. In the real RouterOS boot the loader
reaches `scheduling service startup`, `static(net)` enters RUNNING, and the
switch control plane now enumerates the front-panel ports
(`net/switch-config:0 wr 247`, `net/switch-ports:5/6/7 wr 89`, matching A's
healthy record lengths). Full login/ping acceptance is still BLOCKED by the
next layer (WP8): net never creates the switch-level
`net/switch-ports:16777216` object and the loader never starts
`user/parser/mepty`, so no serial login service is spawned. The kernel is
alive (no hung tasks; tty CR echoes) but the loader goes silent after its
~32 s TERM burst. This is the same loader-stage gap WP7D saw, now narrowed
to the RouterOS net switch-inventory interface.**

### 1. Root cause — captured stack (diag boot 1, kernel #129)

Kernel #129 has CONFIG_DETECT_HUNG_TASK=y (default timeout 30 s),
CONFIG_SOFTLOCKUP_DETECTOR=y, CONFIG_MAGIC_SYSRQ=y(+SERIAL). The diag boot
loaded the modules from a `rdinit=/sh` shell, armed a background SysRq
watchdog (`w`, then `t`, `d`, `l`) and ran `ip link set eth4 up`.

Serial capture `wp7e-diag-debug-1.log` (sha256 `fd48bf6a...`), SysRq-w at
48.17 s and the hung-task report at 91.36 s carry the same stack:

```
task:busybox state:D pid:532 ppid:1
Call trace:
 __switch_to
 __schedule
 schedule
 schedule_preempt_disabled
 __mutex_lock.constprop.0
 __mutex_lock_slowpath
 mutex_lock
 rtnl_lock
 register_switchdev_blocking_notifier+0x14/0x40
 switch_pre_start+0x150/0x1c8 [switch]
 switch_start+0x14/0x44 [switch]
 en7581_master_open+0x140/0x180 [en7581_fp]
 __dev_open
 netif_open
 dev_open
 switch_port_open+0x12c/0x14c [switch]
 __dev_open
 __dev_change_flags
 netif_change_flags
 dev_change_flags
 devinet_ioctl
 inet_ioctl
 sock_ioctl
 __arm64_sys_ioctl
```

`INFO: task busybox:532 is blocked on a mutex likely owned by task
busybox:532` — the task owns rtnl_mutex and tries to take it again.
SysRq-l showed CPUs 0/2/3 idle (only `phy_poll_task` pending on the
workqueue), so nothing was spinning and the PHY path was not involved.

Mechanism (5.6.3 -> 6.18.60 API drift): Linux 6.18
`register_switchdev_blocking_notifier()` wraps
`raw_notifier_chain_register()` with `rtnl_lock()/rtnl_unlock()`
(`net/switchdev/switchdev.c:519-530`), and
`unregister_switchdev_blocking_notifier()` does the same (`:532-543`).
`ndo_open` is always called under RTNL
(`dev_change_flags -> netif_change_flags -> __dev_change_flags -> __dev_open`).
The vendor 5.6.3 kernel's helper was a bare
`blocking_notifier_chain_register()` with no RTNL; proven from the recovered
vendor vmlinux pseudocode:
`kernel726/pseudo_core/functions/0x735810.c` (`register_switchdev_blocking_notifier`)
and `0x735830.c` (`unregister_...`) contain only the notifier-chain call.
The vendor alder ndo_open called `switch_start()` in the same place
(`alder_eth/alder_dp.c:355`), which was safe on 5.6.3 and self-deadlocks on
6.18.

### 2. WP7D hypotheses — confirmed/killed

- **H-A (frozen start/port-enable waits for a phy_helper link notification
  or completion): KILLED.** The stuck task is in `rtnl_lock`, never reaches
  the backend port-enable; all CPUs are idle in the NMI dump. After the fix
  `phy_enable` completes, the PHY reports 1000/full and ping works.
- **H-B (gsw_lock/mdio_lock inversion vs the frozen mac/fdb mutex): KILLED.**
  The contended mutex is rtnl_mutex, owned by the same task; the stack never
  enters en7581_gsw_port_set_enabled. Post-fix logs show `gsw_set_enabled`
  and the MDIO reset completing normally.
- **H-C (start run inside the first ndo_open under RTNL, vs A's ffsw init at
  probe): CONFIRMED**, with the precise mechanism above (not a generic RTNL
  recursion, but the 6.18 notifier helper that gained its own RTNL lock).

### 3. Fix (our realdev tree only; en7581_fp backend)

1. `en7581_fp.h`: new state bit `EN7581_STATE_SWITCH_STARTED`.
2. `en7581_main.c` · `en7581_probe()`: after `en7581_phy_init()` (outside
   RTNL) run `switch_start(fp->mac)` once and set SWITCH_STARTED.  This runs
   the frozen `switch_pre_start()` (type->reset = GSW static setup,
   type->check = identify, l2mtu, workqueue, switchdev notifier
   registration) and `switch_post_start()` in a no-RTNL context.  The GSW
   re-init is harmless (probe already ran GSW init) and no port is up yet.
3. `en7581_main.c` · `en7581_master_open()`: removed `switch_start()`; a
   guard returns `-ENODEV` if the core has not been started (loud failure
   instead of a hang for a racing open during probe).
4. `en7581_main.c` · `en7581_master_stop()`: removed `switch_stop()` (its
   unregister path has the same 6.18 RTNL self-lock under ndo_stop).  The
   core stays started until ->remove; only QDMA/dp/PHY state is torn down
   per close, exactly what the frozen port-close path expects.
5. `en7581_main.c` · error unwind and `en7581_remove()`: call
   `switch_stop()` only with no RTNL held.  In ->remove the front-panel
   netdevs and the master are first closed under RTNL, then
   `switch_stop()` runs unlocked (unregister takes RTNL internally,
   destroys the ordered workqueue, type->stop), then `switch_cleanup()` runs
   under RTNL to free the port objects.  SWITCH_STARTED is cleared before
   the first RTNL section, so a racing open fails with -ENODEV.
6. Second, related 6.18 drift found while chasing the loader gate: the
   master netdev ops installed only `.ndo_do_ioctl = switch_ioctl`.  6.18
   delivers SIOCDEVPRIVATE (0x89f0..) only through `.ndo_siocdevprivate`
   and SIOCGMII* only through `.ndo_eth_ioctl` (no fallback to
   ndo_do_ioctl; `net/core/dev_ioctl.c:521-544,649`).  Added
   `en7581_master_siocdevprivate()` / `en7581_master_eth_ioctl()` wrappers
   that call the frozen `switch_ioctl()`, installed on both the foundation
   table and the WP5 `en7581_dp_master_netdev_ops` table.  This made net's
   first `SIOCDEVPRIVATE cmd=0x89f1 on switch0` work and produced the
   switch-port enumeration seen below.

### 4. Verification on the real board (all 4 attempts used)

| # | Image | Result |
|---|-------|--------|
| diag 1 | #129 + instrumented en7581_fp (no fix), diag initrd, `rdinit=/sh` | Hang reproduced deterministically at the first eth4 open; full stack captured (above); `SET_RC` never printed |
| diag 2 | #129 + instrumented en7581_fp + RTNL fix | `SET_RC=0`; `eth4 operstate=up carrier=1 speed=1000`; `eth4: phy link up (1000/full)`; IPv4 192.168.50.136/24; `ping -c 3 192.168.50.112` = 3/3 replies (0.387/0.670/0.846 ms), 0% loss. No hung tasks; SysRq-l CPUs idle |
| acceptance 1 | #129 + clean en7581_fp + RTNL fix; real RouterOS (`rdinit=/init`) | Modules 11/11, `scheduling service startup`, `static(net)` entering RUNNING, net/devices 1/3/4/5 writes; no net/switch-ports; no user/mepty/login; loader TERM burst at ~32 s, then silent (tty still echoes CR) |
| acceptance 2 | acceptance 1 + master ndo_siocdevprivate/ndo_eth_ioctl slots | Adds `en7581_fp: first SIOCDEVPRIVATE cmd=0x89f1 on switch0` (16.395 s), `net/switch-config:0 wr 247`, `net/switch-ports:5 wr 89`, `:6 wr 89`, `:7 wr 89` (matches A's healthy 89-byte record length), net entering RUNNING. Still no switch-level `:16777216` entry, no user/mepty/login; same ~32 s TERM burst, kernel alive, no hung tasks |

A-stack comparison (`/home/free/real/xg-md-console.log`): the healthy boot
writes the same `net/switch-config:0 wr 247` plus `net/switch-ports:5/6/7`
records AND a switch-level `net/switch-ports:16777216 wr 59/91` entry, and
only then starts `static(user) -> parser -> mepty` and serves `login:`.
Our boots produce the port records but never the switch-level object.

### 5. Remaining blocker (WP8, precisely characterized)

RouterOS `net` speaks NETLINK protocol 31 (`nv::SwitchNetlink`) and
SIOCDEVPRIVATE.  The frozen switch core's vendor handler
(`switch_netlink_rx`, vendor 0x104d10) dispatches:
- op 4 (port): `type->ioctl` at switch_type+0x1a8 (port, nlh);
- op 6 (event/layout): `FUN_00101e60` reply builder (bond layout);
- other ops (GET/SET/ADD/DEL): `type->dump` at switch_type+0x1a0 (mac, nlh).

Our reconstructed `switch_nl.c` implements the socket and an echo/stub
dispatch; `en7581_switch_ops.c` deliberately leaves `.dump`, `.dump2`,
`.ioctl` and the 0x1a0/0x1a8 slots NULL (following the recovered alder
instance).  Net therefore cannot obtain the switch-level inventory object
(`/nova/store/net/switch-ports` key 0x1000000) even though the per-port
records now come through the ioctl path.  With the switch object missing,
the loader never advances to `user/parser/mepty` and there is no serial
login service (and no ros.ip, so ping 192.168.50.136 fails from the
server).  Implementing the vendor protocol-31 GET/dump/port-ioctl reply
contract (or recovering the ffsw-era discovery path) is WP8 work; it needs
the net-service serializer format, not another kernel-side timeout.

The kernel-side assigned defect is fixed: there is no hang, no lost timer,
no PHY wait, and the data path moves packets (3/3 ping).

### 6. Artifacts and hashes (WP7E)

Pre-WP7E backups (verified byte-identical to WP7C/WP7D):
`.config` `87b043cd...`, `Image-fp-p0.gz` `647a5dc9...` (kernel #128),
`xg-md-fp-p0.dtb` `202d488a...`, `en7581_main.c` `a941c71f...`,
`en7581_phy.c` `d8c7d357...`, `en7581_dp.c` `dfcc7b75...`,
`en7581_gsw.c` `2c1d1ce5...` (all under `/home/free/real/wp7e/backup/`).

New artifacts (all new names; A's originals untouched — re-verified at the
end: `Image-fp-p0.gz` `647a5dc9...`, DTB `202d488a...`, ITB `4c95d018...`,
initrd `3c8c1cfd...`, `pon_powerboot_fp.py` `dd12b982...`, `m22.itb`
`a7e1c617...`):

| Item | Path | sha256 |
|---|---|---|
| Debug kernel #129 (hung task 30 s + softlockup + SysRq, gcc 14.4.0) | `/srv/tftp/xg-md/Image-fp-p0-wp7e.gz` | `98a2a1fd99fb1baa092af313ce7bb692b9769901ab4aa6f4bd3c606d11613f1e` |
| Acceptance DTB (599-B bootargs + ` sysrq_always_enabled=1`, 622 B) | `/srv/tftp/xg-md/xg-md-fp-p0-wp7e.dtb` | `eedbe74b21300eb2a1d3442c070ce5b97046d2528b17d3871a043635c57302bf` |
| Diag initrd, instrumented pre-fix module | `/home/free/xg-ros/build/initrd-fp-p0-diag-wp7e.cpio` | `be17f2f52a6c2c10836b5fcea9359cd80a98f4ec90b4f7d33ececa4e54559b9f` |
| Diag initrd, instrumented + RTNL fix | `/home/free/xg-ros/build/initrd-fp-p0-diag-wp7e-fix.cpio` | `efcae9525bcb6c3140f4846427771b3c65f96317f47cd481714a9d51244f7bc8` |
| Acceptance initrd v1 (clean RTNL fix) | `/home/free/xg-ros/build/initrd-fp-p0-wp7e.cpio` | `989216081230ee2b0bfbe2b025745327d664ddd1d623c0d80f85ae699f2f2a01` |
| Acceptance initrd v2 (clean RTNL + ioctl slots) | `/home/free/xg-ros/build/initrd-fp-p0-wp7e2.cpio` | `7753dc7f8e7d04ce7d359262750de0734df5f5e750a0260eac00dab53e895a79` |
| FIT diag v1 | `/srv/tftp/xg-md/xg-md-fwdfast-p0-diag-wp7e.itb` | `96740e827547fa897fc17a0baf31d12f2602a9152838c8da38d7a6f8945c9637` |
| FIT diag fix | `/srv/tftp/xg-md/xg-md-fwdfast-p0-diag-wp7e-fix.itb` | `6e7f22070a74ab53c7e88e1be3adddc68942122a978c97007d88e5f0584d5965` |
| FIT acceptance v1 | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp7e.itb` | `fe025434850a5a2bfe17281b8cf8eef653b0138369a1664e4539377432daf46b` |
| FIT acceptance v2 | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp7e2.itb` | `14dde7d7ffa2c02188925b255420291ec7d563f32aac94275747a0d71b412788` |
| en7581_fp.ko instrumented pre-fix | realdev tree | `cc78455cb37fb4272303642301db9ee740e98f2ec85294006cd9bf6147eb105a` |
| en7581_fp.ko instrumented + RTNL fix | realdev tree | `d35ea42567d9ee713bd3839c440c979c779568771665ed3806d3abd0a5d3e209` |
| en7581_fp.ko clean RTNL fix | realdev tree | `dad6101c82a74c56839857dffd6d06d2303cde528014df21880ea9766ea72be0` |
| en7581_fp.ko clean RTNL + ioctl slots (deployed v2) | realdev tree | `7233743eea2ff4d61cec721b8dc1a7da2c706fe79df1d17d663edf208f1d1ca9` |
| Built kernel Image.gz in tree | `...linux-6.18.60-realdev/arch/arm64/boot/Image.gz` | `98a2a1fd...` (same file) |

Bootargs files: diag `wp7e_bootargs_diag.txt` `0a01bb29...` (620 B),
acceptance `wp7e_bootargs_acc.txt` `0d90949f...` (622 B).  The DTB bootargs
was verified token-for-token: `acc == old_dtb_bootargs + " sysrq_always_enabled=1"`
and the FIT member is byte-equal to the DTB file.

Evidence files (`/home/free/real/wp7e/`, mirrored to this `staging/wp7e/`):

| File | Size | sha256 |
|---|---:|---|
| `wp7e-diag-debug-1.log` (hang + stack) | 136,212 | `fd48bf6a67c471ab7fa1504b41f0fcb2ffbf7091851b2bcaad8e83d82a9fd015` |
| `wp7e-diag-debug-1.log.marker` | 1,811 | `c1d09fe513cfbe246bb99346d0af5942afd7a4aafbac6e47e6679290286befdf` |
| `wp7e-diag-fix-1.log` (SET_RC=0, link up, ping 3/3) | 127,524 | `e45ef373dccac4813e00bf4f3e179c272c15c2dc0009ecae3e44c3077150e873` |
| `wp7e-diag-fix-1.log.marker` | 2,343 | `0305d99c30523b5569f98356ee6a4d5ab13347d0015c911ca3a7659b3903b381` |
| `wp7e-acc-1.log` (RouterOS, net RUNNING, no login) | 61,842 | `4f24d94867f767fb52703c5dcf50fc8d6f3e3f4ad2ba7cdbec4a689a6bd72437` |
| `wp7e-acc-1.log.marker` | 826 | `1767ab93b186147c95a96778154ef7cce8dcb0a6bdf810d147e4cc7349c3f712` |
| `wp7e-acc-2.log` (ioctl fix, switch-port enumeration) | 62,062 | `c15e5dca64e06830fedd6c60b933cc6445f2fe583dcc5e734a399d0b6a64822b` |
| `wp7e-acc-2.log.marker` | 828 | `f5050b12d721a22c7ba464c8118dfef8b34ae23da810232684ac308985a2d261` |

Tools (all new, `/home/free/real/wp7e/`): `wp7e_diagboot.py`
(`c828a0aa...`), `wp7e_acceptboot.py` (`854b3b96...`),
`wp7e_cpio_patch.py` (`97935d68...`, validated byte-identical when
re-inserting an unchanged module), `wp7e_probe.py` (`93d578c9...`).
Instrumented sources archived in `/home/free/real/wp7e/instrumented/`.

### 7. Boot budget, safety and board state

- Four power-on image boots used exactly: 2 diagnostic + 2 acceptance.
  No fifth boot was made.
- RAM-only: every U-Boot `setenv` was RAM (no `saveenv`); no flash/NAND
  write; A's TFTP/ITB/DTB/initrd/script were never overwritten (hashes
  re-verified unchanged at the end).
- Console/relay identities re-verified behaviorally before the first
  power action (`C0 01` -> `C1 00...` on the relay; clean `AN758X>` and
  `version`/`printenv` on the console); LXD `xgser` mapping unchanged
  (host ttyUSB0 console -> container ttyACM1, host ttyUSB1 relay ->
  container ttyUSB0).
- Final state: board powered ON running the acceptance-2 kernel with the
  RouterOS loader stalled before the login service; serial tty alive,
  no console reader process left running.  A future session should
  power-cycle (30 s off) before the next boot.
- Credentials: `$ROS_USER`/`$ROS_PASSWORD` are unset (R10), so REST/CLI
  checks remain for the user:
  `curl -s -u "$ROS_USER:$ROS_PASSWORD" http://192.168.50.136/rest/interface/ethernet`
  and `.../rest/interface/ethernet/pon` (expect eth0/eth1/lan2-4 + pon1,
  QCOM 57D4B6F7, `waiting-for-link-up`, write-sect 0 since reboot).

---

## WP8 — NETLINK-31 switch reply contract recovered; switch-level object created and RouterOS reaches login (2026-11-28 16:35-17:16 UTC)

**Verdict: the final bring-up gap is CLOSED on the real board.** The
switch-level store object `net/switch-ports:16777216` is now created, the
loader advances through `static(user)` -> `parser` -> `mepty`, the RouterOS
login service answers (`Login: ` over TCP/23), and the board pings 3/3 from
the server. Two independent gates were found and fixed: (a) the recovered
`SIOCDEVPRIVATE 0x89FA` CPU-port-map contract, implemented backend-side in
`en7581_fp`; (b) the management-IP assignment, which the compat init performs
before the module-created `eth4` exists — reproduced with the init's own
`ros.netlater=N` retry. No frozen switch-core source was edited.

### 1. Contract recovery (full table: `realdevice_merge/CONTRACT.md`)

- `net` speaks NETLINK-31 (`libumsg` `nv::SwitchNetlink`, family 31, all
  groups) and subscribes to types 0x108/0x202/0x203/0x205/0x206/0x207/0x300/
  0x800/0x801/0x803 (`net` 0x17d788).
- Vendor dispatch (`switch_netlink_rx`, Ghidra 0x104d10 = `.text+0x4670`):
  op 4 (PORT) -> `type+0x1a8(port, nlh)`; op 5 (IFINDEX) -> per-CPU stats
  accounting, no reply; op 6 object 0 -> core-generated 0x600 bond layout;
  all other ops (GET/SET/ADD/DEL) -> `type+0x1a0(mac, nlh)`, with
  `payload[0]` as a switch-index filter (`-1` = any).
- **These are not the `.dump/.dump2/.ioctl` slots.** The recovered ABI's
  +0x180/+0x188/+0x198 serve SIOCDEVPRIVATE 0x89FB/0x89FC/0x89FE;
  the NETLINK-31 handlers are the currently unnamed +0x1a0/+0x1a8.
- Relocation proof from every vendor chip backend available:
  `alder_eth.ko .data+0x22f0`, `hk_eth.ko .data+0x1338`,
  `ath8327.ko .data+0x1c8` all leave +0x1a0/+0x1a8 **NULL** (alder also
  leaves +0x180/+0x188/+0x198 NULL). The vendor product never answered
  NETLINK-31 GET/SET/PORT; `net` treats those sends as best effort. Project
  A's healthy PON boot had **no NETLINK-31 provider at all** (initrd
  `initrd-pon-board-p1.cpio` carries only `ffsw_core.ko`, no 6.18
  `switch.ko`) and still reached login.
- The object-creating exchange is the legacy ioctl (`net` 0x63410):
  `0x89F1` (switch index), `0x89F0` (variant -> Ops), then **`0x89FA`**.
  The frozen `switch_ioctl()` returns
  `word0 = mac->stat_group_count`,
  `word1 = mac->reserved_c0 | (mac->unknown_c4 << 16)`.
  `net` splits word1 into two 16-bit CPU-port ids (`FUN_00061214`); `0xffff`
  is the "no bitmap" sentinel, and a `0xffff` low half also suppresses the
  high half. The vendor core default is `0xffffffff`, which suppresses the
  switch-CPU object; Project A's `ffsw_core` returned word1 = 0
  (`fa_word1` module-param default) and created it.
- Resulting record keys/order now match A exactly:
  `net/switch-config:0 wr 247`, `wr 254`, `net/switch-ports:5/6/7`,
  then `net/switch-ports:16777216`. Record lengths are 89/89/89/91 versus
  A's 57/57/57/59 because `net` selects `MediatekSwitchOps` for our
  variant 0x27 instead of A's `PPESwitchOps` (family 0x16); the keys and
  creation order are identical, and the length delta is attributable
  to the variant/Ops-class difference (0x27 vs 0x16), not to a
  missing record.

### 2. Implementation locus and fix

Backend-side, no freeze violation. `switch_init_add_overhead()` initializes
`reserved_c0 = -1` and `unknown_c4 = 0xffffffff` when the backend resolves
the type; after `switch_init_of()` in `en7581_main.c` WP8 sets both to 0 so
0x89FA returns `{stat_group_count, 0x00000000}`, reproducing A's wire value.
`reserved_c0` is otherwise only the mac-wide switchdev key (front-panel ids
here are 5..7, so 0 cannot collide) and `unknown_c4` has no other reader.
The frozen `switch_port.c` / `switch_nl.c` are untouched.

Added hunk (full diff: `staging/wp8/en7581_main.c.wp8.diff`):

```c
	} else {
		set_bit(EN7581_STATE_SWITCH_INIT, &fp->state);

		/*
		 * WP8 (NETLINK-31 switch reply contract): ...
		 * With word1 = 0xffffffff net's switch-add path ... skips
		 * its CPU-port map insert and never creates the switch-level
		 * object /nova/store/net/switch-ports:16777216 ...
		 * Project A's healthy boot (ffsw_core.c fa_word1 default 0)
		 * returned word1 = 0 ... Reproduce that wire value
		 * backend-side, without touching the frozen module.
		 */
		fp->mac->reserved_c0 = 0;
		fp->mac->unknown_c4 = 0;
```

### 3. Second gate: the management IP (not a switch exchange)

Attempt 1 (switch object created, no IP) still stalled before
`user/parser/mepty`. The compat init's `configure_net()` runs once before
the `ros.insmod` module list is processed. Project A's ffsw was built into
the kernel, so `eth4` already existed and `SIOCSIFADDR`/`SIOCSIFNETMASK`
succeeded. In the fwdfast kernel `en7581_fp` is a module loaded later, so
the early assignment failed (`compat: netdev SIOCSIFADDR failed`), `eth4`
never got the address, and the loader's user stage never ran.

WP8 uses the init's own designed retry hook: `ros.netlater=10` in the
kernel command line. The init forks a child that sleeps N seconds, calls
`configure_net()` again and exits; at ~13 s `eth4` exists, the address is
assigned, and the loader advances. Bootargs/DTB-only change.

### 4. Boot attempts (2 of 3 used)

| # | Image / artifact hashes | Change | Result |
|---|---|---|---|
| 1 | FIT `xg-md-fwdfast-p0-wp8.itb` `7ffa4974...`; initrd `827ff5d3...`; module `d8721b92...` | 0x89FA backend fix | switch object created (`16777216 wr 91`); loader still stalled before `user/parser/mepty`; no management IP |
| 2 | FIT `xg-md-fwdfast-p0-wp8b.itb` `d29cc849...`; DTB `b2c3e782...`; bootargs `0e1d3808...` (638 B) | + `ros.netlater=10` | switch object + `user/parser/mepty/login`; `eth4` 192.168.50.136/24; ping 3/3; `Login: ` on TCP/23 |

### 5. Acceptance table (attempt 2)

| Item | Result |
|---|---|
| Kernel #129 + 11/11 modules, en7581 probe | PASS |
| `net` enters RUNNING | PASS |
| `net/switch-config:0 wr 247` + `wr 254` | PASS |
| switch-level `net/switch-ports:16777216` | **PASS** (91 B; same keys/order as A) |
| per-port `5/6/7` records | PASS (89 B each; A 57 B, see §1) |
| loader -> `static(user)` / `parser` / `mepty` | PASS (log lines 1029-1055; pids 930/932/933) |
| RouterOS login service | PASS (`Login: ` over TCP/23; `login` pids 934-936) |
| ping 192.168.50.136 from server | PASS 3/3, 0% loss, 0.325/0.347/0.376 ms |
| pon1 waiting-for-link-up | `eth5` NO-CARRIER/DOWN, carrier off (honest); REST not run (no credentials, R10) |
| RAM-only, no `saveenv`, no flash write | PASS |
| A originals untouched | PASS (hashes in §7) |

Serial-console nuance: the physical `ttyS0` capture carries the kernel
console only. RouterOS's `serial-login` entry in `flashseed/store/cfg.0000`
points at `serial0`, whose DTB alias is `/soc/serial@1fbf0000` = `ttyS0`,
but the compat chroot's `/ros/dev/serial0` symlink points at `ttyAMA0`
(the vendor rootfs convention). Project A's captured console log likewise
contains no literal prompt (only `login:1 wr 10` store writes). The login
service was therefore verified live through the telnet console, which
returned `Login: `.

### 6. Frozen-module change proposal (documented for authorization; NOT applied, NOT needed)

If full NETLINK-31 object service is ever required:
1. `switch/switch.h`: name the two zero slots at +0x1a0/+0x1a8
   (`nl_dump(mac, nlh)`, `nl_port_ioctl(port, nlh)`); layout unchanged.
2. `switch/switch_nl.c` `sw_handle_msg()`: implement the vendor dispatch —
   op 4 port lookup + nl_port_ioctl; op 5 ifindex stats path; op 6 core bond
   reply (0x600, bond TLVs of §1); default per-mac nl_dump with the
   `payload[0]` switch-index filter; mutex for op < 6, RTNL for op >= 6.
3. `en7581_switch_ops.c` could then populate the two slots.
Evidence that this is not load-bearing: Project A booted with no NETLINK-31
provider; our live system has no userspace proto-31 socket
(`/proc/net/netlink` shows only the kernel's pid-0 proto-31 socket), net is
parked in `do_sys_poll` in its event loop, and the loader/login run.

### 7. Artifacts and hashes (all new names; A originals untouched)

| Item | Path | sha256 |
|---|---|---|
| `en7581_main.c` (patched) | `work/fwdfast_kmod/en7581_fp/en7581_main.c` | `47b8af5e3fa835c0586c41d2984f22ddf4e46d5ea86098286bd7ff3191629761` |
| diff vs WP7E | `staging/wp8/en7581_main.c.wp8.diff` | `aa0307370276c68ee76f7d30f0d3d3fd83dd529a4f1f7d7cbcf424c1f9d4c1de` |
| `en7581_fp.ko` (deployed) | `work/fwdfast_kmod/en7581_fp/en7581_fp.ko` | `d8721b92da258064c237deada12b091cebb13c86f89e68b5a863139fd07ee60a` (1,179,840 B) |
| initrd v3 | `/home/free/xg-ros/build/initrd-fp-p0-wp8.cpio` | `827ff5d37e79a6e405e1a3b7b256022033f7c8ff7bcb88e9a5cbe740a63fd3af` |
| acceptance DTB 2 (netlater) | `/srv/tftp/xg-md/xg-md-fp-p0-wp8.dtb` | `b2c3e782bad88f789b1f1c7f4abecacbc0ea99d26fecf322ad80a8dc6884f1c2` |
| bootargs 1 | `staging/wp8/wp8_bootargs_acc.txt` | `0d90949f8aa8bebb5f2dea97625544eaea00be913600aa7c523f6ad12f1f3954` |
| bootargs 2 | `staging/wp8/wp8_bootargs_acc2.txt` | `0e1d38086eb54cdfd938c3ddc0c32ff790205d41db162b75a97b0c01b33d238e` |
| FIT attempt 1 | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp8.itb` | `7ffa49744bf534c9ce4c377536732498f4fc7338d0902b96f0a2a666fb3ec9d5` |
| FIT attempt 2 | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp8b.itb` | `d29cc849b0d086b6eccd1fb65e0d31f4bdd5ad2db8f0c59a2664bad275e18ed5` |
| kernel (#129) | `/srv/tftp/xg-md/Image-fp-p0-wp7e.gz` | `98a2a1fd99fb1baa092af313ce7bb692b9769901ab4aa6f4bd3c606d11613f1e` |
| WP7E DTB | `/srv/tftp/xg-md/xg-md-fp-p0-wp7e.dtb` | `eedbe74b21300eb2a1d3442c070ce5b97046d2528b17d3871a043635c57302bf` |
| log attempt 1 | `staging/wp8/wp8-acc-1.log` | `92721eff5ecfdd0fbdbdc6b128cf123bd1e0d3e74de4ecbd8485b27e9c29ea09` |
| marker attempt 1 | `staging/wp8/wp8-acc-1.log.marker` | `1d629b2afd881c0a3a8973fdb287b1577cbf3fa9de1a2d1526c0eddc1529dd39` |
| log attempt 2 | `staging/wp8/wp8-acc-2.log` | `d5b7a04b5eac29c351f66987f482dffefe76bc22130ad84ecaa4f16bde176355` |
| marker attempt 2 | `staging/wp8/wp8-acc-2.log.marker` | `9e5bbf39b0f18721f863c9f8c5864c74715675d2962df736f7ca1e8120d08163` |
| boot driver | `staging/wp8/wp8_boot.pl` | `533d1f50648b00e1ffffe7f624c9a2bcdcf15331acfa5583ad92b522f608ec66` |
| log parser | `staging/wp8/wp8_parse.py` | `e4bf368f3cc8be59ab91966794c23f8d3e1c9755e31e7ba578be5660497e3616` |
| console probes | `staging/wp8/wp8_conprobe.pl`, `wp8_conprobe2.pl` | `e947cf59...`, `c902977f...` |
| sysrq test | `staging/wp8/wp8_sysrq_test.pl` | `7fa94972...` |
| telnet probe | `staging/wp8/wp8_telnet_probe.py` | `e0fee068...` |
| contract | `realdevice_merge/CONTRACT.md` | `77a73e718115e7cf0917ed3c5874e32162818ccc3ea4bc5ed5171b124203f640` |

| live evidence | `staging/wp8/wp8-telnet-login-probe.txt`, `wp8-final-ping.txt`, `wp8-dbgsh-ps.txt` | hashes in `SHA256SUMS.wp8` |

Pre-WP8 backups: `/home/free/real/wp8/backup/en7581_main.c.wp7e`
(`b5b2fbf6...`), `en7581_fp.ko.wp7e` (`7233743e...`).
All logs/tools are mirrored in `realdevice_merge/staging/wp8/`.

### 8. Safety and final board state

- Two power-on attempts used (budget 3: diag not needed).
- RAM-only: every U-Boot `setenv` was RAM (no `saveenv`); no flash/NAND
  write. A's TFTP/ITB/DTB/initrd/script verified unchanged:
  `Image-fp-p0.gz` `647a5dc9...`, `xg-md-fp-p0.dtb` `202d488a...`,
  `xg-md-fwdfast-p0.itb` `4c95d018...`, `initrd-fp-p0.cpio` `3c8c1cfd...`,
  `m22.itb` `a7e1c617...`, `pon_powerboot_fp.py` `dd12b982...`.
- Board left powered ON running the acceptance-2 image: `net` RUNNING,
  switch object present, login service up (`Login: ` on TCP/23), ping
  3/3, `eth5`/pon carrier absent. No console reader process left running.
- Credentials `$ROS_USER`/`$ROS_PASSWORD` are unset (R10); REST checks
  remain for the user:
  `curl -s -u "$ROS_USER:$ROS_PASSWORD" http://192.168.50.136/rest/interface/ethernet`
  and `.../rest/interface/ethernet/pon` (expect eth0/eth1/lan2-4 + pon1,
  QCOM 57D4B6F7, `waiting-for-link-up`, write-sect 0 since reboot).
## WP9 — B1 bridge-teardown resets: our IPv6 util-ioctl adapter misused the 6.18 addrconf_notify() contract (root-caused, fixed, verified) (2026-11-29 05:55-06:30 UTC)

**Verdict: the four B1 board resets are NOT a bridge2 / switch.ko defect.** All
four are the same oops in our ROS_FASTPATH kernel support helper
`ros_addrconf_set_disable_ipv6()` (`net/ipv6/addrconf.c`), reached from the
frozen `packet_hook` `/dev/util` ioctl. The helper passed a bare
`struct net_device *` to 6.18 `addrconf_notify()`, which takes a
`struct netdev_notifier_info *` and reads `info->dev` at offset 0. On a
`struct net_device`, offset 0 is the packed `priv_flags` word (0x800a0820 /
0x800a0ae0 in these captures), which was then dereferenced at +0xc0: a level-1
translation fault at 0x800a08e0 / 0x800a0ae0. `CONFIG_PANIC_ON_OOPS=y` then
panics, and the AN7581 watchdog resets the SoC. Every B1 bridge teardown that
re-enabled IPv6 on a bridge port hit this path in RouterOS `net` (32-bit
compat process) and reset the board.

### 1. Captured stack (B1 console capture + our deterministic repro)

B1's report said no crash log was retrievable, but the host serial capture
`/home/free/real/xg-md-pon-console.log` (4,483,190 B,
sha256 `bc84579e7a2f2e60c793039db2c0d4f96e7a3cb291e2ebfaca77e81fe7841375`)
contains all four oops+panic blocks at kernel uptimes 1038.79 s, 114.09 s,
135.84 s and 274.41 s. All four are identical; excerpt:
`staging/wp9/b1-console-oops-excerpts.txt`
(sha256 `5035ce3c8280cfe258292874ef9f38088a4fc58fcb0dbed65403a8695caa14d3`):

```
Unable to handle kernel access to user memory outside uaccess routines at virtual address 00000000800a08e0
Internal error: Oops: 0000000096000005 [#1]  SMP
pc : addrconf_notify+0x18/0x6c0
lr : ros_addrconf_set_disable_ipv6+0x7c/0x94
Call trace:
 addrconf_notify+0x18/0x6c0 (P)
 ros_addrconf_set_disable_ipv6+0x7c/0x94
 util_ioctl+0x160/0x350 [packet_hook]
 __arm64_compat_sys_ioctl+0xc4/0x1a0
 invoke_syscall+0x40/0xe0
 ...
CPU: 0 UID: 0 PID: 838 Comm: net Tainted: G  W  O  6.18.60 #129 NONE
```

Code decode at the fault: `addrconf_notify+0x14: ldr x20,[x2]` loads the
notifier info's `->dev`; `+0x18: ldr x22,[x20,#0xc0]` faults. `x20` is
`net_device.priv_flags` (0x800a0820), and the fault address is exactly
`x20 + 0xc0` (0x800a08e0). The `net` task is issuing `/dev/util` ioctl
0x40087801 (SETFLAG) with value 0 (enable IPv6).

### 2. Root cause: 5.6.3 -> 6.18 notifier contract drift in our support patch

Vendor 5.6.3 `net/ipv6/addrconf.c` `dev_disable_change()` wraps the device:

```c
struct netdev_notifier_info info;
netdev_notifier_info_init(&info, idev->dev);
addrconf_notify(NULL, idev->cnf.disable_ipv6 ? NETDEV_DOWN : NETDEV_UP, &info);
```

Our ROS_FASTPATH helper (added for the reconstructed packet_hook util ioctl)
dropped the wrapper:

```c
idev->cnf.disable_ipv6 = !!disable;
if (disable)
	addrconf_ifdown(dev, 0);
else
	addrconf_notify(NULL, NETDEV_UP, dev);	/* BUG: raw net_device */
```

6.18 `addrconf_notify()` begins with
`netdev_notifier_info_to_dev(ptr)` = `*(void **)ptr`. The ioctl is 0x40087801
`{ifindex,value}`; value 0 re-enables IPv6. RouterOS `net` calls it while
tearing down a bridge whose port had IPv6 disabled, so the wild dereference
happens on every such teardown.

### 3. Fix (our kernel support patch only; no frozen module edited)

`net/ipv6/addrconf.c`, `ros_addrconf_set_disable_ipv6()`: after
`WRITE_ONCE(idev->cnf.disable_ipv6, !!disable)`, call the file-local
`dev_disable_change(idev)` — the exact helper used by the kernel's own
`disable_ipv6` sysctl path and by the existing `roscompat_dev_disable_ipv6`
export. In 6.18 `dev_disable_change()` -> `addrconf_notify(NETDEV_DOWN)` is
equivalent to the old `addrconf_ifdown(dev, false)` for the disable direction,
and it fixes the enable direction. Diff: `staging/wp9/addrconf.c.wp9.diff`.

- pre-fix `addrconf.c` sha256 `21c16c8041871660003fe83470d27e4d15d01827dc4bbca1c5a59acf92022204`
- post-fix `addrconf.c` sha256 `faa1c12d13e8b8f37b924c190ca09d0a81c012f1ceb5fb7124fd7906afb2dbf1`
- rebuild touched only `net/ipv6/addrconf.o` (build log
  `staging/wp9/build-wp9.log`); kernel `#129` -> `#130`; module vermagic
  unchanged (`6.18.60 SMP mod_unload aarch64`, `CONFIG_MODVERSIONS` off), all
  12 modules load (verified via `/proc/modules`).

### 4. Deterministic reproduction and verification

Pre-fix, a static aarch64 helper (`work_wp9/wp9_util_ioctl.c`,
`/srv/tftp/wp9/util_ioctl` sha256
`316478fb9294b5f4fb70165f185c004d58afaf69c9274371efc9ba7fece34894`) run from
the compat debug shell (TCP 2222) reproduced the exact oops:

```
/tmp/util_ioctl eth2 1   -> SETFLAG value=1 rc=0, /proc/.../eth2/disable_ipv6 0->1
/tmp/util_ioctl eth2 0   -> RIP: addrconf_notify+0x18 <- ros_addrconf_set_disable_ipv6+0x7c <- util_ioctl
```

Capture: `staging/wp9/wp9-deterministic-crash-oops.log`. The boot used
`panic=0` / `panic_on_warn=0`, so the kernel printed the complete oops and
`---[ end Kernel panic - not syncing: Oops: Fatal exception ]---` and did not
reboot; the SoC watchdog still reset the board afterwards, but the text was
already on serial. `kernel.panic` read 0 in the fixed boot, so RouterOS does
not override it.

Post-fix, on kernel #130: the same ioctl cycles 3x all return rc 0 with
`disable_ipv6` 0->1->0 and zero oops.

B1 cases re-run exactly as the transcripts describe, on the fixed image
(`staging/wp9/wp9-fixed-*.log`, console log
`staging/wp9/wp9-fixed-verify1.log`):

| case | action | result |
|---|---|---|
| `TC-INTERFACE-BRIDGE-PORT-MONITOR` | bridge `protocol-mode=none` + port `lan2` + `port monitor [find interface=lan2] once` (2 s) + port remove + bridge remove | **PASS**: monitor now returns the full status table (status in-bridge, role designated-port, hw-offload-group switch1); CLI alive; no reset |
| `TC-INTERFACE-BRIDGE-PORT-MST-OVERRIDE` | `mstp`+`vlan-filtering=yes` bridge + port + `mst-override add ...` (same user-space syntax error at col 78) + `print detail` + port/bridge teardown | **PASS**: no reset, every command returns a prompt, teardown clean |
| `TC-INTERFACE-BRIDGE-PORT-MST-OVERRIDE-MONITOR` | same bridge + `.../mst-override/monitor` precheck and monitor form + `print detail` + teardown | **PASS**: RouterOS user-space script error `incorrect usage` from the monitor form, prompt returns, no reset |
| extra: bridge removed with port still attached | B1's other fatal teardown | **PASS** |
| stress | 3 rounds x (none-bridge monitor/teardown + mstp-bridge print/teardown) | **PASS**: 30 commands, no errors, no oops |

Final state check (`staging/wp9/final-check.txt`): version 7.26beta7,
`write-sect-since-reboot: 0`, `/export terse` diff vs the B0 baseline empty,
no `tc-`/`it-`/`br-tc` residue in export or the checked menus, ping 3/3,
login up, uptime 3m58s. The transient `/tmp/util_ioctl` helper was removed.

Notes: the B1 CLI sequences do not by themselves always force RouterOS `net`
into the SETFLAG(0) call on a freshly booted board (the B1 resets happened
after the campaign had accumulated per-device IPv6-disabled state). The
deterministic `/dev/util` cycle above therefore is the direct regression test
for the faulting path; the B1 cases prove the teardown sequences themselves
are non-fatal on the fixed kernel.

Residual (not exercised by B1, unchanged): the reconstructed util ioctl keeps
the documented simplification that value 0 always re-enables IPv6, whereas the
vendor restored a RouterOS-private per-device flag. No B1 case exercises that
semantic difference; the crash fix does not depend on it.

### 5. Artifacts and hashes (new names; A's originals untouched)

| Item | Path | sha256 |
|---|---|---|
| fixed kernel `#130` `Image.gz` | `/srv/tftp/xg-md/Image-fp-p0-wp9.gz` | `962cb62dadb54dec31c4a93dadd9d682db0ebb096be253cec71ade7be41dcf16` |
| pre-fix kernel `#129` (reference) | `/srv/tftp/xg-md/Image-fp-p0-wp7e.gz` | `98a2a1fd99fb1baa092af313ce7bb692b9769901ab4aa6f4bd3c606d11613f1e` |
| built `vmlinux` `#130` | `...linux-6.18.60-realdev/vmlinux` | `f2420203f78400a252460d673046e976bbb20eea78bf02dead68730f8c920c28` |
| debug DTB (WP8 638-B acceptance bootargs + `panic=0 panic_on_warn=0`) | `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` |
| fixed FIT | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp9.itb` | `59dfbc7a7fc72aafedc58c313098c7b97630905ba8313cfc66d35d9b80af9ee6` |
| pre-fix FIT (B1 recovery image) | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp8b.itb` | `d29cc849b0d086b6eccd1fb65e0d31f4bdd5ad2db8f0c59a2664bad275e18ed5` |
| pre-fix DTB | `/srv/tftp/xg-md/xg-md-fp-p0-wp8.dtb` | `b2c3e782bad88f789b1f1c7f4abecacbc0ea99d26fecf322ad80a8dc6884f1c2` |
| `addrconf.c` fix script | `work_wp9/wp9_apply_fix.py` | `24f1628d0a55120fc413039242ae6d6c0af63b805ebb85be11379e4fb421830c` |
| util ioctl helper source / binary | `work_wp9/wp9_util_ioctl.c` / `/srv/tftp/wp9/util_ioctl` | `6802da8b4480364182b71ae0a572ce709751cefdb3adcaae9d04476d1a53611d` / `316478fb9294b5f4fb70165f185c004d58afaf69c9274371efc9ba7fece34894` |
| crash capture (deterministic, pre-fix) | `staging/wp9/wp9-deterministic-crash-oops.log` | see `staging/wp9/SHA256SUMS.wp9` |
| fixed-image console log / marker | `staging/wp9/wp9-fixed-verify1.log(.marker)` | see `staging/wp9/SHA256SUMS.wp9` |
| final check / export | `staging/wp9/final-check.txt`, `final-export.rsc` | see `staging/wp9/SHA256SUMS.wp9` |

### 6. Boot budget, safety and final board state

- Power-on boots this session: 2 — one debug-boot (#129, `panic=0`) that first
  re-ran the MST sequence without crashing and then produced the deterministic
  oops, and one fixed-image (#130) verification boot. One crash reproduction
  used (budget 4). No `saveenv`, no flash write; relay power cycles only
  (RAM-only).
- Console/relay identities re-verified behaviourally before the first power
  action (SysRq `h` help from the running board on host ttyUSB0; relay
  power-on produced a clean `AN758X>` prompt).
- Final state: powered on running kernel `#130` (fixed) with the
  `panic=0` debug bootargs, RouterOS 7.26beta7 login up on 192.168.50.136,
  ping 3/3, `write-sect-since-reboot=0`, export diff empty, no test residue.

## WP9B — B3C1 macvlan `free_netdev` crash class + bonding reboot: initrd shipped non-ABI stock modules; RouterOS bonding `devname` contract (2026-11-29 08:00-08:45 UTC)

**Verdict: two defects, both in our image/module glue; zero frozen recovered
code, zero 6.18-mainline macvlan quirk.**

1. The macvlan `free_netdev` BUG is an ABI mismatch: the WP8 initrd shipped
   **48 stock modules built from the PON/OpenWrt 6.18.60 tree**, whose
   `struct net_device` is 0xc0 smaller (`netdev_priv` at 0x9c0) than our
   RouterOS-support kernel's (0xa80). Fixed by rebuilding all 48 from
   `linux-6.18.60-realdev` and repacking the initrd (WP9B).
2. The bonding STAB-GUARD reboot is RouterOS `net` requiring the MikroTik
   bonding **`devname=`** module parameter. The official 5.6.3 `bonding.ko`
   exports `parm=devname` ("Iface name") and creates the named bond at module
   init; stock 6.18 ignores it and creates `bond0`. Fixed by porting the
   3-line vendor parameter into our 6.18 bonding module (WP9C).

### 1. Captured stack and the exact BUG condition

B3C1 reproduced the same oops twice (`evidence/B3C1-CRASH-20261129T0706Z/`,
`evidence/B3C1-CRASH-MACVLAN-20261129T0719Z/`): `/interface/macvlan add
name=tc-macvlan interface=lan2`, after VLAN/VXLAN churn, `Comm: net` (32-bit
compat), kernel `#130`:

```
Kernel BUG at free_netdev+0x1f8/0x240
pc : free_netdev+0x1f8   lr : free_netdev+0x134
Call trace: free_netdev+0x1f8 <- rtnl_newlink+0x850 <- rtnetlink_rcv_msg
x25: 00000000ffffffea (-EINVAL)
```

Decode in the realdev `vmlinux`: `rtnl_newlink+0x84c/+0x850` is
`rtnl_newlink_create()`'s `if (err < 0) free_netdev(dev)` after
`ops->newlink()`; `free_netdev+0x1f8` is the `brk` of
`BUG_ON(dev->reg_state != NETREG_UNREGISTERED)`. `+0x1d0` defers
`NETREG_UNREGISTERING`, `0/5` take the `kvfree` path. So free_netdev was
called on a device still in `NETREG_REGISTERED`, after macvlan_newlink
returned -EINVAL.

### 2. Root cause: 0xc0 `struct net_device` ABI delta

`include/linux/netdevice.h` in the RouterOS-support tree adds
`l2mtu/mplsmtu` after `mtu`, three function pointers to `net_device_ops`
after `ndo_start_xmit`, and `struct fp_dev fp` before
`net_notifier_list`. `alloc_netdev_mqs` in the running `vmlinux` uses
`ALIGN(sizeof(struct net_device), NETDEV_ALIGN) = 0xa80`; the PON tree's
build uses `0x9c0` — a 0xc0 delta.

Hash classification of every 6.18.60 `.ko` in the WP8 initrd against both
build trees:

| class | count | meaning |
|---|---:|---|
| PON-tree build (mismatched) | 48 | macvlan, bonding, wireguard, 45 nft/netfilter/sched modules |
| realdev build (matched) | 40 | ppp, ebtables, udp_tunnel … (already ours) |
| vendor / PON-proprietary | 21 | recovered modules (packet_hook, switch, phy_helper, en7581_fp, vxlan2, traffic_gen …) built from the realdev tree; airoha PON .ko not loaded |

The shipped `macvlan.ko` is byte-identical to the PON tree build
(`cadd099a…`); its `macvlan_common_newlink` computes
`netdev_priv(dev) = dev + 0x9c0` (`add x22, x20, #0x9c0`), so it wrote
`struct macvlan_dev` over live `net_device` fields and read shifted fields.
The newlink then failed with EINVAL in a state the caller free_netdev()'d.
Our tree's `macvlan.ko` uses `#0xa80` and is correct against this kernel.
This is classification (a) — our kernel-support ABI/image assembly — not
(d) frozen recovered code.

Bonding was a second, independent contract gap: strings in RouterOS
`ros/nova/bin/net` are `tx_queues=1 devname=`,
`kernel/drivers/net/bonding/bonding.ko`, `bonding_masters`, `cmd-failed`.
The vendor hunk is in the GPL package
`gpl-7.25.1-src/.../2025-03-19/linux-5.6.3.patch` (~line 220204): it adds
`module_param(devname, charp, 0)` and calls
`bond_create(&init_net, devname)` in `bonding_init`. With stock bonding the
device is `bond0`, RouterOS cannot find its requested name, and the system
performs an **orderly userspace reboot** (`bonding: unknown parameter
'devname' ignored` then `reboot: Restarting system`, no oops, services
SIGTERM first) — the same behaviour recorded on the 7.23.8 baseline
(plan §3.3 STAB-GUARD).

### 3. Fix (no frozen module edited)

- **WP9B initrd:** rebuilt all 48 stock modules in
  `linux-6.18.60-realdev` (`make modules`, vermagic unchanged), replaced
  them at their exact initrd paths (`apply_wp9b_initrd.py`), repacked with
  the WP5 convention. Verified: exactly 48 content changes, 0 name/mode
  changes, `/ros/bndl/pon` digest unchanged.
- **WP9C initrd:** ported the vendor `devname` parameter to
  `drivers/net/bonding/bond_main.c` (3 edits: `static char *devname;`,
  `module_param(devname, charp, 0)` + `MODULE_PARM_DESC`, and
  `bond_create(&init_net, devname)`), rebuilt only `bonding.ko`. WP9C
  differs from WP9B in exactly one file.
- **Kernel #131:** rebuilt in the same tree (same code as #130; the version
  header was force-regenerated). WP9 debug DTB and bootargs kept
  (`panic=0 panic_on_warn=0`, `ros.netlater=10`).
- Files: `bond_main.c` sha256 pre `5ac38bf0…`, post `16005e43…`; diff
  `staging/wp9b/bond_devname.wp9b.diff`.

### 4. Verification on WP9C / kernel #131 (08:35-08:45 UTC)

Cold boot WP9C FIT; login ~60 s; `write-sect-since-reboot=0`; interface map
unchanged (ether2/ether3/lan2-4/pon1). Board-observed
`sha256sum` of the shipped modules via `ros.dbgsh=2222` confirms
macvlan `8bb7a222…` and bonding `b3ed4285…`.

| case | action (×3 rounds) | result |
|---|---|---|
| `TC-INTERFACE-MACVLAN` | `add name=tc-macvlan interface=lan2` → `print detail` → `remove` → `print` → `lan2` check → identity | **PASS 3/3**; no oops, CLI alive |
| `TC-INTERFACE-BONDING` | `add name=tc-bond slaves=lan2` → `print detail` → `monitor-slaves` (2 s bounded) → `remove` → `print` → `lan2` check → identity | **PASS 3/3**; `slaves=lan2`, `mode=balance-rr`; no oops, no reboot, CLI alive |

Post-run `/export terse` equals the B0 baseline (added/removed empty, no
`tc-` residue); `write-sect-since-reboot=0`; serial log
`wp9c-verify-console.log` has zero Oops/BUG/panic lines. Evidence:
`evidence/TC-INTERFACE-MACVLAN/wp9b/` and
`evidence/TC-INTERFACE-BONDING/wp9b/` (`transcript.txt`, `result.json`, 3
rounds each; record batch `WP9B` in `results.jsonl`). The first bonding
attempt is preserved as `.../wp9b-attempt1-monitor-syntax/`: it failed only
on an invalid `monitor-slaves … once` (the command is a continuous monitor);
no reboot occurred; the corrected run uses a 2 s bounded monitor.

### 5. Artifacts and hashes (new names; A's originals untouched)

| Item | Path | sha256 |
|---|---|---|
| kernel `#131` Image.gz | `/srv/tftp/xg-md/Image-fp-p0-wp9b.gz` | `f8977fe2d1fdb35760dd47e8f236d67c087bd260e51ad6492b2b1a83b4741dc6` |
| built `vmlinux` `#131` | `...linux-6.18.60-realdev/vmlinux` | `be4c0d871b34cd806d4a3145e7cd7f1778ab06ac22bffc7762efbf4a67b320a4` |
| WP9B initrd | `/home/free/xg-ros/build/initrd-fp-p0-wp9b.cpio` | `d72fb56723bfdea0271f2abed2c1fbf4863cd6828f2b04720594613a34658a8e` |
| WP9B FIT | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp9b.itb` | `beef168082e9e7174fece756e33e16aecb08f81fef0b2b174a94648a5116e89e` |
| WP9B ITS | `staging/wp9b/xg-md-fwdfast-p0-wp9b.its` | `463e3d915481d9e2fcd8b0b10a2930afbab8835afd4318c5d8c47cf756fc867c` |
| WP9C initrd | `/home/free/xg-ros/build/initrd-fp-p0-wp9c.cpio` | `d0b75f7a435eb4727a537d1e9d434b21351f39ff806eb3553f8cf427f0c26493` |
| **WP9C FIT (final)** | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp9c.itb` | `2d089b27608fe6aee6a7edeb937ee865e5f5d361653b3007ebd5344015e4a8bf` |
| WP9C ITS | `staging/wp9b/xg-md-fwdfast-p0-wp9c.its` | `1690c2cc4eeac000e89dda058052dd101e292375743727c334a38b4c33b0084d` |
| debug DTB (unchanged) | `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` |
| `macvlan.ko` (realdev build) | initrd `…/kernel/drivers/net/macvlan.ko` | `8bb7a2223779011166a3a131a650aed8e8a6e89bf24a3493f80e5a0f7b214294` |
| `bonding.ko` WP9B (realdev) | initrd | `99de4d3a297defeb11b6f33c36243dd85b2df41831ea8b62621807c82c572d0e` |
| `bonding.ko` WP9C (devname) | initrd | `b3ed42855fd71bff67fa3bdea86b0d2b49c6ed8d67e4ed0674474755ae78544a` |
| initrd replacement script | `staging/wp9b/apply_wp9b_initrd.py` | `37a3b32a1b932d343a661474a9c5db45e3f2b44979346361e4dd25841ee83b62` |
| bonding devname diff | `staging/wp9b/bond_devname.wp9b.diff` | `28fe3e7e52fbc8bc85aa79e6a67a36e18981c6ca56b3c233a8e91215d9cf30d7` |
| verify script | `work/cli_test_726/tools/wp9b_verify.py` | `dfd665987bd3d1c791c55a0b716520fd16e5640701da9cc19f770eadf943dca8` |
| WP9B boot / recovery / WP9C boot logs | `/home/free/real/wp9b/wp9b-boot.log`, `wp9b-recover-bonding.log`, `wp9c-boot.log` | `c6615761…`, `f86d0100…`, `c321e29e…` |
| WP9C verification console | `/home/free/real/wp9b/wp9c-verify-console.log` | `30a460d695fda2b1941c98676c4e52d6add1a92833030c3a2aebe7f89985452a` |
| bonding-reboot serial window | `staging/wp9b/evidence-bonding-reboot/` | `4498349…` (window), full log `5e026033…` |

### 6. Board state, safety, residual

- Power-on boots this session: WP9B, the bonding STAB reproduction (WP9B,
  userspace-initiated `reboot: Restarting system`, no oops), WP9B recovery,
  WP9C. No `saveenv`, no flash write (`write-sect-since-reboot=0` at every
  checkpoint); relay power cycles only (RAM-only).
- Console/relay behaviourally verified; serial capture left running
  (`/home/free/real/wp9b/wp9c-verify-console.log`, then the B3C2 session
  log).
- Residual (not exercised): the vendor bonding also calls `switch_bond_add/
  del/set_state` (`symbol_get`) for switch offload and adds promiscuity/
  l2mtu handling; stock 6.18 bonding works in software and the CLI case is
  green, but switch-level LAG offload is not implemented. `devname` only
  affects the first bond created after module load (RouterOS uses netlink
  for subsequent bonds). Neither blocks B3C2/B4.


## WP10 — B4/C5 open crash classes: BR-03, XFRM and PPP fixed; queue-simple blocked in RouterOS net (2026-11-29 12:40-14:05 UTC)

**Verdict: three of the four OPEN crash classes are root-caused and fixed in
our layers (packet_hook ownership, kernel config, initrd module ABI) and
verified on the real board. The fourth class (queue-simple orderly reboot)
was traced to a missing vendor `sch_rate` qdisc — now reconstructed and
preloaded — but RouterOS `net` still aborts in its userspace simplequeue
provider before any kernel qdisc request; the remaining candidate is the
vendor-patched `sch_htb` ABI, whose port is a behaviour-changing kernel work
item and is reported for authorization. Board left clean, kernel #132,
WP10b FIT, `write-sect=0`, export diff vs B5 empty, serial capture running.**

### 1. BR-03 bridge RX double free — fixed in OUR packet_hook ownership seam

Captured stack (B4, kernel #131):

```
Kernel BUG at kmem_cache_free+0x284/0x2a0
kfree_skbmem <- sk_skb_reason_drop <- br_handle_frame
  <- __netif_receive_skb_core <- fast_path_rx_slow[packet_hook]
  <- switch_rx_fast[switch] <- en7581_qdma_rx_process[en7581_fp] (NAPI)
```

`kmem_cache_free+0x284` is SLUB `set_freepointer()`'s
`BUG_ON(object == fp)` (double free), reached with the skb shell already at
the per-CPU freelist head.

**Root cause.** Vendor bridge2's `br_handle_frame()` keeps ownership of the
skb in the non-forwarding/STP branch: after `br2_custom_packet_hook_rx(skb)`
it falls through to `kfree_skb_reason(skb, SKB_DROP_REASON_BRIDGE_INGRESS_STP_STATE)`.
The vendor `custom_packet_hook_rx()` is reference-balanced: it takes a
reference (`skb_get`) before working on the skb and releases it at the end,
so it never steals the caller's reference. Our reconstructed
`packet_hook/main.c:custom_packet_hook_rx()` instead called `consume_skb(skb)`
with no matching `skb_get`, dropping the bridge's reference; the caller's
drop then freed the same sk_buff again. The RSTP carrier toggle makes an
IPv4 frame arrive on a port that is still blocking/listening, which is
exactly the branch that calls the hook (the `br0: port ... entered
blocking/listening` lines are visible in the B4 serial window).

**Fix (our module, no frozen code change).** Removed the `consume_skb(skb)`
line; the hook now only copies the frame with `skb_to_fp_buf()` and
re-injects the copy, leaving the caller's skb alive for bridge2 to free.
Diff: `staging/wp10/packet_hook_ownership.wp10.diff` (single hunk).
The rebuilt module differs from the WP9D one only in
`custom_packet_hook_rx` symbol size (0x64 -> 0x50); all other 610 symbols are
byte-identical, so no unrelated source drift was introduced.
`packet_hook.ko` sha256 `5f0a4793661b00c76815daefc66197fbf2e84055645bba962e925c596cf4195a`
(was `07aac382dd29...`).

**Verification.** Fresh WP10b boot, `IT-BR-03` corrected for RSTP
forward-delay (the B4 plan polled after 5 s; RSTP needs 15 s listening +
15 s learning):

| check | result |
|---|---|
| RSTP bridge lan2/lan3 + br-test 192.168.70.1/24 | address valid (no INVALID flag), kernel `br0` UP |
| first board->peer ping after bridge creation | **received=1 after 31.1 s** (convergence) |
| port monitor lan3 | role=designated-port, forwarding=yes, edge=yes, hw-offload-group=switch1 |
| peer eth4 carrier down -> up | board alive; no oops/BUG/panic |
| first board->peer ping after carrier up | **received=1 after 26.7 s** (re-convergence) |
| 5 x ping burst immediately after the warm-up | 0/5 (pre-existing IT-BR-01 peer->board burst loss, unchanged) |
| board identity after teardown | `ax3-lab`; `write-sect-since-reboot=0` |
| dmesg | no Oops/BUG/panic (only the known boot `dev_add_pack` WARNING and the command line) |

The crash class is closed. The rapid-burst loss is the pre-existing
IT-BR-01 defect (B4: board->peer 3/3, peer warm-up 1/1, burst 0/3); the WP10
fresh-boot IT-BR-01 spot-check reproduced that baseline exactly, so the
ownership fix did not regress plain bridging.

### 2. XFRM compat oops/warning — fixed by removing the arm64-inapplicable compat translator

Captured signature (B4, kernel #131, 32-bit `ipsec` task):

```
WARNING: CPU: 1 PID: 2892 at xfrm_alloc_compat+0x4ac/0x520
xfrm_alloc_compat <- xfrm_send_policy_notify <- km_policy_notify
  <- xfrm_add_policy <- xfrm_user_rcv_msg <- netlink_unicast ...
```

Faulting check: `WARN_ON_ONCE(src_len != payload + 4)` for
`XFRM_MSG_NEWPOLICY`; registers `x26=0xac (payload+4)`, `x27=0xa8 (src_len)`.

**Root cause.** `net/xfrm/xfrm_compat.c` assumes the x86 compat ABI in which
`compat_u64` is 4-byte aligned, so `compat_xfrm_userpolicy_info` is 4 bytes
smaller than the native struct. On arm64 `compat_u64` is 8-byte aligned
(`CONFIG_COMPAT_FOR_U64_ALIGNMENT` is x86-only), so the compat struct has
the same size as native (payload = src_len = 0xa8); the `payload + 4`
sanity check is false on arm64. The receive path is already gated by
`IS_ENABLED(CONFIG_COMPAT_FOR_U64_ALIGNMENT)` (false on arm64), but the
send/notify translator runs for every notification whenever
`CONFIG_XFRM_USER_COMPAT` is enabled. The vendor 5.6.3 config has
`CONFIG_XFRM_USER_COMPAT` unset; 32-bit xfrm messages are processed natively
and arm32/arm64 layouts match (no pointers; u64 8-byte aligned on both).

**Fix.** `CONFIG_XFRM_USER_COMPAT=n` in the RouterOS-support kernel
(kernel #131 -> #132). `xfrm_compat.o`/`xfrm_alloc_compat` disappear from
the image; the 32-bit `ipsec` process uses the native layouts, exactly as
on the vendor kernel. Kernel `Image.gz` sha256
`f0838614b349687b2c3a65d4dc118cab64167cee56d7dcda86e923e8aa3f815a`,
`vmlinux` `7752ab64a6867e1e585be5297556b4e6f0e095594afa60cf33527dca6d320d79`,
`UTS_VERSION "#132 SMP Sun Nov 29 12:59:06 UTC 2026"`.

**Verification.** `/proc/kallsyms` grep for `xfrm_alloc_compat` = 0;
`/ip ipsec profile/peer/identity/proposal/policy add` (the exact B4 command
sequence) accepted; `policy print detail` shows the policy; dmesg contains
no xfrm warning (only the known boot `dev_add_pack` WARNING); board alive.
The policy-add path is functional; no IKE responder exists in the lab, so
the SA data plane remains E as before.

### 3. PPP compat fatal oops — fixed by rebuilding the stale PON-tree ppp_generic.ko

Captured signature (B4, kernel #131, 32-bit `ppp-worker`):

```
Unable to handle kernel paging request at virtual address cccccccc000000b0
pc : ppp_unattached_ioctl.constprop.0+0x2c [ppp_generic]
     (ldr x0, [x0, #112] ; x0 = net)
lr : ppp_ioctl+0x520
ppp_compat_ioctl <- __arm64_compat_sys_ioctl
x0 = cccccccc00000040 ; fault = x0 + 0x70
```

**Root cause.** The WP9D initrd shipped the PON-tree `ppp_generic.ko`
(`6d8bdbde...`), built against a `task_struct` without
`CONFIG_DETECT_HUNG_TASK_BLOCKER`'s `unsigned long blocker` field. The
RouterOS-support kernel's task_struct has `nsproxy` at offset 1792; the PON
build reads offset 1776 (`current->nsproxy` candidate), which in the
realdev layout is the new blocker/padding field holding
`0xcccccccc00000018`. `ppp_ioctl()` then passes that as `net` to
`ppp_unattached_ioctl()`, which faults at `net->user_ns` (+0x70).
WP9B's hash-based sweep missed this module because the realdev build did
not exist yet when the WP9D initrd was packed.

**Fix (initrd/our module layer).** Path-based audit of every `.ko` under
`ros/lib/modules/6.18.60/` in the exact WP9D cpio against the realdev tree;
13 modules replaced (ppp_generic, pppoe, pppox, slhc, udp_tunnel,
ip6_udp_tunnel, nf_flow_table, nf_tables, nft_ct, act_mirred, act_skbedit,
and both 6.18 packet_hook copies), while 47 entries matching our own
out-of-tree builds (ebtables, cls_fw, recovered modules) were preserved.
`ppp_generic.ko` sha256
`87575cc1bc348e4c9658963d3ef5517c4ea4930b9ac0e59902fd37e6ebdfbc7f`
(PON `6d8bdbde...`).

**Verification.** Board-observed `sha256sum` of
`/ros/lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` =
`87575cc1...`; a real PPPoE session attempt from the OpenWrt peer
(`pppd plugin rp-pppoe.so eth4 ...` against the board's PPPoE server on
lan3, the exact B4 trigger) no longer faults: `/ppp active print detail`
returns, the board stays alive, dmesg has no `ppp_unattached`/Oops/panic.
The session itself still does not establish (peer `ppp0` DOWN, ping 0/3) —
a separate functional PPPoE/L2 issue, not a crash class.

### 4. Queue-simple orderly reboot — sch_rate reconstructed/preloaded; RouterOS net still aborts (OPEN/BLOCKED)

Captured signature (B4 and WP10):

```
net/simplequeues:1 wr 106
net/simplequeues:-2 wr 15
read failed (EOF)  [kernel] reboot: Restarting system   (no oops/panic)
```

**Investigation.** RouterOS `net`'s lazy module loader builds
`/lib/modules/<uname release>/` + relative path and resolves it with
`nv::findFile()` (scans `/pckg/<pkg>/...`, then the literal path). The
simple-queue qdisc is the MikroTik `sch_rate` module (`net/sched/sch_rate.ko`);
it was absent from the initrd and its source is not in the GPL drop. We
reconstructed `sch_rate.ko` for 6.18 from the vendor 5.6.3 binary
(`staging/wp10/sch_rate.c`): single implicit class, internal pfifo child,
raw u32 `TCA_OPTIONS` rate, token bucket with the vendor refill/clamp
arithmetic, vendor class dump/graft/walk/change/delete semantics, qdisc id
`rate`; sha256 `3c7ae0f83e85290afed58051d030a5801f7465ab3afe4382d7755859129c6383`.
It loads cleanly on the board (`sch_rate: registered, ret=0`) and is now
preloaded at boot, together with the stock `sch_htb`, via
`ros.insmod=...,/sch_rate.ko,/sch_htb.ko` (staged at `ros/sch_rate.ko`,
`ros/sch_htb.ko`, and both module roots).

**Result.** The reboot persists even with (a) sch_rate/sch_htb loaded and
(b) the queue add as the **first** configuration action on a fresh boot, with
no prior bridge/PPP/IPsec churn. No `sch_rate: init`/`rate_init` or HTB
qdisc request reaches the kernel; the `net/simplequeues` provider returns
its 15-byte error and `net` exits, after which `/nova/bin/loader` performs
the orderly reboot. This is a RouterOS-userspace abort before kernel qdisc
programming, not a missing module at the path level.

**Remaining candidate / blocker.** The vendor kernel carries a heavily
patched `sch_htb` (GPL `linux-5.6.3.patch`: `TCA_HTB_BTAB` inserted at 3,
`TCA_HTB_CTAB/RTAB/DIRECT_QLEN` shifted to 4/5/6, `struct tc_htb_opt` gains
`burst`, `bbuffer`, `thr_ceil`, `thr_burst`, `interval`, plus burst classes
and rate measurement). Stock 6.18 HTB cannot parse that ABI (it would read
the vendor CTAB as RTAB and the vendor RTAB as DIRECT_QLEN). The 7.23.8
baseline had the same `/queue simple` STAB defect. Porting the vendor HTB
hunk is a large, behaviour-changing kernel work item; per the freeze/change
rule this is **stopped for authorization** (or the alternative is a
RouterOS `net` provider gate/ABI patch, also outside the kernel-support
layer). No frozen recovered code was modified.

### 5. Verification summary

| case | pre-WP10 | WP10 result | evidence |
|---|---|---|---|
| `IT-BR-03` | FAIL-STAB (bridge RX double free, board reset) | **PASS for the crash class**: no oops; RSTP convergence 31.1 s pre / 26.7 s post carrier toggle; port role/state transitions; warm-up traffic recovers; rapid-burst peer->board loss is the pre-existing IT-BR-01 defect | `staging/wp10/verify-br03b.json`, `console-wp10b-final-clean.log` |
| `IT-VPN-01` (XFRM) | FAIL-STAB warning (`xfrm_alloc_compat`) | **FIXED**: policy add accepted, no warning, board alive | `staging/wp10/verify-vpn.json` |
| `IT-VPN-01` (PPP) | FAIL-STAB fatal (`ppp_unattached_ioctl`) | **FIXED**: real session attempt no longer faults/panics; `/ppp active` returns; session itself not established (functional PARTIAL) | `staging/wp10/verify-vpn.json` |
| `TC-QUEUE-SIMPLE` | FAIL-STAB (orderly reboot) | **OPEN/BLOCKED**: sch_rate reconstructed+preloaded; net provider aborts before kernel qdisc request; vendor HTB ABI/authorization needed | `staging/wp10/verify-queue.json`, `console-wp10b-vpn-queue.log` |
| `IT-BR-01` (regression) | PARTIAL | unchanged: board->peer 1/1+3/3; peer warm-up 1/1; peer 3-ping burst 0/3 | `staging/wp10/verify-br01.json` |
| `IT-BR-02`, `IT-FW-01` (regression) | PARTIAL / PASS | not re-run in WP10 (6-boot budget); the WP10 changes touch only the non-forwarding bridge RX hook, the xfrm compat translator, and PPP/module ABI | — |

### 6. Artifacts and hashes (new names; WP9D/B5 artifacts untouched)

| item | path | sha256 |
|---|---|---|
| kernel #132 `Image.gz` | `/srv/tftp/xg-md/Image-fp-p0-wp10.gz` | `f0838614b349687b2c3a65d4dc118cab64167cee56d7dcda86e923e8aa3f815a` |
| built `vmlinux` `#132` | `...linux-6.18.60-realdev/vmlinux` | `7752ab64a6867e1e585be5297556b4e6f0e095594afa60cf33527dca6d320d79` |
| WP10b initrd | `/home/free/xg-ros/build/initrd-fp-p0-wp10b.cpio` | `6716a6a9e0130a3b49e33dadae6d932e95f99fae59a1826937f5fc1384645c01` |
| **WP10b FIT (final)** | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp10b.itb` | `ffd13a1e79c794979fb0d156b06a4ab25d0ddb447faa75c60e7671d4d40dee81` |
| WP10b ITS | `staging/wp10/xg-md-fwdfast-p0-wp10b.its` | `7e1cbf0465faf47b4571310a6f2fcc5fdf1e032594d7e3bfb8f2a108f33c4529` |
| debug DTB (unchanged) | `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` |
| `packet_hook.ko` (BR-03 fix) | `.../fwdfast_kmod/packet_hook/packet_hook.ko` | `5f0a4793661b00c76815daefc66197fbf2e84055645bba962e925c596cf4195a` |
| `sch_rate.ko` (reconstruction) | `.../work/wp10/sch_rate/sch_rate.ko` | `3c7ae0f83e85290afed58051d030a5801f7465ab3afe4382d7755859129c6383` |
| `ppp_generic.ko` (realdev) | initrd `…/kernel/drivers/net/ppp/ppp_generic.ko` | `87575cc1bc348e4c9658963d3ef5517c4ea4930b9ac0e59902fd37e6ebdfbc7f` |
| initrd audit manifest | `staging/wp10/initrd-wp10-manifest.json` | see `staging/wp10/SHA256SUMS.wp10` |
| packet_hook ownership diff | `staging/wp10/packet_hook_ownership.wp10.diff` | see `SHA256SUMS.wp10` |
| sch_rate source / Makefile | `staging/wp10/sch_rate.c`, `staging/wp10/Makefile` | see `SHA256SUMS.wp10` |
| initrd patcher / verify driver / boot driver | `staging/wp10/wp10_patch_initrd.py`, `wp10_verify.py`, `wp10_boot.pl` | see `SHA256SUMS.wp10` |
| console captures | `staging/wp10/console-wp10b-{vpn-queue,capture,final-clean}.log` | see `SHA256SUMS.wp10` |
| per-phase results | `staging/wp10/verify-{status,br01,br03,br03b,vpn,queue,final}.json` | see `SHA256SUMS.wp10` |

### 7. Boot budget, safety and final board state

- Image boots this session: 6, the full 6-boot budget — WP10 #1 (13:04,
  diagnostics, queue reset), WP10 #2 (13:24, fresh BR-01, queue reset),
  WP10b #3 (13:36, BR-03 convergence, queue reset), WP10b #4 (13:46, VPN +
  queue reset), WP10b #5 (13:51, queue-first reset), WP10b #6 (13:54,
  final clean boot with BR-03b and the acceptance checks). Two U-Boot
  `bootm` attempts were rejected (`fdt overwritten`) before the kernel
  started and did not consume an image boot. No `saveenv`, no flash
  writes; relay power cycles only (RAM-only); `write-sect-since-reboot=0`
  at every checkpoint and at the end.
- Final image: WP10b FIT, kernel `#132` (`CONFIG_XFRM_USER_COMPAT=n`),
  initrd built from the exact WP9D cpio with the 13-module ABI audit,
  packet_hook BR-03 fix, sch_rate/sch_htb preload.
- Final state (2026-11-29 14:01 UTC): identity `ax3-lab`, uptime 5m46s,
  `write-sect-since-reboot=0`, `/export terse` vs the B5 final export
  **added 0 / removed 0** (11 normalized statements), residue checks clean,
  dmesg has no Oops/BUG/panic (only the known boot `dev_add_pack` WARNING
  and command-line `panic=0`), serial capture running
  (`/home/free/real/wp10/wp10-final-console.log`, container
  `cat /dev/ttyACM1`), SSH and `ros.dbgsh=2222` up.

## WP11 — vendor sch_htb ABI ported; queue-simple crash FIXED; provider gate was the missing vendor imq device model (2026-11-30 00:55-02:05 UTC)

**Verdict: the `TC-QUEUE-SIMPLE` crash class is fixed. Kernel #133 carries the
vendor MikroTik sch_htb ABI (`TCA_HTB_BTAB` at 3, shifted CTAB/RTAB/DIRECT_QLEN,
72-byte `tc_htb_opt`) and the official RouterOS 7.26beta7 `/nova/bin/net`
`RTM_NEWQDISC`/`RTM_NEWTCLASS` messages are accepted and parsed field-for-field
(dmesg evidence below). The pre-kernel abort that WP10 saw was NOT the HTB ABI:
`net` probes `imq0..imq23` (3 types x max(8, ncpu) devices from the vendor
`drivers/net/imq.ko`) before programming any qdisc, and SIGABRTs when none
exist (`signal=6`, RouterOS crash log captured). A netdev-level `imq.ko`
reconstruction (24 devices, vendor setup/feature/ops, self-retained so the
RouterOS `moduler` startup pass cannot unload it) removes the gate: on a fresh
WP11d boot the exact first config action
`/queue simple add name=tc-q target=lan2 max-limit=10M/10M` succeeds in 0.2 s
with no manual step, and TC-QUEUE-SIMPLE x2, TC-QUEUE-TREE and IT-FW-01 pass.
The QoS **data plane** is still open: traffic is not redirected into the
imq-attached HTB engines because the vendor imq netfilter hooks,
linear/fw lockless-classify provider and `Qdisc_ops.enqueue_classified` are
not present in 6.18; queue counters stay 0 and measured throughput is unshaped.
`IT-QOS-01` therefore remains PARTIAL.**

### 1. Vendor ABI delta (GPL 7.25.1 `linux-5.6.3.patch` + UAPI)

`include/uapi/linux/pkt_sched.h`, `struct tc_htb_opt` 44 -> 72 bytes:

| off | field | vendor net fills |
|---:|---|---|
| 0 | `rate.cell_log` | 3 (rest of ratespec zero) |
| 8 | `rate.rate` | bytes/s (limit-at; normalised >= 32) |
| 12 | `ceil.cell_log` | 3 |
| 20 | `ceil.rate` | bytes/s (max-limit; 1,250,000 = 10 Mbit/s) |
| 24 | `burst.cell_log` | 3 |
| 32 | `burst.rate` | bytes/s (0 when burst disabled) |
| 36 | `buffer` | PSCHED ticks, computed from bucket size |
| 40 | `cbuffer` | same value |
| 44 | `bbuffer` | same value |
| 48 | `quantum` | 0 |
| 52 | `level` | 0 |
| 56 | `prio` | configured priority - 1 (e.g. 7) |
| 60 | `thr_ceil` | burst threshold |
| 64 | `thr_burst` | burst threshold |
| 68 | `interval` | burst measurement interval (x HZ / 16) |

Enum insertion (vendor 5.6.3 base): `TCA_HTB_BTAB` = 3, so
`CTAB=4, RTAB=5, DIRECT_QLEN=6, RATE64=7, CEIL64=8, PAD=9`. 6.18's extra
`TCA_HTB_OFFLOAD` shifts to 10 (adaptation). `tc_htb_xstats` is unchanged by
the vendor patch.

Official-net attribute sequences (REA corpus, see §2):

* root qdisc: `RTM_NEWQDISC` (0x24) flags 0x601, `TCA_KIND="htb"`,
  `TCA_OPTIONS` = { `TCA_HTB_INIT`(2) 20-byte `tc_htb_glob`
  {version=3, rate2quantum=10, defcls=0, debug=0, direct_pkts=0},
  `TCA_HTB_DIRECT_QLEN`(6) u32=50 }.
* class: `RTM_NEWTCLASS` (0x28) flags 0x601, `TCA_OPTIONS` = {
  `TCA_HTB_PARMS`(1) 72-byte `tc_htb_opt`, `TCA_HTB_RTAB`(5) 1024 B,
  `TCA_HTB_CTAB`(4) 1024 B, `TCA_HTB_BTAB`(3) 1024 B }, plus a trailing
  root-level 2-byte attr type 5 (ignored by the kernel).
* leaf: `RTM_NEWQDISC` kind `"rate"` with a raw 4-byte `TCA_OPTIONS`
  (bytes/s), parent = classid.

On stock 6.18 this cannot work: attr 5 (a 1024-byte table) is
`TCA_HTB_DIRECT_QLEN` (NLA_U32) -> EINVAL; `TCA_HTB_PARMS` 72 B vs the stock
44-byte policy -> EINVAL.

### 2. Official-binary analysis (REA corpora, not ad-hoc disassembly)

Primary evidence is the existing server-side REA per-function corpora
(`work/pseudocode_user/nova__bin__net/`, sha fc7ab1e5..., and
`work/pseudocode_user/lib__libumsg.so/`):

| function | corpus file | finding |
|---|---|---|
| FUN_00094240 | `functions/0x94240.c` | builds `RTM_NEWQDISC` kind "htb"; glob {3,10,0,0,0}; DIRECT_QLEN attr 6 = 50 |
| FUN_00093fb8 | `functions/0x93fb8.c` | builds `RTM_NEWTCLASS`; PARMS length 72; RTAB/CTAB/BTAB types 5/4/3, 1024 B each |
| FUN_000943f0 | `functions/0x943f0.c` | builds `RTM_NEWQDISC` kind "rate", 4-byte raw TCA_OPTIONS |
| FUN_00099774 | `functions/0x99774.c` | `addHTBNode()` (queuemanager.cpp): creates root htb + builds the 72-byte opt from 64-bit rates and bucket size |
| FUN_0009acf8/0x9af54 | `functions/0x9af54.c` | rate-install timer: `insmod("net/sched/sch_rate.ko","")`; any nonzero result -> print + `exit(1)` |
| insmod | `lib__libumsg.so/functions/0x52c40.c` | `uname()` -> `/lib/modules/<release>/<path>`, `nv::findFile`, `finit_module`; returns -1 even for EEXIST |
| nv::findFile | `lib__libumsg.so/functions/0x52a6c.c` | scans `/pckg/<pkg>/...`, falls back to the literal path |

Objdump was used only for cross-checks (string/PLT address resolution, insert
lengths r3=0x48/0x400, ioctl constants and the insmod call-site inventory).

### 3. Kernel port and adaptations (kernel #133)

Files: `net/sched/sch_htb.c`, `include/uapi/linux/pkt_sched.h`;
diff `staging/wp11/htb_vendor_abi.wp11.diff`.

Ported vendor hunks: extended `tc_htb_opt`/enum; `HTB_RATEMEASURE`/
`HTB_RATESHIFT`, `burst_class_count`; `htb_class` fields (`actual_ceil`,
`burst`, `acbuffer`/`bbuffer`, `dead`, `dev`, thresholds, rates ring,
`burst_timer`, `qdisc`); `htb_lowater()` -> acbuffer; `htb_accnt_ctokens()` ->
actual_ceil; burst timer with ceil/burst switching and deferred free;
`htb_dump_class()` options dump disabled (vendor `#if 0` behaviour);
`htb_destroy_class()` timer/dead cleanup; `htb_change_class()` burst
precompute/thresholds/bbuffer/timer, `ewma_log=0`, dead init, `cl->qdisc`,
vendor ctokens dead-store; `htb_walk()` classid-based skip/count;
module-exit wait for burst classes.

Adaptations (all marked ADAPT in the diff):

* 6.18 timer API names: `timer_container_of()` and `timer_delete()`.
* `measure_interval == 0` clamped to `HZ / 16` (vendor leaves jiffies+0,
  a timer storm).
* `htb_walk()` keeps the vendor arg->fn/classid semantics instead of 6.18's
  `tc_qdisc_stats_dump()`.
* Not ported (separate vendor core ABI, not needed for configuration):
  `Qdisc_ops.enqueue_classified`/`dump_stats_ext`, `htb_enqueue_classified`/
  `htb_classify_more`, the global `qdisc_pkt_len` change. 6.18's
  `htb_dequeue()` already decrements the root backlog, so the vendor extra
  `qdisc_qstats_backlog_dec(cl->qdisc, skb)` is not duplicated.
* Evidence prints (`pr_info("htb: WP11 init/class ...")`) were added for the
  verification below; they are the only behavioural-free additions.

### 4. Provider gate: the missing vendor imq device model

* WP10's preloaded `sch_rate.ko` was itself a trap: libumsg `insmod()` returns
  `finit_module()`'s -1 on EEXIST and net's rate timer exits(1) on nonzero.
  WP11 therefore does **not** preload `sch_rate.ko` (staged only).
* armstrace (ARM32, run from the initramfs) on `net` during the failing add
  captured: `open /lib/modules/6.18.60/drivers/net/imq.ko -> -2`, then
  `SIOCGIFFLAGS@imq0..imq23 -> ENODEV`, then `writev(fd 2, iov=2, 69 B)`,
  `open /dev/log244`, `--- signal=6 ---`, `pc=0xf7afea1c` (libc), and the
  RouterOS loader line `critical peer died, reboot`. The crash log (recovered
  from the serial trace, `staging/wp11/wp11-crash-log244.txt`) proves a
  userspace SIGABRT, not an insmod exit and not the HTB ABI.
* Root cause: the vendor kernel ships `drivers/net/imq.ko`; official net
  requires its devices as queue attach points. Source is in the GPL drop
  (`2025-03-19/imq/imq.c`), but it depends on vendor-only core
  (`skb_bin`, `skb->okfn`, `linear_lockless_classify`, `fw_lockless_classify`,
  `nf_hook` prio `NF_IP_PRI_IMQ`, `Qdisc_ops.enqueue_classified`).
* WP11 reconstruction `staging/wp11/imq.c` (`imq.ko`, GPL) reproduces the
  vendor **device model** 1:1: `IMQ_TYPE_MAX=3`, `count=max(8, ncpu)=8`, 24
  devices `imq0..imq23`, `ARPHRD_VOID`, MTU 16000, `tx_queue_len=0`,
  `IFF_NOARP`, vendor feature set, `ndo_open/stop/start_xmit`. `start_xmit`
  currently frees the frame (the redirection data plane is the open item).
  RouterOS `moduler` unloads modules it did not load during its startup pass;
  the module takes a self-reference (`try_module_get`) so delete_module returns
  -EBUSY and the devices persist (verified: refcount 1 after moduler).
* `sch_rate.ko` was rebuilt from the WP10 source for #133
  (`a6718f8e...`) and staged at all 6.18.60 module paths but not preloaded.

### 5. Verification (kernel #133, WP11d, 4 boots total)

| check | result | evidence |
|---|---|---|
| boot WP11d `xg-md-fwdfast-p0-wp11d.itb` | kernel `6.18.60 #133 SMP`, FIT members load, no Oops | `wp11-boot4-console.log` |
| imq preloaded at init | `imq: registered 24 imq0..imq23 (types=3, self-retained)`; survives moduler; 24 netdevs; imq8 ifindex 25 | dmesg / `/sys/class/net` |
| modules before add | `sch_htb` loaded; `sch_rate` absent (avoids EEXIST trap) | `/proc/modules` |
| **exact first config action** `/queue simple add name=tc-q target=lan2 max-limit=10M/10M` | **SUCCESS in 0.2 s**, board alive, no reboot | `verify-final-first.json` |
| queue print | entry present: target=lan2, max-limit=10M/10M, queue=default-small | same |
| kernel ABI evidence | `htb: WP11 init version=3 r2q=10 defcls=0 direct_qlen=50`; classes `10000 rate=4294967295`, `10002/10003 rate=32 ceil=1250000 burst=0 buffer=1562500 cbuffer=1562500 bbuffer=1562500 prio=7` | dmesg (boot 3 and boot 4) |
| TC-QUEUE-SIMPLE x2 (campaign command, target=lan3) | **PASS** both rounds (add ok, print detail correct, remove ok) | `verify-campaign-simple-{1,2}.json` |
| TC-QUEUE-TREE | **PASS** (add/print/remove) | `verify-regress.json` |
| IT-FW-01 spot | **PASS** (filter add/print/remove) | `verify-regress.json` |
| Oops/BUG/panic | 0 | dmesg |
| write-sect-since-reboot | 0 | final resource print |
| final export vs WP10 final | **0 added / 0 removed** (10 statements; the transient `/system keymat-provider` default object, a known non-tc drift recorded across the B3C2 transcripts, was removed) | `final-export.rsc`, `wp11_export_diff.py` |
| real shaping (peer eth4 RX counters, UDP blast) | **NOT ACHIEVED**: unshaped 176,407,662 B vs 346,160,832 B with a 10M queue; queue counters 0 | `wp11-live3-console.log`, peer measurements |

### 6. Remaining blocker (data plane, precise)

The HTB qdiscs are attached to imq devices (trace: `DELQDISC`/`GETTCLASS`
ifindex 49 = imq8; a second engine 4: is created for the lan3 queue). Egress
traffic on the real device never enters them because:
1. vendor `imq.ko` registers `NF_INET_LOCAL_IN`/`POST_ROUTING` hooks
   (`NF_IP_PRI_IMQ`) that redirect skbs into the imq qdisc;
2. classification uses the vendor lockless classifiers
   (`linear_lockless_classify`/`fw_lockless_classify`) fed by
   `Qdisc.lockless_classify_arg` and the exported `dev_lockless_classify`;
   the GPL patch only defines/exports the pointer, the provider is an
   out-of-tree RouterOS module not in the GPL drop;
3. enqueue uses `Qdisc_ops.enqueue_classified`, which our sch_htb port
   intentionally does not add (core ABI change) and nothing calls.

Porting those three pieces (plus `skb_bin`/`okfn` reinjection) is a separate
data-plane work item. Until then `/queue simple` configures correctly but does
not shape; `IT-QOS-01` stays PARTIAL.

### 7. Artifacts and hashes

| item | path | sha256 |
|---|---|---|
| kernel #133 `Image.gz` | `/srv/tftp/xg-md/Image-fp-p0-wp11.gz` | `34d944b49460323c702ebf0eb89c2ac9841e2ac223f0abd6fae65e34d5952b03` |
| `vmlinux` #133 | `.../linux-6.18.60-realdev/vmlinux` | `76f0c8e9e0fc2e0484607f05956dfc8374afe4b97c24c44352e3b85a8ae2782a` |
| `sch_htb.ko` (vendor ABI + evidence prints) | `.../linux-6.18.60-realdev/net/sched/sch_htb.ko` | `b5598275276d6eef51061d660d72d806dd2decdb49b01ee928f8090a08503e9f` |
| `sch_rate.ko` (rebuilt for #133) | `work/wp11/sch_rate/sch_rate.ko` | `a6718f8ee0d8641d697b4b10e7ead0df97ac2c9a3fa338995f5bff06e4c386b0` |
| `imq.ko` (vendor device model, self-retained) | `work/wp11/imq/imq.ko` | `638571ff269000cd8593251c12812079273bf61abd2158a54af1d72dbf2f3e10` |
| WP11d initrd | `/home/free/xg-ros/build/initrd-fp-p0-wp11d.cpio` | `05d54b423966a54d8c3a676738b7d931a6b8122bda6609a50448c1bfbcf57905` |
| **WP11d FIT (final)** | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp11d.itb` | `0e1cf3a411c3ba14b2249429d77b87c803f63f4e057b64615eca719dce36d428` |
| WP11d ITS | `/home/free/xg-ros/build/xg-md-fwdfast-p0-wp11d.its` | `4f7568830342a3e0ca1e1b7b355959307a773cb1a83c5f83acd681d033e66194` |
| bootargs (no sch_rate preload, +imq) | `/home/free/real/wp11/wp11c_bootargs_dbg.txt` | `afaee99d6c5a0a5258b77e237a1d3b4f0798d2fefbad234ac7da3d569942a23e` |
| debug DTB (unchanged) | `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` |
| UAPI+HTB diff | `staging/wp11/htb_vendor_abi.wp11.diff` | `148eb7c5d58a5de78dd9a11ccca1362394848e60a67d05c2d2231251c751a6db` |
| imq source/Makefile | `work/wp11/imq/{imq.c,Makefile}`, `staging/wp11/imq.c` | see `SHA256SUMS.wp11` |
| apply/verify/tool scripts | `work/wp11/{apply_wp11_htb.py,apply_wp11_debug.py,wp11_patch_initrd.py,wp11_verify.py,wp11_export_diff.py}` | see `SHA256SUMS.wp11` |
| traffic tools | `work/wp11/{wp11_tx,wp11_udp,wp11_modprobe32,wp11_modprobe64}`, `/home/free/real/armstrace` | `6e1ad8f6…`, `347c1e77…`, `7e86f4af…`, `9b1cb740…`, `59a2c466…` |
| queue verification JSONs | `staging/wp11/verify-{final-first,campaign-simple-1,campaign-simple-2,regress}.json` | see `SHA256SUMS.wp11` |
| net trace / crash log | `/home/free/real/wp11/wp11-live3-console.log`, `staging/wp11/wp11-crash-log244.txt` | see `SHA256SUMS.wp11` |
| final export / baseline / diff | `staging/wp11/{final-export.rsc,baseline-wp10-export.rsc}` | `851acf8c…`, `4cf37166…` |

### 8. Boot budget, safety and final board state

- Four image boots, the stated budget: WP11 (#1, first-action add still
  aborted), WP11b (#2, armstrace diagnosis; SIGABRT at the imq probes), WP11c
  (#3, manual imq load; queue add and all queue campaigns PASS; shaping
  measured negative), WP11d (#4, self-retained imq; fresh-boot first-action
  add PASS; campaigns re-run PASS; clean final state). Relay power cycles only,
  RAM-only, no saveenv, no flash writes.
- Final state (2026-11-30 02:05 UTC): identity `ax3-lab`, uptime 4m12s,
  `write-sect-since-reboot=0`, queues/tree/firewall residue empty,
  `/export terse` vs the WP10 final export **added 0 / removed 0**,
  dmesg Oops/BUG/panic 0, serial capture running
  (`/home/free/real/wp11/wp11-live4-console.log`), SSH and `ros.dbgsh=2222` up.

---

## WP12 — 交换机卸载能力补齐（Class A/B）、H1 硬挂闭环与 Boot #34–#38 真机战役（2026-12-03）

> 本节为 2026-12-03 会话 staging 文档的聚合（合并波 P1，2026-12-04 写入），只做汇总、
> 不改任何源文档。路径缩写 `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`。
> 判定口径：**PROVEN** = 有真硅证据；**IMPLEMENTED** = 实现完成、QEMU 门通过但未上板（或未逐项上板）；
> **INFEASIBLE** = 在 2026-12-03 用户红线「官方 RouterOS ELF 不得修改（含运行期内存补丁）」下的不可达裁定。
> QEMU 结论一律受 S-5 证明边界约束：只证寄存器编码与调用链，不证硅片时序与数据面。
> 负结果与 假设/待证 按原文保留；每个条目均给出源文档路径与文档自身 sha256 前缀（全长见
> `$S/docmerge_wp12/wp12_docmerge_report.md`）。

### 1. 状态总表（2026-12-03 终态）

| 主题 | 终态 | 关键证据 |
|---|---|---|
| H1 `unicast-fdb print` 硬挂 | **CLOSED（Boot #34）** | 守卫 `0x6000–0x60ff`；关守卫 76.2 s 确定性复现 + SoC 看门狗复位（#34 G4） |
| C8 单次寄存器探针 | **PROVEN（#35/#36）** | `0x7ffc/0x4000/0x1040/0x10e0` 单读真值；Port 6 地址 -EINVAL |
| C3 MIB/RMON 计数器 | **PROVEN（#35/#36）** | 48 个具名计数器；lan2 `tx unicast +30`、lan3 `rx byte +47072`；静默对照全 0 |
| C1 端口镜像 | **PROVEN（#35/#36）** | CFC EN/monitor、PCR2 RX/TX_MIR 随 0x89F5 置位/清除；lan4 作源成功 |
| C2 端口限速 | **PROVEN（#35/#36）** | 1000 kbps → ERLCR `0x00fa878f`；官方 `egress-rate=1M` 同值 |
| C4 组播 MDB | **PROVEN（部分维度，#35/#36）** | `bridge mdb add` → ATU `port=2/static=1`；remove 即消；MFC=`0x40404000`；多成员/querier 仅 QEMU |
| P4 写守卫 | **IMPLEMENTED + 板级参数验证（#38）** | QEMU 膝内 23/23、用户态 8/8；#38 G1 三个 `0444` 参数正确；拒绝行为未逐地址上板复测 |
| Q1 扩展守卫 `0x6000–0x6fff` | **PROVEN（Boot #37）** | `0x6200/0x6800/0x6fff` 均 -EINVAL、每条 1 日志、零寄存器访问；`0x7000/0x701c/0x7ffc/0x5ffc` 可读 |
| C5 FDB 全表 dump | **PROVEN（Boot #38；GAP-2 关闭）** | debugfs `en7581_gsw/atu` 43/43/44 ms，`count=10 table=2048 truncated=0`；与 G3 加/删一致 |
| C6 FDB 删除 | **PROVEN（Boot #38；GAP-3 关闭）** | ATU `count 10→11→10`，条目出现/消失并复做一轮 |
| C19 LAG | **IMPLEMENTED；板级 FAIL（两项阻断）** | QEMU 37/37 + 全量回归 0 FAIL；#38 G5：stock bonding 拒 UP 从设备；PTGC `0x100–0x120` 读恒 0、写不保留 |
| Class B 八包（C17/C18/C20–C25） | **INFEASIBLE（现行红线）** | R6/R8：能力位图在 net `.rodata`，命令级先拒；`.mem` 与内核均改不到 |
| 桥 VLAN 卸载（C7） | **超 parity；冻结核心阻断** | R9：attr/obj 两处白名单拒绝；官方 5.6.3 二进制本身无内核 bridge switchdev VLAN 路径 |
| 最终镜像 | **FIT `d0a31489…`；Boot #38 收尾断电** | 127,478,375 B；QEMU 统一门 218 PASS / 0 FAIL |

### 2. H1 硬挂根因与修复（wp12z / wp12z2）

- `$S/switch/wp12z_unicast_fdb_hang_rc.md`（doc sha256 `a0bedfa59fb4…`）：判定 H1。
  `unicast-fdb print` 确实走内核：ufdb 存储对象的 `+0x10c` 同步虚函数 = `FUN_00078ac0`，
  首条硬件动作 `FUN_000603d4(sw,0x6020,0x98003fff)`，随后 `FUN_000604e0(sw,0x6020,0x1f)`
  有界轮询（1000 次）、连读 `0x6020/24/28/2c`、`0x6020` re-arm 循环，全部经 0x89F9/0x89F8
  单寄存器 ioctl 到冻结核心。根因：EN7581 GSW 上 `0x6020–0x602c` 未解码，写读触发 AXI 停摆，
  `readl` 在 `spin_lock_irqsave` 内死等，串口全静默、约 60 s 看门狗复位；0 oops/panic。
  「旧件无 `fdb_get`」与本案无关（ATU 路径是 `0x600–0x60c`）；S3 新件 `2d91ac48…` 亦无关。
  修法只需在 `en7581_fp` 的 `gsw_valid_off()` 拒绝 `0x6000–0x60ff`，无需 S-1。负结果保留：
  官方配置不挂载 Music 菜单，故该硬挂是 Lever B 实验件的副作用，**不修也不影响官方路径**。
- `$S/switch/wp12z2_h1_fix_qemu.md`（doc sha256 `99b0b281b649…`）：H1 修复实现。
  `block_music_win` 模块参数默认 on，`gsw_valid_off()` 拒绝整段 `0x6000–0x60ff`；
  1 文件 +49/−3；补丁 `$S/switch/patches/wp12z2_en7581_gsw_h1.patch`；新 ko
  `21435a37…` / 1,211,736 B；`Module.symvers` `8d6da9db…`。QEMU a/b/c/d 全 PASS
  （含 before/after 差分与关守卫反证），证明 1000 次轮询在首次 -EINVAL 后毫秒级返回空列表。
  板级验证留给 Boot #34。F5 更正（见 `wp12ad`）：`0x6000–0x61ff` 实为 **Port 6 SGMII 寄存块**，
  不是「Music 引擎」；H1 判定与修复不变。

### 3. 特性波次 C1 / C2 / C3 / C4 / C8（实现 + QEMU；真硅状态见 §11）

- `$S/switch/wp12c8_c3_impl.md`（doc sha256 `f0a3a9fe5918…`）：C8 单次寄存器探针 +
  C3 MIB/RMON 补齐。C8 在既有 `debugfs/en7581_gsw/` 下新增只写 `probe` 属性：每次恰好一次
  32 位 `readl/writel`，无轮询/重试/批量；复用并加强 `gsw_valid_off()`；Music/Port 6 窗口
  无条件拒绝（即使 `block_music_win=0`）；写方向需 `probe_write_enable=1`；未知窗口用
  `probe_radius` 记警告。C3 把 `gsw_mib_items[]` 由 33 项扩到 **39 项**（MTK 41 个具名端口
  计数器中除 TOC/ROC 64 位尾部外的全部，新增 6 条映射），索引沿用冻结 `switch_stat_names[]`。
  两个补丁独立可 apply/revert；生产 ko `1fe218ff…` / 1,235,280 B；QEMU C8.a–e + C3.a–c
  **14/14 PASS**、0 Oops。评审返工把 4 条 `EXPORT_SYMBOL` 移到 staging-only
  `wp12c8_qemu_export.patch`，生产补丁零导出。真硅：#35/#36 G3（C8）与 G7（C3）PROVEN。
- `$S/switch/wp12c1_mirror_impl.md`（doc sha256 `fb1c593eb76d…`）：C1 端口镜像。
  填充 `+0x158 set_mirror` / `+0x160 set_mirror_port`；按上游 `mt7530.c` 语义编程
  `CFC`（EN/monitor）与每端口 `PCR` 的 RX/TX mirror 位；CPU 口 6 结构性拒绝（-EINVAL）。
  r2 按用户指令 2026-12-03「不用专门保护 lan4」撤销 lan4 保护，lan4 作为普通前面板端口
  放行（与官方 alder 行为一致）；导出符号移出生产补丁。生产 ko `0ab4026e…` / 1,236,192 B。
  QEMU r2 门禁 **46/46 PASS**、0 Oops，fdb_get 回归 PASS；旧 36/36 保留供追溯。
  真硅：#35/#36 G5 PROVEN（CFC/PCR 随 0x89F5 置位/清除、lan4 作源成功、全部回滚）。
  遗留：官方调用者只构造 8 字节描述符，`args[0]` bit8..15 是 net 端口表索引而非 GSW id；
  若官方 net 在真板从不发端口设备路径，master 路径的「按端口镜像」可能不生效（待板级复核）；
  `switch.ko` 屏蔽返回码是厂商行为，已按此口径验收。
- `$S/switch/wp12c2_rate_limit_impl.md`（doc sha256 `03ff589de27b…`）：C2 端口限速。
  填充 `+0x48 set_bandwidth`，把 tx 速率编码进 `ERLCR_P(p)`，init 时把 `GERLCR.EGR_BC`
  设为上游参考值 `0x18`。关键单位结论：官方 net 发的是 **kbit/s**（反汇编证明），
  首轮 bucket 判读错误已纠正；rate=0 视为 disable（EN=0）；显式 Scheduler 区间守卫
  `0x1000–0x16ff`。QEMU **10/10 PASS** + 负向对照（槽改回 NULL 即静默 no-op），
  逐字节比对五档编码；CPU6 `-EOPNOTSUPP`、port7 `-ERANGE` 均不写 MMIO。
  生产 ko `31a83c72…`。QEMU 只证编码与调用链，不证 `0x1040/0x10e0` 硅片行为（见 §11 首触结果）。
- `$S/switch/wp12c4_mdb_impl.md`（doc sha256 `9a9aa76ffc8a…`）：C4 组播 MDB 卸载。
  填充 `+0xd8 mdb_set` / `+0xe0 mdb_update` / `+0xe8 update_mc_flooding`；`mdb_set` 照抄
  上游 `mt7530_port_mdb_add/del()`（STATIC_EMP 探测 → FDB_READ 回读端口图 → OR/AND →
  FDB_WRITE，空图擦除）；`update_mc_flooding` 重建 `MFC.UNM_FFP`（querier / 非 querier 两分支，
  CPU 口恒含）。范围断言：只碰 ARL/ATU `0x0000–0x0fff` 与 MFC `0x10`。生产 ko `a4f3dd71…`。
  QEMU **11/11 PASS**（G0–G9，含 G8 非 switch netdev 反证、G9 fdb_set/fdb_get 回归），0 Oops。
  真硅：#35/#36 G6「EXERCISED 22/22」（bridge mdb add → ATU `port=2/static=1`，remove 即消，
  MFC=`0x40404000`）；多成员并集、MROUTER/querier 仅 QEMU 覆盖。遗留：C4-G2 官方
  `update_mc_flooding` 的 opts 折回语义、C4-G5 `flush_vlan(+0xd0)` 仍 NULL。

### 4. 合并波与守卫/基线治理（wp12merge / wp12ag / wp12aj / wp12ak / wp12p4）

- `$S/switch/wp12merge_five_patches.md`（doc sha256 `1b1042a22301…`）：五补丁合并
  （C8→C3→C1→C2→C4）。合并树 `$R/en7581_fp_merge`；4 处可预期 hunk 冲突全部手工解决；
  最终 ops 表 6 个目标槽全填、其余 NULL 清单准确；生产 ko `f1c49db5…` / 1,287,888 B，
  零导出（`__ksymtab`=0），`Module.symvers` 保持 `8d6da9db…`。统一 QEMU 回归：
  C8 7/7、C3 12/12、C1 47/47、C2 11/11、C4 11/11 + wp12v 交叉回归全 PASS，0 Oops；
  prod 真身 ko 复核 PASS。Windows 同步 27 源文件 + 6 补丁 0 diff。遗留：板上验证待 P0-V；
  C4 原始补丁仍含 1 条 `EXPORT_SYMBOL`（合并时已剥离），重新单独应用需重复剥离。
- `$S/switch/wp12ag_guard_extension_and_patch_cleanup.md`（doc sha256 `6ab8e2ca14d2…`）：
  守卫由 `0x6000–0x60ff` 扩到 **`0x6000–0x61ff`**（RM §1.1 完整 Port 6 SGMII 512 B 块），
  参数名 `block_music_win` 保持不变以兼容板级记录与模块 ABI。C4 生产补丁的 QEMU-only
  导出按方案 (ii) 直接去掉并重新生成；新增 `patches/merged/` 规范化 5 功能补丁 + 1 总补丁
  （统一 `a/<file>` 前缀、`-p1`、顺序固定）。新生产 ko `7138491c…` / 1,287,776 B；零导出。
  QEMU 核内门 M1=2/0、M3=12/0、M4=47/0、M5=11/0、M6=11/0，用户态 C8 7/7、守卫 22/22、
  wp12v PASS，0 Oops。裁定 Port 5 `0x5000–0x51ff` 与 TOP `0x7800–0x79ff` **不纳入守卫**：
  官方 net 对两者零寄存器访问，且纳入会破坏本后端自身 TOP/MDIO/PHY 访问（负结果保留）。
- `$S/switch/wp12aj_baseline_sync.md`（doc sha256 `9fd4a1703744…`）：共享基线
  `$R/en7581_fp` 漂移修复 + 重建。漂移确认：共享基线停在「pristine + H1」，守卫宏仍是
  `0x60ff`、日志串仍旧——它是最容易被后续 agent 当作事实来源的路径，因此「落后」本身是缺陷。
  修复方法不是整树 cp：原样副本上顺序应用 `patches/merged/` 五补丁（零 fuzz/reject），
  与生产树 `$M` 做 21 个源文件逐字节比对（零差异）后才替换 5 个变更文件；随后重建，
  新 ko **`a2715681…` / 1,287,632 B**（两次构建逐字节相同），与 `7138491c…` 只差调试信息/
  构建路径。`Module.symvers` 保持 `8d6da9db…`，零导出。自本波起规则：任何 merge 波必须
  同波同步共享基线并重建；同步只走补丁栈 + 逐字节比对；ko 哈希不可跨目录比较。
- `$S/switch/wp12ak_unguarded_hang_risk_audit.md`（doc sha256 `e3522258bb66…`）：
  官方 net 未守卫寄存器窗口的 H1 级挂死风险审计。A 案 `0x3080–0x309c`：与 H1 同形
  （启动命令 + 1000 次有界轮询），当前不可达（`0x71f04` 在 variant 39 无静态调用者，
  S17 vtable 不构造）；B 案 `0x4030`：MT7531 RM 明写为只读 MIB 计数器 `TL64PC_P0`，
  net 的 QoS 命令窗属异族芯片语义，写入型风险但可达性未证实；C 案 `0x6040` 已被
  0x6000–0x61ff 守卫覆盖。普查方法学更正：wp12af 的 92 常量口径有误（把第三实参值
  当寄存器），本波重做得到 87 写常量 + 63 读常量 + 116 计算写 + 56 计算读；
  实际 UNGUARDED AND UNVERIFIED 为 **9 段**，其中可达性最高的是 `0x2020–0x2030`
  （端口 set 的五个无条件直写）。
- `$S/switch/wp12p4_write_guards.md`（doc sha256 `729a7310da84…`）：
  H1 类剩余写守卫。新增 `block_aclq_win`（默认 on，`0444`，`0x3080–0x309f` **读+写均拒绝**）
  与 `block_qos_win`（默认 on，`0444`，写-only 拒绝 `0x4030–0x403f`、`0x4050–0x405f`、
  `0x406c–0x406f`、`0x4070–0x4077`，读全部放行以保 C3 MIB/ethtool -S）；
  `block_music_win` 由 `0644` 改 **`0444`**（运行期不可清，证伪改用加载期参数）；
  `0x2020–0x2030` 明确不守卫；`0x400–0x417`、`0x13c2`、`0x3060–0x3067` 仅加警告标签。
  生产 ko `da1b37a9…` / 1,293,064 B（两次构建同哈希）、零导出。QEMU 膝内 **23/23**、
  用户态 **8/8**、合并回归 C8 2/0 + C3 12/12 + C1 47/47 + C2 11/11 + C4 11/11，0 Oops；
  加载期 `insmod block_*_win=0` 是 0444 之后唯一证伪入口。板级：Boot #38 G1 证明三个
  参数为 `0444` 且值为 Y；P4 拒绝行为未在真硅逐地址复测（假设/待证）。
- `$S/switch/wp12aj_c6_divergence_note.md`（doc sha256 `afdf7430e866…`）：C6 官方奇偶
  定性附注（v2，结论相对 v1 反转）。厂商 5.6.3 `switch_fdb_enqueue` 把
  `(event==ADD)` 写进 key 第 8 字节，`switch_fdb_event_work` 传整个 key，`ath8327_fdb_set`
  与 `mv88e6xxx_fdb_op` 均读该字节分流 add/erase；我方 `struct switch_fdb_key` 只有 8 字节、
  没有该字节——这是**移植缺口**，补齐 = 对齐官方，属 Class A，不是 S-1 豁免。
  v1「厂商丢弃该标志」的结论作废（误读链：只追消费者未追后端、把我方 `pad_28` 当官方填充）。

### 5. C5 — FDB 全表 dump（`+0x180` / `+0x188`）

- `$S/switch/wp12c5_fdb_dump_impl.md`（doc sha256 `06bbe308aded…`）：槽位/ioctl 判定：
  **`+0x188 dump2` ← 主设备 `0x89FC` 是 net 唯一实际发出的路径**；`+0x180 dump` ← `0x89FB`
  在本版 net 不可达，但两槽都实现（冻结核心两处均有判空与分派）。算法照抄上游
  `mt7530_port_fdb_dump()`：`ATC.AC_CMD=4`(START) → 逐条 `ATC=5`(NEXT)，按
  `SRCH_HIT(bit13)`/`SRCH_END(bit14)` 终止；硬上限 `2048+8=2056` 次，SRCH_END 不到达则
  `-ETIMEDOUT`，绝不无限自旋。**不写用户缓冲**（net 的 0x89FC 缓冲仅 12 B 且忽略返回值），
  槽位返回条目数，表数据经模块快照 + debugfs；快照上限 256 条（超出 `truncated=1`）；
  `dump2` 限流 1 秒刷新。QEMU C5.1–C5.9 **9/9 PASS**、全量回归 M1/M3/M4/M5/M6/M7 全 0 FAIL、
  0 Oops；生产 ko `c02c8579…` / 1,306,920 B、零导出。真硅：Boot #38 G4 **26/26 PROVEN**，
  三次 43/43/44 ms、`count=10 table=2048 truncated=0`、seq 递增，与 G3 加/删一致；
  `-ETIMEDOUT` 逃逸在健康硅上无法强制（有界性由墙钟 + 2056 上限 + QEMU C5.7 三重证明，
  硅上超时路径标 假设/待证）。C5-G1 登记为最小可证安全偏离：官方六后端两槽全 NULL、
  net 不看返回，若后续取得官方 dump 格式证据按 S-1 重新对齐。

### 6. C6 — FDB 删除：核心 `is_add` 修复 + P3 后端

- `$S/switch/wp12c6_fdb_delete.md`（doc sha256 `8b913d389b16…`）：缺陷确认。
  冻结 `switch_dev.c` 入队时丢掉 switchdev 事件类型，`fdb_set()` 的 key 第 8 字节恒 0；
  官方 5.6.3 入队把 `(event==ADD)` 写进该字节（`0x3b58–0x3b5c`），官方后端逐处读取。
  裁定修复（对齐官方，R-01/S-1），核心只改 `switch_dev.c` 一个文件 +21/−11：key 扩为
  9 字节、`pad_28`→`pad_29`、`switch_fdb_enqueue(..., bool is_add)`、两个调用点传
  `event==ADD_TO_DEVICE`；`type->fdb_set` 原型不变。新 `switch.ko` `678f0e0d…` / 549,336 B，
  `Module.symvers` 逐字节一致（无导出增删，依赖模块无需重编）。QEMU A/B（同一夹具仅换
  `switch.ko`）：A 版 4 次事件 `is_add` 全 0、删除不生效；B 版 add=1/delete=0、删除生效，
  `fails=0`。后端 `en7581_gsw_fdb_set` 仍不识别删除，是独立后续项（由 P3 闭环）。
- `$S/switch/wp12aj_c6_divergence_note.md`（doc sha256 `afdf7430e866…`）：同 §4 定性附注；
  该文同时给出生产者/消费者/两个官方后端/GPL bridge2 四条闭合证据与防复发规则
  （追到最终消费者；不要用我方结构解释官方偏移；「没读到」≠「没传」）。
- `$S/switch/wp12p3_fdb_delete_backend.md`（doc sha256 `88880fdeea00…`）：删除操作码确定。
  MT7531 家族**没有独立删除操作码**：`AC_CMD=001`(WRITE) 条目明写 supports
  modify/add/remove，删除 = 单条目 WRITE 把 STATUS 清 00（`STATIC_EMP`），与上游
  `mt7530_port_fdb_del()` 同构；厂商 `0x60c=0x80000003` 是 AR8327 的 purge，不可照搬。
  改动：`en7581_gsw_fdb_set()` 读 key 第 8 字节分流 `STATIC_ENT`/`STATIC_EMP`，
  key 扩为 9 字节；函数签名不变。QEMU A/B/C 三态：A（旧核+旧后端）5/3、
  B（新核+旧后端）**仍 5/3**（只修核心不够）、C（新核+新后端）**8/0**；三次均 0 崩溃；
  全量回归 C8 7/7、C3 12/12、C1 47/47、C2 11/11、C4 11/11。生产 ko `3027f9bc…` /
  1,287,904 B、零导出。真硅：Boot #38 G3 **34/34 PROVEN**（ATU count 10→11→10，
  `02:dd:57:38:c6:01 VID1 port_mask 0x04 static1`，复做一轮，0x89FE 交叉命中 port=2）。

### 7. C19 — LAG / 端口聚合（实现 + 真硅阻断）

- `$S/switch/wp12c19_lag_impl.md`（doc sha256 `b77ded0cd231…`）：C19 实现。
  填充冻结核心既有 bond 三槽（`+0xf8 bond_add`、`+0x100 bond_set_state`、`+0xf0 bond_flush`），
  并把 `bond_count` 设为 2（否则 `mac->bonds` 不分配、核心早退）；交付口径为**一条 2 口硬件 LAG**，
  默认 lan3+lan4 = GSW 3/4（唯一既是前面板又是文档复位组的端口对）。事件源用 stock 6.18
  bonding 的 `NETDEV_CHANGEUPPER`/`NETDEV_CHANGELOWERSTATE` notifier 翻译到冻结核心已导出的
  `switch_bond_add/del/set_state()`，不给内核树打补丁。寄存器：PTC/PTHS/PTGC0-2/PTGSC0-2/SPTC0，
  三层 CPU 口保护与范围断言；`lag_stop`/成员离开拆解；`lag_enable=0` 运行期回退。
  QEMU C19 **37/37 PASS**、全量回归 C3/C1/C2/C4/C5/P4/Q1 全 0 FAIL、0 Oops；生产 ko
  `ed6d7b80…` / 1,348,800 B、零导出。§8 的 U-C19-1..5（LINK_DWN、SA_LRN_PORT 对 FDB、
  哈希分布、RouterOS 是否真走内核 bonding、单成员 bond）保留为待上板复核。
  真硅：Boot #38 G5 **FAIL**，见 §11；两项阻断（stock bonding 拒 UP 从设备；PTGC 块不可读写）
  均在 C19 代码之外，后续按 S-1 对齐 bonding + 寄存器机制核实。

### 8. Q1 — 扩展守卫 `0x6000–0x6fff`（Boot #37）

- 源：`$S/board20_wp12q1/wp12q1_board37_report.md`（doc sha256 `a6f87028cd21…`）与
  `$S/switch/patches/wp12q1_guard_to_6fff.patch`（本会话无独立 Q1 实现 md，Q1 实现细节由
  该报告 §1.2/§1.4 与补丁记录）。改动仅 `en7581_gsw.c`：`EN7581_GSW_MUSIC_WIN_END`
  `0x61ff` → **`0x6fff`**，日志改为 “Port 6 SGMII + undecoded hole”，并保留 0x6200–0x6fff
  Boot #35/#36 挂死证据注释；`block_aclq_win`/`block_qos_win` 不变。生产 ko
  `0c9553e5…` / 1,312,240 B、零导出。QEMU 先验：统一门 M1=34/0、M3=12/0、M4=47/0、
  M5=11/0、M6=11/0、M7=9/0，P4 23/23，Q1 34/34，用户态 Q1 12/12、P4 8/8，0 Oops。
  真硅 Boot #37：G1 39/39、G2 36/36、G3 **36/36**（0x6200/0x6800/0x6fff 均 -EINVAL、
  每条 1 条 reject、0 次寄存器访问；0x7000=`0x00717fc0`、0x701c=`0x3af90028`、
  0x7ffc=`0x75300000`、0x5ffc=`0x0` 全部可读）、G4 15 条 print 后
  `SAFE_SECMAP_UNREACHABLE`（无 `alloc num:`/`purge`/`write tpid`）、G5 菜单回归、
  G6 收尾；板子断电、锁释放。结论：扩展守卫在真硅成立且边界精确，对官方路径已证明足够；
  secmap 计算族在 variant 39 不可达，扩展守卫纯属防御。
- 关联：`$S/board19_wp12merge/wp12merge_boot35_hang_0x6200.md`（doc sha256 `de122d3ecccc…`）
  记录 Boot #35 首次发现：C8 探针 `r 0x6200` 单次 `readl` 即 AXI 停摆、0 条 oops、看门狗
  复位回 U-Boot；0x6200 正好在当轮守卫 `0x6000–0x61ff` 之外。约束：禁止在板上读写
  0x6200–0x6fff 未验证区间；官方 net 端口 doSet 只碰 `0x6100/0x6104/0x6110/0x6140/
  0x6150–0x615c`（均在守卫内），官方路径不受 0x6200 影响。

### 9. 能力基线与实施计划（wp12aa–wp12ai）

- `$S/switch/wp12aa_ponwrt_offload_baseline.md`（doc sha256 `c0eb3d0a58e8…`）：
  PONWRT（OpenWrt airoha/an7581）交换机卸载能力基线。PONWRT 用标准 Linux DSA
  （`CONFIG_NET_DSA=y`，`mt7530*` MMIO 驱动，`DSA_TAG_PROTO_MTK`），EN7581 支持方式为
  `airoha,en7581-switch` + `mt753x_table[ID_EN7581]`；GSW 窗口 `switch@1fb58000` 32 KiB；
  CPU 口 port 6，lan2/3/4 = gsw_port2/3/4，lan1 走 gdm4 不经交换机。盘点 22 项核心 +
  3 项补充能力（TSV 25 行）。头号意外：PONWRT 有每端口 egress TBF、入口 policer 缺口、
  FDB dump 到用户态；我方有 mirror/MDB 容器槽与 per-VID `port_flush` 而 DSA 无。
- `$S/switch/wp12ab_official_platform_extension.md`（doc sha256 `d94211ed330b…`）：
  官方 7.26beta7 扩展新交换机平台的注册行为完整取证。net 经 0x89F0（variant）/0x89F1
  （index）识别交换机；Ops 工厂 `FUN_000927ec` 有 16 个类，本板 variant `0x27` →
  **Mediatek**（{0xe,0x22,0x27,0x2d}）；Mediatek/Music 的族级虚表 25 槽逐槽相同，
  族级只有槽 13 = 0x89F5 触 ioctl，0x89F8/0x89F9 与 NETLINK-31 不在族级虚表。
  内核侧 `register_switch_type()` 是无锁头插 LIFO，`switch_find_type()` 按 `id` 线性匹配；
  `switch_init_add_overhead()` 才是真正 type 绑定（键是 id，不是 variant）；后端是普通
  platform_driver/module_init。全树仅 5 个模块 `UND register_switch_type`（alder/hk/ath8327/
  marvell_amethyst×3/prestera_dx_mac×2），一个模块可注册多个实例。更正 wp12s：
  `+0x1a0/+0x1a8` 并非厂商全部后端 NULL，prestera 两实例填了 `pdx_netlink_rx*`。
  §D 列出 6 类「不改 net 就做不到」：新 Ops 类、新 store 路径、新 handler id、新 ioctl 子命令、
  新型号字符串、新 NL-31 消息类型；唯一合法面是内核 ioctl ops。
- `$S/switch/wp12ac_kernel_offload_gap_inventory.md`（doc sha256 `8eee5f3258b9…`）：
  内核侧卸载缺口权威清单。关键结论 A：官方栈在本板**根本不经过 `switch_type` 的 GSW
  寄存器 ops**——`mtk_eth.ko` 只引用 switch.ko 的 19 个导出符号，不引用
  `register_switch_type/switch_init_of/switch_start` 等，GSW 寄存器由 `mtk_eth.ko` 自己的
  `mtk_switch_w32/r32`（偏移 +0x10000 后裸 MMIO）与 `mt7530_mdio_w32/r32` 直写。因此 T1 多数
  NULL 槽在官方行为下不可达；真正影响用户可见行为的只有 fdb_get、镜像两槽、read/write、
  set_bandwidth 5 个。新发现 6 组我方不认识的窗口（`0x3000–0x309c`、`0x4030–0x4070`、
  `0x6040–0x6068`、`0x6100–0x615c`、`0x2020–0x2030`、`0x6004`），与已证挂死的
  `0x6020–0x602c` 同段/同构；`set_isolation(+0x58)` 与 `+0x1a0/+0x1a8` 为结构性 dead slot。
  F5 更新（§8）：ACL 有完整寄存器文档、MIB 应按每端口 41 具名计数器计、`0x2020–0x2030`
  实为 PPBV/BSR/STAG 而非盲写。
- `$S/switch/wp12ad_register_reference_sources.md`（doc sha256 `3b38ab328322…`）：
  寄存器权威资料登记与三方交叉核对。确证 `0x6000–0x61ff` 是 **Port 6 SGMII 寄存器块**
  （RM §1.1，512 B），「Music」只是 RouterOS 用户态内部代号（830 页手册 0 次出现）；
  MTK `mt753x_regs.h` 不定义 0x6000/ERLCR；上游 DSA `MT7531_SGMII_REG_BASE(p)=0x5000+
  (p-5)*0x1000` 与手册一致。三源间 2 处实质不一致（Port 6 SGMII 无逐寄存器表；
  MTK mt7531.c AN 模式函数端口索引混用）+ 1 处最小字段差异（`PT_VPM` BIT12）；
  MIB 具名计数器三源均为 41 个。
- `$S/switch/wp12ae_workload_plan_v2.md`（doc sha256 `685567380081…`）：
  工作量评估 v2（取代 v1）。已实现 5 包（C8/C1/C2/C3/C4，IMPLEMENTED + QEMU 门 PASS）；
  H1 真机闭环（Boot #34）。剩余 20 包 / 98 人日（含 P0-V 上板复核），全生命周期约 124 人日。
  下一步最划算：P0-V + C5 FDB 全表 dump（`+0x188 dump2` 是最后一个「填了就改变用户可见行为」
  的 NULL 槽）。最大新风险：`0x6100–0x615C` 与已证不存在的 0x6000–0x60FF 同属 Port 6
  SGMII 块却不在 H1 守卫内。记录更正：`0x6020–0x602c` 是 Port 6 SGMII 而非 Music；
  MIB 是每端口 41 具名计数器；ACL 有完整寄存器文档；`0x2020–0x2030` = STAG/BSR。
- `$S/switch/wp12af_next_packages_register_facts.md`（doc sha256 `42ff9df2dc28…`）：
  C17–C25 的寄存器级事实基。九个包在冻结核心里**没有一个**有专属调用路径；只有
  C22 的 ERLCR（端口级 egress 整形）与 C25 的 PAE/BPDU trap 已在跑。§11 穷举官方 net 的
  0x89F9 写点（92 个常量）与 C17–C25 目标寄存器的交集：**全部为 0**（唯一表面命中
  0x3004 是每端口队列→端口映射命令字，不是 EEE）。重要修正：PIM 基址是 0x58–0x70
  （不是 0x64–0x80）；PVC 的 BC leaky 位是 bit13（SDK 的 bit4 是 MT7530 遗留）；
  LPDET 在 0x30C0/0x30C8/0x30CC/0x30D0（不是 0x30B0 起）。最高价值三包：
  C22-MMSCR、C25 的 SA_LOCK/PORT_LOCK、C21 的 UC/MC/BC 三位。
- `$S/switch/wp12ah_workload_plan_v3.md`（doc sha256 `26bf36d285d4…`）：
  工作量评估 v3（按决策类重构，取代 v2）。Class A（官方奇偶）只剩 **C5 + C6**（加 P0-V），
  C22 的 ERLCR 半已作为 C2 交付，C7 经核验不属于 A 类；Class B（硬件有、官方不用）
  10 包 / 49 人日（C7、C17、C18、C19、C20、C21、C22-MMSCR、C23、C24、C25），需逐项授权；
  Class C 4 包 × 1 天单读探针（C10、C12 + C9、C11）；Class D 关闭 C13/C14/C15。
  剩余 17 行 / 63 人日，全生命周期 26 + 63 = 89 人日。决定性证据：M3 穷举 0x89F9 写
  全部 301 个调用点、去重 92 个常量，C17–C25 目标寄存器命中数全为 0。风险：`0x3080`
  轮询可能是第二个 H1 级挂死点；`0x6100` 守卫改为「先单读、后扩守卫」。
- `$S/switch/wp12ai_classb_s1_design.md`（doc sha256 `ffa2c573c821…`）：
  Class B 九包 S-1 豁免与冻结核心扩展设计。九包全部走选项 (a)：冻结核心已在
  `switch_port.c:1806-1813/2107-2118` 把 0x89FE sub 0 分派到 `type->ioctl(+0x198)`，
  填该槽属「实现既有契约」，`switch/` 源码 **0 行改动**（因此请求的是批准使用厂商既有
  契约面，不是改冻结模块）。选项 (b) `+0x1a0/+0x1a8` 被官方奇偶排除（官方 net 会发
  op 1/2/3 对象类，若接通可能进入我方回调，需全新 REA 证明）；选项 (c) 结构不可行
  （`switch_type` 被 alder_eth `.rela.data` 钉死 0x200 字节，`phy_ops_store` 在 +0x1b0，
  有 static_assert）。统一分派机制 B0 = 0x89FE sub 0 多路复用器，cmd 只用 0xB1..0xB9，
  默认全关；C19 不需要 bonding.ko 补丁，用 `NETDEV_CHANGEUPPER` notifier + 已导出
  `switch_bond_add/del/set_state` 即可（后端内约 80 行）。§15 逐包给出「官方不可达」证明
  与四道门；§17 风险登记延续 0x6020 教训。

### 10. 研究波 R1–R9（wp12al–wp12at）

- **R1** `$S/switch/wp12al_sub0_contract_facts.md`（doc sha256 `56b6e3f529b9…`）：
  0x89FE sub-0（`+0x198 ioctl`）契约核定。线格式 16 字节 `{sub,arg,a4,a5}`，核心先
  copy_from_user 前 8 字节得 sub/arg，再取 a4/a5；后端只收到内核值、看不到用户指针；
  sub-0 不写回。签名 `int (*ioctl)(port, cmd, reg, a4, a5)`（形参名与实参语义不符）。
  **官方全部后端的 `+0x198` 均为 NULL**；未知 cmd 基线是 `-EINVAL`（端口与主设备路径
  一致）。官方二进制共 15 个 `movw #0x89fe` 站点（net 4 + bridge2 11），常量集合
  {1,2,3,6,7,8,9,10,11}，但 bridge2 `0x28748` 的 sub 是运行期计算 `5-*(u8*)(obj+12)`，
  若该字节为 5 则 **sub=0**——「无常量 0」已证，「sub 0 不存在」未证。官方调用者只构造
  8 字节描述符，a4/a5 是垃圾；设计必须自建 16 字节描述符。对 S1 普查的更正：调用点
  9→15、bridge2 5→10、常量集合补 6/7/9。
- **R2** `$S/switch/wp12am_board_silicon_evidence.md`（doc sha256 `07b2af74a717…`）：
  EN7581 GSW 九个 Class B 窗口的既有板级证据盘点。核心发现：`0xdeadbeef` 是 EN7581 GSW
  对「该地址未解码/该端口不存在」的统一填充值，读到它 = 该点名不存在，不是「没读到」；
  这推翻了「0x781c=deadbeef ⇒ 整个 0x78xx 段不可信」的过度推广，也解释了 0x4000=deadbeef
  与 ethtool 计数器为真的表面矛盾。裁定：W1/W3(部分)/W4(部分)/W5(部分)/W6(部分)/W9(部分)
  有真实硅级读写实证；W2(LAG 0x100–0x130) 与 W7(Port5 SGMII) 从未被点名（纯 UNKNOWN，
  风险最高）；W8 已证死（ABSENT）。MIB `0x4000–0x47ff` 的 port2/3/4 子块是活计数器，
  port0 子块 `0x4000`=deadbeef；本板最高成功读偏移 `0x7ffc`=`0x75300000`。
- **R3** `$S/switch/wp12an_classb_userspace_reachability.md`（doc sha256 `d9e0d3353e95…`）：
  Class B 九包用户态可达性第一遍。裁定：**REACHABLE-TODAY 仅 C19**（经 `/interface/bonding`，
  与交换机菜单和 `+0x198` 无关）；其余八个 UNREACHABLE-FROM-USERSPACE。关键新发现：
  net 的能力位集是**按 Ops 类硬编码在 net 内的静态表**（本板只放行位 2/6/14），`.mem`
  只决定菜单显不显示、不决定 net 收不收属性；改 `.mem` 让菜单出现仍会被 net 自己拒绝。
  八个包在官方用户态下是**纯死代码**，除非同时交付 S-9 provider；`+0x198` 应定位为
  「provider 的内核后端」而非「让 RouterOS 命令可用的通道」。建议顺序：C19 先做；
  `+0x198`/B0 降级为 provider 后端；C20/C21/C22 优先于 C17/C18/C24/C25；C23 建议不做。
- **R4** `$S/switch/wp12ao_integration_debt_inventory.md`（doc sha256 `a55e804b36d4…`）：
  集成债清点（17:40 快照）。唯一「最完整单变体树」是 `en7581_fp_work_p4`（A+C），
  但**没有任何现有树同时含 A+B+C+D**；并集 = `en7581_fp` + p3 + p4 + c5 可在 /tmp 干净
  重建（给出 gsw.c/gsw.h/switch_ops.c 期望哈希），但尚未落到持久目录。`en7581_fp` 与
  `en7581_fp_merge` 的 21 个源文件逐字节相同；板级证明件 `7138491c…` 只经 Boot #35/#36。
  18 条过期哈希登记（后续 `wp12c38_prep` 复核为历史快照、inert，保持原值）、10 个 QEMU
  夹具需重建、p4 gate 未覆盖 C5、Windows 镜像存在漂移。给出一次到位的合并顺序与「不要做」清单。
- **R5** `$S/switch/wp12ap_0x6200_hazard_scope.md`（doc sha256 `dd7e2ca5da92…`）：
  0x6200 挂死事件的危险区范围与守卫边界裁定。实测下界 0x6200（Boot #35/#36 两次单读即挂），
  上界未知；RM §1.1 的块表从 0x61ff 直接跳到 0x7000，0x6200–0x6fff 全册零定义，
  MTK/上游/U-Boot/PONWRT 亦零定义；官方 net 对 0x6200–0x6fff 零字面量访问，但两条计算族
  （secmap `0x6800+n*0x10`、rate-limit `(x+0x140)*8` 无显式上界）落在洞内、在 variant 39
  是否可达未证明。建议守卫 **0x6200–0x6fff 读+写均拒绝**，与既有 0x6000–0x61ff 合并为
  `0x6000–0x6fff`；**0x7000 及以上绝不并入**（SYS/TOP 有定义且我方在用）。残余未知
  R1–R5（上界二分探针、secmap 可达性、rate-limit 上界、Port6 全段、官方行为差异）按风险排序。
- **R6** `$S/switch/wp12aq_capability_bitmap_decode.md`（doc sha256 `bc95eb240589…`）：
  net 能力位集的完整指令级解码。Mediatek（variant 0x0e/0x22/0x27/0x2d）类静态数组是
  `{2,6,0x0e}`（3 个 dword，0x1aef10）→ 运行时位集字 `0x4044`（bit2+6+14）；这是
  **「位号数组」而非位图字**。逐位给出 0..31 的属性/错误串/下游动作/消费者。关键：
  bit4 是端口寄存器写入总闸（20 个 GSW 寄存器整段跳过）；bit6 = ingress/egress-rate；
  bit2 = default-vlan-id；bit14 = 镜像 source/target（ioctl 0x89f5）；bit8 = storm-rate
  （本类为 0，故拒绝）。Mediatek 实际放行 default-vlan-id、端口限速、镜像，拒绝
  storm-rate/每队列/vlan-mode/QoS/L3HW 等；整段 20 寄存器写入永不执行，故「CLI 接受」≠
  「芯片生效」。合规边界：位集在 `.rodata`/堆副本，改任一都属红线；被拒属性在现行规则下
  INFEASIBLE，唯一政策途径是把 variant 报成类位集含目标位的型号（架构级取舍，未裁定）。
  预测可上板复核：net 启动日志 `Switch capabilities:` 后应为 `0x4044`（16452）。
- **R7** `$S/switch/wp12ar_classb_second_pass.md`（doc sha256 `45ae838f2024…`）：
  Class B 八包可达性第二遍（317 个 rootfs ELF + `.mem` 原始字节/参数描述符名扫描）。
  相对 R3 的最大增量：**C20 被降级为 (c)**——`qos/map` handler 子树（0x72–0x7e）其实已在
  S1 的 kids 向量内，缺的只是父 `qos` 记录的 `mark`（`flags=0xc220`、`mark=0`），
  纯 `.mem` 4 字节实验（`0x4003eca4+0x70` → `0xffff3314`）即可挂载；C21 由 (c) 判为 (d)。
  计数：a=2（C24/C25 软件）/ b=3（C17、C22 端口级、C18 软件）/ c=1（C20）/ d=4
  （C21、C23、C24 硬件、C25 硬件）。「genuinely dead」清单：C23、C24 硬件 LPDET、
  C25 硬件 PSC/VTC、C21 LKYV、C22 MMSCR、C18 硬件 snooping。唯一「实现即有用户」仍是
  C19。建议对 C20 做一次可回滚 4 字节 `.mem` 实验（QEMU 先行）。
- **R8** `$S/switch/wp12as_s8_s9_feasibility.md`（doc sha256 `ffc7ec147c14…`）：
  C17/C18/C20–C25 的 S-8/S-9 可行性裁定（按 2026-12-03 红线重写）。**八包全部 (v) 无解**：
  闸门在 net 的**命令级**校验（已解析完命令、尚未签发任何 ioctl），查的位图在 net `.rodata`，
  `.mem` 改不到、内核也写不进；S-9 后端模块无法让 net 发它本来不发起的 ioctl；唯一理论
  绕法是改 libumsg 的 PRinf/HDinf 表（运行期改官方 ELF），同属红线。今天可用的替代：
  端口级限速 C2、bridge2 软件 snooping、软件 loop-protect、`/interface dot1x`；
  N-1（`limit-broadcasts` 等三个 bool 是否也被位图拒绝）仍需板级实测（0.5 人日），
  是唯一可能「不改任何东西就部分覆盖 C17」的缝隙；`/system/shell` 克隆验证是红线之下
  唯一可能让用户“敲 CLI 驱动硬件”的形态（1–2 人日 QEMU）。C19 不受影响。
- **R9** `$S/switch/wp12at_bridge_vlan_offload_audit.md`（doc sha256 `ea67013c8dd7…`）：
  桥 VLAN 硬件卸载全链路审计。三问直答：(7a) **今天不到达 en7581_fp**——两处冻结核心
  拒绝，任一都足以阻断：`switch_switchdev_attr_set()` 只接受 `PORT_MROUTER`（其余
  -EOPNOTSUPP），`switch_port_obj_add/del()` 只接受 `PORT_MDB/HOST_MDB`（`PORT_VLAN`
  一律 -EOPNOTSUPP）；桥侧对 -EOPNOTSUPP 静默容忍并回退软件 8021q 过滤，所以用户看到
  「配置成功」但 VTU/PCR/PPBV1 一个寄存器都不写（Boot #6/#12 板级证据一致）。(7b) 主断点
  在冻结核心 → 需 S-1；次断点是自家后端 `port_set_vlan_opts()` 仍为只打印桩、`frame_types`
  从未赋值。(7c) 属**超 parity**，不是 parity 缺口：官方 5.6.3 `switch.ko` 的对应函数
  同样拒绝，官方在本平台的 VLAN 编程实际走用户态 bridge2 直接下发 0x89FE sub 4/5/6
  （Boot #12 kprobe 归因，comm=bridge2）。§7 给出 7 条精确接线（1–3 需 S-1，4–6 后端）；
  §8 保留 U1–U5 未决项与最小板级测试。

### 11. 真机战役 Boot #34–#38

- `$S/board18_wp12z2/wp12z2_board34_report.md`（doc sha256 `b88d4b5577ae…`）：
  Boot #34，H1 修复真机复核。G1 33/33；**G2 PASS（核心门）**：`unicast-fdb print` 1 s 内
  返回空列表、板子存活，串口 40.324–40.386 s 连续 10 条 `music-window reg 0x6020 rejected`
  → 1000 次轮询首次读即 -EINVAL 退出；G3 12/12（sub-11 真实 ATU 命中 port=4/lan4、
  key-fault -EINVAL、回归全 ret=0）；**G4 PASS（证伪成立）**：sysfs 写 `block_music_win=0`
  后同一命令 76.2 s 无 prompt、双失联、0 reject、看门狗复位回 U-Boot；G5 收尾断电、
  write-sect 0/0、export 0/0。结论：H1 硬挂闭环（有条件——Lever B 路径）；残留：Music
  数据面仍需 S-9，`block_music_win` 运行期可写是风险（后由 P4 改 0444）；并如实披露
  b18_g2/g3 脚本变量名笔误（证据完整，reparse 后 PASS）。
- `$S/board19_wp12merge/wp12merge_board35_report.md`（doc sha256 `e9b8e9b82a3c…`）：
  Boot #35/#36，五特性合并件上板。G1 基线健康；G2 官方奇偶 36/36（`unicast-fdb print`
  0.15 s 空、五 print 正常、sub-11 ATU 命中、export 0/0）；G3 C8 探针真硅（0x7ffc/
  0x4000/0x1040/0x10e0 单读真值；0x6100/0x6110 均 -EINVAL 且零访问）；G4 C2 限速首触
  （先单读 0x1240=0，再 1000 kbps → ERLCR `0x00fa878f`，官方 `egress-rate` 同值）；
  G5 C1 镜像（CFC/PCR 随 0x89F5 置/清，lan4 作源成功）；G6 C4 MDB（EXERCISED 22/22）；
  G7 C3 MIB（48 具名计数器、增量自洽、静默对照全 0）；**G8 0x6200 CONFIRMED HANG**
  （安全门，非回归）；G9 收尾。§3 明确 PROVEN 清单：C8、Port6 守卫、C3、C1、C2 PROVEN，
  C4 PROVEN（部分维度）；0x6200 之后 NOT USABLE。两 boot 预算用尽。
- `$S/board19_wp12merge/wp12merge_boot35_hang_0x6200.md`（doc sha256 `de122d3ecccc…`）：
  Boot #35 首发现：C8 探针 `r 0x6200` 单次 `readl` 即挂死 AXI，0 条 oops/panic（与 H1
  同型：`readl` 在 `spin_lock_irqsave` 内死等、IRQ 关闭、串口静默）、看门狗复位回 U-Boot。
  0x6200 恰在当轮守卫 `0x6000–0x61ff` 外一个字节。约束：禁止板级读写 0x6200–0x6fff；
  官方 net 端口 doSet 只碰 0x6100–0x615c（守卫内），官方路径不受影响。
- `$S/board20_wp12q1/wp12q1_board37_report.md`（doc sha256 `a6f87028cd21…`）：
  Boot #37，扩展守卫 0x6000–0x6fff 验证 + secmap 可达性探针（详见 §8）。最终轮 G1 39/39、
  G2 36/36、G3 36/36（0x6200/0x6800/0x6fff 均 -EINVAL、零访问、板存活；0x7000/0x701c/
  0x7ffc/0x5ffc 可读）、G4 `SAFE_SECMAP_UNREACHABLE`、G5 菜单回归、G6 收尾；板子断电。
  #37-1 为脚本谓词缺陷（写路径 3 条判据），非板级失败。
- `$S/board21_wp12c38/wp12c38_board38_report.md`（doc sha256 `e19517171e52…`）：
  **Boot #38，最终并集镜像；G0/G1/G2/G3/G4/G6 PASS，G5 FAIL**。G0 协议 20/20；G1 56/56
  （板侧 `en7581_fp.ko`=`ed6d7b80…`/1,348,800 B、`switch.ko`=`678f0e0d…`/549,336 B、
  8 参数正确、`LAG ready (group 0 pair 3+4, notifier up)`、write-sect 0/0）；G2 36/36；
  **G3 C6 34/34（真硅首次；GAP-3 关闭）**：`bridge host add` → ATU count 10→11、
  `02:dd:57:38:c6:01 VID1 port_mask 0x04 static1`，`remove` → count 10、条目消失，
  复做一轮，0x89FE 交叉 port=2；**G4 C5 26/26（GAP-2 关闭）**：debugfs `atu` 三次 43/43/44 ms、
  `count=10 table=2048 truncated=0`、seq 递增；**G5 C19 FAIL**：官方 CLI 建 bond 成功，
  但 stock 6.18 bonding 拒 enslave UP 的 eth3/eth4（`-EPERM: Device can not be enslaved
  while up`），C19 后端未收事件、PTGC0/1/2 恒 0；诊断轮 #38-4 证明 down 的 eth3 可 enslave、
  notifier/core/backend 链路正常（串口 `LAG member 3 present…`），但 PTGC 块 `0x100–0x120`
  全读 0、写入文档复位值（PTHS/PTGC0/1/2/SPTC0）后读回仍全 0（同窗 0x10e0/0x7ffc/0x1240
  正常）；可能为只写实现（不能排除）。G6 收尾：对象全清、write-sect 0/0、export 0/0、
  板子断电、锁释放。四项轮次 #38-1/#38-2 均为脚本/传输缺陷（非板级失败）；另如实登记
  一次服务器 `pgrep "python3 -"` 过宽误杀另一会话 m3 QEMU 进程（非板级）。
- `$S/board21_wp12c38/55_g5diag/rea_vendor_bond_enslave.md`（doc sha256 `642d66453dbe…`）：
  C19 前置证据。官方 5.6.3 `bonding.ko`（`a316a3a9…`）的 `bond_enslave`（`0x1033fc`）
  对 IFF_UP 从设备先 `dev_close(param_2)` 再继续；stock 6.18 `bond_main.c:1914` 直接
  `return -EPERM`。RouterOS net 不预先 down 从设备，故真机必失败——这是内核行为偏差，
  需按 S-1 对齐并重建 bonding.ko/initrd/FIT（后续波次，本波未实施）。

### 12. 最终收敛与最终 FIT（wp12c38_prep）

- `$S/wp12c38_prep/wp12c38_prep_notes.md`（doc sha256 `48e9490f96b8…`）：
  最终模块收敛 + FIT 组装 + QEMU 冒烟。work_lag 与基线 `en7581_fp` 恰好 5 个文件不同
  （gsw.c +1006/−59、main.c +16、switch_ops.c +47/−4、gsw.h +87/−2、gsw_regs.h +79）；
  并集特性全部在场（C5 dump/dump2、C6 key[8] 后端分支、P4 两个守卫 0444、music 0444、
  Q1 守卫至 0x6fff、C19 三槽 + NETDEV_CHANGEUPPER）。后端产物 `ed6d7b80…`/1,348,800 B、
  核心 `678f0e0d…`/549,336 B（均未重建、哈希匹配）。**最终 FIT
  `xg-md-fwdfast-p0-wp12c38-mem.itb` sha256 `d0a31489dc30c0c2e279deda7a9633280f5f7e7402b35a0cb721f7edf1484599`，
  127,478,375 B**；initrd `7bf2edfe…`/110,242,156 B；仅 ramdisk 成员不同，ramdisk 内仅
  `ros/en7581_fp.ko` 与 `ros/switch.ko` 2 个成员不同。QEMU：统一门 kernel 侧
  **218 PASS / 0 FAIL**（C5 9/0、C19 37/0、P4 23/0、Q1 34/0、C1 47/0、C2 11/0、C3 12/0、
  C4 11/0、M1 34/0），用户态 Q1 12/12、P4 8/8，生产模式 wp12v selftest + ioctl 全 PASS，
  0 崩溃；C6 A/B/C = 5/3、5/3、**8/0（最终验收态）**。哈希登记：`b19_common.py`/
  `b20_common.py` 的 FP_SHA/FP_SIZE 更新为最终件；审计 18 条陈旧登记复核为历史快照
  （inert，保持原值）。遗留 F-01..F-07 保留：C6/C19 未上真机（Boot #38 验证）、C19
  U-C19-1..5 开放、C8 用户态 probe 日志 needle 陈旧、gate 模块未重建（源同一性证明）、
  b19/b20 路径常量需重定向、未跑原版 c6 harness、任务书 13 vs 实测 19 个源文件。

### 13. 账本指针与交付物索引

- **真机账本**：`$S/BOARD_BOOT_LEDGER.md`（doc sha256 `9519588cb786…`，93,162 B），
  现覆盖 **Boot #1–#38**；最新条 `## Boot #38 备注` 起于第 921 行，记录最终 FIT
  `d0a31489…`、四轮启动（#38-1/#38-2 脚本缺陷、#38-3 验收、#38-4 C19 诊断）、
  G0/G1/G2/G3/G4/G6 PASS 与 G5 FAIL 两项阻断。**板卡终态：断电**（relay `c1 10`，
  ≥32 s，ping 100% 丢包），单飞锁已释放，write-sect 0/0、export 0/0。
- **关键产物哈希（本会话终态）**：最终 FIT `d0a31489…`（127,478,375 B，服务器
  `$S/wp12c38_prep/build/` 与 `/srv/tftp/xg-md/` 同名同哈希）；最终 initrd `7bf2edfe…`
  （110,242,156 B）；最终后端 `en7581_fp.ko` `ed6d7b80…`（1,348,800 B）；C6 核心
  `switch.ko` `678f0e0d…`（549,336 B）；内核 `Image.gz` `14d27265…`（#140）；
  `.mem` `5a566ab8…`；`Module.symvers` 参考值 `8d6da9db…`。历史链：
  H1 修复件 `21435a37…`（#34）→ 五补丁合并 `f1c49db5…`（#35/#36 前身）→ 守卫扩展
  `7138491c…`（#35/#36 板级件）→ Q1 `0c9553e5…`（#37）→ work_lag `ed6d7b80…`（#38）。
- **wp12* 文档/补丁库存（本会话，按波次）**：
  - 实现/交付：`wp12c1_mirror_impl.md`、`wp12c2_rate_limit_impl.md`、`wp12c3_mib_counters`
    （并入 c8_c3）、`wp12c4_mdb_impl.md`、`wp12c5_fdb_dump_impl.md`、`wp12c6_fdb_delete.md`、
    `wp12c8_c3_impl.md`、`wp12c19_lag_impl.md`、`wp12p3_fdb_delete_backend.md`、
    `wp12p4_write_guards.md`、`wp12z2_h1_fix_qemu.md`、`wp12z_unicast_fdb_hang_rc.md`；
  - 合并/治理：`wp12merge_five_patches.md`、`wp12ag_guard_extension_and_patch_cleanup.md`、
    `wp12aj_baseline_sync.md`、`wp12aj_c6_divergence_note.md`、
    `wp12ak_unguarded_hang_risk_audit.md`；
  - 基线/计划：`wp12aa_ponwrt_offload_baseline.md`、`wp12ab_official_platform_extension.md`、
    `wp12ac_kernel_offload_gap_inventory.md`、`wp12ad_register_reference_sources.md`、
    `wp12ae_workload_plan_v2.md`、`wp12af_next_packages_register_facts.md`、
    `wp12ah_workload_plan_v3.md`、`wp12ai_classb_s1_design.md`；
  - 研究 R1–R9：`wp12al_sub0_contract_facts.md`、`wp12am_board_silicon_evidence.md`、
    `wp12an_classb_userspace_reachability.md`、`wp12ao_integration_debt_inventory.md`、
    `wp12ap_0x6200_hazard_scope.md`、`wp12aq_capability_bitmap_decode.md`、
    `wp12ar_classb_second_pass.md`、`wp12as_s8_s9_feasibility.md`、
    `wp12at_bridge_vlan_offload_audit.md`；
  - 收敛/真机：`wp12c38_prep/wp12c38_prep_notes.md`、`board18_wp12z2/`、
    `board19_wp12merge/`、`board20_wp12q1/`、`board21_wp12c38/`、`BOARD_BOOT_LEDGER.md`；
  - 补丁：`$S/switch/patches/` 下 `wp12c1_port_mirror.patch`、`wp12c1_qemu_export.patch`、
    `wp12c2_port_rate_limit.patch`、`wp12c3_mib_counters.patch`、`wp12c4_mdb_offload.patch`、
    `wp12c5_fdb_dump.patch`、`wp12c6_fdb_event_type.patch`、`wp12c8_probe_tool.patch`、
    `wp12c8_qemu_export.patch`、`wp12c19_lag.patch`、`wp12p3_fdb_delete_backend.patch`、
    `wp12p4_write_guards.patch`、`wp12q1_guard_to_6fff.patch`、`wp12z2_en7581_gsw_h1.patch`、
    `wp12merge_all.patch`，以及规范化栈 `patches/merged/`（5 功能 + 1 总补丁）。
  - 聚合报告：`$S/docmerge_wp12/wp12_docmerge_report.md`（本节的源文档清单、逐条哈希与
    覆盖映射；不改动任何源 staging 文档）。

### 14. 假设 / 待证 / 未闭环（负结果保留）

1. **C19 两项阻断（Boot #38）**：F-38-01 stock 6.18 bonding 拒绝 IFF_UP 从设备（官方
   5.6.3 为 `dev_close` 后继续，REA 证据 `0x1033fc`），需按 S-1 对齐 bonding 并重建镜像；
   F-38-02 EN7581 上 MT7531 PTC/PTGC 块 `0x100–0x120` 读恒 0、文档复位值写后不保留，
   同窗对照正常；F-38-03 该块是否为「写生效、读恒 0」的只写实现**不能排除**（假设/待证）；
   F-38-04 官方 net 是否自行经 0x89F8/0x89F9 写 trunking 寄存器及偏移/使能条件未定（REA 后续）。
2. **C5 超时路径**：硅上 `-ETIMEDOUT` 逃逸无法在健康硅强制；有界性由墙钟 43 ms + 源码
   2056 上限 + QEMU C5.7 三重证明，硅上超时路径仍为 假设/待证。
3. **C1 语义差**：官方调用者只构造 8 字节描述符，`args[0]` 是 net 端口表索引；若官方 net
   在真板从不发端口设备路径，master 路径的按端口镜像可能不生效（待板级复核）。
4. **C2 首触边界**：QEMU 只证编码与调用链；`0x1040/0x10e0` 的硅片行为由 Boot #35 G4
   首次单读/写入验证（PASS），但更广的限速组合未穷举。
5. **P4 守卫行为**：QEMU 23/23 + 8/8；Boot #38 仅验证 0444 参数，0x3080/0x4030 的拒绝
   未逐地址上板复测（行为由同一 `gsw_valid_off` 机制保证，Q1 已证 0x6000–0x6fff 段）。
6. **Class B 八包**：在「官方 ELF 不可改」红线下 **INFEASIBLE**（R6/R8）；R7 的 C20
   4 字节 `.mem` 实验仅解决菜单可见性，数据面仍需 S-9 provider；N-1（limit-broadcasts
   等三个 bool）与 `/system/shell` 克隆仍是未启动的待办线索。
7. **桥 VLAN 卸载**：当前不通 **= parity**；接通属超 parity，需 S-1（attr/obj 白名单）
   + 后端 `port_set_vlan_opts` 实装，且 `vid==1`/CPU tagged 成员语义需按 R9 U4 重新裁决。
8. **wp12ak 审计**：9 段 UNGUARDED AND UNVERIFIED，其中 `0x2020–0x2030` 可达性最高；
   `0x3080` 轮询可能是第二个 H1 级挂死点（当前不可达，未证实）；`0x4030` 地址语义冲突
   已裁定为异族 QoS 命令窗（MT7531 上为只读 MIB）。
9. **H1 的适用边界**：H1 硬挂是 Lever B（`.mem` 挂载 Music 菜单）实验件的副作用；
   官方配置不挂载 Music 菜单，故该路径在官方配置下不可达——修复是按“可用性/安全性”
   补齐，不是官方 parity 缺口。
10. **QEMU 证明边界**：所有 QEMU 门只证寄存器编码与冻结分派链；真实 EN7581 GSW 的
    ATU 搜索时序、MIB 计数语义、ERLCR 时序、数据面转发均以真硅结果为准（S-5）。

## WP12 — Boot #39/#40：C19 官方对齐、模式门、真硅硬挂归因与软件 LAG 最终交付（2026-12-04）

> 本节汇总 2026-12-03/04 的 Boot #39/#40 两轮真机战役与 C-R1/C-R2/C-R3 服务器侧结论。证据树：`board22_wp12c39/`、`board23_wp12c40/`、`wp12c19s_wedge/`。

### 1. Boot #39（官方对齐 bonding.ko 上板）

- 镜像 `606301b2…`（仅 6.18.60 `bonding.ko` 换为 S-1 D-1 对齐件 `6b806fa7…`/1,280,080）。
- G1 61/61、G2 36/36 PASS。
- P0/P1：`0x100–0x120` 读全 0；6 写 `errno=0`、读回全 0（分支 A 不成立）；P2 不可执行；分支 C（B/C 歧义保留）。
- G5'：`add slaves=lan3` 成功（`LAG member 3 present`）；`set slaves=lan3,lan4` 在活动管理口 lan4 的 `dev_close` 后**真硅硬挂**（串口静默、无 oops/panic/看门狗），断电恢复。

### 2. C-R1/C-R2/C-R3（服务器侧）

- C-R1：官方 5.6.3 `bond_enslave` 裁决（`dev_close`→`dev_open`；不设从设备 MAC/MTU）；S-1 patch → `6b806fa7…`。
- C-R2：QEMU keep-ports 官方 CLI A/B（patched 建链成功；stock -EPERM）。
- C-R3：官方 bonding 仅对 mode∈{1,2,4}+端口标记位调 `switch_bond_add/del`；官方 `bond_netdev_event` 无 CHANGEUPPER；我方 C19 通知器全模式触发=官方语义分歧；QEMU 同二进制三场景阴性；锁序无静态环；串口静默配置层解释；H1/H2/H3 候选；模式门补丁 + 调试内核配置交付。

### 3. Boot #40（模式门 + T 矩阵 + T9 + SysRq）

- 模式门已应用（source `3678fccd…`），`en7581_fp.ko=2b03144e…`/1,354,936；`Module.symvers=8d6da9db…`。
- QEMU P2：gate 全 0 FAIL；官方 CLI mode-0 后端零 LAG；mode-1 `LAG member`/`LAG group 0 enabled`；Q1/P4 探针 PASS；唯一 crash=既有 packet_hook `dev_add_pack` WARN。
- 镜像 `accb420a…`/127,488,943（kernel/fdt 同 #39，仅 fp 差异；initrd `d30f688c…`）。
- T8 诊断内核：最小 NMI 需 `PERF_EVENTS=y`；`Image.gz=5070fff6…`、`-dbg` FIT `b9506a64…`；QEMU 预验证 roscompat `mod_sysfs_setup` Oops → init panic（配置增量 ABI 不兼容）→ **T8/Phase D 推迟**（需重建 roscompat+18 模块，改变二进制）。
- 真机 T 矩阵（每项独立启动；G1 每轮 61/61；T6 轮 G2 36/36；cleanup 每轮 24/24）：
  - T6 纯 lan4 disable/enable：**存活**（串口 eth4 link down/up）→ 基础端口关闭路径单独不挂。
  - T1 mode-0+模式门（scheduler）：**存活**（后端零 LAG）。
  - T1LIVE mode-0+模式门（#39-2 同交互通道，SSH 25 s 超时）：**存活**（peer 全程可达，恢复后 mgmt 返回）→ 触发通道非变量。
  - T4A mode-1 lag_enable=0：**存活**；T4B mode-1 lag_enable=1：**存活**，真硅 `LAG group 0 enabled: ports 3+4`，释放 `LAG group 0 disabled`。
  - T7 was_up=0：**存活**；T5 首从=lan4：**存活**；T2 静默关闭：**存活**。
  - T9：**不可执行**——官方/冻结配置关闭 SA 学习（ATU `count=0`×13；PSC `SA_DIS`；官方无 learn 控件）；官方 ping 出帧已证（`sent=2`）；probe 写 `0x108=0x3221` 接受、读回 0 → H-A/H-B 歧义保留。
  - T3：**不可按原设计执行**（lan3 入 bond 即端口关闭，短接线无法承载流量）。
- **硬挂归因收敛**：唯一正例 #39-2（mode-0、后端未门控、交互触发）；模式门后 mode-0 全变体（交互/scheduler/静默/was_up=0/首从 lan4）与 mode-1 后端活跃均存活；基础端口翻转与 stock D-5 均排除为充分原因。**最小必要组合 = mode-0 balance-rr enslave + C19 后端活动**；后端内部确切卡点仍 待证；故意以 #39 镜像+简化触发复现未成功（强时序敏感）。
- **D-3 真硅实证**：stock 6.18 `bond_release` 移除后不恢复从设备 up（官方会 `dev_open`）；T1 首轮 lan4 滞留 DOWN，经 OOB `ip link set eth4 up` 恢复；后续恢复采用官方 disable/enable 翻转。建议后续 S-1 扩展对齐 D-3。
- **SysRq（主 agent 追加）**：生产/调试配置均 `MAGIC_SYSRQ=y/0x1/SERIAL=y`；健康态 OOB `h` 与串口 BREAK `h` 均在串口打印 HELP（两通道 PASS）；DIAG 轮故意复现 #39-2 未成功 → 无 wedge 窗口；l/t 协议与工具就绪，待正例首动作。诊断例外：`echo 1 > /proc/sys/kernel/sysrq`（RAM）。
- **用户裁定（2026-12-04）**：C19 = 硬件 LAG 卸载不可用（未证实可用）→ 软件 LAG 官方奇偶交付 + 显式能力声明；Airoha EN7581 GSW 文档待获得（H-C/H-A2 暂不可解）。
- 矩阵两副本已更新（`a58abb4e…` 相同）；hash 登记 b19/b20/b21/b39 已更新为 `2b03144e…`。

### 4. 遗留/待证

1. D-3 `bond_release` 官方对齐 — **CLOSED（Boot #41，见 §5）**。
2. 后端硬挂确切机制（PTGC 写 vs 工作队列/RTNL 竞态）：仅 #39-2 正例；需可稳定复现的触发或厂商文档。
3. T9 H-A/H-B：受官方 SA 学习关闭阻断；需 Airoha 文档或受控 PSC 学习实验（超出本波授权）。
4. T8 诊断内核：需重建 roscompat+18 模块；未来重建应设 `MAGIC_SYSRQ_DEFAULT_ENABLE=0xffff`。
5. T3 非管理口流量：因端口关闭语义不可按原设计执行。

### 5. Boot #41（D-3 修复，2026-12-04）

- 补丁：`wp12c19t_bond_release_reopen_align.patch`（官方 `__bond_release_one @0x104dd8`
  行 26 快照 IFF_UP / 行 116 `dev_close` / 行 123–125 条件 `dev_open`，不受 `all` 门控）；
  与 C19R 并集 `bonding.ko=f684d450…`/1,280,216 B。
- 镜像 `00663149…`/127,489,079 B（唯一成员差异 6.18.60 bonding.ko；kernel/fdt 同 #40）。
- QEMU：pos0 恢复 0x1003；neg0 阴性对照 0x1002；pos1 0x1003 + LAG enabled/disabled；
  合并门 0 FAIL。
- 真板（三次启动；#41-1 夹具缺陷安全中止、#41-2 mode-0 PASS/mode-1 管理路径异常、
  **#41-3 最终**）：G0 24/24、G1 61/61、G2 36/36、cleanup 24/24；mode-0 mgmt
  drop 32.0→back 43.2（无 OOB）、释放后 0x1003；mode-1 OOB flags 0x1003×2、
  LAG enabled→disabled、0 crash；管理路径未恢复归因 **C19 teardown**（最后离开成员
  未重放 standalone 配置，后续项）；G6 `write-sect 0/0`、`/export` 0/0，断电 ≥32 s。
- 用户决定（2026-12-04）：wedge 微机制调查关闭为“待证”；SysRq 双通道已证。

## WP12 — Boot #42：S-10 总攻终态（2026-12-04）

- **基线**：内核 `6.18.60 #141`（`Image.gz 6b8e4630…`；唯一增量
  `kernel/patches/0001-ros-compact-link-notify.patch` `603e548e…`，IT-BR-02 S-1 对齐；
  `#140` `14d27265…` 已从 Boot #41 FIT 提取保存，可回退）。
- **FIT**：`xg-md-fwdfast-p0-wp12c42-mem.itb` = `96ea3aa1…` / 127,519,283 B；
  成员 kernel `6b8e4630…`、fdt `61c47d1d…`、ramdisk `d33ff97e…`（A/B 一致）。
- **模块集**：`en7581_fp=5b900d15…`/1,355,264（C19 teardown 修复，
  `wp12c19u_bond_del_reprogram.patch` `ccbd0cf3…`）、`packet_hook=b6f4d15f…`/1,308,744
  （DHCP RX tap 修复，`wp12s10_packet_hook_rx_tap.patch` `65e2a256…`，182 行）、
  `bonding=f684d450…`、`switch=678f0e0d…`。
- **修复门硬件 PROVEN**：IT-BR-02（#141 compact 通知，V1/V2/V5 PASS）、C19 teardown
  （mode-0 + mode-1×2 PASS；SSP `0xffff` FID1=3、PCR matrix `0x40`、flags `0x1003`、
  ~32 s 掉线后 ~43 s 自愈）、IT-DHCP-01（lease `bound`、四步 pcap）、IT-IPV6-01
  （`DAc` connected 路由 + 双向 ping6 3/3，判据修正）。
- **S-10 台账终态**：清点 97 个 latest-by-id PARTIAL（A 60 / B 34 / C 3）；
  Boot #42 追加 61 行（PASS 43 / E 15 / NOT-CLOSED 1 / PARTIAL-by-design 1 / H 1，
  其中含 1 行 C19-TEARDOWN 验证 PASS）；**latest-by-id PARTIAL = 0**（1136 对象）；
  `results.jsonl` 最终 `0df2f249…`；G0 25/25、G1 64/64、G2 36/36；板卡 OFF、锁释放。
- **7 个真实模块恢复缺口**：mesh×3、OVPN client×3、macsec×1；官方 7.26beta7 NPK 随包
  提供 5.6.3 `mesh.ko`/`ovpn.ko`/`macsec.ko`，我方无 6.18.60 对应件且
  `CONFIG_OVPN`/`CONFIG_MACSEC` 未开；本战役不恢复，登记后续波次（用户决策待定）。
- **开放项**：PPPoE 生命周期家族（板级 monitor E）、SCEP RA renew NOT-CLOSED、
  OVPN server export E、IT-BR-01 E1 拓扑受限（E2/E3/E5 已采集）、SSH/TELNET 凭据交互 E、
  ACME/备份恢复 E。详见 `docs/RESEARCH-STATE.md` 与
  `docs/board/reports/board25_wp12c42/wp12c42_board42_report.md`。

### S-10 附注（2026-12-04）：WireGuard「私钥不导出」语义更正（R-10 留档）

- **更正对象**：此前闭环交接中的简写“private-key non-export = 官方行为”**不成立**，自 2026-12-04 起作废。
- 路径变量：`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；`$P=/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__net`。
- **REA 证据**（官方 `net` sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`，Ghidra 12.2）：
  - `FUN_000df344 @0xdf344` 的 `wg-export` 分支（param_4==1）在私钥已配置时写 `PrivateKey = <接口私钥>`（`$P/functions/0xdf344.c:142`；xref `$S/partial_closure/rea_wg/xref_privatekey_prefix.json`）。
  - `FUN_000dd2f0 @0xdd2f0` 的客户端配置生成：私钥为空时写固定占位 `PrivateKey = AAAA…AEA=`（`0xdd2f0.c:52`），私钥已配置时写真实私钥（`0xdd2f0.c:55`）；`FUN_000df344` 的 param_4==4 分支调用它并返回 conf/qr（`0xdf344.c:44-77`）。
  - `FUN_000deffc @0xdeffc` 接受 `config-file`/`config-string`（`0xdeffc.c:47`），`FUN_000d77b4 @0xd77b4` 解析 `PrivateKey`/`ListenPort`（`0xd77b4.c:141/145`）。
- **我方口径**：不执行 `wg-export` / 完整 `wg-import` / `show-client-config`，是 **R-10/PON R10 证据纪律下的有意设计偏离**（私钥材料不得进入验收证据/仓库/文档/脚本），**不是官方 parity**；三行保留 `PARTIAL-by-design`，`ops=0`。
- **依据交付**：`$S/partial_closure/wp12s10_partial_inventory.md`（sha256 `067365e644bd8f0506004f51e6b7ad6c1ac8bfb404964fc263fa87be14b34935`）§3.1–§3.4；改判登记册 `$S/partial_closure/wp12s10_reclass_register.md` §3。
- **R-10**：负结果/更正结果留档，不删除、不改写旧记录；本附注只追加。
