# SPDX-License-Identifier: GPL-2.0
#
# RouterOS bridge2_netfilter.ko, recovered from the shipped 5.6.3 binary
# (sha256 2f7a0c44e177b5e4233caadfb18655f22de9ca8f2faf376e1eddd9a0ab39aa84)
# on top of the 6.18 in-tree br_netfilter sources plus the REA-proven
# RouterOS vendor deltas (D-A/D-B/D-C) and D-2 (no br_nf_local_in).
#
# Build against a kernel with CONFIG_BRIDGE_NETFILTER=y.  The module must be
# built after bridge2 because it imports br_handle_frame_finish,
# br_forward_finish, br_dev_queue_push_xmit and nf_br_ops from bridge2.
obj-m := bridge2_netfilter.o

bridge2_netfilter-y := br_netfilter_hooks.o br_netfilter_ipv6.o

# Keep struct net_bridge/net_bridge_port layouts identical to bridge2: the
# bridge2 module forces these on, and bridge2_netfilter uses bridge private
# data (br->fake_rtable, br_opt_get(), BROPT_NF_CALL_*).
ccflags-y += -DCONFIG_BRIDGE=1 -DCONFIG_BRIDGE_IGMP_SNOOPING=1 \
	     -DCONFIG_BRIDGE_VLAN_FILTERING=1
ccflags-y += -I$(src)/../bridge2

KBUILD_EXTRA_SYMBOLS := $(src)/../bridge2/Module.symvers
