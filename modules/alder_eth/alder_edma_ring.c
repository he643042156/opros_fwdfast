// SPDX-License-Identifier: GPL-2.0
/*
 * alder_edma_ring.c - WP6: EDMA ring/descriptor allocation, session
 * lifecycle, IRQ/NAPI framework, edma_hw leading-region reconstruction and
 * the low-level MDIO section helpers owned by the EDMA cluster.
 *
 * Vendor source of truth: alder_eth.ko 7.26beta7 arm64, Linux 5.6.3.
 * The 37 functions assigned to WP6 by INVENTORY.md are implemented here
 * under their recovered names (see NOTES_WP6.md for the address table).
 *
 * 6.18 adaptations (INTEGRATION_NOTES_P0_FIX.md rules 5/6):
 *   - no skb_bin recycle handshake: buffers are kmalloc'd through
 *     skb_bin_alloc_buffer() and released with skb_bin_free_buffer();
 *   - no arm_noncoherent_io / __inval_dcache_area / manual virt_to_phys:
 *     every buffer handed to the EDMA is mapped with dma_map_single() and
 *     unmapped with dma_unmap_single(); WP7 must use
 *     dma_sync_single_for_cpu()/dma_sync_single_for_device() around the
 *     packet payload;
 *   - struct napi_struct is 0x1f0 bytes in 6.18, so the vendor's four
 *     0x188-byte NAPI slots at edma_hw+0x000..0x620 cannot hold it.  The
 *     vendor field map is preserved, but NAPI lives in a module-private
 *     array (alder_edma_napi_ctx()) instead;
 *   - the vendor per-CPU fp_state tail at +0x2ab0/+0x2c38 is packet_hook
 *     private state not present in the 6.18 reconstruction; only the
 *     documented xmit_switched[]/count commit drain is performed.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/cpumask.h>
#include <linux/delay.h>
#include <linux/hrtimer.h>
#include <linux/atomic.h>
#include <linux/dma-mapping.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/clk.h>
#include <linux/gpio/consumer.h>
#include <linux/netdevice.h>
#include <linux/rtnetlink.h>
#include <linux/smp.h>
#include <asm/barrier.h>

#include "alder_eth.h"
#include "alder_edma.h"
#include "alder_ppe.h"
#include "alder_uniphy.h"
#include "fwdfast.h"
#include "switch.h"

/* ------------------------------------------------------------------ */
/* WP4/WP5 entry points consumed by this file (owned by other WPs).    */
/* Prototypes are also appended to alder_edma.h.                       */
/* ------------------------------------------------------------------ */
int adpt_hppe_ucast_priority_class_set(u32 cls, u32 prio, u32 val);
int adpt_hppe_ucast_hash_map_set(u32 map, u32 idx, u8 val);
void ppe_release_sfp(struct switch_mac *mac);

/* ------------------------------------------------------- MDIO section state
 *
 * Vendor .bss objects DAT_0013dcc8/0013dcd0 (reset GPIOs), DAT_0013dcd8
 * (section hrtimer), DAT_0013dd18 (current 3 x u16 command), DAT_0013dd20
 * (retry counter).  The survey assigns the nine low-level helpers that use
 * them to WP6; WP2's mdio_init()/mdio_section_*() must consume these
 * extern objects instead of defining their own copies.
 */
struct hrtimer alder_mdio_section_timer;
struct alder_mdio_section_cmd *alder_mdio_section_cur;
u32 alder_mdio_section_retry;
struct gpio_desc *alder_mdio_phy_reset_gpiod;
struct gpio_desc *alder_mdio_switch_reset_gpiod;

/* ------------------------------------------------------------ definitions */

/* Forward declarations (definitions further below). */
static irqreturn_t edma_handle_irq(int irq, void *dev_id);
static irqreturn_t edma_handle_misc_irq(int irq, void *dev_id);
int edma_napi(struct napi_struct *napi, int budget);

/* Vendor ring-state record stride (buffer-table geometry is in the header). */
#define ALDER_EDMA_RING_REC_SIZE	0x40

/* EDMA register block offsets (relative to alder_edma_base). */
#define EDMA_REG_CTRL			0x004
#define EDMA_REG_ERR_MASK		0x060
#define EDMA_REG_ERR_STATUS		0x05c
#define EDMA_REG_IPQ5332_MISC		0x06c

#define EDMA_TXDESC_PRODUCER		0x1004
#define EDMA_TXDESC_CONSUMER		0x1008
#define EDMA_TXDESC_ENTRIES		0x100c
#define EDMA_TXDESC_IRQ_EN		0x1010
#define EDMA_TXDESC_SHADOW		0x1014
#define EDMA_TXDESC_BASE		0x1000	/* (ring + 1) * 0x1000 */

#define EDMA_TXCMPL_BASE		0x79000	/* (ring + 0x79) * 0x1000 */
#define EDMA_TXCMPL_ENTRIES		0x7900c
#define EDMA_TXCMPL_MODERATE		0x79010
#define EDMA_TXCMPL_PRODUCER		0x79014
#define EDMA_TXCMPL_COALESCE		0x99008
#define EDMA_TXCMPL_CTRL		0x9900c

#define EDMA_RXFILL_BASE		0x29000	/* (ring + 0x29) * 0x1000 */
#define EDMA_RXFILL_PRODUCER		0x29004
#define EDMA_RXFILL_CONSUMER		0x29008
#define EDMA_RXFILL_ENTRIES		0x2900c
#define EDMA_RXFILL_BURST		0x29018
#define EDMA_RXFILL_IRQ_EN		0x2901c
#define EDMA_RXFILL_MASK		0x31004
#define EDMA_RXFILL_MASK_ACK		0x31008

#define EDMA_RXDESC_BASE		0x39000	/* (ring + 0x39) * 0x1000 */
#define EDMA_RXDESC_IRQ_EN		0x39018
#define EDMA_RXDESC_ENTRIES		0x3900c
#define EDMA_RXDESC_MODERATE		0x39014
#define EDMA_RXDESC_SHADOW		0x39028
#define EDMA_RXDESC_PRODUCER		0x39004
#define EDMA_RXDESC_CONSUMER		0x39008
#define EDMA_RXDESC_COALESCE		0x59008
#define EDMA_RXDESC_CTRL		0x5900c
#define EDMA_RXDESC_MASK		0x59004
#define EDMA_RXDESC_MASK_ACK		0x59008

#define EDMA_TXCMPL_MASK		0x99004
#define EDMA_TXCMPL_MASK_ACK		0x99008

/* Descriptor templates (vendor formats). */
struct edma_txdesc_desc {
	u32	addr;		/* +0x00 lower 32 bits of the buffer DMA addr */
	u32	pad_04;
	u32	buf_index;	/* +0x08 */
	u32	pad_0c;
	u32	len_flags;	/* +0x10 length << 16 | 0x2000_0000 */
	u32	frame_len;	/* +0x14 */
	u32	pad_18[2];
};
static_assert(sizeof(struct edma_txdesc_desc) == 0x20);

struct edma_rxfill_desc {
	u32	addr;		/* +0x00 lower 32 bits of payload DMA addr */
	u32	len;		/* +0x04 buffer length << 16 */
	u32	index;		/* +0x08 */
	u32	pad_0c;
};
static_assert(sizeof(struct edma_rxfill_desc) == 0x10);

/*
 * txcmpl completion descriptor: the hardware writes the 0x10-byte record;
 * only +0x00 (buffer index into the txdesc buffer table) is consumed by
 * edma_clean_tx().
 */
struct edma_txcmpl_desc {
	u32	buf_index;	/* +0x00 */
	u32	status[3];	/* +0x04 hardware status */
};
static_assert(sizeof(struct edma_txcmpl_desc) == 0x10);

/* ------------------------------------------------------------- globals */

/* Strong definition; replaces the WP1 weak stub. */
struct alder_edma_hw edma_hw;

/* 6.18 NAPI contexts (vendor: four 0x188-byte slots at edma_hw+0x000). */
static struct napi_struct alder_edma_napi_store[ALDER_EDMA_NAPI_CTX_COUNT];

/* nss-edma-clk rate in MHz (vendor DAT_0013dcc0), used for coalescing. */
static u32 alder_edma_clk_mhz;

/* Ring register accessors. */
static inline u32 edma_readl(u32 off)
{
	return readl((u8 __iomem *)alder_edma_base + off);
}

static inline void edma_writel(u32 off, u32 val)
{
	writel(val, (u8 __iomem *)alder_edma_base + off);
}

#define EDMA_TXDESC_REC(hw, i) \
	((struct alder_edma_txdesc_ring *)((u8 *)(hw)->txdesc_ring_mem + \
					   (i) * ALDER_EDMA_RING_REC_SIZE))
#define EDMA_TXCMPL_REC(hw, i) \
	((struct alder_edma_txcmpl_ring *)((u8 *)(hw)->txcmpl_ring_mem + \
					   (i) * ALDER_EDMA_RING_REC_SIZE))
#define EDMA_RXFILL_REC(hw, i) \
	((struct alder_edma_rxfill_ring *)((u8 *)(hw)->rxfill_ring_mem + \
					   (i) * ALDER_EDMA_RING_REC_SIZE))
#define EDMA_RXDESC_REC(hw, i) \
	((struct alder_edma_rxdesc_ring *)((u8 *)(hw)->rxdesc_ring_mem + \
					   (i) * ALDER_EDMA_RING_REC_SIZE))

/* --------------------------------------------------------- small helpers */

/*
 * edma_kzalloc_ring_state - vendor FUN_00102698: __kmalloc(size,
 * GFP_KERNEL | __GFP_ZERO) = kzalloc().
 */
