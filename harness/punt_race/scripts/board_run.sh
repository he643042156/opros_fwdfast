#!/bin/bash
# S-11r3 IT-BR-01 CPU-punt harness: Boot #47 board runner (STAGED).
#
# PRECONDITIONS (enforced unless overridden):
#   * the Boot #47 single-flight lock is already held by the boot driver;
#     this script never takes or releases it;
#   * the official image (bridge2-fix gates) is already up and the bridge2
#     gates have finished;
#   * lan2<->lan3 short is in place and both links are link-ok.
#
# Runs the full N=50 churn + N=50 steady harness, then a read-only crash
# scan and a leftover-object check.  It does NOT power off the board.
set -u
D=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race
ROSENV=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/board12_wp12f/tools/rosenv.sh
LOCK=/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/.lock
N=50
SERIAL=""
OUT=""
SKIP_PRE=0
LOCK_CHECK=1
ARMS=both
ATU_FLAG="--atu-every"
ATU_N=1
FDB_PROBE_N=0
while [ $# -gt 0 ]; do
  case "$1" in
    --n) N=$2; shift 2 ;;
    --serial) SERIAL=$2; shift 2 ;;
    --out) OUT=$2; shift 2 ;;
    --skip-preflight) SKIP_PRE=1; shift ;;
    --no-lock-check) LOCK_CHECK=0; shift ;;
    --arms) ARMS=$2; shift 2 ;;
    --atu-every) ATU_FLAG="--atu-every"; shift ;;
    --atu-n) ATU_N=$2; ATU_FLAG="--atu-every"; shift 2 ;;
    --no-atu) ATU_FLAG="--no-atu"; shift ;;
    --fdb-probe-arm) FDB_PROBE_N=$2; shift 2 ;;
    *) echo "usage: $0 [--n 50] [--serial LOG] [--out DIR] [--arms both|churn|steady] [--no-atu] [--fdb-probe-arm N] [--skip-preflight] [--no-lock-check]" >&2; exit 2 ;;
  esac
done
STAMP=$(date -u +%Y%m%dT%H%M%SZ)
[ -n "$OUT" ] || OUT=$D/board_run_$STAMP
mkdir -p "$OUT"
exec > >(tee -a "$OUT/board_run.log") 2>&1
echo "== S-11r3 board run $STAMP N=$N OUT=$OUT"

if [ "$LOCK_CHECK" = 1 ]; then
  if [ ! -e "$LOCK" ]; then
    echo "LOCK FILE MISSING: $LOCK (pass --no-lock-check only if the boot driver uses another lock)" >&2
    exit 2
  fi
  if flock -n "$LOCK" -c true; then
    echo "SINGLE-FLIGHT LOCK IS FREE: refusing to run (take the lock first)" >&2
    exit 2
  fi
  echo "lock held: $LOCK"
fi

set -a
. "$ROSENV"
set +a
export ROS_HOST=${ROS_HOST:-192.168.50.136}

if [ "$SKIP_PRE" != 1 ]; then
  python3 "$D/scripts/board_preflight.py" --out "$OUT/preflight"
  rc=$?
  echo "PREFLIGHT_RC=$rc"
  [ $rc -eq 0 ] || { echo "preflight failed; aborting"; exit $rc; }
fi

# ---- main arms ------------------------------------------------------------
if [ "$ARMS" = both ] || [ "$ARMS" = churn ]; then
  echo "== arm churn N=$N"
  timeout 3600 python3 "$D/scripts/punt_harness.py" \
    --backend board --arm churn --n "$N" \
    --out "$OUT/harness" $ATU_FLAG --atu-every-n "$ATU_N" \
    --setup-wait 3.0 --frame-gap 1.0 --settle 0.6 \
    > "$OUT/harness_churn.out" 2>&1
  echo "CHURN_RC=$?"
