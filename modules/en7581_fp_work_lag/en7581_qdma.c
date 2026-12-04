// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_qdma.c - EN7581 QDMA0 engine, IRQ banks and NAPI (WP2).
 *
 * Implements the four WP2 entry points consumed by the foundation
 * (en7581_hw.c / en7581_main.c):
 *
 *	en7581_qdma_init()     probe: request the four IRQ banks, allocate and
 *			       program all rings, initialise the LMGR queues and
 *			       the QDMA globals.  No DMA/NAPI is enabled yet.
 *	en7581_qdma_start()    master ndo_open: fill the RX rings, enable NAPI,
 *			       arm the interrupt masks and start RX/TX DMA.
 *	en7581_qdma_stop()     master ndo_stop: mask interrupts, stop NAPI and
 *			       DMA, release every in-flight RX/TX buffer.
 *	en7581_qdma_cleanup()  remove/error: stop plus NAPI/netdev teardown.
 *
 * Register sequencing mirrors drivers/net/ethernet/airoha/airoha_eth.c
 * (airoha_qdma_hw_init(), airoha_irq_handler(), airoha_qdma_start_napi(),
 * airoha_qdma_cleanup()).  The split between probe and open exists because
 * the design defers the data path to switch0 up; upstream initialises and
 * enables everything in one probe.  Everything else - GLOBAL_CFG value,
 * IRQ mask layout, bank pin maps, QOS/TRTCM init, TX completion-queue
 * acknowledgement - is the upstream sequence unchanged.
 *
 * The actual packet movers are WP3 (en7581_txrx.c): this file registers
 * NAPI wrappers that call en7581_qdma_rx_process()/en7581_qdma_tx_process()
 * and owns napi_complete(), the IRQ re-arms and the completion-queue
 * acknowledgement.  The exact contract is documented in en7581_qdma.h.
 */
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "en7581_qdma.h"

/* ------------------------------------------------------------ private */

struct en7581_qdma_priv;

struct en7581_qdma_irq {
	struct en7581_qdma	*qdma;
	struct en7581_qdma_priv	*priv;
	spinlock_t		lock;
	int			irq;
	unsigned int		bank;
};

/*
 * Per-QDMA state that has no home in the frozen en7581_qdma struct: the
 * IRQ-bank locks/numbers and the lifecycle flags.  The module is a
 * singleton (en7581_fp is one board instance), so a file-scope array is
 * sufficient; the frozen irqmask[][] itself is used for the last value
 * written to REG_INT_ENABLE(), as its comment promises.
 */
struct en7581_qdma_priv {
	struct en7581_qdma	*qdma;
	unsigned int		id;
	bool			initialized;
	bool			started;
	struct en7581_qdma_irq	banks[EN7581_NUM_IRQ_BANKS];
};

static struct en7581_qdma_priv en7581_qpriv[EN7581_NUM_QDMA];

static struct en7581_qdma_priv *
en7581_qdma_priv(const struct en7581_qdma *q)
{
	struct en7581_fp *fp = q->fp;
	unsigned int id;

	if (!fp)
		return NULL;

	id = (unsigned int)(q - fp->qdma);
	if (id >= EN7581_NUM_QDMA)
		return NULL;

	return &en7581_qpriv[id];
}

/*
 * fp->napi_node is tagged [2] in the frozen header and documented as the
 * "dummy napi netdev", but its declared type is struct device_node *.  It
 * is never dereferenced as a node anywhere in the backend, so the
 * net_device pointer is stored through an opaque cast to keep the
 * foundation's per-instance slot instead of introducing hidden global
 * state.
 */
static struct net_device *en7581_qdma_napi_dev(const struct en7581_fp *fp)
{
	return (struct net_device *)(void *)fp->napi_node;
}

static void en7581_qdma_set_napi_dev(struct en7581_fp *fp,
				     struct net_device *dev)
{
	fp->napi_node = (struct device_node *)(void *)dev;
}

/* --------------------------------------------------------- irq masks */

/*
 * Read-modify-write one REG_INT_ENABLE() register and mirror the result in
 * the frozen q->irqmask[][] array.  Serialised per bank; reads the register
 * back so the update is complete before the lock is dropped, exactly like
 * upstream airoha_qdma_set_irqmask().
 */
