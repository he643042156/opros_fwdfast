# SPDX-License-Identifier: GPL-2.0
#
# sch_agr.ko - RouterOS packet packing qdisc (kind "agr"), recovered from
# the official 7.26beta7 net/sched/sch_agr.ko
# (sha256 0fcdc29a2bbb5f2fc7cfb15b8553540d4b8f5a6fe23feca9acbd2707834ee029).
#
# Build against the k149 6.18.60 tree (out-of-tree kbuild):
#   make -C <linux-6.18.60-149-src> O=<build149> M=$PWD \
#        ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
#
# The official module is loaded by the official `discover` process with
# insmod("net/sched/sch_agr.ko") when a PACKER object exists for an
# interface (store /nova/store/ppacker).  It exports no symbols; the wire
# format is shared with proto_agr through the identical agr_compr.c codec.

obj-m := sch_agr.o

sch_agr-y := sch_agr_main.o agr_compr.o
