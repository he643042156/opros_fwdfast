// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_dp.c - EN7581 fast-path data plane: GDM netdevs and lifecycle.
 *
 * WP5 of the standalone EN7581 backend.  This file owns:
 *
 *   - the two data-path GDM net_devices required by design section 6.2:
 *       eth0 = GDM1, the switch CPU-port conduit / management netdev;
 *       eth1 = GDM4, the direct 2.5G path (EN8811H, phylink in en7581_phy.c);
 *   - the WP8-lite PON netdev eth5 = GDM2 (MERGE_DESIGN 3.3): a carrier-off,
 *     name-only backend for the driver-agnostic portinfo shim, with no QDMA1
 *     ring, no GDM2 MAC/forwarding programming and no PON data path;
 *   - the complete switch0 master net_device_ops table, replacing the
 *     WP1 skeleton so that ndo_start_xmit is packet_hook's vendor contract
 *     fast_path_start_xmit() and ndo_fast_path_xmit is WP3's en7581_tx_fast();
 *   - the GDM4-direct TX descriptor builder (FPORT = FE_PSE_PORT_GDM4, no
 *     SP_TAG).  WP3's en7581_tx_fast()/en7581_tx_skb() are GDM1-only and
 *     must not be reused for eth1 (NOTES_EN7581_WP3.md section 4.3);
 *   - the master open/stop hooks en7581_dp_open()/en7581_dp_stop() that run
 *     between switch_start()/switch_stop() and the WP2 QDMA start/stop in
 *     the foundation's en7581_master_open()/stop() sequence.
 *
 * The foundation already creates and registers switch0 and calls
 * switch_init_of(); this file does not duplicate that.  It only replaces the
 * master ops table (fp->master->netdev_ops), programs the GDM forwarding
 * that the foundation deliberately left to WP5, allocates the switch.ko
 * port pcpu stats through en7581_init_port_stats(), and creates the GDM
 * netdevs.
 *
 * Netdev naming (landed order): en7581_probe() calls en7581_dp_init() between
 * en7581_master_create() and switch_init_of(), so eth0/eth1 reserve their
 * names and the frozen port constructor allocates eth2..eth4.  The WP8-lite
 * eth5 is created afterwards, inside the probe's switch_init_of() RTNL block
 * (en7581_dp_create_pon()), when those names are final.
 */
#include <linux/bits.h>
#include <linux/compiler.h>
#include <linux/dma-mapping.h>
#include <linux/errno.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/if_ether.h>
#include <linux/irqflags.h>
#include <linux/kernel.h>
#include <linux/mii.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/percpu.h>
#include <linux/phylink.h>
#include <linux/rtnetlink.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/smp.h>
#include <linux/string.h>
#include <linux/types.h>
#include <net/net_namespace.h>

#include "en7581_dp.h"
#include "en7581_fp.h"
#include "en7581_qdma.h"
#include "en7581_txrx.h"

/* Four CPU-affine backend TX rings (WP2/WP3 contract). */
static inline unsigned int en7581_dp_tx_qid(void)
{
	return raw_smp_processor_id() & (EN7581_ACTIVE_TX_RINGS - 1);
}

/* --------------------------------------------------------- GDM plumbing */

/*
 * en7581_dp_program_gdm - program one GDM's FE forwarding and frame limits.
 *
 * The foundation's en7581_hw.c leaves the GDM OCFQ/MCFQ/BCFQ/UCFQ writes to
 * WP5 (NOTES_EN7581_FOUNDATION.md section 11.1).  GDM1 (switch conduit) and
 * GDM4 (lan1) both forward to CDM1, the CPU queue that owns the QDMA0 RX
 * rings.  @l2mtu is the L2 payload limit; the register takes the full
 * on-wire length (L2 + FCS).
 *
 * GDM4 additionally needs the special-tag enable bit that upstream
 * airoha_dev_open() sets for every GDM with id > 2.
 */
void en7581_dp_program_gdm(struct en7581_fp *fp, u32 gdm, u32 l2mtu)
{
	if (!fp || gdm < EN7581_GDM1_IDX || gdm > EN7581_GDM4_IDX)
		return;

	en7581_gdm_set_fwd_cfg(fp, gdm, EN7581_PSE_PORT_CDM1);
	en7581_gdm_set_frame_size(fp, gdm, l2mtu + ETH_FCS_LEN);

	if (gdm == EN7581_GDM4_IDX)
		en7581_fe_rmw(fp, REG_GDM_INGRESS_CFG(gdm), GDM_STAG_EN_MASK,
			      GDM_STAG_EN_MASK);
}

static u32 en7581_dp_low24(const u8 *addr)
{
	return ((u32)addr[3] << 16) | ((u32)addr[4] << 8) | addr[5];
}

/*
 * en7581_dp_program_lan_macs - program REG_FE_LAN_MAC_H and the LMIN/LMAX
 * range covering every LAN MAC on the board.
 *
 * This mirrors airoha_set_macaddr(): the hardware requires the first three
 * bytes to be identical across LAN devices, and the accepted low-address
 * range spans the generated switch-port addresses and the GDM netdevs.  A
 * mismatching MSB is reported and the shared base is kept, because writing
 * a different high word would break FE forwarding for every other port.
 */
void en7581_dp_program_lan_macs(struct en7581_fp *fp)
{
	const u8 *primary;
	u32 lmin, lmax, val;
	unsigned int i;

	if (!fp)
		return;

	if (fp->sw.mac_valid)
		primary = fp->sw.mac;
	else if (fp->master && !is_zero_ether_addr(fp->master->dev_addr))
		primary = fp->master->dev_addr;
	else
		return;

	lmin = en7581_dp_low24(primary);
	lmax = lmin;

	for (i = 0; i < ARRAY_SIZE(fp->gdm); i++) {
		struct en7581_gdm *gdm = &fp->gdm[i];

		if (!gdm->mac_valid)
			continue;
		if (memcmp(primary, gdm->mac, 3)) {
			dev_warn_once(fp->dev,
				      "GDM%u MAC %pM has different MSBs than %pM\n",
				      gdm->id, gdm->mac, primary);
			continue;
		}
		val = en7581_dp_low24(gdm->mac);
		lmin = min(lmin, val);
		lmax = max(lmax, val);
	}

	if (fp->mac) {
		for (i = 0; i < fp->mac->port_count && i < 128; i++) {
			struct switch_port *port = fp->mac->ports[i];

			if (!port || !port->dev)
				continue;
			if (memcmp(primary, port->dev->dev_addr, 3))
				continue;
			val = en7581_dp_low24(port->dev->dev_addr);
			lmin = min(lmin, val);
			lmax = max(lmax, val);
		}
	}

	en7581_fe_wr(fp, REG_FE_LAN_MAC_H,
		     ((u32)primary[0] << 16) | ((u32)primary[1] << 8) |
		     primary[2]);
	en7581_fe_wr(fp, REG_FE_MAC_LMIN(REG_FE_LAN_MAC_H), lmin);
	en7581_fe_wr(fp, REG_FE_MAC_LMAX(REG_FE_LAN_MAC_H), lmax);
}

