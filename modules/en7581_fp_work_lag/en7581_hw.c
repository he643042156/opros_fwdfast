// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_hw.c - EN7581 FE initialisation, reset sequencing and GDM helpers.
 *
 * WP1 foundation.  Register sequences are transcribed from the PONWRT
 * 6.18.60 reference driver (drivers/net/ethernet/airoha/airoha_eth.c:
 * airoha_hw_init/airoha_fe_init and the GDM helpers); the code here is the
 * backend's own and the in-tree driver is never linked or patched.
 *
 * Scope decisions taken from DESIGN_EN7581_BACKEND.md:
 *   - PPE/NPU are not initialised: the fast path forwards through the GSW
 *     and the CPU port, so the PPE block stays disabled (section 6.6/8.4).
 *     Consequently the PPE2 PSE reservations of the upstream sequence are
 *     omitted; every unconditional upstream step is kept so a register
 *     dump still matches the stock driver.
 *   - QDMA1/GDM2 (PON) are out of scope for phase 1; en7581_fe_init still
 *     programs the shared FE registers exactly as upstream does.
 *   - GDM1/GDM4 forwarding is programmed to FE_PSE_PORT_CDM1 (0) by the
 *     data plane (WP5) through en7581_gdm_set_fwd_cfg(); the foundation
 *     only provides the helper.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/iopoll.h>
#include <linux/if_ether.h>
#include <linux/etherdevice.h>

#include "en7581_fp.h"

/* Upstream airoha_eth.h constants used by the FE init sequence. */
#define EN7581_PSE_RSV_PAGES		128
#define EN7581_PSE_QUEUE_RSV_PAGES	64
#define EN7581_FE_MC_MAX_VLAN_TABLE	64
#define EN7581_FE_MC_MAX_VLAN_PORT	16

/* PPP/DHCP ethertypes used by the FE VIP table (upstream verbatim). */
#define EN7581_PPP_LCP			0xc021
#define EN7581_PPP_IPCP			0x8021
#define EN7581_PPP_CHAP			0xc223
#define EN7581_PPP_IPV6CP		0x8057
#define EN7581_PPP_PAP			0xc023

static void en7581_fe_maccr_init(struct en7581_fp *fp)
{
	u32 p;

	for (p = 1; p <= EN7581_NUM_GDM; p++) {
		en7581_fe_rmw(fp, REG_GDM_FWD_CFG(p), 0,
			      GDM_TCP_CKSUM_MASK | GDM_UDP_CKSUM_MASK |
			      GDM_IP4_CKSUM_MASK | GDM_DROP_CRC_ERR_MASK);
		en7581_fe_rmw(fp, REG_GDM_LEN_CFG(p),
			      GDM_SHORT_LEN_MASK | GDM_LONG_LEN_MASK,
			      FIELD_PREP(GDM_SHORT_LEN_MASK, 60) |
			      FIELD_PREP(GDM_LONG_LEN_MASK,
					 EN7581_MAX_RX_SIZE));
	}

	en7581_fe_rmw(fp, REG_CDM_VLAN_CTRL(1), CDM_VLAN_MASK,
		      FIELD_PREP(CDM_VLAN_MASK, 0x8100));
	en7581_fe_rmw(fp, REG_FE_CPORT_CFG, 0, FE_CPORT_PAD);
}