static void *edma_kzalloc_ring_state(size_t size)
{
	return kzalloc(size, GFP_KERNEL);
}

/*
 * edma_free_rx_buffer - vendor FUN_001026a0.
 *
 * The vendor pushes the buffer on the per-CPU skb_bin recycle list and only
 * frees it when that list is full.  P0 rule 5 forbids porting that
 * handshake: return the buffer to the kmalloc heap directly.
 */
static void edma_free_rx_buffer(void *buf)
{
	skb_bin_free_buffer(buf);
}

/*
 * edma_free_tx_buffer - release one entry of the txdesc buffer table.
 * The table stores the tagged fp_buf value: low 48 bits address, high 16
 * bits frame length (see <linux/ros_fastpath.h>).  Untag before freeing.
 */
static void edma_free_tx_buffer(struct alder_edma_hw *hw, u32 ring_index,
				u32 slot)
{
	void **tbl = alder_edma_txdesc_buf_slot(hw, ring_index, slot);
	unsigned long tagged = (unsigned long)*tbl;
	void *buf;

	if (!tagged)
		return;
	*tbl = NULL;
	buf = (void *)(unsigned long)((tagged & FP_BUF_ADDR_MASK) |
				      FP_BUF_ADDR_EXT);
	skb_bin_free_buffer(buf);
}

/*
 * edma_release_rx_slot - unmap and free one rxdesc/rxfill buffer slot.
 *
 * The rxfill descriptor owned the DMA mapping; its length field (bits
 * 31:16) is the exact dma_map_single() length, so the unmap uses it.
 */
static void edma_release_rx_slot(struct alder_edma_hw *hw,
				 struct alder_edma_rxdesc_ring *rec, u32 slot)
{
	void **tbl;
	void *buf;
	struct edma_rxfill_desc *d;
	u32 len;

	tbl = alder_edma_rxdesc_buf_slot(hw,
			rec->index - hw->rxdesc.start, slot);
	buf = *tbl;
	if (!buf)
		return;
	*tbl = NULL;

	if (rec->rxfill && rec->rxfill->desc &&
	    slot < *alder_edma_rxfill_entries(rec->rxfill)) {
		d = (struct edma_rxfill_desc *)((u8 *)rec->rxfill->desc +
						slot * sizeof(*d));
		len = d->len >> 16;
		if (len && d->addr)
			dma_unmap_single(&hw->pdev->dev, d->addr, len,
					 DMA_FROM_DEVICE);
		memset(d, 0, sizeof(*d));
	}
	skb_bin_free_buffer(buf);
}

/* ------------------------------------------------ ring cleanup helpers
 *
 * These are the vendor FUN_00102708 (txdesc), FUN_001029e8 (txcmpl),
 * FUN_001027f0 (rxfill) and FUN_001028c8 (rxdesc), rewritten around the
 * 6.18 DMA API and the kmalloc buffer model.
 */

static void edma_cleanup_txdesc_ring(struct alder_edma_hw *hw,
				     struct alder_edma_txdesc_ring *rec)
{
	struct device *dev = &hw->pdev->dev;
	struct edma_txdesc_desc *desc = rec->desc;
	u32 ring = rec->index - hw->txdesc.start;
	u32 producer, consumer, i;

	producer = edma_readl(ring * 0x1000 + EDMA_TXDESC_PRODUCER) & 0xffff;
	consumer = edma_readl(ring * 0x1000 + EDMA_TXDESC_CONSUMER) & 0xffff;

	for (i = consumer; i != producer; i = (i + 1) & (rec->entries - 1)) {
		if (!desc)
			break;
		edma_free_tx_buffer(hw, ring, desc[i].buf_index & 0x7ff);
	}

	/* Anything still resident is a leftover from a failed allocation. */
	for (i = 0; i < rec->entries; i++)
		edma_free_tx_buffer(hw, ring, i);

	if (rec->desc) {
		dma_free_attrs(dev, (size_t)rec->entries << 5, rec->desc,
			       rec->desc_dma, 0);
		rec->desc = NULL;
	}
	if (rec->shadow) {
		dma_free_attrs(dev, (size_t)rec->entries << 5, rec->shadow,
			       rec->shadow_dma, 0);
		rec->shadow = NULL;
	}
}

static void edma_cleanup_txcmpl_ring(struct alder_edma_hw *hw,
				     struct alder_edma_txcmpl_ring *rec)
{
	struct device *dev = &hw->pdev->dev;
	union {
		int (*fn)(struct alder_edma_hw *,
			  struct alder_edma_txcmpl_ring *);
		void *p;
	} clean;

	/* Vendor FUN_001029e8: run edma_clean_tx() before freeing the ring. */
	if (hw->clean_tx && rec->desc) {
		clean.p = hw->clean_tx;
		clean.fn(hw, rec);
	}

	if (rec->desc) {
		dma_free_attrs(dev, (size_t)rec->entries << 4, rec->desc,
			       rec->desc_dma, 0);
		rec->desc = NULL;
	}
}

static void edma_cleanup_rxfill_ring(struct alder_edma_hw *hw,
				     struct alder_edma_rxfill_ring *rec)
{
	struct device *dev = &hw->pdev->dev;
	struct edma_rxfill_desc *desc = rec->desc;
	u32 ring = rec->index - hw->rxfill.start;
	u32 producer, consumer, i;

	if (!desc)
		goto free_ring;

	producer = edma_readl(ring * 0x1000 + EDMA_RXFILL_PRODUCER) & 0xffff;
	consumer = edma_readl(ring * 0x1000 + EDMA_RXFILL_CONSUMER) & 0xffff;

	for (i = producer; i != consumer;
	     i = (i + 1) & (*alder_edma_rxfill_entries(rec) - 1)) {
		void **tbl;
		void *buf;

		tbl = alder_edma_rxdesc_buf_slot(hw, ring, i);
		buf = *tbl;
		if (buf) {
			*tbl = NULL;
			edma_free_rx_buffer(buf);
		}
	}

free_ring:
	if (rec->desc) {
		dma_free_attrs(dev,
			       (size_t)*alder_edma_rxfill_entries(rec) << 4,
			       rec->desc, rec->desc_dma, 0);
		rec->desc = NULL;
	}
}

static void edma_cleanup_rxdesc_ring(struct alder_edma_hw *hw,
				     struct alder_edma_rxdesc_ring *rec)
{
	struct device *dev = &hw->pdev->dev;
	u32 ring = rec->index - hw->rxdesc.start;
	u32 producer, consumer, i;

	producer = edma_readl(ring * 0x1000 + EDMA_RXDESC_PRODUCER) & 0xffff;
	consumer = edma_readl(ring * 0x1000 + EDMA_RXDESC_CONSUMER) & 0xffff;

	for (i = consumer; i != producer; i = (i + 1) & (rec->entries - 1))
		edma_release_rx_slot(hw, rec, i);

	/* Leftovers from a partial initialisation. */
	for (i = 0; i < rec->entries; i++)
		edma_release_rx_slot(hw, rec, i);

	if (rec->desc) {
		dma_free_attrs(dev, (size_t)rec->entries << 5, rec->desc,
			       rec->desc_dma, 0);
		rec->desc = NULL;
	}
	if (rec->shadow) {
		dma_free_attrs(dev, (size_t)rec->entries << 5, rec->shadow,
			       rec->shadow_dma, 0);
		rec->shadow = NULL;
	}
}

/* ---------------------------------------------------- IRQ mask helpers */

/*
 * edma_clear_ring_irq_status - vendor FUN_00102508: zero the per-ring
 * status/mask registers of the three completion groups and the misc mask.
 * The vendor iterates the platform ring maxima, not the active windows.
 */
static void edma_clear_ring_irq_status(struct alder_edma_hw *hw)
{
	u32 i;

	for (i = 0; i < ipq->txcmpl_ring_max; i++)
		edma_writel(i * 0x1000 + EDMA_TXCMPL_MASK, 0);
	for (i = 0; i < ipq->rxfill_ring_max; i++)
		edma_writel(i * 0x1000 + EDMA_RXFILL_MASK, 0);
	for (i = 0; i < ipq->rxdesc_ring_max; i++)
		edma_writel(i * 0x1000 + EDMA_RXDESC_MASK, 0);
	edma_writel(EDMA_REG_ERR_MASK, 0);
}

/*
 * edma_mask_all_ring_irqs - vendor FUN_001025b8: clear bit0 of the per-ring
 * IRQ-enable registers for every platform ring id.
 */
static void edma_mask_all_ring_irqs(struct alder_edma_hw *hw)
{
	u32 i;

	for (i = 0; i < ipq->rxdesc_ring_max; i++) {
		u32 off = i * 0x1000 + EDMA_RXDESC_IRQ_EN;

		edma_writel(off, edma_readl(off) & ~1u);
	}
	for (i = 0; i < ipq->rxfill_ring_max; i++) {
		u32 off = i * 0x1000 + EDMA_RXFILL_IRQ_EN;

		edma_writel(off, edma_readl(off) & ~1u);
	}
	for (i = 0; i < ipq->txdesc_ring_max; i++) {
		u32 off = i * 0x1000 + EDMA_TXDESC_IRQ_EN;

		edma_writel(off, edma_readl(off) & ~1u);
	}
}

/* ------------------------------------------------- clock configuration */

struct edma_clock_cfg {
	const char	*name;
	unsigned long	rate;
	u32		board_mask;
};

/*
 * Vendor .rodata table at image 0x115e28, 26 x 24 bytes, sentinel
 * "edma_setup_txdesc_ring_res" at 0x116098.  board_mask is ANDed with
 * g_board_info (0x10000000 IPQ9574, 0x20000000 IPQ5332).
 */