static void en7581_qdma_set_irqmask(struct en7581_qdma *q, unsigned int bank,
				     unsigned int index, u32 clear, u32 set)
{
	struct en7581_qdma_priv *priv = en7581_qdma_priv(q);
	unsigned long flags;

	if (WARN_ON_ONCE(bank >= EN7581_NUM_IRQ_BANKS) ||
	    WARN_ON_ONCE(index >= EN7581_QDMA_INT_REG_MAX))
		return;
	if (!priv)
		return;

	spin_lock_irqsave(&priv->banks[bank].lock, flags);
	q->irqmask[bank][index] &= ~clear;
	q->irqmask[bank][index] |= set;
	en7581_qdma_wr(q, REG_INT_ENABLE(bank, index),
		       q->irqmask[bank][index]);
	en7581_qdma_rr(q, REG_INT_ENABLE(bank, index));
	spin_unlock_irqrestore(&priv->banks[bank].lock, flags);
}

static void en7581_qdma_irq_enable(struct en7581_qdma *q, unsigned int bank,
				   unsigned int index, u32 mask)
{
	en7581_qdma_set_irqmask(q, bank, index, 0, mask);
}

static void en7581_qdma_irq_disable(struct en7581_qdma *q, unsigned int bank,
				    unsigned int index, u32 mask)
{
	en7581_qdma_set_irqmask(q, bank, index, mask, 0);
}

/* ------------------------------------------------------- TX completion */

/*
 * Acknowledge @done consumed entries on the TX completion queue.  The
 * hardware consumes the length in 7-bit chunks; upstream writes 0x80 per
 * full chunk and the remainder last.
 */
static void en7581_qdma_tx_irq_ack(struct en7581_qdma *q, unsigned int id,
				   int done)
{
	int i, chunks = done >> 7;

	for (i = 0; i < chunks; i++)
		en7581_qdma_rmw(q, REG_IRQ_CLEAR_LEN(id), IRQ_CLEAR_LEN_MASK,
				0x80);
	en7581_qdma_rmw(q, REG_IRQ_CLEAR_LEN(id), IRQ_CLEAR_LEN_MASK,
			done & 0x7f);
}

/*
 * Drain the hardware TX completion queue and re-arm its software mirror for
 * the next start.  The QDMA is not soft-reset on an ifdown/ifup cycle, so
 * entries left behind by the last running phase would otherwise be consumed
 * by the restarted NAPI and release the wrong descriptor slots.
 */
static void en7581_qdma_tx_irq_reset(struct en7581_qdma *q, unsigned int id)
{
	struct en7581_tx_irq *irq = &q->tx_irq[id];
	u32 status, queued;

	status = en7581_qdma_rr(q, REG_IRQ_STATUS(id));
	queued = FIELD_GET(IRQ_ENTRY_LEN_MASK, status);
	if (queued)
		en7581_qdma_tx_irq_ack(q, id, (int)queued);

	status = en7581_qdma_rr(q, REG_IRQ_STATUS(id));
	if (FIELD_GET(IRQ_ENTRY_LEN_MASK, status))
		dev_warn_once(q->fp->dev,
			      "QDMA0 TX IRQ queue %u did not drain\n", id);

	if (irq->q)
		memset(irq->q, 0xff, irq->size * sizeof(*irq->q));
}

/* -------------------------------------------------------------- NAPI */

int en7581_qdma_rx_napi_poll(struct napi_struct *napi, int budget)
{
	struct en7581_rx_ring *rx = container_of(napi, struct en7581_rx_ring,
						 napi);
	struct en7581_qdma *q = en7581_rx_ring_qdma(rx);
	unsigned int qid, intr_reg, bit;
	int cur, done = 0;

	if (!q) {
		napi_complete(napi);
		return 0;
	}

	qid = en7581_rx_ring_qid(q, rx);

	do {
		cur = en7581_qdma_rx_process(rx, budget - done);
		done += cur;
	} while (cur && done < budget);

	/*
	 * Re-enable this ring's done interrupt in every bank that owns its
	 * pin, mirroring airoha_qdma_rx_napi_poll().
	 */
	if (done < budget && napi_complete(napi)) {
		int i;

		intr_reg = qid < RX_DONE_HIGH_OFFSET ?
			   EN7581_QDMA_INT_REG_IDX1 :
			   EN7581_QDMA_INT_REG_IDX2;
		bit = qid % RX_DONE_HIGH_OFFSET;

		for (i = 0; i < EN7581_NUM_IRQ_BANKS; i++) {
			if (!(BIT(qid) & en7581_rx_irq_bank_pin_mask(i)))
				continue;
			en7581_qdma_irq_enable(q, i, intr_reg, BIT(bit));
		}
	}

	return done;
}

