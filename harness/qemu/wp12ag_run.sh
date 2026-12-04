#!/bin/bash
# wp12merge isolated QEMU launcher (new file; does not modify any existing
# launcher).  Boots kernel #140 + the wp12merge initrd, which carries:
#   /ros/en7581_fp.ko        = the merged PRODUCTION artifact
#   /ros/wp12merge_gate.ko   = merged sources + unified gate (replaces the
#                              backend: it embeds every en7581_fp object)
#   /ros/wp12c8c3_probe      = userland C8 gate driver
#   /ros/wp12v_selftest.ko   = fdb_get / vendor-parity cross-regression
#   /ros/wp12v_ioctl         = userland counterpart
# Profile via MODE=prod|gate (default gate).  Ports distinct from wp12v
# (9974/15222), wp12z2 (9984/15224), wp12c8c3 (9994/15234), wp12c1
# (19974/25222), wp12c4 (10016/15236) and m3b CHR (8890/8891/8894).
set -u
Q=/home/free/xg-ros/qemu-xg
P=${P:-$Q/wp12ag}
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev
KERNEL=$K/arch/arm64/boot/Image.gz
INITRD=${INITRD:-/home/free/xg-ros/build/wp12ag/initrd-fp-p0-wp12ag.cpio}
DTB=$Q/virt-qemu-2g2c.dtb
BOOTARGS=$Q/bootargs.qemu
KERNEL_SHA=14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73
DTB_SHA=7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14
LOG=$P/console.log; SOCK=$P/console.sock; FIFO=$P/serial.in
MON=$P/monitor.sock; PID=$P/qemu.pid; HOLD=$P/serial-hold.pid
MEM=2048; SMP=2
NET=10.0.2.0/24; NET_HOST=10.0.2.2; DHCPSTART=10.0.2.15
SSH_PORT=${SSH_PORT:-10044}; DBG_PORT=${DBG_PORT:-15264}
HTTP_PORT=${HTTP_PORT:-10040}; TELNET_PORT=${TELNET_PORT:-10043}
WIN_PORT=${WIN_PORT:-10041}
MODE=${MODE:-gate}
ident() {
    local what=$1 path=$2 want=$3 got
    [ -f "$path" ] || { echo "MISSING $what: $path" >&2; return 1; }
    got=$(sha256sum "$path" | awk '{print $1}')
    if [ "$got" != "$want" ]; then
        echo "IDENTITY MISMATCH $what: $path" >&2
        echo "  expected $want" >&2; echo "  got      $got" >&2; return 1
    fi
    echo "id ok: $what $(stat -c %s "$path") B $got"
}
start() {
    mkdir -p "$P"
    ident kernel "$KERNEL" "$KERNEL_SHA" || exit 1
    [ -f "$INITRD" ] || { echo "MISSING initrd $INITRD" >&2; exit 1; }
    echo "initrd $(stat -c %s "$INITRD") B $(sha256sum "$INITRD" | awk '{print $1}')"
    ident dtb "$DTB" "$DTB_SHA" || exit 1
    [ -f "$BOOTARGS" ] || { echo "missing $BOOTARGS" >&2; exit 1; }
    if [ -f "$PID" ] && kill -0 "$(cat "$PID")" 2>/dev/null; then
        echo "already running pid $(cat "$PID")"; exit 0
    fi
    pkill -f "qemu-system-aarch64.*$SOCK" 2>/dev/null
    rm -f "$LOG" "$SOCK" "$FIFO" "$MON" "$PID" "$HOLD"
    local append; append=$(cat "$BOOTARGS")
    local base=/packet_hook.ko,/xt_misc.ko,/phy_helper.ko,/switch.ko
    local insmod
    case "$MODE" in
    prod) insmod=$base,/en7581_fp.ko,/wp12v_selftest.ko ;;
    gate) insmod=$base,/wp12merge_gate.ko ;;
    *) echo "bad MODE=$MODE" >&2; exit 2 ;;
    esac
    insmod=${INSMOD:-$insmod}
    [ -n "$insmod" ] && append="$append ros.insmod=$insmod"
    [ -n "${BOOTARGS_EXTRA:-}" ] && append="$append $BOOTARGS_EXTRA"
    local g=10.0.2.15
    local fwds="hostfwd=tcp:127.0.0.1:$WIN_PORT-$g:8291"
    fwds="$fwds,hostfwd=tcp:127.0.0.1:$TELNET_PORT-$g:23"
    fwds="$fwds,hostfwd=tcp:127.0.0.1:$HTTP_PORT-$g:80"
    fwds="$fwds,hostfwd=tcp:127.0.0.1:$SSH_PORT-$g:22"
    fwds="$fwds,hostfwd=tcp:127.0.0.1:$DBG_PORT-$g:2222"
    qemu-system-aarch64 \
        -M virt -cpu cortex-a53 -m "$MEM" -smp "$SMP" \
        -dtb "$DTB" -kernel "$KERNEL" -initrd "$INITRD" -append "$append" \
        -chardev "socket,id=ser0,path=$SOCK,server=on,wait=off,logfile=$LOG" \
        -serial chardev:ser0 -monitor "unix:$MON,server=on,wait=off" \
        -netdev "user,id=mgmt,net=$NET,host=$NET_HOST,dhcpstart=$DHCPSTART,$fwds" \
        -device "virtio-net-device,netdev=mgmt,mac=52:54:00:12:34:56" \
        -display none -no-reboot -daemonize -pidfile "$PID"
    sleep 0.5
    nohup python3 "$Q/serial-hold.py" "$SOCK" "$LOG.hold" "$FIFO" >/dev/null 2>&1 &
    echo $! > "$HOLD"
    echo "started wp12merge qemu pid=$(cat "$PID") mode=$MODE log=$LOG"
    echo "  SSH :$SSH_PORT dbgsh :$DBG_PORT REST :$HTTP_PORT telnet :$TELNET_PORT winbox :$WIN_PORT"
    echo "  ros.insmod=$insmod"
}
stop() {
    [ -f "$HOLD" ] && { kill "$(cat "$HOLD")" 2>/dev/null; rm -f "$HOLD"; }
    if [ -f "$PID" ]; then
        kill "$(cat "$PID")" 2>/dev/null; sleep 1; rm -f "$PID"; echo stopped
    else
        pkill -f "qemu-system-aarch64.*$SOCK" 2>/dev/null && echo "stopped by pattern" || echo "not running"
    fi
    rm -f "$SOCK" "$MON" "$FIFO"
}
status() {
    if [ -f "$PID" ] && kill -0 "$(cat "$PID")" 2>/dev/null; then
        echo "RUNNING pid=$(cat "$PID") log=$LOG"
    else
        echo "NOT running"; return 1
    fi
}
case "${1:-status}" in
    start) start ;;
    stop) stop ;;
    status) status ;;
    *) echo "usage: $0 {start|stop|status}" >&2; exit 2 ;;
esac
