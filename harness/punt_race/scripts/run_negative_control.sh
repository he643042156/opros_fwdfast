#!/bin/bash
# S-11r3 QEMU negative control: prove the harness detects loss.
#
# Starts a second private QEMU stack whose relay counts matching A frames
# but deliberately does not inject them into the guest's lan2 NIC.  The
# harness must classify all four frames as l3_to_l2 (wire left the inject
# NIC, never seen at the bridge port) and report first_failure_iter=1.
set -u
D=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race
RUN=${1:-$D/qemu_validation/negative_control_$(date -u +%Y%m%dT%H%M%SZ)}
R=/tmp/wp12s11r3_punt_neg
mkdir -p "$RUN"
exec > >(tee -a "$RUN/negative.log") 2>&1
ROSENV=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/board12_wp12f/tools/rosenv.sh
set -a; . "$ROSENV"; set +a

echo "== negative control RUN=$RUN"
PUNT_RUNTIME=$R bash "$D/scripts/qemu_stack.sh" stop >/dev/null 2>&1 || true
PUNT_RUNTIME=$R DROP_MATCH=1 \
  A_PORT=19240 B_PORT=19241 SSH_PORT=22494 DBG_PORT=22422 \
  HTTP_PORT=22490 TELNET_PORT=22493 WIN_PORT=22491 \
  bash "$D/scripts/qemu_stack.sh" start | tee "$RUN/qemu_start.txt"
for i in $(seq 1 90); do
  ss -ltn 2>/dev/null | grep -q ":22494 " && break
  sleep 2
done
sleep 15
timeout 600 python3 "$D/scripts/punt_harness.py" \
  --backend qemu --arm steady --n 1 \
  --host 127.0.0.1 --ssh-port 22494 --dbg-port 22422 \
  --out "$RUN/harness" --relay-stats "$R/relay.stats.json" \
  --fdb-probe --no-atu --setup-wait 2.0 --frame-gap 0.3 --settle 0.3 \
  > "$RUN/harness.out" 2>&1
echo "HARNESS_RC=$?"
PUNT_RUNTIME=$R bash "$D/scripts/qemu_stack.sh" stop >/dev/null 2>&1 || true
sleep 1
for f in relay.log relay.stats.json console.log; do
  [ -f "$R/$f" ] && cp -p "$R/$f" "$RUN/$f" 2>/dev/null || true
done
python3 - "$RUN" <<'PY'
import json, os, sys
run = sys.argv[1]
s = json.load(open(os.path.join(run, "harness", "summary.json")))
arm = s.get("arms", {}).get("steady", {})
res = {"n_frames": arm.get("n_frames"), "frames_ok": arm.get("frames_ok"),
       "hops": arm.get("hops"), "first_failure_iter":
       arm.get("first_failure_iter"),
       "fdb_present_frames": arm.get("fdb_present_frames"),
       "expected": "4/4 l3_to_l2, first_failure_iter=1, no FDB learning",
       "ok": (arm.get("frames_ok") == 0 and
              (arm.get("hops") or {}).get("l3_to_l2") == 4 and
              arm.get("first_failure_iter") == 1 and
              arm.get("fdb_present_frames") == 0)}
with open(os.path.join(run, "negative_result.json"), "w",
          encoding="utf-8") as f:
    json.dump(res, f, indent=1, ensure_ascii=False)
print(json.dumps(res, indent=1, ensure_ascii=False))
sys.exit(0 if res["ok"] else 1)
PY
echo "NEG_RC=$?"
( cd "$RUN" && find . -type f ! -name SHA256SUMS -print0 | sort -z | \
    xargs -0 sha256sum > SHA256SUMS 2>/dev/null || true )
echo "== negative control done"