int en7581_qdma_tx_napi_poll(struct napi_struct *napi, int budget)
{
	struct en7581_tx_irq *irq = container_of(napi, struct en7581_tx_irq,
						 napi);
	struct en7581_qdma *q = en7581_tx_irq_qdma(irq);
	unsigned int id;
	int done;

	if (!q) {
		napi_complete(napi);
		return 0;
	}

	id = en7581_tx_irq_id(q, irq);

	done = en7581_qdma_tx_process(irq, budget);

	if (done)
		en7581_qdma_tx_irq_ack(q, id, done);

	if (done < budget && napi_complete(napi))
		en7581_qdma_irq_enable(q, 0, EN7581_QDMA_INT_REG_IDX0,
				       TX_DONE_INT_MASK(id));

	return done;
}

/* --------------------------------------------------------- irq handler */

/*
 * Four QDMA0 bank handlers.  Every bank reports the same five interrupt
 * status words; the handler keeps only the bits enabled in that bank's
 * mask, acknowledges them, disables the RX/TX completion sources and
 * schedules the NAPI instance that owns them.  The corresponding NAPI poll
 * re-enables the source when it completes.
 */
static irqreturn_t en7581_qdma_irq_handler(int irq, void *dev_id)
{
	struct en7581_qdma_irq *bank = dev_id;
	struct en7581_qdma *q = bank->qdma;
	struct en7581_qdma_priv *priv = bank->priv;
	u32 intr[EN7581_QDMA_INT_REG_MAX];
	u32 rx_intr_mask = 0, rx_intr;
	int i;

	for (i = 0; i < EN7581_QDMA_INT_REG_MAX; i++) {
		intr[i] = en7581_qdma_rr(q, REG_INT_STATUS(i));
		intr[i] &= READ_ONCE(q->irqmask[bank->bank][i]);
		en7581_qdma_wr(q, REG_INT_STATUS(i), intr[i]);
	}

	if (!READ_ONCE(priv->started))
		return IRQ_NONE;

	rx_intr = intr[EN7581_QDMA_INT_REG_IDX1] & RX_DONE_LOW_INT_MASK;
	if (rx_intr) {
		en7581_qdma_irq_disable(q, bank->bank,
					EN7581_QDMA_INT_REG_IDX1, rx_intr);
		rx_intr_mask |= rx_intr;
	}

	rx_intr = intr[EN7581_QDMA_INT_REG_IDX2] & RX_DONE_HIGH_INT_MASK;
	if (rx_intr) {
		en7581_qdma_irq_disable(q, bank->bank,
					EN7581_QDMA_INT_REG_IDX2, rx_intr);
		rx_intr_mask |= rx_intr << RX_DONE_HIGH_OFFSET;
	}

	for (i = 0; rx_intr_mask && i < EN7581_NUM_RX_RING; i++) {
		if (!q->rx[i].ndesc)
			continue;
		if (rx_intr_mask & BIT(i))
			napi_schedule(&q->rx[i].napi);
	}

	if (intr[EN7581_QDMA_INT_REG_IDX0] & INT_TX_MASK) {
		for (i = 0; i < EN7581_NUM_TX_IRQ; i++) {
			if (!(intr[EN7581_QDMA_INT_REG_IDX0] &
			      TX_DONE_INT_MASK(i)))
				continue;

			en7581_qdma_irq_disable(q, bank->bank,
						EN7581_QDMA_INT_REG_IDX0,
						TX_DONE_INT_MASK(i));
			napi_schedule(&q->tx_irq[i].napi);
		}
	}

	return IRQ_HANDLED;
}

static int en7581_qdma_init_irq_banks(struct en7581_fp *fp,
				      struct en7581_qdma *q)
{
	struct en7581_qdma_priv *priv = en7581_qdma_priv(q);
	unsigned int i;