/* ------------------------------------------------------ GDM4 direct TX */

/*
 * en7581_dp_gdm4_tx_enqueue - build one GDM4-direct QDMA0 TX descriptor.
 *
 * Unlike WP3's en7581_tx_fast()/en7581_tx_skb(), which both encode
 * FPORT = FE_PSE_PORT_GDM1 and the GSW SP_TAG, eth1 egress uses
 * FPORT = FE_PSE_PORT_GDM4 with SP_TAG = 0 (the frame is not routed through
 * the GSW).  Completion bookkeeping is the WP3 convention: port =
 * EN7581_TX_PORT_UNACCOUNTED so the shared completion walker does not call
 * switch_tx(), and base is the exact skb_bin allocation (never interior).
 *
 * The buffer is consumed on every path: it is either queued (return 1) or
 * freed through @base with an error.
 */
static int en7581_dp_gdm4_tx_enqueue(struct en7581_fp *fp,
				     struct net_device *dev,
				     struct fp_buf *fpb, void *base)
{
	struct en7581_qdma *q;
	struct en7581_tx_ring *tx;
	struct en7581_tx_buf *b;
	struct en7581_qdma_desc *desc;
	struct en7581_txrx_stats *st = en7581_txrx_stats_this_cpu();
	struct device *dma_dev;
	void *addr;
	unsigned int len, max_len, qid, idx;
	dma_addr_t dma;

	if (!fp || !fp->dev || !dev || !fpb || !base)
		goto drop;

	addr = fp_buf_addr(fpb);
	len = fp_buf_len(fpb);
	dma_dev = fp->dev;

	if (len < ETH_HLEN || len > 0xffff)
		goto drop;

	max_len = READ_ONCE(skb_bin_state.max_len);
	if (!max_len)
		max_len = EN7581_SKB_BIN_MIN_PAYLOAD;
	if (len > max_len)
		goto drop;

	if (len < ETH_ZLEN) {
		memset((u8 *)addr + len, 0, ETH_ZLEN - len);
		len = ETH_ZLEN;
	}

	q = &fp->qdma[EN7581_QDMA0];
	qid = en7581_dp_tx_qid();
	tx = &q->tx[qid];
	if (!tx->ndesc)
		goto drop;

	spin_lock_bh(&tx->lock);
	if (en7581_tx_ring_free(tx) == 0) {
		spin_unlock_bh(&tx->lock);
		st->tx_ring_full++;
		goto drop;
	}

	idx = tx->head;
	desc = &tx->desc[idx];

	dma = dma_map_single(dma_dev, addr, len, DMA_TO_DEVICE);
	if (dma_mapping_error(dma_dev, dma) || upper_32_bits(dma)) {
		spin_unlock_bh(&tx->lock);
		st->tx_map_errors++;
		goto drop;
	}

	b = &tx->bufs[idx];
	memset(b, 0, sizeof(*b));
	b->fpb = *fpb;
	b->base = base;
	b->dma = dma;
	b->len = (u16)len;
	b->port = EN7581_TX_PORT_UNACCOUNTED;
	b->tpid = EN7581_MTK_TPID_UNTAGGED;

	WRITE_ONCE(desc->tcp_ts_reply, 0);
	WRITE_ONCE(desc->addr, cpu_to_le32(lower_32_bits(dma)));
	WRITE_ONCE(desc->data,
		   cpu_to_le32(FIELD_PREP(QDMA_DESC_NEXT_ID_MASK,
					  (idx + 1) & (tx->ndesc - 1))));
	WRITE_ONCE(desc->msg0,
		   cpu_to_le32(FIELD_PREP(QDMA_ETH_TXMSG_CHAN_MASK,
					  EN7581_QDMA_CHAN(qid)) |
			       FIELD_PREP(QDMA_ETH_TXMSG_QUEUE_MASK,
					  EN7581_QDMA_QUEUE(qid)) |
			       FIELD_PREP(QDMA_ETH_TXMSG_SP_TAG_MASK,
					  EN7581_SP_TAG(EN7581_MTK_TPID_UNTAGGED,
							0))));
	WRITE_ONCE(desc->msg1,
		   cpu_to_le32(FIELD_PREP(QDMA_ETH_TXMSG_NBOQ_MASK,
					  EN7581_GDM4_NBOQ) |
			       FIELD_PREP(QDMA_ETH_TXMSG_FPORT_MASK,
					  EN7581_PSE_PORT_GDM4) |
			       FIELD_PREP(QDMA_ETH_TXMSG_METER_MASK,
					  EN7581_QDMA_METER_NONE)));
	WRITE_ONCE(desc->msg2, cpu_to_le32(0xffff));
	WRITE_ONCE(desc->msg3, 0);
	WRITE_ONCE(desc->ctrl,
		   cpu_to_le32(FIELD_PREP(QDMA_DESC_LEN_MASK, len)));

	tx->head = (idx + 1) & (tx->ndesc - 1);
	tx->queued++;

	/* The forwarding path never runs packet_hook's commit flush, so the
	 * doorbell is rung with the producer lock held (same rule as WP3).
	 */
	en7581_qdma_tx_kick(q, qid);
	spin_unlock_bh(&tx->lock);

	st->tx_packets++;
	st->tx_bytes += len;
	dev_sw_netstats_tx_add(dev, 1, len);
	return 1;

drop:
	if (base)
		skb_bin_free_buffer(base);
	st->tx_drops++;
	return -ENOSPC;
}

/*
 * en7581_dp_gdm4_xmit_fast - eth1 ndo_fast_path_xmit.
 *
 * packet_hook hands over a tagged fp_buf whose address may be interior
 * (base+0x40 after RX, or further after a VLAN/PPPoE/MPLS handler pull), so
 * the allocation base is recovered with WP2's 0x800 alignment rule exactly
 * as WP3 does for the GDM1 path.
 */