static const struct edma_clock_cfg edma_clock_table[] = {
	{ "nss-csr-clk",		 100000000, 0x30000000 },
	{ "nss-nssnoc-csr-clk",		 100000000, 0x30000000 },
	{ "nss-ts-clk",			  24000000, 0x30000000 },
	{ "nss-nsscc-clk",		 100000000, 0x30000000 },
	{ "nss-nsscfg-clk",		 100000000, 0x30000000 },
	{ "nss-nsscnoc-atb-clk",	 240000000, 0x10000000 },
	{ "nss-nssnoc-atb-clk",		 240000000, 0x20000000 },
	{ "nss-nssnoc-nsscc-clk",	 100000000, 0x30000000 },
	{ "nss-nssnoc-pcnoc-1-clk",	 100000000, 0x30000000 },
	{ "nss-nssnoc-qosgen-ref-clk",	   6000000, 0x30000000 },
	{ "nss-nssnoc-snoc-1-clk",	 342857143, 0x10000000 },
	{ "nss-nssnoc-snoc-clk",	 342857143, 0x10000000 },
	{ "nss-nssnoc-timeout-ref-clk",	   6000000, 0x30000000 },
	{ "nss-nssnoc-xo-dcd-clk",	  24000000, 0x30000000 },
	{ "nss-imem-qsb-clk",		 353000000, 0x10000000 },
	{ "nss-nssnoc-imem-qsb-clk",	 353000000, 0x10000000 },
	{ "nss-imem-ahb-clk",		 100000000, 0x10000000 },
	{ "nss-nssnoc-imem-ahb-clk",	 100000000, 0x10000000 },
	{ "nss-mem-noc-nssnoc-clk",	 533333333, 0x10000000 },
	{ "nss-tbu-clk",		 533333333, 0x10000000 },
	{ "nss-nssnoc-mem-noc-1-clk",	 533333333, 0x10000000 },
	{ "nss-nssnoc-memnoc-clk",	 533333333, 0x10000000 },
	{ "nss-ce-ahb-clk",		 200000000, 0x20000000 },
	{ "nss-ce-axi-clk",		 200000000, 0x20000000 },
	{ "nss-nssnoc-ce-ahb-clk",	 200000000, 0x20000000 },
	{ "nss-nssnoc-ce-axi-clk",	 200000000, 0x20000000 },
};

/*
 * edma_configure_clocks - vendor 0x102a28.
 */
static void edma_configure_clocks(void)
{
	struct clk *clk;
	unsigned long rate;
	unsigned int i;

	if (!alder_edma_node)
		return;

	for (i = 0; i < ARRAY_SIZE(edma_clock_table); i++) {
		if (!(edma_clock_table[i].board_mask & g_board_info))
			continue;
		ssdk_clock_rate_set_and_enable(alder_edma_node,
					       edma_clock_table[i].name,
					       edma_clock_table[i].rate);
	}

	clk = of_clk_get_by_name(alder_edma_node, "nss-edma-clk");
	if (!IS_ERR_OR_NULL(clk)) {
		rate = clk_get_rate(clk);
		clk_put(clk);
		alder_edma_clk_mhz = rate / 1000000;
		pr_info(ALDER_ETH_NAME ": nss-edma-clk %lu Hz (%u MHz)\n",
			rate, alder_edma_clk_mhz);
	} else {
		pr_err(ALDER_ETH_NAME ": failed to get nss-edma-clk\n");
		alder_edma_clk_mhz = 0;
	}
}

/* ------------------------------------------------------- ring allocation */

static void *edma_dma_alloc(struct alder_edma_hw *hw, size_t size,
			    dma_addr_t *dma)
{
	return dma_alloc_attrs(&hw->pdev->dev, size, dma, GFP_KERNEL, 0);
}

/*
 * Allocate and program the four ring groups.  The vendor order is
 * rxfill, rxdesc, txdesc, txcmpl for the state arrays and
 * txdesc, txcmpl, rxfill, rxdesc for the DMA descriptor arrays.
 */
static int edma_alloc_txdesc_rings(struct alder_edma_hw *hw)
{
	struct device *dev = &hw->pdev->dev;
	u32 i, count = hw->txdesc.count;

	for (i = 0; i < count; i++) {
		struct alder_edma_txdesc_ring *rec = EDMA_TXDESC_REC(hw, i);
		u16 entries = hw->tx_ring_entries;

		rec->index = hw->txdesc.start + i;
		rec->entries = entries;
		rec->desc = edma_dma_alloc(hw, (size_t)entries << 5,
					   &rec->desc_dma);
		if (!rec->desc)
			return -ENOMEM;
		rec->shadow = edma_dma_alloc(hw, (size_t)entries << 5,
					     &rec->shadow_dma);
		if (!rec->shadow) {
			dma_free_attrs(dev, (size_t)entries << 5, rec->desc,
				       rec->desc_dma, 0);
			rec->desc = NULL;
			return -ENOMEM;
		}
	}
	return 0;
}

static int edma_alloc_txcmpl_rings(struct alder_edma_hw *hw)
{
	u32 i, count = hw->txcmpl.count;

	for (i = 0; i < count; i++) {
		struct alder_edma_txcmpl_ring *rec = EDMA_TXCMPL_REC(hw, i);
		u16 entries = hw->tx_ring_entries;

		rec->index = hw->txcmpl.start + i;
		rec->entries = entries;
		rec->desc = edma_dma_alloc(hw, (size_t)entries << 4,
					   &rec->desc_dma);
		if (!rec->desc)
			return -ENOMEM;
	}
	return 0;
}

static int edma_alloc_rxfill_rings(struct alder_edma_hw *hw)
{
	u32 i, count = hw->rxfill.count;

	for (i = 0; i < count; i++) {
		struct alder_edma_rxfill_ring *rec = EDMA_RXFILL_REC(hw, i);
		u16 entries = hw->rx_ring_entries;

		rec->index = hw->rxfill.start + i;
		*alder_edma_rxfill_entries(rec) = entries;
		rec->desc = edma_dma_alloc(hw, (size_t)entries << 4,
					   &rec->desc_dma);
		if (!rec->desc)
			return -ENOMEM;
	}
	return 0;
}

static int edma_alloc_rxdesc_rings(struct alder_edma_hw *hw)
{
	struct device *dev = &hw->pdev->dev;
	u32 i, count = hw->rxdesc.count;
	u32 rxfill_count = hw->rxfill.count;

	for (i = 0; i < count; i++) {
		struct alder_edma_rxdesc_ring *rec = EDMA_RXDESC_REC(hw, i);
		u16 entries = hw->rx_ring_entries;

		rec->index = hw->rxdesc.start + i;
		rec->entries = entries;
		/* Pair rxdesc ring i with rxfill ring (i % rxfill_count). */
		rec->rxfill = rxfill_count ?
			EDMA_RXFILL_REC(hw, i % rxfill_count) : NULL;
		rec->desc = edma_dma_alloc(hw, (size_t)entries << 5,
					   &rec->desc_dma);
		if (!rec->desc)
			return -ENOMEM;
		rec->shadow = edma_dma_alloc(hw, (size_t)entries << 5,
					     &rec->shadow_dma);
		if (!rec->shadow) {
			dma_free_attrs(dev, (size_t)entries << 5, rec->desc,
				       rec->desc_dma, 0);
			rec->desc = NULL;
			return -ENOMEM;
		}
		alder_edma_rxdesc_cached_consumer(rec)[0] = 0;
	}
	return 0;
}

/* Free everything allocated so far by edma_hw_init_res(). */
static void edma_hw_free_partial(struct alder_edma_hw *hw)
{
	struct device *dev;
	u32 i;

	if (!hw->pdev)
		return;
	dev = &hw->pdev->dev;

	if (hw->txdesc_ring_mem)
		for (i = 0; i < hw->txdesc.count; i++)
			edma_cleanup_txdesc_ring(hw, EDMA_TXDESC_REC(hw, i));
	if (hw->txcmpl_ring_mem)
		for (i = 0; i < hw->txcmpl.count; i++)
			edma_cleanup_txcmpl_ring(hw, EDMA_TXCMPL_REC(hw, i));
	if (hw->rxfill_ring_mem)
		for (i = 0; i < hw->rxfill.count; i++)
			edma_cleanup_rxfill_ring(hw, EDMA_RXFILL_REC(hw, i));
	if (hw->rxdesc_ring_mem)
		for (i = 0; i < hw->rxdesc.count; i++)
			edma_cleanup_rxdesc_ring(hw, EDMA_RXDESC_REC(hw, i));

	kfree(hw->rxfill_ring_mem);
	kfree(hw->rxdesc_ring_mem);
	kfree(hw->txdesc_ring_mem);
	kfree(hw->txcmpl_ring_mem);
	hw->rxfill_ring_mem = NULL;
	hw->rxdesc_ring_mem = NULL;
	hw->txdesc_ring_mem = NULL;
	hw->txcmpl_ring_mem = NULL;
}

/* ------------------------------------------------------ ring programming */

static void edma_program_txdesc_ring(struct alder_edma_hw *hw,
				     struct alder_edma_txdesc_ring *rec)
{
	u32 ring = rec->index;

	edma_writel((ring + 1) * 0x1000, lower_32_bits(rec->desc_dma));
	edma_writel(ring * 0x1000 + EDMA_TXDESC_SHADOW,
		    lower_32_bits(rec->shadow_dma));
	edma_writel(ring * 0x1000 + EDMA_TXDESC_ENTRIES, rec->entries);
	edma_writel(ring * 0x1000 + EDMA_TXDESC_PRODUCER, 0);
	edma_writel(ring * 0x1000 + EDMA_TXDESC_IRQ_EN,
		    (u32)(*alder_edma_txdesc_flags(rec) & 7) << 1);
}