static void en7581_fe_vip_setup(struct en7581_fp *fp)
{
	en7581_fe_wr(fp, REG_FE_VIP_PATN(3), ETH_P_PPP_DISC);
	en7581_fe_wr(fp, REG_FE_VIP_EN(3), PATN_FCPU_EN_MASK | PATN_EN_MASK);

	en7581_fe_wr(fp, REG_FE_VIP_PATN(4), EN7581_PPP_LCP);
	en7581_fe_wr(fp, REG_FE_VIP_EN(4),
		     PATN_FCPU_EN_MASK | FIELD_PREP(PATN_TYPE_MASK, 1) |
		     PATN_EN_MASK);

	en7581_fe_wr(fp, REG_FE_VIP_PATN(6), EN7581_PPP_IPCP);
	en7581_fe_wr(fp, REG_FE_VIP_EN(6),
		     PATN_FCPU_EN_MASK | FIELD_PREP(PATN_TYPE_MASK, 1) |
		     PATN_EN_MASK);

	en7581_fe_wr(fp, REG_FE_VIP_PATN(7), EN7581_PPP_CHAP);
	en7581_fe_wr(fp, REG_FE_VIP_EN(7),
		     PATN_FCPU_EN_MASK | FIELD_PREP(PATN_TYPE_MASK, 1) |
		     PATN_EN_MASK);

	/* BOOTP (0x43) */
	en7581_fe_wr(fp, REG_FE_VIP_PATN(8), 0x43);
	en7581_fe_wr(fp, REG_FE_VIP_EN(8),
		     PATN_FCPU_EN_MASK | PATN_SP_EN_MASK |
		     FIELD_PREP(PATN_TYPE_MASK, 4) | PATN_EN_MASK);

	/* BOOTP (0x44) */
	en7581_fe_wr(fp, REG_FE_VIP_PATN(9), 0x44);
	en7581_fe_wr(fp, REG_FE_VIP_EN(9),
		     PATN_FCPU_EN_MASK | PATN_SP_EN_MASK |
		     FIELD_PREP(PATN_TYPE_MASK, 4) | PATN_EN_MASK);

	/* ISAKMP */
	en7581_fe_wr(fp, REG_FE_VIP_PATN(10), 0x1f401f4);
	en7581_fe_wr(fp, REG_FE_VIP_EN(10),
		     PATN_FCPU_EN_MASK | PATN_DP_EN_MASK | PATN_SP_EN_MASK |
		     FIELD_PREP(PATN_TYPE_MASK, 4) | PATN_EN_MASK);

	en7581_fe_wr(fp, REG_FE_VIP_PATN(11), EN7581_PPP_IPV6CP);
	en7581_fe_wr(fp, REG_FE_VIP_EN(11),
		     PATN_FCPU_EN_MASK | FIELD_PREP(PATN_TYPE_MASK, 1) |
		     PATN_EN_MASK);

	/* DHCPv6 */
	en7581_fe_wr(fp, REG_FE_VIP_PATN(12), 0x2220223);
	en7581_fe_wr(fp, REG_FE_VIP_EN(12),
		     PATN_FCPU_EN_MASK | PATN_DP_EN_MASK | PATN_SP_EN_MASK |
		     FIELD_PREP(PATN_TYPE_MASK, 4) | PATN_EN_MASK);

	en7581_fe_wr(fp, REG_FE_VIP_PATN(19), EN7581_PPP_PAP);
	en7581_fe_wr(fp, REG_FE_VIP_EN(19),
		     PATN_FCPU_EN_MASK | FIELD_PREP(PATN_TYPE_MASK, 1) |
		     PATN_EN_MASK);

	/* ETH->ETH_P_1905 (0x893a) */
	en7581_fe_wr(fp, REG_FE_VIP_PATN(20), 0x893a);
	en7581_fe_wr(fp, REG_FE_VIP_EN(20),
		     PATN_FCPU_EN_MASK | PATN_EN_MASK);

	en7581_fe_wr(fp, REG_FE_VIP_PATN(21), ETH_P_LLDP);
	en7581_fe_wr(fp, REG_FE_VIP_EN(21),
		     PATN_FCPU_EN_MASK | PATN_EN_MASK);
}

static u32 en7581_fe_get_pse_queue_rsv_pages(struct en7581_fp *fp, u32 port,
					     u32 queue)
{
	en7581_fe_rmw(fp, REG_FE_PSE_QUEUE_CFG_WR,
		      PSE_CFG_PORT_ID_MASK | PSE_CFG_QUEUE_ID_MASK,
		      FIELD_PREP(PSE_CFG_PORT_ID_MASK, port) |
		      FIELD_PREP(PSE_CFG_QUEUE_ID_MASK, queue));

	return en7581_fe_get(fp, REG_FE_PSE_QUEUE_CFG_VAL,
			     PSE_CFG_OQ_RSV_MASK);
}