fi
if [ "$ARMS" = both ] || [ "$ARMS" = steady ]; then
  echo "== arm steady N=$N"
  timeout 2400 python3 "$D/scripts/punt_harness.py" \
    --backend board --arm steady --n "$N" \
    --out "$OUT/harness_steady" $ATU_FLAG --atu-every-n "$ATU_N" \
    --setup-wait 3.0 --frame-gap 1.0 --settle 0.6 \
    > "$OUT/harness_steady.out" 2>&1
  echo "STEADY_RC=$?"
fi
if [ "$FDB_PROBE_N" -gt 0 ]; then
  echo "== FDB-learning arm N=$FDB_PROBE_N (deletes source FDB entry per frame)"
  timeout 1200 python3 "$D/scripts/punt_harness.py" \
    --backend board --arm steady --n "$FDB_PROBE_N" \
    --out "$OUT/harness_fdb" --fdb-probe --no-atu \
    --setup-wait 2.0 --frame-gap 0.5 --settle 0.3 \
    > "$OUT/harness_fdb.out" 2>&1
  echo "FDB_RC=$?"
fi

# ---- post-run evidence ----------------------------------------------------
{
  echo "== dmesg crash scan"
  python3 - <<'PY'
import sys
sys.path.insert(0, "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race/scripts")
from punt_cli import dbgsh
out, err = dbgsh("192.168.50.136", 2222,
                 "dmesg | grep -cE 'Oops|BUG:|kernel panic|NETDEV WATCHDOG'; "
                 "dmesg | grep -iE 'symbol_get|en7581|switch' | tail -20; "
                 "echo __DONE__", timeout=30)
print(out)
if err: print("ERR", err)
PY
} > "$OUT/post_crash_scan.txt" 2>&1

if [ -n "$SERIAL" ] && [ -f "$SERIAL" ]; then
  cp -p "$SERIAL" "$OUT/serial.log"
  grep -cE "Oops|BUG:|kernel panic|NETDEV WATCHDOG|restart_task" \
    "$SERIAL" > "$OUT/serial_crash_count.txt" 2>&1 || true
  tail -c 200000 "$SERIAL" > "$OUT/serial_tail.txt"
fi

{
  echo "== leftover check"
  python3 - <<'PY'
import sys
sys.path.insert(0, "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race/scripts")
from punt_cli import CliSession
c = CliSession("192.168.50.136", 22).connect()
for cmd in ("/interface bridge print detail",
            "/interface bridge port print detail",
            "/ip address print detail where comment~\"s11r3\"",
            "/ip arp print detail where comment~\"s11r3\"",
            "/interface ethernet print stats"):
    print("### " + cmd)
    print(c.run(cmd, timeout=30))
c.close()
PY
} > "$OUT/post_leftover_check.txt" 2>&1

# Best-effort removal of this harness's own objects if a run was interrupted.
python3 - <<'PY' > "$OUT/cleanup.txt" 2>&1
import sys
sys.path.insert(0, "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race/scripts")
from punt_cli import CliSession
c = CliSession("192.168.50.136", 22).connect()
for cmd in ("/ip arp remove [find where comment=s11r3-punt]",
            "/ip address remove [find where comment=s11r3-punt]",
            "/interface bridge port remove [find where comment=s11r3-punt]",
            "/interface bridge remove [find where comment=s11r3-punt]"):
    try:
        print(c.run(cmd, 25))
    except Exception as e:
        print("ERR", e)
c.close()
PY

# ---- archive hashes -------------------------------------------------------
{
  echo "== harness artifacts"
  sha256sum "$D/scripts/punt_harness.py" "$D/scripts/punt_cli.py" \
    "$D/scripts/punt_relay.py" "$D/scripts/board_preflight.py"
  echo "== serial"
  sha256sum "$OUT/serial.log" 2>/dev/null || true
} > "$OUT/artifact_hashes.txt" 2>&1

( cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | \
    sort -z | xargs -0 sha256sum > SHA256SUMS )
echo "== done $STAMP"
