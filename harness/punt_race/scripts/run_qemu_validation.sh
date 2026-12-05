#!/bin/bash
# S-11r3 QEMU mechanics validation driver (S-5 pre-validation).
#
# Starts a private QEMU full-stack instance (kernel #141 + production initrd,
# official RouterOS 7.26beta7 userspace), runs the N=50 x 2-arm harness,
# an FDB-learning probe arm, and the raw-frame bridge-delivery proof, then
# stops the exact PIDs and archives console/relay/pcap evidence.
set -u
D=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race
R=/tmp/wp12s11r3_punt
STAMP=$(date -u +%Y%m%dT%H%M%SZ)
RUN=$D/qemu_validation/run_$STAMP
H=$RUN/harness
mkdir -p "$RUN" "$H"
OUTER=$RUN/driver.log
exec > >(tee -a "$OUTER") 2>&1
ROSENV=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/board12_wp12f/tools/rosenv.sh
set -a
. "$ROSENV"
set +a

echo "== S-11r3 QEMU validation $STAMP"
echo "RUN=$RUN"

cleanup() {
  echo "== stopping private QEMU (exact PIDs)"
  bash "$D/scripts/qemu_stack.sh" stop || true
  for f in console.log relay.log relay.pcap relay.stats.json; do
    [ -f "$R/$f" ] && cp -p "$R/$f" "$RUN/$f" 2>/dev/null || true
  done
}
trap cleanup EXIT

bash "$D/scripts/qemu_stack.sh" stop >/dev/null 2>&1 || true
sleep 2
bash "$D/scripts/qemu_stack.sh" start | tee "$RUN/qemu_start.txt"
for i in $(seq 1 90); do
  if ss -ltn 2>/dev/null | grep -q ":22394 "; then break; fi
  sleep 2
done
sleep 20
# Ready probe: official CLI inside the guest
for i in $(seq 1 30); do
  if python3 - "$RUN" <<'PY'
import sys, os
sys.path.insert(0, "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race/scripts")
from punt_cli import CliSession
try:
    c = CliSession("127.0.0.1", 22394).connect(timeout=20)
    out = c.run("/system identity print", timeout=20)
    c.close()
    print(out)
    sys.exit(0 if "name:" in (out or "") else 1)
except Exception as e:
    print("not ready:", e)
    sys.exit(1)
PY
  then echo "CLI_READY"; break; fi
  sleep 3
done

# ---- environment evidence -------------------------------------------------
{
  echo "== guest uname"; python3 - <<'PY'
import sys
sys.path.insert(0, "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race/scripts")
from punt_cli import dbgsh
for cmd in ("uname -a", "cat /proc/modules", "cat /sys/kernel/fp_bridge_active",
            "cat /sys/kernel/fp_bridge_counter",
            "ls -l /sys/kernel/fp_bridge_active /sys/kernel/fp_bridge_counter",
            "sha256sum /packet_hook.ko /xt_misc.ko 2>/dev/null",
            "ls /sys/kernel/debug", "dmesg | grep -iE 'packet_hook|bridge2|symbol_get' | tail -20",
            "ip -d link show", "/bin/true"):
    out, err = dbgsh("127.0.0.1", 22322, cmd + "; echo __DONE__", timeout=25)
    print("### " + cmd)
    print(out)
    if err: print("ERR", err)
PY
  echo "== official interfaces"; python3 - <<'PY'
import sys
sys.path.insert(0, "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race/scripts")
from punt_cli import CliSession
c = CliSession("127.0.0.1", 22394).connect()
for cmd in ("/interface print detail", "/interface ethernet print detail",
            "/system resource print", "/system package print"):
    print("### " + cmd)
    print(c.run(cmd, timeout=25))
c.close()
PY
  echo "== artifacts"; sha256sum "$D/artifacts/Image.gz-k141" "$D/artifacts/virt-qemu-2g2c.dtb"
  sha256sum /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/board26_wp12c43/build/initrd-fp-p0-wp12c43-mem.cpio
  qemu-system-aarch64 --version | head -1
} > "$RUN/environment.txt" 2>&1

# ---- main statistical arms ------------------------------------------------
echo "== harness N=50 x 2 arms"
timeout 5400 python3 "$D/scripts/punt_harness.py" \
  --backend qemu --arm both --n 50 \
  --out "$H" \
  --relay-stats "$R/relay.stats.json" \
  --setup-wait 3.0 --frame-gap 1.0 --settle 0.4 --relay-settle 0.2 \
  > "$RUN/harness.out" 2>&1
echo "HARNESS_RC=$?"

# ---- FDB-learning probe (3 iterations, source entry deleted per frame) ---
echo "== FDB probe arm"
timeout 900 python3 "$D/scripts/punt_harness.py" \
  --backend qemu --arm steady --n 3 \
  --out "$RUN/fdbprobe" \
  --relay-stats "$R/relay.stats.json" \
  --fdb-probe --no-atu \
  --setup-wait 2.0 --frame-gap 0.5 --settle 0.3 --relay-settle 0.1 \
  > "$RUN/fdbprobe.out" 2>&1
echo "FDBPROBE_RC=$?"

# ---- generic-layer delivery proof ----------------------------------------
echo "== delivery proof"
timeout 300 python3 "$D/scripts/punt_delivery.py" \
  --out "$RUN/delivery" > "$RUN/delivery.out" 2>&1
echo "DELIVERY_RC=$?"

# ---- post-run crash scan --------------------------------------------------
{
  echo "== dmesg crash scan"
  python3 - <<'PY'
import sys
sys.path.insert(0, "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race/scripts")
from punt_cli import dbgsh
out, err = dbgsh("127.0.0.1", 22322,
                 "dmesg | grep -cE 'Oops|BUG:|kernel panic|NETDEV WATCHDOG'; "
                 "dmesg | grep -iE 'symbol_get|bridge2' | tail -10; "
                 "echo __DONE__", timeout=25)
print(out)
if err: print("ERR", err)
PY
} > "$RUN/post_crash_scan.txt" 2>&1

echo "== archiving runtime evidence"
cp -p "$R/console.log" "$RUN/console.log" 2>/dev/null || true
cp -p "$R/relay.log" "$RUN/relay.log" 2>/dev/null || true
cp -p "$R/relay.pcap" "$RUN/relay.pcap" 2>/dev/null || true
cp -p "$R/relay.stats.json" "$RUN/relay.stats.json" 2>/dev/null || true

echo "== summary"
python3 "$D/scripts/qemu_summarize.py" --run "$RUN" > "$RUN/summarize.out" 2>&1
echo "SUMMARIZE_RC=$?"
echo "== done $STAMP"