static void en7581_fe_set_pse_queue_rsv_pages(struct en7581_fp *fp, u32 port,
					      u32 queue, u32 val)
{
	en7581_fe_rmw(fp, REG_FE_PSE_QUEUE_CFG_VAL, PSE_CFG_OQ_RSV_MASK,
		      FIELD_PREP(PSE_CFG_OQ_RSV_MASK, val));
	en7581_fe_rmw(fp, REG_FE_PSE_QUEUE_CFG_WR,
		      PSE_CFG_PORT_ID_MASK | PSE_CFG_QUEUE_ID_MASK |
		      PSE_CFG_WR_EN_MASK | PSE_CFG_OQRSV_SEL_MASK,
		      FIELD_PREP(PSE_CFG_PORT_ID_MASK, port) |
		      FIELD_PREP(PSE_CFG_QUEUE_ID_MASK, queue) |
		      PSE_CFG_WR_EN_MASK | PSE_CFG_OQRSV_SEL_MASK);
}

static u32 en7581_fe_get_pse_all_rsv(struct en7581_fp *fp)
{
	return en7581_fe_get(fp, REG_FE_PSE_BUF_SET, PSE_ALLRSV_MASK);
}

static int en7581_fe_set_pse_oq_rsv(struct en7581_fp *fp, u32 port, u32 queue,
				    u32 val)
{
	u32 orig_val = en7581_fe_get_pse_queue_rsv_pages(fp, port, queue);
	u32 tmp, all_rsv, fq_limit;

	en7581_fe_set_pse_queue_rsv_pages(fp, port, queue, val);

	/* modify all rsv */
	all_rsv = en7581_fe_get_pse_all_rsv(fp);
	all_rsv += val - orig_val;
	en7581_fe_rmw(fp, REG_FE_PSE_BUF_SET, PSE_ALLRSV_MASK,
		      FIELD_PREP(PSE_ALLRSV_MASK, all_rsv));

	/* modify high/medium/low thresholds */
	fq_limit = en7581_fe_get(fp, PSE_FQ_CFG, PSE_FQ_LIMIT_MASK);
	tmp = fq_limit - all_rsv - 0x20;
	en7581_fe_rmw(fp, REG_PSE_SHARE_USED_THD,
		      PSE_SHARE_USED_HTHD_MASK,
		      FIELD_PREP(PSE_SHARE_USED_HTHD_MASK, tmp));

	tmp = fq_limit - all_rsv - 0x100;
	en7581_fe_rmw(fp, REG_PSE_SHARE_USED_THD,
		      PSE_SHARE_USED_MTHD_MASK,
		      FIELD_PREP(PSE_SHARE_USED_MTHD_MASK, tmp));
	tmp = (3 * tmp) >> 2;
	en7581_fe_rmw(fp, REG_FE_PSE_BUF_SET, PSE_SHARE_USED_LTHD_MASK,
		      FIELD_PREP(PSE_SHARE_USED_LTHD_MASK, tmp));

	return 0;
}

/*
 * PSE output-queue reservations.  Queue counts per PSE port are the
 * upstream table; the PPE2 block is omitted because this backend never
 * enables PPE (see the file header).
 */
