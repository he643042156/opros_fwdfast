#!/bin/bash
# Boot #50 combined-artifact QEMU launcher (kernel #147 + combined initrd).
# mgmt = slirp; hp2/hp3 = two hubports on the same internal L2 hub (id=7).
# Host-side filter-dump attaches to both hubports for independent wire pcap.
set -u
Q=/home/free/xg-ros/qemu-xg
I=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/mom_impl/integration
P=${P:?set P}
K=${KERNEL:-$I/fit/Image.gz-k147}
KERNEL_SHA=${KERNEL_SHA:-1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5}
INITRD=${INITRD:-$I/fit/initrd-boot50-k147-mesh-ovpn-macsec.cpio}
INITRD_SHA=${INITRD_SHA:-3383bcd4a9a37e88d4ffe4e3fc2a2bc9728ba645d0ee45e2f84e5eb3dc9624b7}
DTB=$Q/virt-qemu-2g2c.dtb
DTB_SHA=7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14
BOOTARGS=$Q/bootargs.qemu
LOG=$P/console.log; SOCK=/tmp/b50_$(basename "$P").sock; MON=/tmp/b50_$(basename "$P").mon; PID=$P/qemu.pid
MEM=2048; SMP=2
NET=10.0.2.0/24; NET_HOST=10.0.2.2; DHCPSTART=10.0.2.15
SSH_PORT=${SSH_PORT:-24994}; DBG_PORT=${DBG_PORT:-24995}
HTTP_PORT=${HTTP_PORT:-24990}; TELNET_PORT=${TELNET_PORT:-24993}
WIN_PORT=${WIN_PORT:-24991}
SSH_PORT=${SSH_PORT}; DBG_PORT=${DBG_PORT}
ident(){ local what=$1 path=$2 want=$3 got; [ -f "$path" ] || { echo "MISSING $what: $path" >&2; exit 1; }; got=$(sha256sum "$path"|awk "{print \$1}"); [ "$got" = "$want" ] || { echo "IDENTITY MISMATCH $what: $path got $got want $want" >&2; exit 1; }; echo "id ok: $what $(stat -c %s "$path") B $got"; }
start(){
  mkdir -p "$P"
  ident kernel "$K" "$KERNEL_SHA"
  ident initrd "$INITRD" "$INITRD_SHA"
  ident dtb "$DTB" "$DTB_SHA"
  if [ -f "$PID" ] && kill -0 "$(cat "$PID")" 2>/dev/null; then echo "already running pid $(cat "$PID")"; exit 0; fi
  rm -f "$LOG" "$SOCK" "$MON" "$PID" "$P"/hub2.pcap "$P"/hub3.pcap
  local append; append=$(cat "$BOOTARGS")
  local insmod=${INSMOD:-/packet_hook.ko,/phy_helper.ko,/switch.ko,/bridge2.ko,/air_en8811h.ko,/en7581_fp.ko,/xt_misc.ko,/cls_fw.ko,/ebtables.ko,/ebtable_filter.ko,/ebtable_nat.ko,/portinfo.ko}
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
    -dtb "$DTB" -kernel "$K" -initrd "$INITRD" -append "$append" \
    -chardev "socket,id=ser0,path=$SOCK,server=on,wait=off,logfile=$LOG" \
    -serial chardev:ser0 -monitor "unix:$MON,server=on,wait=off" \
    -netdev "user,id=mgmt,net=$NET,host=$NET_HOST,dhcpstart=$DHCPSTART,$fwds" \
    -device "virtio-net-device,netdev=mgmt,mac=52:54:00:12:34:56" \
    -netdev "hubport,id=hp2,hubid=7" \
    -device "virtio-net-device,netdev=hp2,mac=52:54:00:12:35:02" \
    -netdev "hubport,id=hp3,hubid=7" \
    -device "virtio-net-device,netdev=hp3,mac=52:54:00:12:35:03" \
    -object "filter-dump,id=fd2,netdev=hp2,file=$P/hub2.pcap" \
    -object "filter-dump,id=fd3,netdev=hp3,file=$P/hub3.pcap" \
    -display none -no-reboot -daemonize -pidfile "$PID"
  echo "started pid=$(cat "$PID") log=$LOG ssh=$SSH_PORT dbg=$DBG_PORT"
  echo "kernel=$KERNEL_SHA initrd=$INITRD_SHA insmod=$insmod"
}
stop(){
  local pid=""; [ -f "$PID" ] && pid=$(cat "$PID")
  if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then kill "$pid" 2>/dev/null; for _ in $(seq 1 20); do kill -0 "$pid" 2>/dev/null || break; sleep 0.5; done; kill -0 "$pid" 2>/dev/null && kill -9 "$pid" 2>/dev/null; echo "stopped pid=$pid"; else echo "not running"; fi
  rm -f "$PID" "$SOCK" "$MON"
}
status(){ if [ -f "$PID" ] && kill -0 "$(cat "$PID")" 2>/dev/null; then echo "RUNNING pid=$(cat "$PID")"; else echo "NOT running"; return 1; fi; }
case "${1:-status}" in start) start;; stop) stop;; status) status;; *) echo usage >&2; exit 2;; esac
