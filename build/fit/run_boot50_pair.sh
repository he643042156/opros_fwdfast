#!/bin/bash
# Boot #50 mesh two-guest QEMU launcher: two RouterOS guests joined by a QEMU
# socket L2 link (role A = listen, role B = connect).  Each guest boots kernel
# #147 + the combined initrd and exposes one link NIC as ether1 plus a slirp
# mgmt NIC as ether2.
set -u
Q=/home/free/xg-ros/qemu-xg
I=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/mom_impl/integration
P=${P:?set P}
ROLE=${ROLE:?set ROLE to A or B}
K=${KERNEL:-$I/fit/Image.gz-k147}
KERNEL_SHA=${KERNEL_SHA:-1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5}
INITRD=${INITRD:-$I/fit/initrd-boot50-k147-mesh-ovpn-macsec.cpio}
INITRD_SHA=${INITRD_SHA:-3383bcd4a9a37e88d4ffe4e3fc2a2bc9728ba645d0ee45e2f84e5eb3dc9624b7}
DTB=$Q/virt-qemu-2g2c.dtb
DTB_SHA=7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14
BOOTARGS=$Q/bootargs.qemu
LINK_PORT=${LINK_PORT:-25010}
LOG=$P/console.log; SOCK=/tmp/b50p_$(basename "$P").sock; MON=/tmp/b50p_$(basename "$P").mon; PID=$P/qemu.pid
MEM=2048; SMP=2
SSH_PORT=${SSH_PORT:?}; DBG_PORT=${DBG_PORT:?}
HTTP_PORT=${HTTP_PORT:?}; TELNET_PORT=${TELNET_PORT:?}; WIN_PORT=${WIN_PORT:?}
if [ "$ROLE" = "A" ]; then
  LINK_ARGS="-netdev socket,id=link,listen=127.0.0.1:$LINK_PORT"
  LINK_MAC=52:54:00:12:36:01
  MGMT_MAC=52:54:00:12:34:56
else
  LINK_ARGS="-netdev socket,id=link,connect=127.0.0.1:$LINK_PORT"
  LINK_MAC=52:54:00:12:36:02
  MGMT_MAC=52:54:00:12:34:57
fi
ident(){ local what=$1 path=$2 want=$3 got; [ -f "$path" ] || { echo "MISSING $what: $path" >&2; exit 1; }; got=$(sha256sum "$path"|awk "{print \$1}"); [ "$got" = "$want" ] || { echo "IDENTITY MISMATCH $what: $path got $got want $want" >&2; exit 1; }; echo "id ok: $what $(stat -c %s "$path") B $got"; }
start(){
  mkdir -p "$P"
  ident kernel "$K" "$KERNEL_SHA"
  ident initrd "$INITRD" "$INITRD_SHA"
  ident dtb "$DTB" "$DTB_SHA"
  if [ -f "$PID" ] && kill -0 "$(cat "$PID")" 2>/dev/null; then echo "already running pid $(cat "$PID")"; exit 0; fi
  rm -f "$LOG" "$SOCK" "$MON" "$PID" "$P"/link.pcap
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
  # shellcheck disable=SC2086
  qemu-system-aarch64 \
    -M virt -cpu cortex-a53 -m "$MEM" -smp "$SMP" \
    -dtb "$DTB" -kernel "$K" -initrd "$INITRD" -append "$append" \
    -chardev "socket,id=ser0,path=$SOCK,server=on,wait=off,logfile=$LOG" \
    -serial chardev:ser0 -monitor "unix:$MON,server=on,wait=off" \
    $LINK_ARGS \
    -device "virtio-net-device,netdev=link,mac=$LINK_MAC" \
    -object "filter-dump,id=fdlink,netdev=link,file=$P/link.pcap" \
    -netdev "user,id=mgmt,net=10.0.2.0/24,host=10.0.2.2,dhcpstart=$g,$fwds" \
    -device "virtio-net-device,netdev=mgmt,mac=$MGMT_MAC" \
    -display none -no-reboot -daemonize -pidfile "$PID"
  echo "started role=$ROLE pid=$(cat "$PID") log=$LOG ssh=$SSH_PORT dbg=$DBG_PORT link=$LINK_PORT"
}
stop(){
  local pid=""; [ -f "$PID" ] && pid=$(cat "$PID")
  if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then kill "$pid" 2>/dev/null; for _ in $(seq 1 20); do kill -0 "$pid" 2>/dev/null || break; sleep 0.5; done; kill -0 "$pid" 2>/dev/null && kill -9 "$pid" 2>/dev/null; echo "stopped pid=$pid"; else echo "not running"; fi
  rm -f "$PID" "$SOCK" "$MON"
}
status(){ if [ -f "$PID" ] && kill -0 "$(cat "$PID")" 2>/dev/null; then echo "RUNNING pid=$(cat "$PID")"; else echo "NOT running"; return 1; fi; }
case "${1:-status}" in start) start;; stop) stop;; status) status;; *) echo usage >&2; exit 2;; esac
