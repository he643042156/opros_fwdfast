#!/bin/bash
# S-11r3 CPU-punt race harness: own QEMU full-stack instance.
#
# Boots the delivered kernel #141 + production initrd (official RouterOS
# 7.26beta7 userspace + LeverB .mem) with FOUR NICs:
#   mgmt  : slirp 10.0.2.0/24 + hostfwd (CLI SSH / dbgsh)
#   l3    : QEMU socket -> relay port A   (guest tx "out lan3")
#   l2    : QEMU socket <- relay port B   (guest ingress "lan2")
# The relay loops A->B only frames addressed to the bridge admin MAC,
# emulating the Boot #46 lan3 -> short -> lan2 path at L2.
#
# Exact-PID cleanup only: stop() kills the PIDs recorded in $R, never a
# name/pattern.  Other waves' QEMU instances are untouched.
set -eu

D=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/punt_race
ART=$D/artifacts
R=${PUNT_RUNTIME:-/tmp/wp12s11r3_punt}
KERNEL=$ART/Image.gz-k141
DTB=$ART/virt-qemu-2g2c.dtb
INITRD=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/board26_wp12c43/build/initrd-fp-p0-wp12c43-mem.cpio
BOOTARGS=/home/free/xg-ros/qemu-xg/bootargs.qemu
SERIAL_HOLD=/home/free/xg-ros/qemu-xg/serial-hold.py
KERNEL_SHA=6b8e4630bafb55866d84892e691b968b6c369879eb8eee0c320da38231cae007
DTB_SHA=7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14
INITRD_SHA=fc1a9c7118dc45fb103152c77bb6ebd10657ad8802f715e627b16e6f90deba8e

A_PORT=${A_PORT:-19230}
B_PORT=${B_PORT:-19231}
SSH_PORT=${SSH_PORT:-22394}
DBG_PORT=${DBG_PORT:-22322}
HTTP_PORT=${HTTP_PORT:-22390}
TELNET_PORT=${TELNET_PORT:-22393}
WIN_PORT=${WIN_PORT:-22391}
MEM=${MEM:-2048}
SMP=${SMP:-2}
BR_MAC=${BR_MAC:-02:11:22:33:44:55}

ident() {
  got=$(sha256sum "$1" | awk '{print $1}')
  [ "$got" = "$2" ] || { echo "IDENTITY MISMATCH $1 got=$got want=$2" >&2; exit 1; }
}

port_free() {
  ! ss -ltn 2>/dev/null | grep -qE ":$1[[:space:]]"
}

