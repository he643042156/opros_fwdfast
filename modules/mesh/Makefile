# SPDX-License-Identifier: GPL-2.0
#
# mesh.ko - RouterOS mesh, recovered from the 7.26beta7 vendor mesh.ko
# (sha256 5dea8195...).  Out-of-tree kbuild, same pattern as packet_hook:
#   make -C <kernel-tree> M=$PWD modules
#
# mesh.ko imports register_rx_handler()/unregister_rx_handler() from
# packet_hook.ko, so packet_hook must be built first and its Module.symvers
# made visible to modpost.  Load order on the target: packet_hook.ko before
# mesh.ko (the official loader does this as well).
obj-m := mesh.o

mesh-y := mesh_main.o mesh_fdb.o mesh_notify.o mesh_ioctl.o mesh_dp.o \
	  mesh_abi_check.o

ccflags-y := -I$(src)/../include

KBUILD_EXTRA_SYMBOLS := $(src)/../packet_hook/Module.symvers
export KBUILD_EXTRA_SYMBOLS
