# 2026-11-18 12:48:47 by RouterOS 7.26beta7
# software id = IEMK-2YU4
#
# model = xg-040g-md
# serial number = 
/ip settings set ipv4-high-fragment-thresh=32.0MiB
/ipv6 settings set max-neighbor-entries=16384 min-neighbor-entries=4096 soft-max-
neighbor-entries=8192
/interface ethernet switch port set lan2 ingress-rate=0bps
/interface ethernet switch port set lan3 egress-rate=0bps ingress-rate=0bps
/ip ssh set host-key-type=rsa known-hosts-validation=no
/interface ethernet set [ find default-name=ether1 ] name=ether2
/interface ethernet set [ find default-name=ether2 ] name=ether3
/system identity set name=ax3-lab
/system logging action set 1 disk-file-name=flash/log
#error exporting "/tool/traffic-generator" (timeout)
/ip address add address=10.0.2.15/24 comment=lab interface=*2 network=10.0.2.0
/system resource irq rps add disabled=no interface=*2
