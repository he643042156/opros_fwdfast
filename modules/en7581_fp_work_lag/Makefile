# SPDX-License-Identifier: GPL-2.0
#
# en7581_fp - Airoha EN7581 RouterOS fast-path backend (XG-040G-MD).
# External-module Kbuild, same pattern as ../alder_eth.
#
# Final assembled object list (WP0..WP5).  en7581_wip_stubs.c was deleted
# when every weak WIP symbol gained its strong owner:
#	foundation: en7581_main en7581_dts en7581_hw en7581_abi_check
#	WP2 QDMA:   en7581_qdma en7581_ring
#	WP3 movers: en7581_txrx en7581_stats
#	WP4 GSW:    en7581_gsw en7581_switch_ops
#	WP5 dp/phy: en7581_dp en7581_phy
obj-m := en7581_fp.o

en7581_fp-y := en7581_main.o en7581_dts.o en7581_hw.o \
               en7581_abi_check.o \
               en7581_qdma.o en7581_ring.o \
               en7581_txrx.o en7581_stats.o \
               en7581_gsw.o en7581_switch_ops.o \
               en7581_dp.o en7581_phy.o

# switch.h comes from the frozen switch/ module; fwdfast.h from include/.
ccflags-y := -I$(src) -I$(src)/../switch -I$(src)/../include