static void edma_program_txcmpl_ring(struct alder_edma_hw *hw,
				     struct alder_edma_txcmpl_ring *rec)
{
	u32 ring = rec->index;
	u32 coalesce = (alder_edma_clk_mhz * 250) >> 7 & 0xffff;

	edma_writel((ring + 0x79) * 0x1000, lower_32_bits(rec->desc_dma));
	edma_writel(ring * 0x1000 + EDMA_TXCMPL_ENTRIES, rec->entries);
	edma_writel(ring * 0x1000 + EDMA_TXCMPL_PRODUCER, 0);
	if (alder_edma_clk_mhz) {
		edma_writel(ring * 0x1000 + EDMA_TXCMPL_COALESCE, coalesce);
		edma_writel(ring * 0x1000 + EDMA_TXCMPL_MODERATE, 0x10);
	}
	edma_writel(ring * 0x1000 + EDMA_TXCMPL_CTRL, 2);
}

static void edma_program_rxfill_ring(struct alder_edma_hw *hw,
				     struct alder_edma_rxfill_ring *rec)
{
	u32 ring = rec->index;

	edma_writel((ring + 0x29) * 0x1000, lower_32_bits(rec->desc_dma));
	edma_writel(ring * 0x1000 + EDMA_RXFILL_ENTRIES,
		    *alder_edma_rxfill_entries(rec));
	edma_writel(ring * 0x1000 + EDMA_RXFILL_BURST, 0x40);
}

static void edma_program_rxdesc_ring(struct alder_edma_hw *hw,
				     struct alder_edma_rxdesc_ring *rec)
{
	u32 ring = rec->index;
	u32 coalesce = (alder_edma_clk_mhz * 25) >> 7 & 0xffff;

	edma_writel((ring + 0x39) * 0x1000, lower_32_bits(rec->desc_dma));
	edma_writel(ring * 0x1000 + EDMA_RXDESC_SHADOW,
		    lower_32_bits(rec->shadow_dma));
	edma_writel(ring * 0x1000 + EDMA_RXDESC_ENTRIES, rec->entries);
	if (alder_edma_clk_mhz) {
		edma_writel(ring * 0x1000 + EDMA_RXDESC_COALESCE, coalesce);
		edma_writel(ring * 0x1000 + EDMA_RXDESC_MODERATE, 0x10);
	}
	edma_writel(ring * 0x1000 + EDMA_RXDESC_CTRL, 2);
	alder_edma_rxdesc_cached_consumer(rec)[0] = 0;
}

/* --------------------------------------------------- queue-map programming */

/*
 * Vendor .data table at image 0x118420 (24 bytes + 0xffffffff tail):
 * txdesc ring id ranges -> queue-map register holding six 5-bit fields.
 */
static const struct edma_tx_qmap {
	u32	reg;
	u8	first;
	u8	last;
} edma_tx_qmap[] = {
	{ 0x8c, 0x00, 0x05 },
	{ 0x90, 0x06, 0x0b },
	{ 0x94, 0x0c, 0x11 },
	{ 0x98, 0x12, 0x17 },
	{ 0x9c, 0x18, 0x1d },
	{ 0xa0, 0x1e, 0x7f },
};

static u32 edma_tx_qmap_reg(u32 ring)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(edma_tx_qmap); i++)
		if (ring >= edma_tx_qmap[i].first &&
		    ring <= edma_tx_qmap[i].last)
			return edma_tx_qmap[i].reg;
	return edma_tx_qmap[ARRAY_SIZE(edma_tx_qmap) - 1].reg;
}

/*
 * Program the txdesc -> txcmpl queue map, the rxdesc -> rxfill 3-bit map and
 * the 0xb9000 RSS/queue table exactly as edma_hw_init_res does.
 */
static void edma_program_queue_maps(struct alder_edma_hw *hw)
{
	u32 txcmpl_ring = hw->txcmpl.start;
	u32 ring;
	unsigned int i;

	/* Zero the six queue-map registers. */
	for (i = 0; i < ARRAY_SIZE(edma_tx_qmap); i++)
		edma_writel(edma_tx_qmap[i].reg, 0);

	/* txdesc ring -> txcmpl ring, one 5-bit field per ring. */
	for (ring = hw->txdesc.start; ring < hw->txdesc.end; ring++) {
		u32 reg = edma_tx_qmap_reg(ring);
		u32 val = edma_readl(reg);
		u32 shift = (ring % 6) * 5;

		val |= (txcmpl_ring & 0x1f) << shift;
		edma_writel(reg, val);

		txcmpl_ring++;
		if (txcmpl_ring == hw->txcmpl.end)
			txcmpl_ring = hw->txcmpl.start;
	}

	/* 0xb9000 table: eight dwords of rxdesc-start-derived bytes. */
	{
		u32 v = hw->rxdesc.start & 0x1f;

		for (i = 0; i < 8; i++)
			edma_writel(0xb9000 + i * 4,
				    (v + (i >> 1)) * 0x01010101);
		for (i = 0; i < 4; i++)
			edma_writel(0xb9100 + i * 4, v * 0x01010101);
	}

	/* rxdesc ring -> rxfill ring, three bits per ring. */
	edma_writel(0x14, 0);
	edma_writel(0x18, 0);
	edma_writel(0x1c, 0);

	for (i = 0; i < hw->rxdesc.count; i++) {
		struct alder_edma_rxdesc_ring *rec = EDMA_RXDESC_REC(hw, i);
		u32 ring_id = rec->index;
		u32 reg, shift, val, rxfill_id;

		if (ring_id < 10)
			reg = 0x14;
		else if (ring_id - 10 < 10)
			reg = 0x18;
		else
			reg = 0x1c;

		rxfill_id = rec->rxfill ? (rec->rxfill->index & 7) : 0;
		shift = (ring_id % 10) * 3;
		val = edma_readl(reg);
		val |= rxfill_id << shift;
		edma_writel(reg, val);
	}
}

/* --------------------------------------------------- RX buffer preallocation */

/*
 * edma_this_cpu_skb_bin - vendor FUN_001024d0: this_cpu_ptr(per_cpu_skb_bin).
 * The vendor recycle path used this bin; in the kmalloc reconstruction the
 * per-CPU max_len field is informational only, so the global skb_bin_state
 * remains the authoritative length source.
 */
static struct skb_bin_pcpu *edma_this_cpu_skb_bin(void)
{
	return this_cpu_ptr(&per_cpu_skb_bin);
}

static u32 edma_rx_buffer_len(void)
{
	struct skb_bin_pcpu *bin = edma_this_cpu_skb_bin();
	u32 len = READ_ONCE(bin->max_len);

	if (!len)
		len = READ_ONCE(skb_bin_state.max_len);
	/* packet_hook's SKB_BIN_MIN_LEN is 0x5ee + 0x180. */
	return len ? len : 0x5ee;
}

/*
 * edma_prealloc_rx_buffer - vendor 0x105348.
 *
 * Fill every rxfill descriptor with a freshly allocated buffer.  The
 * vendor stores the manual physical address; the 6.18 port maps the payload
 * with dma_map_single() and stores the DMA handle instead.
 */
static void edma_prealloc_rx_buffer(struct alder_edma_hw *hw)
{
	struct device *dev = &hw->pdev->dev;
	u32 r;

	for (r = 0; r < hw->rxfill.count; r++) {
		struct alder_edma_rxfill_ring *rec = EDMA_RXFILL_REC(hw, r);
		struct edma_rxfill_desc *desc = rec->desc;
		u32 ring = rec->index - hw->rxfill.start;
		u32 len = edma_rx_buffer_len();
		u16 entries = *alder_edma_rxfill_entries(rec);
		u16 produced = 0;
		u32 i;

		if (!desc)
			continue;

		memset(desc, 0, (size_t)entries * sizeof(*desc));

		for (i = 0; i < entries; i++) {
			void **tbl = alder_edma_rxdesc_buf_slot(hw, ring, i);
			dma_addr_t dma;
			void *buf;

			if (*tbl) {
				produced = i + 1;
				continue;
			}

			buf = skb_bin_alloc_buffer(GFP_KERNEL);
			if (!buf) {
				if (net_ratelimit())
					pr_err(ALDER_ETH_NAME
					       ": edma_prealloc_rx_buffer: alloc failed\n");
				break;
			}

			dma = dma_map_single(dev, (u8 *)buf + 0x40, len,
					     DMA_FROM_DEVICE);
			if (dma_mapping_error(dev, dma)) {
				skb_bin_free_buffer(buf);
				if (net_ratelimit())
					pr_err(ALDER_ETH_NAME
					       ": edma_prealloc_rx_buffer: dma map failed\n");
				break;
			}
			if (upper_32_bits(dma)) {
				dma_unmap_single(dev, dma, len,
						 DMA_FROM_DEVICE);
				skb_bin_free_buffer(buf);
				break;
			}

			desc[i].addr = lower_32_bits(dma);
			desc[i].len = len << 16;
			desc[i].index = i;
			*tbl = buf;
			produced = i + 1;
		}

		dsb(st);
		edma_writel(ring * 0x1000 + EDMA_RXFILL_PRODUCER, produced);
	}
}

/* --------------------------------------------------------- hardware init */

/*
 * edma_hw_init_res - vendor 0x102b00.
 *
 * Allocates the per-ring state arrays and descriptor memory, zeroes the
 * buffer tables, programs every ring and queue-map register, preallocates
 * the RX buffers and finally unmasks the active ring interrupts.
 */