	/*
	 * The block may still report reset-time condition bits.  Clear them
	 * before any handler can be invoked so a shared/level IRQ line does
	 * not storm while the masks are still zero.
	 */
	for (i = 0; i < EN7581_QDMA_INT_REG_MAX; i++)
		en7581_qdma_wr(q, REG_INT_STATUS(i), 0xffffffff);

	for (i = 0; i < EN7581_NUM_IRQ_BANKS; i++) {
		struct en7581_qdma_irq *bank = &priv->banks[i];
		unsigned int irq_index = 4 * priv->id + i;
		const char *name;
		int err;

		spin_lock_init(&bank->lock);
		bank->qdma = q;
		bank->priv = priv;
		bank->bank = i;

		bank->irq = platform_get_irq(fp->pdev, irq_index);
		if (bank->irq < 0)
			return bank->irq;

		name = devm_kasprintf(fp->dev, GFP_KERNEL, EN7581_FP_NAME ".%u",
				      irq_index);
		if (!name)
			return -ENOMEM;

		err = devm_request_irq(fp->dev, bank->irq,
				       en7581_qdma_irq_handler, IRQF_SHARED,
				       name, bank);
		if (err) {
			dev_err(fp->dev, "QDMA%u IRQ %u (%d) request failed: %d\n",
				priv->id, irq_index, bank->irq, err);
			return err;
		}
	}

	return 0;
}

/* ------------------------------------------------------- QOS/LMGR init */

static void en7581_qdma_init_qos(struct en7581_qdma *q)
{
	en7581_qdma_rmw(q, REG_TXWRR_MODE_CFG, TWRR_WEIGHT_SCALE_MASK, 0);
	en7581_qdma_rmw(q, REG_TXWRR_MODE_CFG, 0, TWRR_WEIGHT_BASE_MASK);

	en7581_qdma_rmw(q, REG_PSE_BUF_USAGE_CFG, PSE_BUF_ESTIMATE_EN_MASK, 0);

	en7581_qdma_rmw(q, REG_EGRESS_RATE_METER_CFG, 0,
			EGRESS_RATE_METER_EN_MASK |
			EGRESS_RATE_METER_EQ_RATE_EN_MASK);
	/* 2047us x 31 = 63.457ms */
	en7581_qdma_rmw(q, REG_EGRESS_RATE_METER_CFG,
			EGRESS_RATE_METER_WINDOW_SZ_MASK,
			FIELD_PREP(EGRESS_RATE_METER_WINDOW_SZ_MASK, 0x1f));
	en7581_qdma_rmw(q, REG_EGRESS_RATE_METER_CFG,
			EGRESS_RATE_METER_TIMESLICE_MASK,
			FIELD_PREP(EGRESS_RATE_METER_TIMESLICE_MASK, 0x7ff));

	/* ratelimit init */
	en7581_qdma_rmw(q, REG_GLB_TRTCM_CFG, 0, GLB_TRTCM_EN_MASK);
	/* fast-tick 25us */
	en7581_qdma_rmw(q, REG_GLB_TRTCM_CFG, GLB_FAST_TICK_MASK,
			FIELD_PREP(GLB_FAST_TICK_MASK, 25));
	en7581_qdma_rmw(q, REG_GLB_TRTCM_CFG, GLB_SLOW_TICK_RATIO_MASK,
			FIELD_PREP(GLB_SLOW_TICK_RATIO_MASK, 40));

	en7581_qdma_rmw(q, REG_EGRESS_TRTCM_CFG, 0, EGRESS_TRTCM_EN_MASK);
	en7581_qdma_rmw(q, REG_EGRESS_TRTCM_CFG, EGRESS_FAST_TICK_MASK,
			FIELD_PREP(EGRESS_FAST_TICK_MASK, 25));
	en7581_qdma_rmw(q, REG_EGRESS_TRTCM_CFG, EGRESS_SLOW_TICK_RATIO_MASK,
			FIELD_PREP(EGRESS_SLOW_TICK_RATIO_MASK, 40));

	en7581_qdma_rmw(q, REG_INGRESS_TRTCM_CFG, 0, INGRESS_TRTCM_EN_MASK);
	en7581_qdma_rmw(q, REG_INGRESS_TRTCM_CFG, INGRESS_TRTCM_MODE_MASK, 0);
	en7581_qdma_rmw(q, REG_INGRESS_TRTCM_CFG, INGRESS_FAST_TICK_MASK,
			FIELD_PREP(INGRESS_FAST_TICK_MASK, 125));
	en7581_qdma_rmw(q, REG_INGRESS_TRTCM_CFG, INGRESS_SLOW_TICK_RATIO_MASK,
			FIELD_PREP(INGRESS_SLOW_TICK_RATIO_MASK, 8));

	en7581_qdma_rmw(q, REG_SLA_TRTCM_CFG, 0, SLA_TRTCM_EN_MASK);
	en7581_qdma_rmw(q, REG_SLA_TRTCM_CFG, SLA_FAST_TICK_MASK,
			FIELD_PREP(SLA_FAST_TICK_MASK, 25));
	en7581_qdma_rmw(q, REG_SLA_TRTCM_CFG, SLA_SLOW_TICK_RATIO_MASK,
			FIELD_PREP(SLA_SLOW_TICK_RATIO_MASK, 40));
}