static int en7581_dp_gdm4_xmit_fast(struct net_device *dev,
				    struct fp_buf *fpb)
{
	struct en7581_fp *fp = READ_ONCE(en7581_fp);
	void *base;

	if (!fpb || !(fpb->buf & FP_BUF_ADDR_MASK))
		return -EINVAL;

	base = en7581_fp_buf_base(fpb);

	if (unlikely(!fp || !dev)) {
		skb_bin_free_buffer(base);
		return -ENODEV;
	}

	return en7581_dp_gdm4_tx_enqueue(fp, dev, fpb, base);
}

/* en7581_dp_gdm4_tx_skb - eth1 management/normal skb transmit. */
static int en7581_dp_gdm4_tx_skb(struct net_device *dev, struct sk_buff *skb)
{
	struct en7581_fp *fp = READ_ONCE(en7581_fp);
	unsigned int len, max_len;
	struct fp_buf fpb;
	void *base;
	int ret;

	if (!skb)
		return -EINVAL;

	len = skb->len;
	if (!fp || len < ETH_HLEN || len > 0xffff)
		goto drop;

	/* Never copy more than the global skb_bin class: a GSO/encap skb
	 * larger than the class would otherwise overflow the fresh buffer.
	 */
	max_len = READ_ONCE(skb_bin_state.max_len);
	if (!max_len)
		max_len = EN7581_SKB_BIN_MIN_PAYLOAD;
	if (len > max_len)
		goto drop;

	base = skb_bin_alloc_buffer(GFP_ATOMIC | __GFP_NOWARN);
	if (!base)
		goto drop;

	if (skb_copy_bits(skb, 0, (u8 *)base + EN7581_RX_DATA_OFFSET, len) < 0) {
		skb_bin_free_buffer(base);
		goto drop;
	}

	if (len < ETH_ZLEN) {
		memset((u8 *)base + EN7581_RX_DATA_OFFSET + len, 0,
		       ETH_ZLEN - len);
		len = ETH_ZLEN;
	}

	fp_buf_set(&fpb, (u8 *)base + EN7581_RX_DATA_OFFSET, (u16)len);
	ret = en7581_dp_gdm4_tx_enqueue(fp, dev, &fpb, base);
	dev_kfree_skb_any(skb);
	return ret;

drop:
	dev_kfree_skb_any(skb);
	return -ENOSPC;
}

static netdev_tx_t en7581_dp_gdm4_start_xmit(struct sk_buff *skb,
					     struct net_device *dev)
{
	en7581_dp_gdm4_tx_skb(dev, skb);
	return NETDEV_TX_OK;
}

/* -------------------------------------------------- GDM1 management TX */

static netdev_tx_t en7581_dp_gdm1_start_xmit(struct sk_buff *skb,
					     struct net_device *dev)
{
	en7581_tx_skb(dev, skb);
	return NETDEV_TX_OK;
}

/* -------------------------------------------------------- master TX ops */

/*
 * The vendor contract installs packet_hook's fast_path_start_xmit() as the
 * master ndo_start_xmit.  The reconstructed export returns int while 6.18
 * expects netdev_tx_t; the wrapper keeps the vendor semantics without a
 * cast warning (same shape as alder_dp_fast_start_xmit).
 */
static netdev_tx_t en7581_dp_master_start_xmit(struct sk_buff *skb,
					       struct net_device *dev)
{
	fast_path_start_xmit(skb, dev);
	return NETDEV_TX_OK;
}

/* ------------------------------------------------------- GDM l2mtu/MAC */

static int en7581_dp_gdm_change_l2mtu(struct net_device *dev, int new_l2mtu)
{
	struct en7581_gdm_priv *priv = netdev_priv(dev);
	struct en7581_fp *fp = priv->fp;

	if (new_l2mtu < 68 || new_l2mtu > EN7581_L2MTU_MAX)
		return -EINVAL;

	if (fp) {
		en7581_dp_program_gdm(fp, priv->gdm_id, (u32)new_l2mtu);
		/* Grow the skb_bin class for jumbo frames.  Existing RX slots
		 * keep their size (WP2 open question 2); this only affects
		 * buffers allocated after the change.
		 */
		skb_bin_request(dev->name, new_l2mtu + EN7581_SKB_BIN_HEADROOM);
	}

	WRITE_ONCE(dev->l2mtu, (unsigned int)new_l2mtu);
	dev->max_mtu = (unsigned int)new_l2mtu;
	if (dev->mtu > (unsigned int)new_l2mtu)
		dev->mtu = (unsigned int)new_l2mtu;
	return 0;
}

static int en7581_dp_gdm_set_mac_address(struct net_device *dev, void *p)
{
	struct en7581_gdm_priv *priv = netdev_priv(dev);
	struct en7581_fp *fp = priv->fp;
	struct sockaddr *addr = p;
	int err;

	err = eth_prepare_mac_addr_change(dev, p);
	if (err)
		return err;

	/*
	 * The FE LAN MAC high word is shared by every LAN device; upstream
	 * rejects a change that would split the first three bytes (the
	 * hardware requires them to match).
	 */
	if (fp && fp->master &&
	    memcmp(fp->master->dev_addr, addr->sa_data, 3)) {
		netdev_warn(dev,
			    "MAC %pM must keep the LAN MSBs %02x:%02x:%02x\n",
			    addr->sa_data, fp->master->dev_addr[0],
			    fp->master->dev_addr[1], fp->master->dev_addr[2]);
		return -EINVAL;
	}

	eth_commit_mac_addr_change(dev, p);
	if (fp)
		en7581_dp_program_lan_macs(fp);
	return 0;
}

/* ------------------------------------------------------------ ethtool */

static void en7581_dp_gdm_get_drvinfo(struct net_device *dev,
				      struct ethtool_drvinfo *info)
{
	struct en7581_gdm_priv *priv = netdev_priv(dev);

	strscpy(info->driver, EN7581_FP_NAME, sizeof(info->driver));
	strscpy(info->version, "0.1", sizeof(info->version));
	snprintf(info->bus_info, sizeof(info->bus_info), "gdm%u", priv->gdm_id);
}

static int en7581_dp_gdm_get_link_ksettings(struct net_device *dev,
					    struct ethtool_link_ksettings *cmd)
{
	struct en7581_gdm_priv *priv = netdev_priv(dev);

	if (!priv->phylink)
		return -EOPNOTSUPP;
	return phylink_ethtool_ksettings_get(priv->phylink, cmd);
}

