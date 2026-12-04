# SPDX-License-Identifier: GPL-2.0
#
# vxlan2 - reconstruction of the RouterOS 7.26beta7 VXLAN module
# (drivers/net/vxlan2.ko).
#
#   vxlan2_core.c	net device, socket, netlink, rtnl_link_ops
#   vxlan2_fdb.c		FDB (rhashtable), switchdev and nexthop glue
#   vxlan2_tunnel.c	encap/decap data path (xmit/xmit_one/rcv/GRO)
#   vxlan2_fp.c		packet_hook fast-path layer

obj-m := vxlan2.o

vxlan2-y := vxlan2_core.o vxlan2_fdb.o vxlan2_tunnel.o vxlan2_fp.o

ccflags-y := -I$(src)/../include