static void en7581_qdma_init_qos_stats(struct en7581_qdma *q)
{
	int i;

	for (i = 0; i < EN7581_NUM_QOS_CHANNELS; i++) {
		/* Tx-cpu transferred count */
		en7581_qdma_wr(q, REG_CNTR_VAL(i << 1), 0);
		en7581_qdma_wr(q, REG_CNTR_CFG(i << 1),
			       CNTR_EN_MASK | CNTR_ALL_QUEUE_EN_MASK |
			       CNTR_ALL_DSCP_RING_EN_MASK |
			       FIELD_PREP(CNTR_CHAN_MASK, i));
		/* Tx-fwd transferred count */
		en7581_qdma_wr(q, REG_CNTR_VAL((i << 1) + 1), 0);
		en7581_qdma_wr(q, REG_CNTR_CFG((i << 1) + 1),
			       CNTR_EN_MASK | CNTR_ALL_QUEUE_EN_MASK |
			       CNTR_ALL_DSCP_RING_EN_MASK |
			       FIELD_PREP(CNTR_SRC_MASK, 1) |
			       FIELD_PREP(CNTR_CHAN_MASK, i));
	}
}

/*
 * airoha_qdma_hw_init(): clear pending interrupts, program the TX ring to
 * IRQ-binding map, the QDMA global configuration, QOS/TRTCM, disable the
 * per-ring RX delay interrupt and set the TX congestion drop bits.
 *
 * Upstream also arms the RX/TX interrupt masks here.  This backend leaves
 * them masked until qdma_start() because probe and data-path enablement are
 * separated; the mask values written at start are the same.
 */
static int en7581_qdma_hw_init(struct en7581_qdma *q)
{
	unsigned int i, idx;

	for (i = 0; i < EN7581_NUM_IRQ_BANKS; i++) {
		/* clear pending irqs */
		en7581_qdma_wr(q, REG_INT_STATUS(i), 0xffffffff);
		for (idx = 0; idx < EN7581_QDMA_INT_REG_MAX; idx++)
			en7581_qdma_irq_disable(q, i, idx, 0xffffffff);
	}

	/* setup irq binding */
	for (i = 0; i < EN7581_ACTIVE_TX_RINGS; i++) {
		if (!q->tx[i].ndesc)
			continue;

		if (TX_RING_IRQ_BLOCKING_MAP_MASK & BIT(i))
			en7581_qdma_rmw(q, REG_TX_RING_BLOCKING(i), 0,
					TX_RING_IRQ_BLOCKING_CFG_MASK);
		else
			en7581_qdma_rmw(q, REG_TX_RING_BLOCKING(i),
					TX_RING_IRQ_BLOCKING_CFG_MASK, 0);
	}

	en7581_qdma_wr(q, REG_QDMA_GLOBAL_CFG,
		       FIELD_PREP(GLOBAL_CFG_DMA_PREFERENCE_MASK, 3) |
		       GLOBAL_CFG_CPU_TXR_RR_MASK |
		       GLOBAL_CFG_PAYLOAD_BYTE_SWAP_MASK |
		       GLOBAL_CFG_MULTICAST_MODIFY_FP_MASK |
		       GLOBAL_CFG_MULTICAST_EN_MASK |
		       GLOBAL_CFG_IRQ0_EN_MASK | GLOBAL_CFG_IRQ1_EN_MASK |
		       GLOBAL_CFG_TX_WB_DONE_MASK |
		       FIELD_PREP(GLOBAL_CFG_MAX_ISSUE_NUM_MASK, 2));

	en7581_qdma_init_qos(q);

	/* disable qdma rx delay interrupt */
	for (i = 0; i < EN7581_NUM_RX_RING; i++) {
		if (!q->rx[i].ndesc)
			continue;
		en7581_qdma_rmw(q, REG_RX_DELAY_INT_IDX(i), RX_DELAY_INT_MASK,
				0);
	}

	en7581_qdma_rmw(q, REG_TXQ_CNGST_CFG, 0,
			TXQ_CNGST_DROP_EN | TXQ_CNGST_DEI_DROP_EN);
	en7581_qdma_init_qos_stats(q);

	return 0;
}

