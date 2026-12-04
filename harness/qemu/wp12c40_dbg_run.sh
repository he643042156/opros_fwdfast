#!/bin/bash
# wp12c19r isolated QEMU launcher (new file; touches no existing launcher).
# Boots kernel #140 + wp12c38 final module set + patched 6.18.60 bonding.ko.
# Gate initrd = wp12c38-gate with ONLY the 6.18.60 bonding.ko member replaced
# by the S-1 aligned build (sha 6b806fa7...).  Ports distinct from all others.
set -u
Q=/home/free/xg-ros/qemu-xg
P=${P:-$Q/wp12c40-dbg}
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev
KERNEL=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-b40dbg/arch/arm64/boot/Image.gz
INITRD=${INITRD:-/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/wp12c19r/initrd-fp-p0-wp12c19r-gate.cpio}
DTB=$Q/virt-qemu-2g2c.dtb
BOOTARGS=$Q/bootargs.qemu
KERNEL_SHA=5070fff6324adafa38de16586d09d72daad3811eeebd9165ceec187ce11d9213
DTB_SHA=7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14
LOG=$P/console.log; SOCK=$P/console.sock; FIFO=$P/serial.in
MON=$P/monitor.sock; PID=$P/qemu.pid; HOLD=$P/serial-hold.pid
MEM=2048; SMP=2
NET=10.0.2.0/24; NET_HOST=10.0.2.2; DHCPSTART=10.0.2.15
SSH_PORT=${SSH_PORT:-10504}; DBG_PORT=${DBG_PORT:-15544}
HTTP_PORT=${HTTP_PORT:-10500}; TELNET_PORT=${TELNET_PORT:-10503}
WIN_PORT=${WIN_PORT:-10501}
MODE=${MODE:-gate}
ident() {
    local what=$1 path=$2 want=$3 got
    [ -f "$path" ] || { echo "MISSING $what: $path" >&2; return 1; }
    got=$(sha256sum "$path" | awk "{print \$1}")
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
    echo "initrd $(stat -c %s "$INITRD") B $(sha256sum "$INITRD" | awk "{print \$1}")"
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
    echo "started wp12c19r qemu pid=$(cat "$PID") mode=$MODE log=$LOG"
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