static void en7581_fe_pse_ports_init(struct en7581_fp *fp)
{
	static const u8 pse_port_num_queues[] = {
		[EN7581_PSE_PORT_CDM1] = 6,
		[EN7581_PSE_PORT_GDM1] = 6,
		[EN7581_PSE_PORT_GDM2] = 32,
		[EN7581_PSE_PORT_GDM3] = 6,
		[EN7581_PSE_PORT_PPE1] = 4,
		[EN7581_PSE_PORT_CDM2] = 6,
		[EN7581_PSE_PORT_CDM3] = 8,
		[EN7581_PSE_PORT_CDM4] = 10,
		[EN7581_PSE_PORT_GDM4] = 2,
		[EN7581_PSE_PORT_CDM5] = 2,
	};
	int q;

	/* CDM1 */
	for (q = 0; q < pse_port_num_queues[EN7581_PSE_PORT_CDM1]; q++)
		en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_CDM1, q,
					 EN7581_PSE_QUEUE_RSV_PAGES);
	/* GDM1 */
	for (q = 0; q < pse_port_num_queues[EN7581_PSE_PORT_GDM1]; q++)
		en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_GDM1, q,
					 EN7581_PSE_QUEUE_RSV_PAGES);
	/* GDM2: the upstream driver reserves queues 0..5 implicitly (they
	 * keep their reset value) and explicitly zeroes 6..31. */
	for (q = 6; q < pse_port_num_queues[EN7581_PSE_PORT_GDM2]; q++)
		en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_GDM2, q, 0);
	/* GDM3 */
	for (q = 0; q < pse_port_num_queues[EN7581_PSE_PORT_GDM3]; q++)
		en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_GDM3, q,
					 EN7581_PSE_QUEUE_RSV_PAGES);
	/* PPE1: first half reserved even when the PPE is disabled */
	for (q = 0; q < pse_port_num_queues[EN7581_PSE_PORT_PPE1]; q++) {
		if (q < pse_port_num_queues[EN7581_PSE_PORT_PPE1] / 2)
			en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_PPE1, q,
						 EN7581_PSE_QUEUE_RSV_PAGES);
		else
			en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_PPE1, q, 0);
	}
	/* CDM2 */
	for (q = 0; q < pse_port_num_queues[EN7581_PSE_PORT_CDM2]; q++)
		en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_CDM2, q,
					 EN7581_PSE_QUEUE_RSV_PAGES);
	/* CDM3 */
	for (q = 0; q < pse_port_num_queues[EN7581_PSE_PORT_CDM3] - 1; q++)
		en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_CDM3, q, 0);
	/* CDM4 */
	for (q = 4; q < pse_port_num_queues[EN7581_PSE_PORT_CDM4]; q++)
		en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_CDM4, q,
					 EN7581_PSE_QUEUE_RSV_PAGES);
	/* GDM4 */
	for (q = 0; q < pse_port_num_queues[EN7581_PSE_PORT_GDM4]; q++)
		en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_GDM4, q,
					 EN7581_PSE_QUEUE_RSV_PAGES);
	/* CDM5 */
	for (q = 0; q < pse_port_num_queues[EN7581_PSE_PORT_CDM5]; q++)
		en7581_fe_set_pse_oq_rsv(fp, EN7581_PSE_PORT_CDM5, q,
					 EN7581_PSE_QUEUE_RSV_PAGES);
}

static int en7581_fe_mc_vlan_clear(struct en7581_fp *fp)
{
	int i;

	for (i = 0; i < EN7581_FE_MC_MAX_VLAN_TABLE; i++) {
		int err, j;
		u32 val;

		en7581_fe_wr(fp, REG_MC_VLAN_DATA, 0x0);

		val = FIELD_PREP(MC_VLAN_CFG_TABLE_ID_MASK, i) |
		      MC_VLAN_CFG_TABLE_SEL_MASK | MC_VLAN_CFG_RW_MASK;
		en7581_fe_wr(fp, REG_MC_VLAN_CFG, val);
		err = read_poll_timeout(en7581_fe_rr, val,
					val & MC_VLAN_CFG_CMD_DONE_MASK,
					USEC_PER_MSEC, 5 * USEC_PER_MSEC,
					false, fp, REG_MC_VLAN_CFG);
		if (err)
			return err;

		for (j = 0; j < EN7581_FE_MC_MAX_VLAN_PORT; j++) {
			en7581_fe_wr(fp, REG_MC_VLAN_DATA, 0x0);

			val = FIELD_PREP(MC_VLAN_CFG_TABLE_ID_MASK, i) |
			      FIELD_PREP(MC_VLAN_CFG_PORT_ID_MASK, j) |
			      MC_VLAN_CFG_RW_MASK;
			en7581_fe_wr(fp, REG_MC_VLAN_CFG, val);
			err = read_poll_timeout(en7581_fe_rr, val,
						val & MC_VLAN_CFG_CMD_DONE_MASK,
						USEC_PER_MSEC,
						5 * USEC_PER_MSEC, false, fp,
						REG_MC_VLAN_CFG);
			if (err)
				return err;
		}
	}

	return 0;
}