/* ---------------------------------------------------- engine lifecycle */

int en7581_qdma_init(struct en7581_fp *fp)
{
	struct en7581_qdma *q;
	struct en7581_qdma_priv *priv;
	struct net_device *napi_dev;
	unsigned int i;
	int err;

	if (!fp || !fp->qdma_base[EN7581_QDMA0])
		return -ENODEV;

	q = &fp->qdma[EN7581_QDMA0];
	if (q->fp)
		return -EBUSY;

	q->fp = fp;
	q->base = fp->qdma_base[EN7581_QDMA0];

	priv = en7581_qdma_priv(q);
	if (!priv)
		return -ENODEV;

	memset(priv, 0, sizeof(*priv));
	priv->qdma = q;
	priv->id = EN7581_QDMA0;
	priv->initialized = true;

	napi_dev = alloc_netdev_dummy(0);
	if (!napi_dev) {
		err = -ENOMEM;
		goto err_cleanup;
	}
	/* Enable threaded NAPI by default, like upstream. */
	napi_dev->threaded = true;
	strscpy(napi_dev->name, EN7581_QDMA_NAPI_NAME,
		sizeof(napi_dev->name));
	en7581_qdma_set_napi_dev(fp, napi_dev);

	err = en7581_qdma_init_irq_banks(fp, q);
	if (err)
		goto err_cleanup;

	for (i = 0; i < EN7581_NUM_RX_RING; i++) {
		err = en7581_ring_init_rx(q, i, napi_dev);
		if (err) {
			dev_err(fp->dev, "RX ring %u init failed: %d\n", i,
				err);
			goto err_cleanup;
		}
	}

	for (i = 0; i < EN7581_ACTIVE_TX_RINGS; i++) {
		err = en7581_ring_init_tx(q, i);
		if (err) {
			dev_err(fp->dev, "TX ring %u init failed: %d\n", i,
				err);
			goto err_cleanup;
		}
	}

	for (i = 0; i < EN7581_NUM_TX_IRQ; i++) {
		err = en7581_ring_init_tx_irq(q, i, napi_dev);
		if (err) {
			dev_err(fp->dev, "TX IRQ queue %u init failed: %d\n",
				i, err);
			goto err_cleanup;
		}
	}

	err = en7581_ring_init_hfwd(q);
	if (err) {
		dev_err(fp->dev, "QDMA0 LMGR init failed: %d\n", err);
		goto err_cleanup;
	}

	err = en7581_qdma_hw_init(q);
	if (err)
		goto err_cleanup;

	dev_dbg(fp->dev,
		"QDMA0 ready: %u RX rings, %u TX rings, TX-IRQ queues %u/%u\n",
		EN7581_NUM_RX_RING, EN7581_ACTIVE_TX_RINGS,
		EN7581_IRQ_QUEUE_LEN(0), EN7581_IRQ_QUEUE_LEN(1));

	return 0;

err_cleanup:
	en7581_qdma_cleanup(fp);
	return err;
}