static int
en7581_dp_gdm_set_link_ksettings(struct net_device *dev,
				 const struct ethtool_link_ksettings *cmd)
{
	struct en7581_gdm_priv *priv = netdev_priv(dev);

	if (!priv->phylink)
		return -EOPNOTSUPP;
	return phylink_ethtool_ksettings_set(priv->phylink, cmd);
}

static const struct ethtool_ops en7581_dp_eth0_ethtool_ops = {
	.get_drvinfo		= en7581_dp_gdm_get_drvinfo,
	.get_link		= ethtool_op_get_link,
};

static const struct ethtool_ops en7581_dp_eth1_ethtool_ops = {
	.get_drvinfo		= en7581_dp_gdm_get_drvinfo,
	.get_link		= ethtool_op_get_link,
	.get_link_ksettings	= en7581_dp_gdm_get_link_ksettings,
	.set_link_ksettings	= en7581_dp_gdm_set_link_ksettings,
};

/* ------------------------------------------------------- open/stop glue */

/*
 * The switch core's master open refcount lives in switch_mac.open_count:
 * switch_port_open() and switch_port_stop() increment/decrement it and the
 * last user closes switch0.  eth0/eth1 share the same QDMA and GSW data
 * path, so they take a reference with the same rules.  This keeps the QDMA
 * running while either backend GDM netdev is up, even if no switch port is.
 */
static int en7581_dp_master_hold(struct en7581_fp *fp)
{
	struct switch_mac *mac = fp->mac;
	int ret;

	/*
	 * switch_start() dereferences mac->type and the port array, so the
	 * master must not be opened before switch_init_of() succeeded.  The
	 * check also covers the probe window created by moving
	 * en7581_dp_init() before switch_init_of() (section 9.2).
	 */
	if (!mac || !mac->dev || !mac->type ||
	    !test_bit(EN7581_STATE_SWITCH_INIT, &fp->state))
		return -ENODEV;

	if (!netif_running(mac->dev)) {
		ret = dev_open(mac->dev, NULL);
		if (ret)
			return ret;
	}

	mac->open_count++;
	return 0;
}

static void en7581_dp_master_put(struct en7581_fp *fp)
{
	struct switch_mac *mac = fp->mac;

	if (!mac || !mac->dev)
		return;

	if (mac->open_count && --mac->open_count == 0)
		dev_close(mac->dev);
}

static int en7581_dp_gdm_open(struct net_device *dev)
{
	struct en7581_gdm_priv *priv = netdev_priv(dev);
	struct en7581_fp *fp = priv->fp;
	int ret;

	if (!fp)
		return -ENODEV;

	ret = en7581_dp_master_hold(fp);
	if (ret)
		return ret;
	priv->master_held = true;

	/* Buffer class first (design 8.1): the master open did this for the
	 * master l2mtu; repeat for a larger GDM l2mtu.  Existing RX slots are
	 * not resized (WP2 risk 2), so this only helps later allocations.
	 */
	skb_bin_request(dev->name, (int)dev->l2mtu + EN7581_SKB_BIN_HEADROOM);

	en7581_dp_program_gdm(fp, priv->gdm_id, dev->l2mtu);

	if (priv->gdm_id == EN7581_GDM4_IDX) {
		ret = en7581_phy_gdm4_open(dev);
		if (ret) {
			en7581_gdm_set_fwd_cfg(fp, EN7581_GDM4_IDX,
					       EN7581_PSE_PORT_DROP);
			priv->master_held = false;
			en7581_dp_master_put(fp);
			return ret;
		}
		/* phylink owns the carrier for eth1. */
		netif_carrier_off(dev);
	} else {
		/* GDM1 is the internal 10G switch conduit: always "linked"
		 * while the netdev is administratively up.
		 */
		netif_carrier_on(dev);
	}

	netif_tx_start_all_queues(dev);
	return 0;
}

static int en7581_dp_gdm_stop(struct net_device *dev)
{
	struct en7581_gdm_priv *priv = netdev_priv(dev);
	struct en7581_fp *fp = priv->fp;

	netif_tx_stop_all_queues(dev);
	netif_carrier_off(dev);

	if (fp && priv->gdm_id == EN7581_GDM4_IDX) {
		en7581_phy_gdm4_stop(dev);
		en7581_gdm_set_fwd_cfg(fp, EN7581_GDM4_IDX,
				       EN7581_PSE_PORT_DROP);
	}

	if (priv->master_held) {
		priv->master_held = false;
		en7581_dp_master_put(fp);
	}
	return 0;
}

/* ------------------------------------------------------- netdev_ops */

static const struct net_device_ops en7581_dp_master_netdev_ops = {
	.ndo_open		= en7581_master_open,
	.ndo_stop		= en7581_master_stop,
	.ndo_start_xmit		= en7581_dp_master_start_xmit,
	.ndo_fast_path_xmit	= en7581_tx_fast,
	.ndo_xmit_commit	= en7581_tx_commit,
	.ndo_select_queue	= switch_select_queue,
	.ndo_change_mtu		= switch_change_mtu,
	.ndo_change_l2mtu	= en7581_master_change_l2mtu,
	/*
	 * WP7e: 6.18 delivers SIOCDEVPRIVATE only through
	 * ndo_siocdevprivate and the legacy MII ioctls only through
	 * ndo_eth_ioctl; both forward to the frozen switch_ioctl() (see
	 * en7581_master_siocdevprivate).  Without this, RouterOS's switch
	 * ioctls on switch0 return -EOPNOTSUPP on 6.18.
	 */
	.ndo_do_ioctl		= switch_ioctl,
	.ndo_siocdevprivate	= en7581_master_siocdevprivate,
	.ndo_eth_ioctl		= en7581_master_eth_ioctl,
	.ndo_set_mac_address	= switch_set_mac_address,
	.ndo_validate_addr	= eth_validate_addr,
	.ndo_tx_timeout		= switch_tx_timeout,
	.ndo_get_stats64	= fast_path_get_stats64,
};

static const struct net_device_ops en7581_dp_eth0_netdev_ops = {
	.ndo_open		= en7581_dp_gdm_open,
	.ndo_stop		= en7581_dp_gdm_stop,
	.ndo_start_xmit		= en7581_dp_gdm1_start_xmit,
	.ndo_fast_path_xmit	= en7581_tx_fast,
	.ndo_xmit_commit	= en7581_tx_commit,
	.ndo_change_l2mtu	= en7581_dp_gdm_change_l2mtu,
	.ndo_set_mac_address	= en7581_dp_gdm_set_mac_address,
	.ndo_validate_addr	= eth_validate_addr,
	.ndo_get_stats64	= fast_path_get_stats64,
};

