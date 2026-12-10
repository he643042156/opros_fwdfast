# SPDX-License-Identifier: GPL-2.0
#
# proto_agr.ko - RouterOS packet packing de-aggregation protocol handler,
# recovered from the official 7.26beta7 net/sched/proto_agr.ko
# (sha256 a6704f361283f1c3c0f9e1b35c6df320e962299b6f49d771a4d47302e975d19d).
#
# Build against the k149 6.18.60 tree (out-of-tree kbuild):
#   make -C <linux-6.18.60-149-src> O=<build149> M=$PWD \
#        ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
#
# The official module is loaded by the official `discover` process with
# insmod("net/sched/proto_agr.ko") when a PACKER object exists for an
# interface (store /nova/store/ppacker).  It has no dependency on other
# recovered modules and exports no symbols.

obj-m := proto_agr.o

proto_agr-y := proto_agr_main.o agr_compr.o