int edma_hw_init_res(struct alder_edma_hw *hw)
{
	struct device *dev;
	u32 i;
	int ret = 0;

	if (hw->flags & ALDER_EDMA_FLAG_HW)
		return 0;

	(void)edma_readl(0);		/* vendor reads the ID/status register */

	hw->field_22fd8 = 1;
	hw->field_22fdc = 1;
	hw->field_22fe0 = 3;
	hw->field_23004 = 0;
	misc_resets(1);
	if (g_board_info & ALDER_BOARD_IPQ5332)
		misc_resets(2);
	hw->field_22fe4 = 0xff;

	{
		union {
			int (*fn)(struct alder_edma_hw *,
				  struct alder_edma_txcmpl_ring *);
			void *p;
		} tx;
		union {
			unsigned int (*fn)(struct alder_edma_hw *,
					   struct alder_edma_rxdesc_ring *,
					   unsigned int);
			void *p;
		} rx;

		tx.fn = edma_clean_tx;
		hw->clean_tx = tx.p;
		rx.fn = edma_clean_rx;
		hw->clean_rx = rx.p;
	}

	if (g_board_info & ALDER_BOARD_IPQ5332)
		edma_writel(EDMA_REG_IPQ5332_MISC, 0xffff);

	edma_clear_ring_irq_status(hw);
	edma_mask_all_ring_irqs(hw);

	/* Per-ring state arrays, vendor order rxfill/rxdesc/txdesc/txcmpl. */
	hw->rxfill_ring_mem = edma_kzalloc_ring_state(
		(size_t)hw->rxfill.count * ALDER_EDMA_RING_REC_SIZE);
	hw->rxdesc_ring_mem = edma_kzalloc_ring_state(
		(size_t)hw->rxdesc.count * ALDER_EDMA_RING_REC_SIZE);
	hw->txdesc_ring_mem = edma_kzalloc_ring_state(
		(size_t)hw->txdesc.count * ALDER_EDMA_RING_REC_SIZE);
	hw->txcmpl_ring_mem = edma_kzalloc_ring_state(
		(size_t)hw->txcmpl.count * ALDER_EDMA_RING_REC_SIZE);

	if (!hw->rxfill_ring_mem || !hw->rxdesc_ring_mem ||
	    !hw->txdesc_ring_mem || !hw->txcmpl_ring_mem) {
		pr_err(ALDER_ETH_NAME ": edma_hw_init_res: ring state alloc failed\n");
		ret = -ENOMEM;
		goto err;
	}

	if (!hw->pdev) {
		ret = -ENODEV;
		goto err;
	}
	dev = &hw->pdev->dev;
	dma_set_coherent_mask(dev, DMA_BIT_MASK(32));
	hw->tx_ring_entries = 0x800;
	hw->rx_ring_entries = 0x800;

	/*
	 * Zero the RX/TX buffer-pointer tables before any descriptor memory
	 * exists so a partial-initialisation unwind can safely walk them.
	 */
	memset((u8 *)hw + ALDER_EDMA_RXDESC_BUF_BASE, 0, 0x20000);

	/* Descriptor memory. */
	ret = edma_alloc_txdesc_rings(hw);
	if (ret)
		goto err;
	ret = edma_alloc_txcmpl_rings(hw);
	if (ret)
		goto err;
	ret = edma_alloc_rxfill_rings(hw);
	if (ret)
		goto err;
	ret = edma_alloc_rxdesc_rings(hw);
	if (ret)
		goto err;

	/* Program the rings in vendor order. */
	for (i = 0; i < hw->txdesc.count; i++)
		edma_program_txdesc_ring(hw, EDMA_TXDESC_REC(hw, i));
	for (i = 0; i < hw->txcmpl.count; i++)
		edma_program_txcmpl_ring(hw, EDMA_TXCMPL_REC(hw, i));
	for (i = 0; i < hw->rxfill.count; i++)
		edma_program_rxfill_ring(hw, EDMA_RXFILL_REC(hw, i));

	edma_prealloc_rx_buffer(hw);

	for (i = 0; i < hw->rxdesc.count; i++)
		edma_program_rxdesc_ring(hw, EDMA_RXDESC_REC(hw, i));

	/* Global control registers and queue maps. */
	edma_writel(0x20, 0x22003);
	edma_writel(0x44, 0x30003);
	edma_writel(0x3c, 0x20003);
	edma_program_queue_maps(hw);
	edma_writel(0x48, 0x7ff0);

	/* Unmask the interrupts of the active rings. */
	for (i = hw->rxdesc.start; i < hw->rxdesc.end; i++) {
		u32 off = i * 0x1000 + EDMA_RXDESC_IRQ_EN;

		edma_writel(off, edma_readl(off) | 1);
	}
	for (i = hw->rxfill.start; i < hw->rxfill.end; i++) {
		u32 off = i * 0x1000 + EDMA_RXFILL_IRQ_EN;

		edma_writel(off, edma_readl(off) | 1);
	}
	for (i = hw->txdesc.start; i < hw->txdesc.end; i++) {
		u32 off = i * 0x1000 + EDMA_TXDESC_IRQ_EN;

		edma_writel(off, edma_readl(off) | 1);
	}

	edma_writel(EDMA_REG_CTRL, 3);

	/* Unicast priority class table (vendor .rodata at image 0x116115). */
	{
		static const u8 prio[16] = {
			0, 1, 2, 3, 4, 5, 6, 7,
			7, 7, 7, 7, 7, 7, 7, 7,
		};

		for (i = 0; i < ARRAY_SIZE(prio); i++)
			adpt_hppe_ucast_priority_class_set(0, i, prio[i]);
	}

	/*
	 * Round-robin the online CPUs over the 256 unicast hash slots; the
	 * vendor caps the CPU list at four entries (cpu << 3).
	 */
	{
		u32 cpu_map[4];
		unsigned int ncpu = 0, cpu;

		for_each_possible_cpu(cpu) {
			if (ncpu == ARRAY_SIZE(cpu_map))
				break;
			cpu_map[ncpu++] = (u32)cpu << 3;
		}
		if (!ncpu) {
			cpu_map[0] = 0;
			ncpu = 1;
		}
		for (i = 0; i < 0x100; i++)
			adpt_hppe_ucast_hash_map_set(0, i, cpu_map[i % ncpu]);
	}

	hw->flags |= ALDER_EDMA_FLAG_HW;
	return 0;

err:
	edma_hw_free_partial(hw);
	hw->flags |= ALDER_EDMA_FLAG_ERROR;
	return ret;
}

/*
 * edma_hw_cleanup_res - vendor 0x103638.
 */
void edma_hw_cleanup_res(struct alder_edma_hw *hw)
{
	u32 i;

	if (!(hw->flags & ALDER_EDMA_FLAG_HW))
		return;

	edma_mask_all_ring_irqs(hw);
	edma_clear_ring_irq_status(hw);
	edma_writel(EDMA_REG_CTRL, 0);

	/* Release every buffer still resident in the two tables. */
	if (hw->rxdesc_ring_mem)
		for (i = 0; i < hw->rxdesc.count; i++) {
			struct alder_edma_rxdesc_ring *rec =
				EDMA_RXDESC_REC(hw, i);
			u32 s;

			for (s = 0; s < rec->entries; s++)
				edma_release_rx_slot(hw, rec, s);
		}
	if (hw->txdesc_ring_mem)
		for (i = 0; i < hw->txdesc.count; i++) {
			struct alder_edma_txdesc_ring *rec =
				EDMA_TXDESC_REC(hw, i);
			u32 s;

			for (s = 0; s < rec->entries; s++)
				edma_free_tx_buffer(hw, i, s);
		}

	if (hw->txdesc_ring_mem)
		for (i = 0; i < hw->txdesc.count; i++)
			edma_cleanup_txdesc_ring(hw, EDMA_TXDESC_REC(hw, i));
	if (hw->txcmpl_ring_mem)
		for (i = 0; i < hw->txcmpl.count; i++)
			edma_cleanup_txcmpl_ring(hw, EDMA_TXCMPL_REC(hw, i));
	if (hw->rxfill_ring_mem)
		for (i = 0; i < hw->rxfill.count; i++)
			edma_cleanup_rxfill_ring(hw, EDMA_RXFILL_REC(hw, i));
	if (hw->rxdesc_ring_mem)
		for (i = 0; i < hw->rxdesc.count; i++)
			edma_cleanup_rxdesc_ring(hw, EDMA_RXDESC_REC(hw, i));

	kfree(hw->rxfill_ring_mem);
	kfree(hw->rxdesc_ring_mem);
	kfree(hw->txdesc_ring_mem);
	kfree(hw->txcmpl_ring_mem);
	hw->rxfill_ring_mem = NULL;
	hw->rxdesc_ring_mem = NULL;
	hw->txdesc_ring_mem = NULL;
	hw->txcmpl_ring_mem = NULL;

	hw->flags &= ~ALDER_EDMA_FLAG_HW;
}

/* ------------------------------------------------------------- NAPI */

struct napi_struct *alder_edma_napi_ctx(unsigned int cpu)
{
	if (cpu >= ALDER_EDMA_NAPI_CTX_COUNT)
		cpu = 0;
	return &alder_edma_napi_store[cpu];
}

/*
 * edma_add_napi - vendor 0x103828: register all four per-CPU NAPI
 * instances on the first netdev that opens.
 */