static const struct net_device_ops en7581_dp_eth1_netdev_ops = {
	.ndo_open		= en7581_dp_gdm_open,
	.ndo_stop		= en7581_dp_gdm_stop,
	.ndo_start_xmit		= en7581_dp_gdm4_start_xmit,
	.ndo_fast_path_xmit	= en7581_dp_gdm4_xmit_fast,
	.ndo_xmit_commit	= en7581_tx_commit,
	.ndo_change_l2mtu	= en7581_dp_gdm_change_l2mtu,
	.ndo_set_mac_address	= en7581_dp_gdm_set_mac_address,
	.ndo_validate_addr	= eth_validate_addr,
	.ndo_get_stats64	= fast_path_get_stats64,
};

/* -------------------------------------------------------- commit purge */

/*
 * en7581_tx_skb() appends the transmitting net_device to packet_hook's
 * per-CPU commit list, and packet_hook only drains that list from
 * fast_path_start_xmit().  WP3's en7581_tx_commit_purge() removes the
 * master only; eth0 can appear in the list through en7581_tx_skb() and
 * eth0/eth1 can appear through en7581_tx_fast(), so remove them here before
 * their netdevs are freed.
 */
static void en7581_dp_purge_dev_cpu(void *info)
{
	struct fp_state *fps = this_cpu_ptr(&per_cpu_fp_state);
	struct net_device *dev = info;
	unsigned int i, n, out = 0;

	n = READ_ONCE(fps->xmit_switched_count);
	if (n > FP_XMIT_SWITCHED_MAX)
		n = FP_XMIT_SWITCHED_MAX;

	for (i = 0; i < n; i++) {
		struct net_device *entry = fps->xmit_switched[i];

		if (entry == dev)
			continue;
		fps->xmit_switched[out++] = entry;
	}
	for (i = out; i < FP_XMIT_SWITCHED_MAX; i++)
		fps->xmit_switched[i] = NULL;

	WRITE_ONCE(fps->xmit_switched_count, out);
}

static void en7581_dp_purge_dev(struct net_device *dev)
{
	if (dev)
		on_each_cpu(en7581_dp_purge_dev_cpu, dev, 1);
}

/* ---------------------------------------------------------- netdev init */

static void en7581_dp_pick_addr(struct en7581_fp *fp, u32 gdm_id, u8 *addr)
{
	struct en7581_gdm *gdm = &fp->gdm[gdm_id - 1];
	const u8 *primary;

	if (fp->sw.mac_valid)
		primary = fp->sw.mac;
	else if (fp->master && !is_zero_ether_addr(fp->master->dev_addr))
		primary = fp->master->dev_addr;
	else
		primary = NULL;

	if (gdm->mac_valid) {
		ether_addr_copy(addr, gdm->mac);
		/*
		 * The FE accepts one LAN MSB triple.  If the DT gives GDM4 a
		 * different OUI, keep the last three bytes but restore the
		 * shared prefix so FE forwarding still matches.
		 */
		if (primary && memcmp(primary, addr, 3)) {
			dev_warn(fp->dev,
				 "GDM%u MAC %pM does not share the LAN MSBs %pM; using %02x:%02x:%02x:%02x:%02x:%02x\n",
				 gdm_id, gdm->mac, primary, primary[0],
				 primary[1], primary[2], addr[3], addr[4],
				 addr[5]);
			addr[0] = primary[0];
			addr[1] = primary[1];
			addr[2] = primary[2];
		}
	} else if (primary) {
		ether_addr_copy(addr, primary);
	} else {
		eth_random_addr(addr);
	}
}

/* First available "airoha,eth-port" child, else the GDM node itself. */
static struct device_node *en7581_dp_pick_port_node(struct en7581_gdm *gdm,
						    u32 *nbq)
{
	struct device_node *child;

	*nbq = 0;
	child = of_get_next_available_child(gdm->np, NULL);
	while (child) {
		if (of_device_is_compatible(child,
					    EN7581_DT_GDM_PORT_COMPATIBLE))
			break;
		child = of_get_next_available_child(gdm->np, child);
	}

	if (child) {
		u32 reg;

		if (!of_property_read_u32(child, "reg", &reg))
			*nbq = reg;
		return child;
	}

	return of_node_get(gdm->np);
}

static int en7581_dp_create_gdm(struct en7581_fp *fp, u32 gdm_id,
				const char *name)
{
	struct en7581_gdm *gdm = &fp->gdm[gdm_id - 1];
	struct en7581_gdm_priv *priv;
	struct net_device *dev;
	u8 addr[ETH_ALEN];
	int ret;

	if (fp->eth_gdm[gdm_id - 1])
		return 0;
	if (!gdm->present)
		return 0;

	dev = alloc_etherdev_mqs(sizeof(*priv), EN7581_NUM_SWITCH_QUEUES, 1);
	if (!dev)
		return -ENOMEM;

	priv = netdev_priv(dev);
	priv->dev = dev;
	priv->fp = fp;
	priv->gdm_id = gdm_id;

	dev->netdev_ops = gdm_id == EN7581_GDM4_IDX ?
			  &en7581_dp_eth1_netdev_ops :
			  &en7581_dp_eth0_netdev_ops;
	dev->ethtool_ops = gdm_id == EN7581_GDM4_IDX ?
			   &en7581_dp_eth1_ethtool_ops :
			   &en7581_dp_eth0_ethtool_ops;
	dev->l2mtu = fp->master && fp->master->l2mtu >= 68 ?
		     fp->master->l2mtu : EN7581_DEFAULT_L2MTU;
	/* Keep the stack MTU within the L2 limit this device programs. */
	dev->max_mtu = dev->l2mtu;
	dev->watchdog_timeo = EN7581_WATCHDOG_TIMEO;
	dev->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS;
	dev->addr_len = ETH_ALEN;
	dev->priv_flags |= IFF_NO_QUEUE;
	dev->tx_queue_len = 0;
	dev->needs_free_netdev = true;

	en7581_dp_pick_addr(fp, gdm_id, addr);
	eth_hw_addr_set(dev, addr);

	priv->port_np = en7581_dp_pick_port_node(gdm, &priv->nbq);
	dev->dev.of_node = priv->port_np;

	SET_NETDEV_DEV(dev, fp->dev);

	/*
	 * Try the design name first.  If the foundation's switch_init_of()
	 * already ran, the frozen port constructor has consumed eth0..ethN;
	 * fall back to the next free eth%d and make the ordering problem
	 * visible instead of failing probe.
	 */
	if (__dev_get_by_name(&init_net, name)) {
		dev_warn(fp->dev,
			 "%s is already taken (switch ports created before en7581_dp_init); using eth%%d - move en7581_dp_init() before switch_init_of()\n",
			 name);
		strscpy(dev->name, "eth%d", IFNAMSIZ);
	} else {
		strscpy(dev->name, name, IFNAMSIZ);
	}

	ret = register_netdevice(dev);
	if (ret) {
		dev_err(fp->dev, "register_netdevice(%s) failed: %d\n",
			dev->name, ret);
		if (priv->port_np)
			of_node_put(priv->port_np);
		priv->port_np = NULL;
		free_netdev(dev);
		return ret;
	}

	fp->eth_gdm[gdm_id - 1] = dev;
	return 0;
}

