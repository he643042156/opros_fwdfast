# SPDX-License-Identifier: GPL-2.0
#
# bridge2 - RouterOS bridge module (GPL bridge2/ ported to Linux 6.18).
#
# The vendor Makefile built bridge2.ko + bridge2_netfilter.ko; only the
# main module is produced here (the netfilter pieces are stubbed out).
#
# File split is kept identical to the GPL source:
#   br.c br_device.c br_if.c br_input.c br_forward.c br_fdb.c
#   br_ioctl.c br_nf_core.c fast_path.c br_multicast.c br_mdb.c
#   br_vlan.c br_vlan_options.c br_vlan_tunnel.c br_netlink.c
#   br_netlink_tunnel.c br_switchdev.c br_dhcp_snooping.c

obj-m := bridge2.o

bridge2-y := br.o br_device.o br_if.o br_input.o br_forward.o br_fdb.o \
	     br_ioctl.o br_nf_core.o fast_path.o br_multicast.o br_mdb.o \
	     br_vlan.o br_vlan_options.o br_vlan_tunnel.o br_netlink.o \
	     br_netlink_tunnel.o br_switchdev.o br_dhcp_snooping.o

ccflags-y := -I$(src)/../include -I$(src)/../packet_hook