static int edma_add_napi(struct alder_edma_hw *hw, struct net_device *netdev)
{
	unsigned int i;

	if (hw->flags & ALDER_EDMA_FLAG_NAPI)
		return 0;

	for (i = 0; i < ALDER_EDMA_NAPI_CTX_COUNT; i++)
		netif_napi_add_weight(netdev, &alder_edma_napi_store[i],
				      edma_napi, 0x40);

	hw->flags |= ALDER_EDMA_FLAG_NAPI;
	return 0;
}

static void edma_del_napi(struct alder_edma_hw *hw)
{
	unsigned int i;

	if (!(hw->flags & ALDER_EDMA_FLAG_NAPI))
		return;

	for (i = 0; i < ALDER_EDMA_NAPI_CTX_COUNT; i++)
		netif_napi_del(&alder_edma_napi_store[i]);

	hw->flags &= ~ALDER_EDMA_FLAG_NAPI;
}

/* ------------------------------------------------------------- IRQ */

/*
 * edma_irq_set_mask - vendor 0x103d98: write the per-group ring masks and
 * the misc mask recovered by edma_hw_init_res().
 */
static int edma_irq_set_mask(struct alder_edma_hw *hw)
{
	u32 i;

	for (i = 0; i < hw->rxfill.count; i++)
		edma_writel(EDMA_RXFILL_REC(hw, i)->index * 0x1000 +
			    EDMA_RXFILL_MASK, hw->field_22fd8);
	for (i = 0; i < hw->txcmpl.count; i++)
		edma_writel(EDMA_TXCMPL_REC(hw, i)->index * 0x1000 +
			    EDMA_TXCMPL_MASK, hw->field_22fe0);
	for (i = 0; i < hw->rxdesc.count; i++)
		edma_writel(EDMA_RXDESC_REC(hw, i)->index * 0x1000 +
			    EDMA_RXDESC_MASK, hw->field_22fdc);
	edma_writel(EDMA_REG_ERR_MASK, hw->field_22fe4);
	return 0;
}

static void edma_irq_free_group(struct platform_device *pdev, u32 *irqs,
				u32 count)
{
	u32 i;

	for (i = 0; i < count; i++) {
		if ((int)irqs[i] < 0)
			continue;
		synchronize_irq(irqs[i]);
		free_irq(irqs[i], pdev);
		irqs[i] = (u32)-1;
	}
}

/*
 * edma_irq_init - vendor 0x1038e0.
 *
 * IRQ order is vendor-critical: txcmpl[0..n), rxdesc[0..n), rxfill[0..n),
 * misc.  The mainline DTS lists rxfill before rxdesc and must not be copied.
 * Safety divergence: the vendor leaks already-requested lines and forgets
 * the error flag when a txcmpl request fails; this port unwinds all groups
 * and always records the error.
 */
static int edma_irq_init(struct alder_edma_hw *hw)
{
	struct platform_device *pdev = hw->pdev;
	u32 i, irq_index = 0;
	int ret, irq;

	if (!pdev) {
		ret = -ENODEV;
		goto fail;
	}
	if (hw->flags & ALDER_EDMA_FLAG_IRQ)
		return 0;

	/* Mark every slot empty so the error unwind is well defined. */
	for (i = 0; i < hw->txcmpl.count; i++)
		hw->txcmpl_irq[i] = (u32)-1;
	for (i = 0; i < hw->rxdesc.count; i++)
		hw->rxdesc_irq[i] = (u32)-1;
	for (i = 0; i < hw->rxfill.count; i++)
		hw->rxfill_irq[i] = (u32)-1;
	hw->misc_irq = -1;

	for (i = 0; i < hw->txcmpl.count; i++) {
		irq = platform_get_irq(pdev, irq_index++);
		if (irq < 0) {
			ret = irq;
			goto fail;
		}
		hw->txcmpl_irq[i] = irq;
	}
	for (i = 0; i < hw->rxdesc.count; i++) {
		irq = platform_get_irq(pdev, irq_index++);
		if (irq < 0) {
			ret = irq;
			goto fail;
		}
		hw->rxdesc_irq[i] = irq;
	}
	for (i = 0; i < hw->rxfill.count; i++) {
		irq = platform_get_irq(pdev, irq_index++);
		if (irq < 0) {
			ret = irq;
			goto fail;
		}
		hw->rxfill_irq[i] = irq;
	}
	irq = platform_get_irq(pdev, irq_index);
	if (irq < 0) {
		ret = irq;
		goto fail;
	}
	hw->misc_irq = irq;

	for (i = 0; i < hw->txcmpl.count; i++) {
		u32 start = hw->txcmpl.start + i;

		snprintf(hw->txcmpl_irq_name[i],
			 sizeof(hw->txcmpl_irq_name[i]),
			 "edma_eth_txcmpl_%d", start);
		irq_modify_status(hw->txcmpl_irq[i], 0, IRQ_DISABLE_UNLAZY);
		ret = request_threaded_irq(hw->txcmpl_irq[i], edma_handle_irq,
					   NULL, IRQF_SHARED,
					   hw->txcmpl_irq_name[i], pdev);
		if (ret) {
			pr_err(ALDER_ETH_NAME ": edma_irq_init: %s failed (%d)\n",
			       hw->txcmpl_irq_name[i], ret);
			hw->txcmpl_irq[i] = (u32)-1;
			goto fail;
		}
		if (i < nr_cpu_ids)
			irq_set_affinity(hw->txcmpl_irq[i], cpumask_of(i));
	}

	for (i = 0; i < hw->rxdesc.count; i++) {
		u32 start = hw->rxdesc.start + i;

		snprintf(hw->rxdesc_irq_name[i],
			 sizeof(hw->rxdesc_irq_name[i]),
			 "edma_eth_rxdesc_%d", start);
		irq_modify_status(hw->rxdesc_irq[i], 0, IRQ_DISABLE_UNLAZY);
		ret = request_threaded_irq(hw->rxdesc_irq[i], edma_handle_irq,
					   NULL, IRQF_SHARED,
					   hw->rxdesc_irq_name[i], pdev);
		if (ret) {
			pr_err(ALDER_ETH_NAME ": edma_irq_init: %s failed (%d)\n",
			       hw->rxdesc_irq_name[i], ret);
			hw->rxdesc_irq[i] = (u32)-1;
			goto fail;
		}
		if (i < nr_cpu_ids)
			irq_set_affinity(hw->rxdesc_irq[i], cpumask_of(i));
	}

	for (i = 0; i < hw->rxfill.count; i++) {
		u32 start = hw->rxfill.start + i;

		snprintf(hw->rxfill_irq_name[i],
			 sizeof(hw->rxfill_irq_name[i]),
			 "edma_eth_rxfill_%d", start);
		irq_modify_status(hw->rxfill_irq[i], 0, IRQ_DISABLE_UNLAZY);
		ret = request_threaded_irq(hw->rxfill_irq[i], edma_handle_irq,
					   NULL, IRQF_SHARED,
					   hw->rxfill_irq_name[i], pdev);
		if (ret) {
			pr_err(ALDER_ETH_NAME ": edma_irq_init: %s failed (%d)\n",
			       hw->rxfill_irq_name[i], ret);
			hw->rxfill_irq[i] = (u32)-1;
			goto fail;
		}
		if (i < nr_cpu_ids)
			irq_set_affinity(hw->rxfill_irq[i], cpumask_of(i));
	}

	ret = request_threaded_irq((unsigned int)hw->misc_irq,
				   edma_handle_misc_irq, NULL, IRQF_SHARED,
				   "edma_eth_misc", pdev);
	if (ret) {
		pr_err(ALDER_ETH_NAME ": edma_irq_init: edma_eth_misc failed (%d)\n",
		       ret);
		hw->misc_irq = -1;
		goto fail;
	}

	/* Leave every ring group masked until edma_session_prepare(). */
	for (i = 0; i < hw->txcmpl.count; i++)
		edma_writel(EDMA_TXCMPL_REC(hw, i)->index * 0x1000 +
			    EDMA_TXCMPL_MASK, 0);
	for (i = 0; i < hw->rxfill.count; i++)
		edma_writel(EDMA_RXFILL_REC(hw, i)->index * 0x1000 +
			    EDMA_RXFILL_MASK, 0);
	for (i = 0; i < hw->rxdesc.count; i++)
		edma_writel(EDMA_RXDESC_REC(hw, i)->index * 0x1000 +
			    EDMA_RXDESC_MASK, 0);
	edma_writel(EDMA_REG_ERR_MASK, 0);

	hw->flags |= ALDER_EDMA_FLAG_IRQ;
	return 0;

fail:
	if (pdev) {
		edma_irq_free_group(pdev, hw->txcmpl_irq, hw->txcmpl.count);
		edma_irq_free_group(pdev, hw->rxdesc_irq, hw->rxdesc.count);
		edma_irq_free_group(pdev, hw->rxfill_irq, hw->rxfill.count);
		if (hw->misc_irq >= 0) {
			synchronize_irq(hw->misc_irq);
			free_irq(hw->misc_irq, pdev);
			hw->misc_irq = -1;
		}
	}
	hw->flags |= ALDER_EDMA_FLAG_ERROR;
	return ret;
}

/*
 * edma_irq_deinit - vendor 0x103e78.  Free order: txcmpl, rxfill,
 * rxdesc, misc.
 */
