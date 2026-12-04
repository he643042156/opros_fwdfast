# SPDX-License-Identifier: GPL-2.0
#
# unicl - reconstruction of the RouterOS 7.26beta7 hotspot unicast
# listener (net/ipv4/unicl.ko).
#
# Split follows the vendor function groups:
#   main.c	init/exit, /dev/unicl misc device, ioctl dispatch, ipreq lists
#   iface.c	ifindex/srvid hashes, netdev notifier, interface list
#   nf.c		netfilter hooks (6 ops), packet gating and address handoff
#   ct.c		module-local TCP flow tracker
#   nat.c		1:1 address translation rules
#   ftp.c		FTP PORT/EPRT/227 payload rewriting

obj-m := unicl.o

unicl-y := main.o iface.o nf.o ct.o nat.o ftp.o

ccflags-y := -I$(src)/../include
