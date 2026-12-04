# SPDX-License-Identifier: GPL-2.0
#
# phy_helper.ko: P1 core (phy_main/phy_core/phy_cl22_cl45/phy_settings/
# phy_eeprom/phy_hwmon) + P2 SFP/i2c-gpio (phy_sfp/phy_sfp_fsm/
# phy_sfp_eeprom/phy_sfp_quirks/phy_i2c_gpio) + P3 Airoha/MediaTek/QCA
# (phy_airoha/phy_qca) + the eight Marvell ops-table placeholders.
#
# phy_marvell_stubs.o is deliberately kept: Marvell recovery is skipped by
# user directive, but the vendor export surface must stay complete because
# alder_eth imports phy_mv_88x3540_ops.  See phy_marvell_stubs.c.
obj-m := phy_helper.o

phy_helper-y := phy_main.o \
		phy_core.o \
		phy_cl22_cl45.o \
		phy_settings.o \
		phy_eeprom.o \
		phy_hwmon.o \
		phy_sfp.o \
		phy_sfp_fsm.o \
		phy_sfp_eeprom.o \
		phy_sfp_quirks.o \
		phy_i2c_gpio.o \
		phy_airoha.o \
		phy_qca.o \
		phy_marvell_stubs.o

ccflags-y := -I$(src)