static void edma_irq_deinit(struct alder_edma_hw *hw)
{
	struct platform_device *pdev = hw->pdev;
	u32 i;

	if (!(hw->flags & ALDER_EDMA_FLAG_IRQ))
		return;

	for (i = 0; i < hw->txcmpl.count; i++) {
		if ((int)hw->txcmpl_irq[i] < 0)
			continue;
		synchronize_irq(hw->txcmpl_irq[i]);
		free_irq(hw->txcmpl_irq[i], pdev);
		hw->txcmpl_irq[i] = (u32)-1;
	}
	for (i = 0; i < hw->rxfill.count; i++) {
		if ((int)hw->rxfill_irq[i] < 0)
			continue;
		synchronize_irq(hw->rxfill_irq[i]);
		free_irq(hw->rxfill_irq[i], pdev);
		hw->rxfill_irq[i] = (u32)-1;
	}
	for (i = 0; i < hw->rxdesc.count; i++) {
		if ((int)hw->rxdesc_irq[i] < 0)
			continue;
		synchronize_irq(hw->rxdesc_irq[i]);
		free_irq(hw->rxdesc_irq[i], pdev);
		hw->rxdesc_irq[i] = (u32)-1;
	}
	if (hw->misc_irq >= 0) {
		synchronize_irq(hw->misc_irq);
		free_irq(hw->misc_irq, pdev);
		hw->misc_irq = -1;
	}
	hw->flags &= ~ALDER_EDMA_FLAG_IRQ;
}

/* ------------------------------------------------------ IRQ handlers/NAPI */

static inline u32 edma_ring_cpu(struct alder_edma_hw *hw)
{
	u32 cpu = raw_smp_processor_id();

	if (cpu >= ALDER_EDMA_NAPI_CTX_COUNT)
		cpu = 0;
	if (hw->txcmpl.count && cpu >= hw->txcmpl.count)
		cpu = hw->txcmpl.count - 1;
	if (hw->rxdesc.count && cpu >= hw->rxdesc.count)
		cpu = hw->rxdesc.count - 1;
	if (hw->rxfill.count && cpu >= hw->rxfill.count)
		cpu = hw->rxfill.count - 1;
	return cpu;
}

/* Re-arm the three ring-group masks for one CPU after NAPI completion. */
static void edma_irq_unmask_cpu(struct alder_edma_hw *hw, u32 cpu)
{
	u32 rxdesc_ring = EDMA_RXDESC_REC(hw, cpu)->index;
	u32 txcmpl_ring = EDMA_TXCMPL_REC(hw, cpu)->index;
	u32 rxfill_ring = EDMA_RXFILL_REC(hw, cpu)->index;

	edma_writel(rxdesc_ring * 0x1000 + EDMA_RXDESC_MASK,
		    hw->field_22fdc);
	edma_writel(txcmpl_ring * 0x1000 + EDMA_TXCMPL_MASK,
		    hw->field_22fe0);
	edma_writel(rxfill_ring * 0x1000 + EDMA_RXFILL_MASK,
		    hw->field_22fd8);
}

/*
 * edma_napi - vendor 0x105cb0.
 *
 * Polls the TX completion and RX rings bound to the current CPU, drains the
 * per-CPU xmit_switched commit list and, when the budget is exhausted,
 * re-arms the ring masks.
 */
int edma_napi(struct napi_struct *napi, int budget)
{
	struct alder_edma_hw *hw = &edma_hw;
	struct fp_state *fps;
	u32 cpu = edma_ring_cpu(hw);
	int tx_done, rx_done, total;

	tx_done = edma_clean_tx(hw, EDMA_TXCMPL_REC(hw, cpu));
	rx_done = edma_clean_rx(hw, EDMA_RXDESC_REC(hw, cpu), budget);
	total = tx_done + rx_done;

	fps = this_cpu_ptr(&per_cpu_fp_state);
	if (fps->xmit_switched_count) {
		unsigned int i;
		unsigned int count = min_t(u32, fps->xmit_switched_count,
					   FP_XMIT_SWITCHED_MAX);

		for (i = 0; i < count; i++) {
			struct net_device *dev = fps->xmit_switched[i];

			if (dev && dev->netdev_ops &&
			    dev->netdev_ops->ndo_xmit_commit)
				dev->netdev_ops->ndo_xmit_commit(dev);
		}
		fps->xmit_switched_count = 0;
	}

	if (total < budget) {
		napi_complete_done(napi, 0);
		edma_irq_unmask_cpu(hw, cpu);
		return total;
	}
	return budget;
}

/*
 * edma_handle_irq - vendor 0x105e70.
 *
 * Acknowledges the three ring status registers of the interrupted CPU and
 * schedules that CPU's NAPI instance when RX work is pending.
 */
static irqreturn_t edma_handle_irq(int irq, void *dev_id)
{
	struct platform_device *pdev = dev_id;
	struct alder_edma_hw *hw = platform_get_drvdata(pdev);
	struct napi_struct *napi;
	u32 cpu, off;
	u32 rxdesc_status, rxfill_status, txcmpl_status;

	if (!hw)
		return IRQ_NONE;

	cpu = edma_ring_cpu(hw);

	off = EDMA_RXDESC_REC(hw, cpu)->index * 0x1000 + EDMA_RXDESC_MASK;
	rxdesc_status = edma_readl(off);
	edma_writel(off + 4, 0);

	off = EDMA_TXCMPL_REC(hw, cpu)->index * 0x1000 + EDMA_TXCMPL_MASK;
	txcmpl_status = edma_readl(off);
	edma_writel(off + 4, 0);

	off = EDMA_RXFILL_REC(hw, cpu)->index * 0x1000 + EDMA_RXFILL_MASK;
	rxfill_status = edma_readl(off);
	edma_writel(off + 4, 0);

	(void)txcmpl_status;	/* not part of the vendor schedule condition */

	if ((rxdesc_status & 3) || (rxfill_status & 1)) {
		napi = alder_edma_napi_ctx(cpu);
		if (napi_schedule_prep(napi))
			__napi_schedule(napi);
	}

	return IRQ_HANDLED;
}

/*
 * edma_handle_misc_irq - vendor 0x105f50.
 */
static irqreturn_t edma_handle_misc_irq(int irq, void *dev_id)
{
	struct platform_device *pdev = dev_id;
	struct alder_edma_hw *hw = platform_get_drvdata(pdev);
	u32 status;

	if (!hw)
		return IRQ_NONE;

	status = edma_readl(EDMA_REG_ERR_STATUS) & hw->field_22fe4;
	if (!status)
		return IRQ_NONE;

	edma_writel(EDMA_REG_ERR_MASK, 0);
	if (net_ratelimit())
		pr_err(ALDER_ETH_NAME ": edma misc error 0x%x\n", status);
	edma_writel(EDMA_REG_ERR_MASK, hw->field_22fe4);
	return IRQ_HANDLED;
}

/* ------------------------------------------------------- session lifecycle */

/*
 * edma_session_init - vendor 0x102278.
 *
 * The first open initializes the global EDMA resources; every open bumps
 * the session reference count.
 */
int edma_session_init(struct alder_edma_hw *hw, struct net_device *netdev)
{
	int ret = 0;

	if (!(hw->flags & ALDER_EDMA_FLAG_SESSION)) {
		hw->flags &= ~ALDER_EDMA_FLAG_ERROR;

		ret = edma_hw_init_res(hw);
		if (!ret) {
			ret = edma_add_napi(hw, netdev);
			if (ret)
				pr_err(ALDER_ETH_NAME
				       ": edma_session_init: add napi failed\n");
			else {
				ret = edma_irq_init(hw);
				if (ret)
					pr_err(ALDER_ETH_NAME
					       ": edma_session_init: irq init failed\n");
			}
		} else {
			pr_err(ALDER_ETH_NAME
			       ": edma_session_init: hw init failed\n");
		}

		hw->flags |= ALDER_EDMA_FLAG_SESSION;
	}

	if (hw->flags & ALDER_EDMA_FLAG_ERROR) {
		/*
		 * Deliberate safety divergence from the vendor: unwind the
		 * partial state and clear the attempt flags so a later open
		 * can retry.  The vendor keeps the error latch forever, which
		 * leaks the ring memory until module unload and makes every
		 * subsequent open fail.
		 */
		pr_err(ALDER_ETH_NAME ": edma_session_init: session error\n");
		edma_hw_cleanup_res(hw);
		edma_irq_deinit(hw);
		edma_del_napi(hw);
		hw->flags &= ~(ALDER_EDMA_FLAG_SESSION |
			       ALDER_EDMA_FLAG_ERROR);
		return -1;
	}

	hw->field_23004++;
	return 0;
}

/*
 * edma_session_cleanup - vendor 0x102378.
 */
void edma_session_cleanup(struct alder_edma_hw *hw)
{
	if (!(hw->flags & ALDER_EDMA_FLAG_SESSION))
		return;

	if (hw->field_23004 && --hw->field_23004)
		return;

	pr_info(ALDER_ETH_NAME ": edma_session_cleanup\n");
	edma_hw_cleanup_res(hw);
	edma_irq_deinit(hw);
	edma_del_napi(hw);
	hw->flags &= ~(ALDER_EDMA_FLAG_SESSION | ALDER_EDMA_FLAG_ERROR);
}

/*
 * edma_session_prepare - vendor 0x1023e8.
 */
int edma_session_prepare(struct alder_edma_hw *hw)
{
	unsigned int i;

	if ((hw->flags & 3) != ALDER_EDMA_FLAG_SESSION) {
		pr_err(ALDER_ETH_NAME ": edma_session_prepare: not initialized\n");
		return 0;
	}
	if (hw->flags & ALDER_EDMA_FLAG_PREPARED)
		return 0;

	for (i = 0; i < ALDER_EDMA_NAPI_CTX_COUNT; i++)
		napi_enable(&alder_edma_napi_store[i]);
	edma_irq_set_mask(hw);
	hw->flags |= ALDER_EDMA_FLAG_PREPARED;
	return 0;
}

