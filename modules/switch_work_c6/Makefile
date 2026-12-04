# SPDX-License-Identifier: GPL-2.0
#
# switch.ko - RouterOS switch framework.
#   switch_nl.c       NETLINK protocol 31 control plane
#   switch_type.c     switch_type registry + device-tree node walkers
#   switch_core.c     device/mac lifecycle, queue helpers, hang detector
#   switch_port.c     port/master net_device ops, ioctls, switchdev objects
#   switch_dev.c      switchdev events/attrs, bond and multicast flooding
#   switch_abi_check.c compile-time assertions for the recovered ABI
obj-m := switch.o

switch-y := switch_nl.o switch_type.o switch_core.o switch_port.o \
	    switch_dev.o switch_abi_check.o

ccflags-y := -I$(src)/../include -I$(src)/../packet_hook

# switch.ko now calls the packet_hook fast-path exports directly, exactly as
# the vendor module did; make their Module.symvers visible to modpost so the
# standalone checkpoint build resolves them.  A command-line value overrides.
KBUILD_EXTRA_SYMBOLS := $(src)/../packet_hook/Module.symvers
export KBUILD_EXTRA_SYMBOLS