static void en7581_fe_crsn_qsel_init(struct en7581_fp *fp)
{
	/* CDM1_CRSN_QSEL */
	en7581_fe_rmw(fp, REG_CDM_CRSN_QSEL(1, 0x16 >> 2),
		      CDM_CRSN_QSEL_REASON_MASK(0x16),
		      FIELD_PREP(CDM_CRSN_QSEL_REASON_MASK(0x16), 1));
	en7581_fe_rmw(fp, REG_CDM_CRSN_QSEL(1, 0x8 >> 2),
		      CDM_CRSN_QSEL_REASON_MASK(0x8),
		      FIELD_PREP(CDM_CRSN_QSEL_REASON_MASK(0x8), 1));
	en7581_fe_rmw(fp, REG_CDM_CRSN_QSEL(1, 0x15 >> 2),
		      CDM_CRSN_QSEL_REASON_MASK(0x15),
		      FIELD_PREP(CDM_CRSN_QSEL_REASON_MASK(0x15), 1));
	en7581_fe_rmw(fp, REG_CDM_CRSN_QSEL(1, 0x18 >> 2),
		      CDM_CRSN_QSEL_REASON_MASK(0x18),
		      FIELD_PREP(CDM_CRSN_QSEL_REASON_MASK(0x18), 6));
	en7581_fe_rmw(fp, REG_CDM_CRSN_QSEL(1, 0x19 >> 2),
		      CDM_CRSN_QSEL_REASON_MASK(0x19),
		      FIELD_PREP(CDM_CRSN_QSEL_REASON_MASK(0x19), 1));
	/* CDM2_CRSN_QSEL */
	en7581_fe_rmw(fp, REG_CDM_CRSN_QSEL(2, 0x8 >> 2),
		      CDM_CRSN_QSEL_REASON_MASK(0x8),
		      FIELD_PREP(CDM_CRSN_QSEL_REASON_MASK(0x8), 1));
	en7581_fe_rmw(fp, REG_CDM_CRSN_QSEL(2, 0x15 >> 2),
		      CDM_CRSN_QSEL_REASON_MASK(0x15),
		      FIELD_PREP(CDM_CRSN_QSEL_REASON_MASK(0x15), 1));
	en7581_fe_rmw(fp, REG_CDM_CRSN_QSEL(2, 0x16 >> 2),
		      CDM_CRSN_QSEL_REASON_MASK(0x16),
		      FIELD_PREP(CDM_CRSN_QSEL_REASON_MASK(0x16), 1));
	en7581_fe_rmw(fp, REG_CDM_CRSN_QSEL(2, 0x18 >> 2),
		      CDM_CRSN_QSEL_REASON_MASK(0x18),
		      FIELD_PREP(CDM_CRSN_QSEL_REASON_MASK(0x18), 6));
	en7581_fe_rmw(fp, REG_CDM_CRSN_QSEL(2, 0x19 >> 2),
		      CDM_CRSN_QSEL_REASON_MASK(0x19),
		      FIELD_PREP(CDM_CRSN_QSEL_REASON_MASK(0x19), 1));
}

/*
 * en7581_fe_init - the upstream airoha_fe_init() sequence without PPE.
 *
 * Called once from en7581_hw_init() after the resets have been released.
 */
