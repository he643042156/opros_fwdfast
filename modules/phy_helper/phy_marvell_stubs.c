// SPDX-License-Identifier: GPL-2.0
/*
 * phy_marvell_stubs.c - intentional Marvell ops-table placeholders.
 *
 * WHY THIS FILE EXISTS (read before deleting):
 *   Marvell PHY recovery (P4/P5: 88E1545/1548/1780/2110, 88X3310/3540/3610
 *   and the generic marvel table, plus marvell_mtd firmware loading) is
 *   INTENTIONALLY SKIPPED for this project by user directive: the
 *   XG-040G-MD board does not use these PHYs and the vendor ABI contract
 *   only requires the export names to exist.
 *
 *   However, the vendor phy_helper.ko exports these eight tables and
 *   alder_eth.ko imports phy_mv_88x3540_ops.  Dropping them would break
 *   the 77/77 vendor export surface and the alder_eth link/load.  The
 *   tables are therefore kept as zero-filled weak placeholders with no
 *   vendor behaviour; a future Marvell WP would replace them with strong
 *   definitions (and then must delete this file, because modpost rejects
 *   the duplicate EXPORT_SYMBOL).
 *
 * This file supersedes phy_stubs_wip.c: every P2 SFP/i2c-gpio stub and
 * every P3 Airoha/MediaTek/QCA stub has been removed because the strong
 * implementations landed (phy_sfp*.c, phy_i2c_gpio.c, phy_airoha.c,
 * phy_qca.c).  Only the eight skipped Marvell tables remain.
 */
#include <linux/module.h>
#include <linux/export.h>
#include "phy_helper.h"

struct phy_ops phy_mv_88e1545_ops __weak;
EXPORT_SYMBOL(phy_mv_88e1545_ops);
struct phy_ops phy_mv_88e1548_ops __weak;
EXPORT_SYMBOL(phy_mv_88e1548_ops);
struct phy_ops phy_mv_88e1780_ops __weak;
EXPORT_SYMBOL(phy_mv_88e1780_ops);
struct phy_ops phy_mv_88e2110_ops __weak;
EXPORT_SYMBOL(phy_mv_88e2110_ops);
struct phy_ops phy_mv_88x3310_ops __weak;
EXPORT_SYMBOL(phy_mv_88x3310_ops);
struct phy_ops phy_mv_88x3540_ops __weak;
EXPORT_SYMBOL(phy_mv_88x3540_ops);
struct phy_ops phy_mv_88x3610_ops __weak;
EXPORT_SYMBOL(phy_mv_88x3610_ops);
struct phy_ops phy_marvel_ops __weak;
EXPORT_SYMBOL(phy_marvel_ops);
