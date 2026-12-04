#!/bin/bash
# wp12l milestone-3: official RouterOS pairing launcher (official 5.6.3 kernel
# + stock/derived initramfs + official NPK disk image). Guest writes are
# disposable (snapshot=on).
# Usage: run_official.sh start|stop|status|send <text>
# Env: K/I/D/APPEND/LOG, MODE=uefi (default) or MODE=dt, DTB, QEMU_EXTRA,
#      MEM, SMP.
set -u
M=/home/free/xg-ros/qemu-xg/m3
Q=/home/free/xg-ros/qemu-xg
K=${K:-$M/artifacts/Image726}
I=${I:-$M/artifacts/chr_initramfs.cpio}
D=${D:-$M/artifacts/chr7238-base.img}
APPEND=${APPEND:-"console=ttyAMA0,115200 ignore_loglevel"}
LOG=${LOG:-$M/logs/console.log}
MODE=${MODE:-uefi}
DTB=${DTB:-$Q/virt-qemu-2g2c.dtb}
SOCK=$M/console.sock
FIFO=$M/serial.in
MON=$M/monitor.sock
PID=$M/qemu.pid
HOLD=$M/serial-hold.pid
MEM=${MEM:-2048}; SMP=${SMP:-2}
NET=${NET:-10.0.2.0/24}; NET_HOST=${NET_HOST:-10.0.2.2}; DHCPSTART=${DHCPSTART:-10.0.2.15}; GUEST=${GUEST:-10.0.2.15}

start() {
  [ -f "$PID" ] && kill -0 "$(cat "$PID")" 2>/dev/null && { echo "already running pid $(cat "$PID")"; exit 0; }
  pkill -f "qemu-system-aarch64.*$SOCK" 2>/dev/null
  rm -f "$LOG" "$SOCK" "$FIFO" "$MON" "$PID" "$HOLD" "$LOG.hold"
  local bootdev=()
  if [ "$MODE" = "uefi" ]; then
    bootdev=(-bios /usr/share/qemu-efi-aarch64/QEMU_EFI.fd)
  else
    bootdev=(-dtb "$DTB")
  fi
  local diskargs=()
  if [ "$D" != "none" ]; then
    diskargs=(-drive if=none,id=hd0,format=raw,file=$D,snapshot=on -device virtio-blk-device,drive=hd0)
  fi
  qemu-system-aarch64 \
    -M virt -cpu cortex-a53 -m "$MEM" -smp "$SMP" \
    "${bootdev[@]}" \
    -kernel "$K" -initrd "$I" -append "$APPEND" \
    "${diskargs[@]}" \
    -chardev "socket,id=ser0,path=$SOCK,server=on,wait=off,logfile=$LOG" \
    -serial chardev:ser0 \
    -monitor "unix:$MON,server=on,wait=off" \
    -netdev "user,id=mgmt,net=$NET,host=$NET_HOST,dhcpstart=$DHCPSTART,hostfwd=tcp:127.0.0.1:8894-$GUEST:22,hostfwd=tcp:127.0.0.1:8890-$GUEST:80,hostfwd=tcp:127.0.0.1:8891-$GUEST:8291" \
    -device "virtio-net-device,netdev=mgmt,mac=52:54:00:12:34:56" \
    ${QEMU_EXTRA:-} \
    -display none -no-reboot -daemonize -pidfile "$PID"
  sleep 0.5
  nohup python3 "$Q/serial-hold.py" "$SOCK" "$LOG.hold" "$FIFO" >/dev/null 2>&1 &
  echo $! > "$HOLD"
  echo "started qemu pid=$(cat "$PID") mode=$MODE log=$LOG"
  echo "  kernel=$K"
  echo "  initrd=$I"
  echo "  disk  =$D"
  echo "  append=$APPEND"
}
stop() {
  [ -f "$HOLD" ] && { kill "$(cat "$HOLD")" 2>/dev/null; rm -f "$HOLD"; }
  [ -f "$PID" ] && { kill "$(cat "$PID")" 2>/dev/null; sleep 1; rm -f "$PID"; }
  pkill -f "qemu-system-aarch64.*$SOCK" 2>/dev/null
  rm -f "$SOCK" "$MON" "$FIFO"
  echo stopped
}
status() {
  if [ -f "$PID" ] && kill -0 "$(cat "$PID")" 2>/dev/null; then
    echo "RUNNING pid=$(cat "$PID") log=$LOG"
    tail -n 6 "$LOG" 2>/dev/null
  else echo "NOT running"; return 1; fi
}
send() {
  if [ -f "$HOLD" ] && kill -0 "$(cat "$HOLD")" 2>/dev/null; then
    printf "%s\n" "$*" > "$FIFO"
  else
    echo "send: no serial reader"
  fi
}
case "${1:-status}" in
  start) start;; stop) stop;; status) status;;
  send) shift; send "$@";;
  *) echo usage >&2; exit 2;;
esac