int en7581_fe_init(struct en7581_fp *fp)
{
	en7581_fe_maccr_init(fp);

	/* PSE input-queue reservations */
	en7581_fe_rmw(fp, REG_PSE_IQ_REV1, PSE_IQ_RES1_P2_MASK,
		      FIELD_PREP(PSE_IQ_RES1_P2_MASK, 0x10));
	en7581_fe_rmw(fp, REG_PSE_IQ_REV2,
		      PSE_IQ_RES2_P5_MASK | PSE_IQ_RES2_P4_MASK,
		      FIELD_PREP(PSE_IQ_RES2_P5_MASK, 0x40) |
		      FIELD_PREP(PSE_IQ_RES2_P4_MASK, 0x34));

	/* enable FE copy engine for KA/DPI */
	en7581_fe_wr(fp, REG_FE_PCE_CFG, PCE_DPI_EN_MASK | PCE_KA_EN_MASK);
	/* VIP queue selection -> ring 1 */
	en7581_fe_rmw(fp, REG_CDM_FWD_CFG(1), CDM_VIP_QSEL_MASK,
		      FIELD_PREP(CDM_VIP_QSEL_MASK, 0x4));
	en7581_fe_rmw(fp, REG_CDM_FWD_CFG(2), CDM_VIP_QSEL_MASK,
		      FIELD_PREP(CDM_VIP_QSEL_MASK, 0x4));
	/* GDM4 source-interface offset = 8 (upstream EN7581 value) */
	en7581_fe_rmw(fp, REG_GDM_SRC_PORT_SET(4),
		      GDM_SPORT_OFF2_MASK | GDM_SPORT_OFF1_MASK |
		      GDM_SPORT_OFF0_MASK,
		      FIELD_PREP(GDM_SPORT_OFF2_MASK, 8) |
		      FIELD_PREP(GDM_SPORT_OFF1_MASK, 8) |
		      FIELD_PREP(GDM_SPORT_OFF0_MASK, 8));

	/* PSE page size 128 B and L2 space */
	en7581_fe_rmw(fp, REG_FE_DMA_GLO_CFG,
		      FE_DMA_GLO_L2_SPACE_MASK | FE_DMA_GLO_PG_SZ_MASK,
		      FIELD_PREP(FE_DMA_GLO_L2_SPACE_MASK, 2) |
		      FE_DMA_GLO_PG_SZ_MASK);
	en7581_fe_wr(fp, REG_FE_RST_GLO_CFG,
		     FE_RST_CORE_MASK | FE_RST_GDM3_MBI_ARB_MASK |
		     FE_RST_GDM4_MBI_ARB_MASK);
	usleep_range(1000, 2000);

	/* RxRing1/RxRing15 -> PSE port 0 OQ-1, other rings -> OQ-0 */
	en7581_fe_wr(fp, REG_FE_CDM1_OQ_MAP0, BIT(4));
	en7581_fe_wr(fp, REG_FE_CDM1_OQ_MAP1, BIT(28));
	en7581_fe_wr(fp, REG_FE_CDM1_OQ_MAP2, BIT(4));
	en7581_fe_wr(fp, REG_FE_CDM1_OQ_MAP3, BIT(28));

	en7581_fe_vip_setup(fp);
	en7581_fe_pse_ports_init(fp);

	en7581_fe_rmw(fp, REG_GDM_MISC_CFG, 0,
		      GDM2_RDM_ACK_WAIT_PREF_MASK |
		      GDM2_CHN_VLD_MODE_MASK);
	en7581_fe_rmw(fp, REG_CDM_FWD_CFG(2), CDM_OAM_QSEL_MASK,
		      FIELD_PREP(CDM_OAM_QSEL_MASK, 15));

	/* fragment/assemble force ports (upstream NPU/QDMA values) */
	en7581_fe_rmw(fp, REG_IP_FRAG_FP,
		      IP_FRAGMENT_PORT_MASK | IP_FRAGMENT_NBQ_MASK,
		      FIELD_PREP(IP_FRAGMENT_PORT_MASK, 6) |
		      FIELD_PREP(IP_FRAGMENT_NBQ_MASK, 3));
	en7581_fe_rmw(fp, REG_IP_FRAG_FP,
		      IP_ASSEMBLE_PORT_MASK | IP_ASSEMBLE_NBQ_MASK,
		      FIELD_PREP(IP_ASSEMBLE_PORT_MASK, 0) |
		      FIELD_PREP(IP_ASSEMBLE_NBQ_MASK, 22));

	en7581_fe_rmw(fp, REG_GDM_FWD_CFG(EN7581_GDM3_IDX), 0,
		      GDM_PAD_EN_MASK | GDM_STRIP_CRC_MASK);
	en7581_fe_rmw(fp, REG_GDM_FWD_CFG(EN7581_GDM4_IDX), 0,
		      GDM_PAD_EN_MASK | GDM_STRIP_CRC_MASK);

	/* split MIB counters for GDM3/GDM4 */
	en7581_fe_rmw(fp, REG_FE_GDM_MIB_CFG(EN7581_GDM3_IDX), 0,
		      FE_GDM_TX_MIB_SPLIT_EN_MASK |
		      FE_GDM_RX_MIB_SPLIT_EN_MASK);
	en7581_fe_rmw(fp, REG_FE_GDM_MIB_CFG(EN7581_GDM4_IDX), 0,
		      FE_GDM_TX_MIB_SPLIT_EN_MASK |
		      FE_GDM_RX_MIB_SPLIT_EN_MASK);

	en7581_fe_crsn_qsel_init(fp);

	en7581_fe_rmw(fp, REG_FE_CPORT_CFG, FE_CPORT_QUEUE_XFC_MASK, 0);
	en7581_fe_rmw(fp, REG_FE_CPORT_CFG, 0, FE_CPORT_PORT_XFC_MASK);

	/* default aging mode for the MBI unlock issue */
	en7581_fe_rmw(fp, REG_GDM_CHN_RLS(2),
		      MBI_RX_AGE_SEL_MASK | MBI_TX_AGE_SEL_MASK,
		      FIELD_PREP(MBI_RX_AGE_SEL_MASK, 3) |
		      FIELD_PREP(MBI_TX_AGE_SEL_MASK, 3));

	/* IFC disabled by default */
	en7581_fe_rmw(fp, REG_FE_CSR_IFC_CFG, FE_IFC_EN_MASK, 0);

	/* enable 1:N VLAN action and clear the table */
	en7581_fe_rmw(fp, REG_MC_VLAN_EN, 0, MC_VLAN_EN_MASK);

	return en7581_fe_mc_vlan_clear(fp);
}

