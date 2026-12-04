# SPDX-License-Identifier: GPL-2.0
#
# alder_eth - MikroTik Qualcomm IPQ9574/IPQ5332 NSS ethernet driver.
# External-module Kbuild, same pattern as ../dot1x.
#
# Canonical assembly: WP1..WP7, 18 translation units (NOTES_WP7.md sec 10).
# alder_wip_stubs.o is gone -- all 14 stub definitions it carried are now
# strong definitions in the landed WPs.
obj-m := alder_eth.o

alder_eth-y := alder_main.o alder_dts.o alder_util.o \
               alder_clk.o alder_mdio.o alder_phy_qca808x.o \
               alder_phy_qca81xx.o alder_ppe_core.o alder_port_mac.o \
               alder_sfp.o alder_ssdk_mht.o alder_switch_ops.o \
               alder_uniphy.o alder_adpt_hppe.o alder_edma_ring.o \
               alder_miami.o alder_edma_txrx.o alder_dp.o

ccflags-y := -I$(src) -I$(src)/../switch -I$(src)/../include