/*
 * edma_session_unprepare - vendor 0x102478.
 */
void edma_session_unprepare(struct alder_edma_hw *hw)
{
	unsigned int i;

	if (!(hw->flags & ALDER_EDMA_FLAG_PREPARED) ||
	    hw->field_23004 != 1)
		return;

	for (i = 0; i < ALDER_EDMA_NAPI_CTX_COUNT; i++)
		napi_disable(&alder_edma_napi_store[i]);
	hw->flags &= ~ALDER_EDMA_FLAG_PREPARED;
}

/* ------------------------------------------------------ module entry points */

/*
 * edma_module_init - vendor 0x1020c0.
 *
 * Resolve the edma node/resources, request the register window, ioremap it,
 * configure the DMA domain, publish edma_hw as the platform drvdata and
 * configure the EDMA clocks.  WP1's nss_alder_module_init() calls this
 * after ppe_init() and sets ALDER_INIT_EDMA on success.
 */
int edma_module_init(void)
{
	struct alder_edma_hw_lead *lead = alder_edma_lead(&edma_hw);
	struct resource res;
	int ret;

	ret = dts_edma_of_get_data(&res);
	if (ret) {
		alder_edma_dt_cleanup();
		return ret;
	}

	alder_edma_region = helper_request_mem_region(res.start,
						      resource_size(&res),
						      ALDER_ETH_NAME);
	if (!alder_edma_region) {
		ret = -ENXIO;
		goto err_cleanup;
	}

	alder_edma_phys = (u32)res.start;
	alder_edma_base = ioremap(res.start, resource_size(&res));
	if (!alder_edma_base) {
		pr_err(ALDER_ETH_NAME ": edma_module_init: ioremap failed\n");
		ret = -ENOMEM;
		goto err_cleanup;
	}

	lead->node = alder_edma_node;
	lead->pdev = alder_edma_pdev;
	lead->phys = alder_edma_phys;
	lead->base = alder_edma_base;
	lead->region = alder_edma_region;
	edma_hw.pdev = alder_edma_pdev;
	edma_hw.field_668 = alder_edma_base;

	ret = of_dma_configure(&alder_edma_pdev->dev, alder_edma_node, true);
	if (ret)
		pr_err(ALDER_ETH_NAME ": edma_module_init: of_dma_configure %d\n",
		       ret);

	platform_set_drvdata(alder_edma_pdev, &edma_hw);
	edma_configure_clocks();

	pr_info(ALDER_ETH_NAME ": EDMA initialized at 0x%08x\n",
		alder_edma_phys);
	return 0;

err_cleanup:
	alder_edma_dt_cleanup();
	return ret;
}

/*
 * edma_module_cleanup - vendor 0x1021b8.
 *
 * Tear down every data-plane netdev recorded in edma_hw+0x620, stop the
 * EDMA register block and release the DT resources.
 */
void edma_module_cleanup(void)
{
	struct alder_edma_hw_lead *lead = alder_edma_lead(&edma_hw);
	unsigned int i, j;

	for (i = 0; i < ALDER_EDMA_LEAD_NETDEVS; i++) {
		struct net_device *dev = lead->netdev[i];
		struct switch_mac *mac;

		if (!dev)
			continue;

		mac = netdev_priv(dev);
		ppe_release_sfp(mac);
		rtnl_lock();
		if (mac->variant == (u32)-1) {
			if (phy_cleanup)
				phy_cleanup(&mac->master_phy);
		} else {
			switch_cleanup(mac);
		}

		for (j = i; j < ALDER_EDMA_LEAD_NETDEVS; j++)
			if (lead->netdev[j] == dev)
				lead->netdev[j] = NULL;

		unregister_netdevice_queue(dev, NULL);
		rtnl_unlock();
		free_netdev(dev);
	}

	if (alder_edma_base)
		edma_writel(EDMA_REG_CTRL, 0);

	alder_edma_dt_cleanup();
	lead->node = NULL;
	lead->base = NULL;
	lead->region = NULL;
	edma_hw.pdev = NULL;
	edma_hw.field_668 = NULL;
}

/* ====================================================================== */
/* Low-level MDIO section helpers (vendor 0x105fd8 .. 0x1061c0)           */
/*                                                                        */
/* The survey assigns these nine functions to the EDMA cluster.  They are */
/* consumed by WP2's mdio_section_read()/mdio_section_write()/bulk code;  */
/* WP2 must call the names below instead of defining its own copies.      */
/* ====================================================================== */

/*
 * alder_mdio_wait_busy - vendor FUN_00105fd8 (mdio_wait_busy).
 * Polls the busy bit of the MDIO command register (mdio_base + 0x50).
 */
int alder_mdio_wait_busy(void)
{
	int retries = 10;

	if (!g_ioregs.mdio_base)
		return -ENODEV;

	do {
		dmb(ld);
		if (!(readl(g_ioregs.mdio_base + 0x50) & 0x10000))
			return 0;
		__const_udelay(0x1f752);
	} while (--retries);

	if (net_ratelimit())
		pr_err(ALDER_ETH_NAME ": mdio_wait_busy: timeout\n");
	return -ETIMEDOUT;
}

/* alder_mdio_phy_reset_set - vendor FUN_00106060. */
void alder_mdio_phy_reset_set(int value)
{
	if (!alder_mdio_phy_reset_gpiod ||
	    IS_ERR(alder_mdio_phy_reset_gpiod))
		return;
	gpiod_set_value_cansleep(alder_mdio_phy_reset_gpiod, value);
}

/* alder_mdio_switch_reset_set - vendor FUN_00106088. */
void alder_mdio_switch_reset_set(int value)
{
	if (!alder_mdio_switch_reset_gpiod ||
	    IS_ERR(alder_mdio_switch_reset_gpiod))
		return;
	gpiod_set_value_cansleep(alder_mdio_switch_reset_gpiod, value);
}

/*
 * alder_mdio_lock_cmpxchg - vendor FUN_001060b0.
 * Atomic (expected -> 1) exchange on the MDIO section lock; the caller runs
 * the slow path when the old value is non-zero.  FUN_00107118 (WP2) is the
 * vendor's out-of-line implementation of this primitive.
 */
int alder_mdio_lock_cmpxchg(int *lock, int expected)
{
	return cmpxchg(lock, expected, 1);
}

/* alder_mdio_lock_barrier - vendor FUN_001060dc (empty body). */
void alder_mdio_lock_barrier(void)
{
}

/*
 * alder_mdio_timer_rearm - vendor FUN_001060e0.
 * Vendor: hrtimer_forward(&timer, timer->base->get_time(), 30000).
 */
void alder_mdio_timer_rearm(void)
{
	hrtimer_forward_now(&alder_mdio_section_timer, ns_to_ktime(30000));
}

/*
 * alder_mdio_cmd_data - vendor FUN_00106110.
 * Indirect (MMD) command: 0x1510f -> reg 0x40, phy/reg -> 0x44,
 * data -> 0x48, start -> 0x50, then wait for the busy bit.
 */
void alder_mdio_cmd_data(u32 phy, u32 reg, u32 data)
{
	void __iomem *base = g_ioregs.mdio_base;

	if (!base)
		return;
	if (reg == 0xffffffff)
		reg = (data >> 16) & 0x1f;

	dmb(st);
	writel(0x1510f, base + 0x40);
	dmb(st);
	writel(reg | (phy << 8), base + 0x44);
	dmb(st);
	writel(data & 0xffff, base + 0x48);
	dmb(st);
	writel(0x100, base + 0x50);
	alder_mdio_wait_busy();
}

/*
 * alder_mdio_cmd_addr - vendor FUN_00106180.
 * Clause-22 address phase: 0x1500f -> reg 0x40, phy/reg -> 0x44.
 */
void alder_mdio_cmd_addr(u32 phy, u32 reg)
{
	void __iomem *base = g_ioregs.mdio_base;

	if (!base)
		return;
	dmb(st);
	writel(0x1500f, base + 0x40);
	dmb(st);
	writel(reg | (phy << 8), base + 0x44);
}

/*
 * alder_mdio_cmd_exec - vendor FUN_001061c0.
 *
 * Executes one 3 x u16 section command:
 *	word0 bits 3..7  PHY address
 *	word0 bit1       1 = indirect/MMD access (word0 bits 8..12 = register)
 *	word0 bit2       1 = no data phase (write-address or read-trigger)
 *	word1            register for the address phase / data for indirect
 *	word2            data for the clause-22 write continuation
 */
void alder_mdio_cmd_exec(void)
{
	struct alder_mdio_section_cmd *cmd = alder_mdio_section_cur;
	u16 flags, data;
	u32 phy, reg;

	if (!cmd || !g_ioregs.mdio_base)
		return;

	flags = cmd->flags;
	phy = (flags >> 3) & 0x1f;

	if (!(flags & 0x2)) {
		alder_mdio_cmd_addr(phy, cmd->reg);
		if (flags & 0x4) {
			writel(0x100, g_ioregs.mdio_base + 0x50);
			alder_mdio_section_retry = 0;
			return;
		}
		data = cmd->data;
	} else {
		reg = (flags >> 8) & 0x1f;
		alder_mdio_cmd_data(phy, reg, cmd->reg);
		if (flags & 0x4) {
			writel(0x102, g_ioregs.mdio_base + 0x50);
			alder_mdio_section_retry = 0;
			return;
		}
		data = cmd->data;
	}

	dmb(st);
	writel(data, g_ioregs.mdio_base + 0x48);
	dmb(st);
	writel(0x101, g_ioregs.mdio_base + 0x50);
	alder_mdio_section_retry = 0;
}