/* ------------------------------------------------------------------ */
/* Reset sequencing                                                   */
/* ------------------------------------------------------------------ */

/*
 * en7581_hw_reset - upstream airoha_hw_init() reset order:
 * assert xsi, assert fe/pdma/qdma, deassert xsi, 20 ms,
 * deassert fe/pdma/qdma, 20 ms.
 */
int en7581_hw_reset(struct en7581_fp *fp)
{
	int ret;

	if (!fp->xsi_rsts[0].rstc && !fp->rsts[0].rstc)
		return 0;

	ret = reset_control_bulk_assert(ARRAY_SIZE(fp->xsi_rsts),
					fp->xsi_rsts);
	if (ret)
		return ret;

	ret = reset_control_bulk_assert(ARRAY_SIZE(fp->rsts), fp->rsts);
	if (ret)
		return ret;

	ret = reset_control_bulk_deassert(ARRAY_SIZE(fp->xsi_rsts),
					  fp->xsi_rsts);
	if (ret)
		return ret;

	msleep(20);

	ret = reset_control_bulk_deassert(ARRAY_SIZE(fp->rsts), fp->rsts);
	if (ret)
		return ret;

	msleep(20);
	return 0;
}

/* ------------------------------------------------------------------ */
/* GDM helpers (consumed by WP5, and by WP8 for GDM2)                 */
/* ------------------------------------------------------------------ */

void en7581_gdm_set_fwd_cfg(struct en7581_fp *fp, u32 gdm, u32 pse_port)
{
	u32 off;

	if (gdm < 1 || gdm > EN7581_NUM_GDM)
		return;
	off = REG_GDM_FWD_CFG(gdm);

	en7581_fe_rmw(fp, off, GDM_OCFQ_MASK,
		      FIELD_PREP(GDM_OCFQ_MASK, pse_port));
	en7581_fe_rmw(fp, off, GDM_MCFQ_MASK,
		      FIELD_PREP(GDM_MCFQ_MASK, pse_port));
	en7581_fe_rmw(fp, off, GDM_BCFQ_MASK,
		      FIELD_PREP(GDM_BCFQ_MASK, pse_port));
	en7581_fe_rmw(fp, off, GDM_UCFQ_MASK,
		      FIELD_PREP(GDM_UCFQ_MASK, pse_port));
}

/*
 * en7581_gdm_set_frame_size - program the GDM short/long frame limits.
 * @frame_len is the full on-wire length including headers and FCS.
 */
