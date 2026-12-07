# SPDX-License-Identifier: GPL-2.0
#
# RouterOS bridge2.ko (module-ized from the in-tree net/bridge integration).
#
# The kernel is built with CONFIG_BRIDGE=n so the standard bridge no longer
# exports the br_* symbols.  These sources are the 6.18 bridge with the
# RouterOS vendor additions (fast_path.c, br_dhcp_snooping.c, ctl.h ABI) that
# previously lived in the kernel tree.  CONFIG_BRIDGE and the two bridge
# sub-options are forced on the command line: br_private.h includes
# <linux/if_bridge.h>, whose prototypes are compiled out when CONFIG_BRIDGE
# is not visible, and the VLAN/multicast objects must keep their vendor
# behaviour.  CONFIG_BRIDGE_NETFILTER is taken from the kernel config: when
# the running kernel enables it (CONFIG_BRIDGE_NETFILTER=y) br_nf_core.o is
# linked in so the fake rtable and the nf_call_* sysfs/netlink ABI exist,
# matching the official bridge2 binary.  The bridge filtering hooks live in
# the separate bridge2_netfilter.ko.
obj-m := bridge2.o

bridge2-y := br.o br_device.o br_fdb.o br_forward.o br_if.o br_input.o 	br_ioctl.o br_stp.o br_stp_bpdu.o br_stp_if.o br_stp_timer.o 	br_netlink.o br_netlink_tunnel.o br_arp_nd_proxy.o 	fast_path.o br_dhcp_snooping.o br_sysfs_if.o br_sysfs_br.o 	br_multicast.o br_mdb.o br_multicast_eht.o 	br_vlan.o br_vlan_tunnel.o br_vlan_options.o br_mst.o 	br_switchdev.o br_nf_utils.o bridge_trace.o

bridge2-$(subst m,y,$(CONFIG_BRIDGE_NETFILTER)) += br_nf_core.o

ccflags-y += -DCONFIG_BRIDGE=1 -DCONFIG_BRIDGE_IGMP_SNOOPING=1 	-DCONFIG_BRIDGE_VLAN_FILTERING=1
