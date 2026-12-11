# SPDX-License-Identifier: GPL-2.0
# Out-of-tree Kbuild for the recovered RouterOS ULOG family:
#   ulog.ko      - misc core (exports ulog_target, owns NETLINK_NFLOG socket)
#   ipt_ulog.ko  - iptables ULOG target + ulog match (IPv4/IPv6)
#   ebt_ulog.ko  - ebtables ULOG target + ulog match (bridge)
obj-m += ulog.o
obj-m += ipt_ulog.o
obj-m += ebt_ulog.o