start() {
  mkdir -p "$R"
  ident "$KERNEL" "$KERNEL_SHA"
  ident "$DTB" "$DTB_SHA"
  ident "$INITRD" "$INITRD_SHA"
  for p in "$A_PORT" "$B_PORT" "$SSH_PORT" "$DBG_PORT" "$HTTP_PORT" \
           "$TELNET_PORT" "$WIN_PORT"; do
    port_free "$p" || { echo "PORT $p already in use; refusing" >&2; exit 1; }
  done
  if [ -f "$R/qemu.pid" ] && kill -0 "$(cat "$R/qemu.pid")" 2>/dev/null; then
    echo "already running qemu pid $(cat "$R/qemu.pid")"; exit 0
  fi
  rm -f "$R"/qemu.pid "$R"/relay.pid "$R"/serial-hold.pid \
        "$R"/console.sock "$R"/monitor.sock "$R"/serial.in \
        "$R"/relay.ready "$R"/relay.stats.json "$R"/console.log \
        "$R"/console.log.hold "$R"/relay.log "$R"/relay.pcap \
        "$R"/relay.ctl

  local relay_extra=()
  [ "${DROP_MATCH:-0}" = "1" ] && relay_extra+=(--drop-match)
  nohup python3 "$D/scripts/punt_relay.py" \
    --a-port "$A_PORT" --b-port "$B_PORT" \
    --log "$R/relay.log" --pcap "$R/relay.pcap" \
    --stats "$R/relay.stats.json" --ready-file "$R/relay.ready" \
    --ctl "$R/relay.ctl" "${relay_extra[@]}" \
    --filter-dst "$BR_MAC" >"$R/relay.out" 2>&1 &
  echo $! > "$R/relay.pid"
  for _ in $(seq 1 50); do
    [ -f "$R/relay.ready" ] && break
    sleep 0.1
  done
  [ -f "$R/relay.ready" ] || { echo "relay did not become ready" >&2; exit 1; }

  local append
  # ros.novirtiotest=1 makes the compat init rewrite every virtio NIC to the
  # management MAC (the board QEMU baseline only ever used one data NIC).
  # The three-NIC punt topology needs distinct MACs, so it is stripped unless
  # KEEP_NOVIRTIOTEST=1 is explicitly requested.
  append=$(cat "$BOOTARGS")
  if [ "${KEEP_NOVIRTIOTEST:-0}" != "1" ]; then
    append=$(printf '%s' "$append" | sed 's/ ros\.novirtiotest=1//')
  fi
  append="$append ros.insmod=${INSMOD:-/packet_hook.ko,/xt_misc.ko}"
  local fwds="hostfwd=tcp:127.0.0.1:$WIN_PORT-10.0.2.15:8291"
  fwds="$fwds,hostfwd=tcp:127.0.0.1:$TELNET_PORT-10.0.2.15:23"
  fwds="$fwds,hostfwd=tcp:127.0.0.1:$HTTP_PORT-10.0.2.15:80"
  fwds="$fwds,hostfwd=tcp:127.0.0.1:$SSH_PORT-10.0.2.15:22"
  fwds="$fwds,hostfwd=tcp:127.0.0.1:$DBG_PORT-10.0.2.15:2222"

  qemu-system-aarch64 \
    -M virt -cpu cortex-a53 -m "$MEM" -smp "$SMP" \
    -dtb "$DTB" -kernel "$KERNEL" -initrd "$INITRD" -append "$append" \
    -chardev "socket,id=ser0,path=$R/console.sock,server=on,wait=off,logfile=$R/console.log" \
    -serial chardev:ser0 -monitor "unix:$R/monitor.sock,server=on,wait=off" \
    -netdev "user,id=mgmt,net=10.0.2.0/24,host=10.0.2.2,dhcpstart=10.0.2.15,$fwds" \
    -device "virtio-net-device,netdev=mgmt,mac=52:54:00:12:34:56" \
    -netdev "socket,id=l3,connect=127.0.0.1:$A_PORT" \
    -device "virtio-net-device,netdev=l3,mac=52:54:00:12:35:11" \
    -netdev "socket,id=l2,connect=127.0.0.1:$B_PORT" \
    -device "virtio-net-device,netdev=l2,mac=52:54:00:12:35:12" \
    -display none -no-reboot -daemonize -pidfile "$R/qemu.pid"
  sleep 0.5
  nohup python3 "$SERIAL_HOLD" "$R/console.sock" "$R/console.log.hold" \
        "$R/serial.in" >/dev/null 2>&1 &
  echo $! > "$R/serial-hold.pid"
  echo "qemu pid=$(cat "$R/qemu.pid") relay pid=$(cat "$R/relay.pid")" \
       "ssh=127.0.0.1:$SSH_PORT dbgsh=127.0.0.1:$DBG_PORT" \
       "relay=$A_PORT/$B_PORT"
}

stop() {
  for f in serial-hold.pid qemu.pid relay.pid; do
    if [ -f "$R/$f" ]; then
      pid=$(cat "$R/$f")
      kill "$pid" 2>/dev/null || true
      for _ in $(seq 1 30); do
        kill -0 "$pid" 2>/dev/null || break
        sleep 0.1
      done
      kill -9 "$pid" 2>/dev/null || true
      rm -f "$R/$f"
    fi
  done
  rm -f "$R/console.sock" "$R/monitor.sock" "$R/serial.in" "$R/relay.ctl"
  echo "stopped (exact PIDs from $R)"
}

status() {
  if [ -f "$R/qemu.pid" ] && kill -0 "$(cat "$R/qemu.pid")" 2>/dev/null; then
    echo "RUNNING qemu=$(cat "$R/qemu.pid") relay=$(cat "$R/relay.pid" 2>/dev/null)"
    tail -n 3 "$R/console.log" 2>/dev/null || true
  else
    echo "NOT running"
    return 1
  fi
}

case "${1:-status}" in
  start) start ;;
  stop) stop ;;
  status) status ;;
  *) echo "usage: $0 {start|stop|status}" >&2; exit 2 ;;
esac