void en7581_qdma_cleanup(struct en7581_fp *fp)
{
	struct en7581_qdma *q;
	struct en7581_qdma_priv *priv;
	struct net_device *napi_dev;
	unsigned int i;

	if (!fp)
		return;

	q = &fp->qdma[EN7581_QDMA0];
	priv = en7581_qdma_priv(q);
	if (!priv || !priv->initialized)
		return;

	en7581_qdma_stop(fp);

	for (i = 0; i < EN7581_NUM_RX_RING; i++) {
		if (!q->rx[i].napi_added)
			continue;
		netif_napi_del(&q->rx[i].napi);
		q->rx[i].napi_added = false;
	}

	for (i = 0; i < EN7581_NUM_TX_IRQ; i++) {
		if (!q->tx_irq[i].napi_added)
			continue;
		netif_napi_del(&q->tx_irq[i].napi);
		q->tx_irq[i].napi_added = false;
	}

	/* qdma_stop() drained these when it ran; repeat for init-error paths. */
	for (i = 0; i < EN7581_NUM_RX_RING; i++)
		en7581_qdma_rx_drain(q, i);
	for (i = 0; i < EN7581_ACTIVE_TX_RINGS; i++)
		en7581_qdma_tx_drain(q, i);

	napi_dev = en7581_qdma_napi_dev(fp);
	if (napi_dev) {
		free_netdev(napi_dev);
		en7581_qdma_set_napi_dev(fp, NULL);
	}

	memset(q->rx, 0, sizeof(q->rx));
	memset(q->tx, 0, sizeof(q->tx));
	memset(q->tx_irq, 0, sizeof(q->tx_irq));
	memset(q->irqmask, 0, sizeof(q->irqmask));

	priv->initialized = false;
	priv->started = false;
	priv->qdma = NULL;
	q->base = NULL;
	q->fp = NULL;
}

/*
 * Master-open entry point.  Order: ring fill first, then NAPI enable, then
 * the interrupt masks and finally DMA, so no completion can be scheduled
 * before the rings are posted and the NAPI instances are live.  The ring
 * fill must happen after skb_bin_request() (foundation master open calls it
 * first).
 */
int en7581_qdma_start(struct en7581_fp *fp)
{
	struct en7581_qdma *q;
	struct en7581_qdma_priv *priv;
	unsigned int i;

	if (!fp)
		return -ENODEV;

	q = &fp->qdma[EN7581_QDMA0];
	priv = en7581_qdma_priv(q);
	if (!priv || !priv->initialized)
		return -ENODEV;
	if (priv->started)
		return 0;

	/*
	 * Fill the rings before the NAPI instances become live; upstream
	 * fills them during probe, before airoha_qdma_start_napi().  The
	 * buffer class was requested by the foundation master open before
	 * this call.
	 */
	for (i = 0; i < EN7581_NUM_RX_RING; i++) {
		if (!q->rx[i].ndesc)
			continue;
		en7581_qdma_rx_refill(q, i);
	}

	for (i = 0; i < EN7581_NUM_TX_IRQ; i++)
		napi_enable(&q->tx_irq[i].napi);
	for (i = 0; i < EN7581_NUM_RX_RING; i++) {
		if (!q->rx[i].ndesc)
			continue;
		napi_enable(&q->rx[i].napi);
	}

	priv->started = true;

	for (i = 0; i < EN7581_NUM_IRQ_BANKS; i++)
		en7581_qdma_wr(q, REG_INT_STATUS(i), 0xffffffff);

	/* setup rx irqs (upstream airoha_qdma_hw_init) */
	for (i = 0; i < EN7581_NUM_IRQ_BANKS; i++) {
		u32 pins = en7581_rx_irq_bank_pin_mask(i);

		en7581_qdma_irq_enable(q, i, EN7581_QDMA_INT_REG_IDX0,
				       INT_RX0_MASK(pins));
		en7581_qdma_irq_enable(q, i, EN7581_QDMA_INT_REG_IDX1,
				       INT_RX1_MASK(pins));
		en7581_qdma_irq_enable(q, i, EN7581_QDMA_INT_REG_IDX2,
				       INT_RX2_MASK(pins));
		en7581_qdma_irq_enable(q, i, EN7581_QDMA_INT_REG_IDX3,
				       INT_RX3_MASK(pins));
	}

	/* setup tx irqs */
	en7581_qdma_irq_enable(q, 0, EN7581_QDMA_INT_REG_IDX0,
			       TX_COHERENT_LOW_INT_MASK | INT_TX_MASK);
	en7581_qdma_irq_enable(q, 0, EN7581_QDMA_INT_REG_IDX4,
			       TX_COHERENT_HIGH_INT_MASK);

	en7581_qdma_rmw(q, REG_QDMA_GLOBAL_CFG, 0,
			GLOBAL_CFG_TX_DMA_EN_MASK |
			GLOBAL_CFG_RX_DMA_EN_MASK);

	/* One ring-0 slot is always posted first; report the usable size. */
	dev_info(fp->dev,
		 "QDMA0 started: %u RX rings, %u TX rings, RX slot capacity %u B\n",
		 EN7581_NUM_RX_RING, EN7581_ACTIVE_TX_RINGS,
		 q->rx[0].bufs[0].base ? q->rx[0].bufs[0].map_len : 0);
	return 0;
}