/* ------------------------------------------------- WP8-lite: eth5 (GDM2) */

/*
 * MERGE_DESIGN section 3.3: the PON netdev exists only so the driver-agnostic
 * portinfo shim (a netdev literally named "eth5" with non-NULL ethtool_ops)
 * can make official RouterOS create PON@pon1.  There is no QDMA1 ownership,
 * no GDM2 MAC/forwarding programming and no PON PCS: the carrier is
 * permanently off and every transmitted frame is dropped, which is exactly
 * the honest "waiting-for-link-up" state of the reference board without
 * fibre (no fake state, R6).
 *
 * The private struct is en7581_gdm_priv for uniformity; gdm_id is 2 and the
 * phylink/master_held/port_np fields stay zero, so none of the GDM1/GDM4
 * paths can be entered from this netdev.
 */

static int en7581_dp_pon_open(struct net_device *dev)
{
	/* No hardware to bring up and no link to poll. */
	netif_carrier_off(dev);
	netif_tx_start_all_queues(dev);
	return 0;
}

static int en7581_dp_pon_stop(struct net_device *dev)
{
	netif_tx_stop_all_queues(dev);
	netif_carrier_off(dev);
	return 0;
}

/*
 * There is no PON data path yet: consume and account the frame as dropped.
 * Returning NETDEV_TX_OK matches the "no fake offload/state" rule; claiming a
 * transmit on a carrier-off port would make RouterOS statistics lie.
 */
static netdev_tx_t en7581_dp_pon_start_xmit(struct sk_buff *skb,
					    struct net_device *dev)
{
	if (skb) {
		dev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
	}
	return NETDEV_TX_OK;
}

static int en7581_dp_pon_change_mtu(struct net_device *dev, int new_mtu)
{
	if (new_mtu < 68 || new_mtu > EN7581_L2MTU_MAX)
		return -EINVAL;

	WRITE_ONCE(dev->mtu, (unsigned int)new_mtu);
	return 0;
}

/* Store-only l2mtu: unlike eth0/eth1, no GDM2 register is written. */
static int en7581_dp_pon_change_l2mtu(struct net_device *dev, int new_l2mtu)
{
	if (new_l2mtu < 68 || new_l2mtu > EN7581_L2MTU_MAX)
		return -EINVAL;

	WRITE_ONCE(dev->l2mtu, (unsigned int)new_l2mtu);
	dev->max_mtu = (unsigned int)new_l2mtu;
	if (dev->mtu > (unsigned int)new_l2mtu)
		dev->mtu = (unsigned int)new_l2mtu;
	return 0;
}

/* No hardware address filter exists for GDM2 in WP8-lite. */
static int en7581_dp_pon_set_mac_address(struct net_device *dev, void *p)
{
	int err;

	err = eth_prepare_mac_addr_change(dev, p);
	if (err)
		return err;

	eth_commit_mac_addr_change(dev, p);
	return 0;
}

static void en7581_dp_pon_get_stats64(struct net_device *dev,
				      struct rtnl_link_stats64 *stats)
{
	netdev_stats_to_stats64(stats, &dev->stats);
}

static const struct net_device_ops en7581_dp_pon_netdev_ops = {
	.ndo_open		= en7581_dp_pon_open,
	.ndo_stop		= en7581_dp_pon_stop,
	.ndo_start_xmit		= en7581_dp_pon_start_xmit,
	.ndo_change_mtu		= en7581_dp_pon_change_mtu,
	.ndo_change_l2mtu	= en7581_dp_pon_change_l2mtu,
	.ndo_set_mac_address	= en7581_dp_pon_set_mac_address,
	.ndo_validate_addr	= eth_validate_addr,
	.ndo_get_stats64	= en7581_dp_pon_get_stats64,
};

/*
 * Dedicated const table: portinfo copies the whole ethtool_ops structure at
 * NETDEV_REGISTER and only replaces get_drvinfo, so it must be a real table
 * with a get_drvinfo slot.  bus_info reports "gdm2" through the shared
 * helper; get_link reads the permanently-off carrier.
 */
static const struct ethtool_ops en7581_dp_pon_ethtool_ops = {
	.get_drvinfo		= en7581_dp_gdm_get_drvinfo,
	.get_link		= ethtool_op_get_link,
	.get_link_ksettings	= en7581_dp_gdm_get_link_ksettings,
};

/*
 * en7581_dp_create_pon - register the WP8-lite GDM2 PON netdev.
 *
 * Called from en7581_probe() while RTNL is held, after switch_init_of()
 * succeeded and after the per-port stats were allocated, i.e. when eth0,
 * eth1 and the switch ports eth2..eth4 own their names.  @fp->gdm[1] must be
 * present and marked airoha,pon-data-path; otherwise one warning is logged
 * and the Ethernet fast path continues without a PON netdev.
 *
 * The literal name "eth5" is never replaced by an eth%d fallback: portinfo
 * matches by name, so a collision is reported loudly instead (MERGE_DESIGN
 * risk R2).
 */
