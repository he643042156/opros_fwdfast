#!/bin/sh
N=${1:-50}
CM=/sys/kernel/debug/en7581_gsw/cpu_mib
E2=/sys/class/net/eth2/statistics/rx_packets
E3=/sys/class/net/eth3/statistics/tx_packets
FP=/sys/kernel/fp_bridge_counter
snap() {
  c=$(cat $CM 2>/dev/null | tr '\n' ' ')
  e=$(cat $E2 2>/dev/null)
  t=$(cat $E3 2>/dev/null)
  f=$(cat $FP 2>/dev/null | tr '\n' ' ')
  echo "$c|$e|$t|$f"
}
A=$(snap); sleep 5; B=$(snap)
echo "BG|$A|$B"
i=1
while [ $i -le $N ]; do
  A=$(snap)
  busybox dd if=/dev/zero bs=64 count=1 2>/dev/null | busybox timeout 6 busybox nc -u -w 1 -s 192.168.72.1 192.168.72.9 5233 >/dev/null 2>&1
  sleep 1
  B=$(snap)
  echo "F$i|$A|$B"
  i=$((i+1))
done
echo END
