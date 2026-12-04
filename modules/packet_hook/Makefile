# SPDX-License-Identifier: GPL-2.0
obj-m := packet_hook.o

packet_hook-y := main.o handler.o fastpath.o skb_bin.o log.o addrlist.o gre.o vlan.o bond.o tunnel.o fasttrack.o fasttrack6.o util.o \
		 rps.o sniffer.o vrrp.o ptp.o trafflow.o

ccflags-y := -I$(src)/../include