int en7581_dp_create_pon(struct en7581_fp *fp)
{
	struct en7581_gdm *gdm;
	struct en7581_gdm_priv *priv;
	struct net_device *dev;
	u8 addr[ETH_ALEN];
	int ret;

	if (!fp)
		return -EINVAL;
	if (fp->pon_dev)
		return 0;

	gdm = &fp->gdm[EN7581_GDM2_IDX - 1];
	if (!gdm->present || !gdm->pon) {
		dev_warn(fp->dev,
			 "GDM2 PON node absent or not marked airoha,pon-data-path; eth5 not created (Ethernet fast path unaffected)\n");
		return 0;
	}

	if (__dev_get_by_name(&init_net, EN7581_PON_GDM_NAME)) {
		dev_err(fp->dev,
			"%s is already taken; PON netdev not created and portinfo cannot hook it\n",
			EN7581_PON_GDM_NAME);
		return -EEXIST;
	}

	dev = alloc_etherdev_mqs(sizeof(*priv), EN7581_NUM_SWITCH_QUEUES, 1);
	if (!dev)
		return -ENOMEM;

	priv = netdev_priv(dev);
	priv->dev = dev;
	priv->fp = fp;
	priv->gdm_id = EN7581_GDM2_IDX;

	dev->netdev_ops = &en7581_dp_pon_netdev_ops;
	dev->ethtool_ops = &en7581_dp_pon_ethtool_ops;
	dev->l2mtu = fp->master && fp->master->l2mtu >= 68 ?
		     fp->master->l2mtu : EN7581_DEFAULT_L2MTU;
	dev->max_mtu = dev->l2mtu;
	/* dev->stats + ndo_get_stats64, no pcpu tstats: nothing allocates or
	 * frees them here and the drop counters stay trivially consistent.
	 */
	dev->pcpu_stat_type = NETDEV_PCPU_STAT_NONE;
	dev->addr_len = ETH_ALEN;
	dev->priv_flags |= IFF_NO_QUEUE;
	dev->tx_queue_len = 0;
	dev->needs_free_netdev = true;

	/* DT identity: the MAC comes from the GDM2 local-mac-address (WP2
	 * supplies 02:dd:57:d4:b6:f7, from which RouterOS derives PON serial
	 * 57D4B6F7); the node is published for default-name/ros-name =
	 * "pon1".  The node reference stays owned by fp->gdm[] until
	 * en7581_dts_cleanup(), which always runs after this netdev has been
	 * unregistered.
	 */
	en7581_dp_pick_addr(fp, EN7581_GDM2_IDX, addr);
	eth_hw_addr_set(dev, addr);
	dev->dev.of_node = gdm->np;

	SET_NETDEV_DEV(dev, fp->dev);
	strscpy(dev->name, EN7581_PON_GDM_NAME, IFNAMSIZ);

	/* Carrier off before the name becomes visible: on an unregistered
	 * netdev this only sets the state bit (no linkwatch event).
	 */
	netif_carrier_off(dev);

	ret = register_netdevice(dev);
	if (ret) {
		dev_err(fp->dev, "register_netdevice(%s) failed: %d\n",
			EN7581_PON_GDM_NAME, ret);
		dev->dev.of_node = NULL;
		free_netdev(dev);
		return ret;
	}

	fp->pon_dev = dev;
	dev_info(fp->dev,
		 "%s ready: GDM2 PON netdev MAC %pM, carrier off, no QDMA1/data path\n",
		 dev->name, dev->dev_addr);
	return 0;
}

/* ------------------------------------------------------- WP5 entry points */

/* Assumes the RTNL lock is held by the caller. */
static void en7581_dp_cleanup_locked(struct en7581_fp *fp);

int en7581_dp_init(struct en7581_fp *fp)
{
	struct net_device *master;
	u32 l2mtu;
	int ret;

	if (!fp)
		return -EINVAL;

	master = fp->master;

	l2mtu = master && master->l2mtu >= 68 ? master->l2mtu :
		EN7581_DEFAULT_L2MTU;

	/* GDM forwarding toward CDM1 and the shared LAN MAC range. */
	en7581_dp_program_gdm(fp, EN7581_GDM1_IDX, l2mtu);
	en7581_dp_program_gdm(fp, EN7581_GDM4_IDX, l2mtu);
	en7581_dp_program_lan_macs(fp);

	/*
	 * en7581_probe() calls this function after en7581_master_create() and
	 * before switch_init_of(), so eth0/eth1 reserve their names and the
	 * frozen port constructor later receives eth2..eth4.  The master is
	 * already registered (and may be opened by userspace in the probe
	 * window), so install the complete WP5 ops table inside the RTNL
	 * section: both tables are static and valid, the store is WRITE_ONCE,
	 * and RTNL serialises dev_open()/dev_close().
	 */
	rtnl_lock();
	if (master)
		WRITE_ONCE(master->netdev_ops, &en7581_dp_master_netdev_ops);
	ret = en7581_dp_create_gdm(fp, EN7581_GDM1_IDX, EN7581_GDM1_NAME);
	if (!ret)
		ret = en7581_dp_create_gdm(fp, EN7581_GDM4_IDX,
					   EN7581_GDM4_NAME);
	rtnl_unlock();
	if (ret) {
		/* The foundation's dp_init error path jumps straight to
		 * switch_cleanup() and never calls en7581_dp_cleanup(), so
		 * roll back any netdev created above here.
		 */
		rtnl_lock();
		en7581_dp_cleanup_locked(fp);
		rtnl_unlock();
		return ret;
	}

	/* Frozen switch_port_create() does not request per-CPU stats. */
	en7581_init_port_stats(fp->mac);

	/* Select the fast xmit path on the master, every port and eth0/eth1. */
	en7581_update_fp_stats(fp->mac);

	dev_info(fp->dev,
		 "dp ready: %s=%s %s=%s master=%s\n",
		 EN7581_GDM1_NAME,
		 fp->eth_gdm[EN7581_GDM1_IDX - 1] ?
		 fp->eth_gdm[EN7581_GDM1_IDX - 1]->name : "(absent)",
		 EN7581_GDM4_NAME,
		 fp->eth_gdm[EN7581_GDM4_IDX - 1] ?
		 fp->eth_gdm[EN7581_GDM4_IDX - 1]->name : "(absent)",
		 master ? master->name : "(absent)");

	return 0;
}

/*
 * en7581_dp_open / en7581_dp_stop run inside the foundation's master
 * lifecycle:
 *
 *	open:	skb_bin_request -> qdma_start -> dp_open -> switch_start
 *	stop:	switch_stop -> dp_stop -> qdma_stop -> skb_bin_release
 *
 * so they never touch the QDMA or GSW state themselves.  dp_open refreshes
 * the GDM programming and (re)runs phy_setup() on every port after an
 * ifdown/ifup cycle; dp_stop tears the PHY helper state down while the
 * switch.ko port objects are still alive and purges the frozen commit
 * lists.
 */