void en7581_gdm_set_frame_size(struct en7581_fp *fp, u32 gdm, u32 frame_len)
{
	if (gdm < 1 || gdm > EN7581_NUM_GDM)
		return;

	en7581_fe_rmw(fp, REG_GDM_LEN_CFG(gdm),
		      GDM_SHORT_LEN_MASK | GDM_LONG_LEN_MASK,
		      FIELD_PREP(GDM_SHORT_LEN_MASK, 60) |
		      FIELD_PREP(GDM_LONG_LEN_MASK, frame_len));
}

/*
 * en7581_gdm_set_mac - write the LAN/WAN MAC high register and the low
 * range, mirroring airoha_set_macaddr().  GDM1..GDM4 are all LAN ports on
 * this board, so REG_FE_LAN_MAC_H is used; the caller guarantees that every
 * LAN device shares the same first three bytes (hardware requirement).
 */
int en7581_gdm_set_mac(struct en7581_fp *fp, u32 gdm, const u8 *addr)
{
	u32 reg, val, lmin;

	if (!addr || is_zero_ether_addr(addr))
		return -EINVAL;
	if (gdm < 1 || gdm > EN7581_NUM_GDM)
		return -EINVAL;

	lmin = ((u32)addr[3] << 16) | ((u32)addr[4] << 8) | addr[5];
	reg = REG_FE_LAN_MAC_H;
	val = ((u32)addr[0] << 16) | ((u32)addr[1] << 8) | addr[2];

	en7581_fe_wr(fp, reg, val);
	en7581_fe_wr(fp, REG_FE_MAC_LMIN(reg), lmin);
	en7581_fe_wr(fp, REG_FE_MAC_LMAX(reg), lmin);

	return 0;
}

/* ------------------------------------------------------------------ */
/* Top-level hardware init/teardown                                   */
/* ------------------------------------------------------------------ */

/*
 * GSW block reset (EN7581_GSW_RST on the switch node).  The DSA driver used
 * a 5 ms low pulse; WP4's gsw_init then polls MT753X_TRAP for the chip to
 * become ready, exactly like mt7531_setup() does after its reset pulse.
 */
static int en7581_gsw_reset(struct en7581_fp *fp)
{
	int ret;

	if (!fp->sw.rst)
		return 0;

	ret = reset_control_assert(fp->sw.rst);
	if (ret)
		return ret;
	usleep_range(5000, 5100);
	ret = reset_control_deassert(fp->sw.rst);
	if (ret)
		return ret;
	msleep(10);
	return 0;
}

int en7581_hw_init(struct en7581_fp *fp)
{
	int ret;

	ret = en7581_hw_reset(fp);
	if (ret) {
		dev_err(fp->dev, "reset sequence failed: %d\n", ret);
		return ret;
	}

	ret = en7581_gsw_reset(fp);
	if (ret) {
		dev_err(fp->dev, "GSW reset failed: %d\n", ret);
		return ret;
	}

	ret = en7581_fe_init(fp);
	if (ret) {
		dev_err(fp->dev, "FE init failed: %d\n", ret);
		return ret;
	}
	set_bit(EN7581_STATE_HW, &fp->state);

	ret = en7581_qdma_init(fp);
	if (ret) {
		dev_err(fp->dev, "QDMA init failed: %d\n", ret);
		goto err_fe;
	}
	set_bit(EN7581_STATE_QDMA, &fp->state);

	ret = en7581_gsw_init(fp);
	if (ret) {
		dev_err(fp->dev, "GSW init failed: %d\n", ret);
		goto err_qdma;
	}
	set_bit(EN7581_STATE_GSW, &fp->state);

	return 0;

err_qdma:
	en7581_qdma_cleanup(fp);
	clear_bit(EN7581_STATE_QDMA, &fp->state);
err_fe:
	clear_bit(EN7581_STATE_HW, &fp->state);
	return ret;
}

void en7581_hw_cleanup(struct en7581_fp *fp)
{
	if (test_and_clear_bit(EN7581_STATE_GSW, &fp->state))
		en7581_gsw_cleanup(fp);
	if (test_and_clear_bit(EN7581_STATE_QDMA, &fp->state))
		en7581_qdma_cleanup(fp);
	clear_bit(EN7581_STATE_HW, &fp->state);
}