/*
 * Master-stop entry point.  Mask the sources, stop NAPI, stop both DMA
 * engines and wait for idle, then release every in-flight buffer.  This is
 * the upstream remove order (stop_napi -> tx_cleanup -> rx cleanup) adapted
 * to an ifdown/ifup cycle: descriptors and ring bases stay programmed, so
 * the next start only has to refill and re-enable.
 */
void en7581_qdma_stop(struct en7581_fp *fp)
{
	struct en7581_qdma *q;
	struct en7581_qdma_priv *priv;
	unsigned int i, idx;
	u32 status;
	int ret;

	if (!fp)
		return;

	q = &fp->qdma[EN7581_QDMA0];
	priv = en7581_qdma_priv(q);
	if (!priv || !priv->started)
		return;

	/* Mask every source before tearing anything down. */
	for (i = 0; i < EN7581_NUM_IRQ_BANKS; i++) {
		for (idx = 0; idx < EN7581_QDMA_INT_REG_MAX; idx++)
			en7581_qdma_irq_disable(q, i, idx, 0xffffffff);
	}
	for (i = 0; i < EN7581_NUM_IRQ_BANKS; i++)
		en7581_qdma_wr(q, REG_INT_STATUS(i), 0xffffffff);

	priv->started = false;

	for (i = 0; i < EN7581_NUM_TX_IRQ; i++)
		napi_disable(&q->tx_irq[i].napi);
	for (i = 0; i < EN7581_NUM_RX_RING; i++) {
		if (!q->rx[i].ndesc)
			continue;
		napi_disable(&q->rx[i].napi);
	}

	en7581_qdma_rmw(q, REG_QDMA_GLOBAL_CFG,
			GLOBAL_CFG_TX_DMA_EN_MASK |
			GLOBAL_CFG_RX_DMA_EN_MASK, 0);
	ret = read_poll_timeout(en7581_qdma_rr, status,
				!(status & GLOBAL_CFG_RX_DMA_BUSY_MASK),
				USEC_PER_MSEC, 50 * USEC_PER_MSEC, true, q,
				REG_QDMA_GLOBAL_CFG);
	if (ret)
		dev_warn(fp->dev, "QDMA0 RX DMA busy timeout\n");
	ret = read_poll_timeout(en7581_qdma_rr, status,
				!(status & GLOBAL_CFG_TX_DMA_BUSY_MASK),
				USEC_PER_MSEC, 50 * USEC_PER_MSEC, true, q,
				REG_QDMA_GLOBAL_CFG);
	if (ret)
		dev_warn(fp->dev, "QDMA0 TX DMA busy timeout\n");

	for (i = 0; i < EN7581_NUM_TX_IRQ; i++)
		en7581_qdma_tx_irq_reset(q, i);

	for (i = 0; i < EN7581_NUM_RX_RING; i++)
		en7581_qdma_rx_drain(q, i);
	for (i = 0; i < EN7581_ACTIVE_TX_RINGS; i++)
		en7581_qdma_tx_drain(q, i);

	dev_dbg(fp->dev, "QDMA0 stopped\n");
}

/* ----------------------------------------------------------- WP3 movers */

/*
 * en7581_qdma_rx_process()/en7581_qdma_tx_process() are the strong WP3
 * definitions in en7581_txrx.c.  The WP2-only weak fallbacks were removed
 * in the canonical assembly (NOTES_EN7581_WP2.md 8.1 cleanup).
 */