int en7581_dp_open(struct en7581_fp *fp)
{
	u32 l2mtu;

	if (!fp)
		return -EINVAL;

	l2mtu = fp->master && fp->master->l2mtu >= 68 ?
		fp->master->l2mtu : EN7581_DEFAULT_L2MTU;

	en7581_dp_program_gdm(fp, EN7581_GDM1_IDX, l2mtu);
	en7581_dp_program_gdm(fp, EN7581_GDM4_IDX, l2mtu);
	en7581_dp_program_lan_macs(fp);

	return en7581_phy_ports_start(fp);
}

void en7581_dp_stop(struct en7581_fp *fp)
{
	if (!fp)
		return;

	/*
	 * The forwarding path never drains packet_hook's per-CPU commit
	 * list, so the master pointer must be removed before teardown.
	 * WP3 contract: this sleeps (on_each_cpu) and needs process context.
	 * The foundation calls dp_stop *before* qdma_stop(); no new frame can
	 * be appended here because switch_stop() has stopped every port and
	 * dev_close() stopped the master TX queues.  dp_cleanup() purges
	 * again after qdma_stop().
	 */
	en7581_tx_commit_purge();

	/* switch_stop() has disabled the GSW ports through the set_enabled
	 * wrapper; release the phy_helper state while the port objects are
	 * still valid.
	 */
	en7581_phy_ports_stop(fp);
}

/*
 * en7581_dp_cleanup_locked - remove the backend GDM netdevs (WP8-lite eth5,
 * then eth1/GDM4 and eth0/GDM1) and release all WP5 resources.  The caller
 * holds RTNL.
 */
static void en7581_dp_cleanup_locked(struct en7581_fp *fp)
{
	struct net_device *eth0, *eth1;
	struct device_node *np0, *np1, *pcs1;

	if (!fp)
		return;

	/*
	 * Probe-unwind safety net: if userspace opened the master during the
	 * probe window, the foundation's err_switch path would otherwise run
	 * switch_cleanup() (freeing ports, clearing mac->type) and only then
	 * unregister a still-running master.  Close it here while the type
	 * and ports are valid.  In ->remove the foundation already closed it
	 * before switch_cleanup() (mac->type is NULL here), so this is a
	 * no-op there.
	 */
	if (fp->mac && fp->mac->type && fp->master &&
	    netif_running(fp->master))
		dev_close(fp->master);

	/*
	 * WP8-lite eth5 first (MERGE_DESIGN 3.3 item 6): it has no data path,
	 * no phylink and no packet_hook commit-list entry, so it needs neither
	 * a purge nor any ordering against the GDM1/GDM4 TX paths.  Closing it
	 * before the GDM1/eth0 teardown keeps the DT node published by
	 * fp->gdm[] valid for the whole unregister.
	 */
	if (fp->pon_dev) {
		struct net_device *pon = fp->pon_dev;

		fp->pon_dev = NULL;
		if (netif_running(pon))
			dev_close(pon);
		pon->dev.of_node = NULL;
		unregister_netdevice(pon);
	}

	eth0 = fp->eth_gdm[EN7581_GDM1_IDX - 1];
	eth1 = fp->eth_gdm[EN7581_GDM4_IDX - 1];

	/*
	 * eth1 first: stop phylink, destroy the instance while the private
	 * data is still alive, then unregister and free the netdev.  The
	 * MDIO bus is released after the PHY device is disconnected.
	 */
	if (eth1) {
		struct en7581_gdm_priv *priv = netdev_priv(eth1);

		np1 = priv->port_np;
		pcs1 = priv->pcs_np;
		priv->port_np = NULL;
		priv->pcs_np = NULL;

		if (netif_running(eth1))
			dev_close(eth1);
		en7581_phy_gdm4_destroy(fp);

		eth1->dev.of_node = NULL;
		unregister_netdevice(eth1);
		/*
		 * Purge after unregister: unregister_netdevice_many() ran
		 * synchronize_net() and unlisted the device, so no new
		 * fast_path_tx()/en7581_tx_fast() can append it.  The netdev
		 * memory is still allocated until this RTNL section is
		 * unlocked, so the pointer comparison is valid.
		 */
		en7581_dp_purge_dev(eth1);
		fp->eth_gdm[EN7581_GDM4_IDX - 1] = NULL;

		/* port_np and pcs_np each hold their own reference, even
		 * when both point at the same DT node.
		 */
		if (np1)
			of_node_put(np1);
		if (pcs1)
			of_node_put(pcs1);
	}

	if (eth0) {
		struct en7581_gdm_priv *priv = netdev_priv(eth0);

		np0 = priv->port_np;
		priv->port_np = NULL;

		if (netif_running(eth0))
			dev_close(eth0);

		eth0->dev.of_node = NULL;
		unregister_netdevice(eth0);
		en7581_dp_purge_dev(eth0);
		fp->eth_gdm[EN7581_GDM1_IDX - 1] = NULL;

		if (np0)
			of_node_put(np0);
	}

	/* Deferred phylink/MDIO teardown when eth1 was still up in
	 * en7581_phy_cleanup() (module remove order in en7581_main.c).
	 */
	en7581_phy_gdm4_destroy(fp);
	en7581_phy_mdio_release(fp);

	/* Second purge, now that WP2 qdma_stop() has run. */
	en7581_tx_commit_purge();
}

/*
 * en7581_dp_cleanup - called from two foundation contexts:
 *
 *   - probe unwind (`err_dp` in en7581_probe): RTNL is not held and
 *     EN7581_STATE_SWITCH_INIT is still set;
 *   - ->remove: en7581_remove() takes RTNL for the whole teardown and
 *     clears EN7581_STATE_SWITCH_INIT before calling switch_cleanup().
 *
 * The state bit is therefore a reliable "caller owns RTNL" discriminator.
 * (rtnl_is_locked() cannot be used: it reports any owner, not the current
 * task.)
 */
void en7581_dp_cleanup(struct en7581_fp *fp)
{
	bool probe_unwind;

	if (!fp)
		return;

	probe_unwind = test_bit(EN7581_STATE_SWITCH_INIT, &fp->state);
	if (probe_unwind)
		rtnl_lock();

	en7581_dp_cleanup_locked(fp);

	if (probe_unwind)
		rtnl_unlock();
}
