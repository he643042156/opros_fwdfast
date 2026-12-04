/* SPDX-License-Identifier: GPL-2.0 */
/*
 * alder_edma.h - EDMA ring/descriptor definitions shared by WP6 and WP7.
 *
 * Recovered from the vendor .bss object `edma_hw` (0x23040 bytes at
 * .bss offset 0x140) and the ring setup code in edma_hw_init_res().
 *
 * Ring memory (vendor): for each ring type four kmalloc()ed arrays of
 * 0x40-byte ring-state records are hung off edma_hw+0x22680..+0x22698.
 * The actual DMA descriptor memory is allocated with dma_alloc_attrs() and
 * its virtual/DMA addresses live in those records; WP6 must keep using the
 * DMA API (never the vendor's manual VA->PA arithmetic).
 */
#ifndef _ALDER_EDMA_H
#define _ALDER_EDMA_H

#include <linux/types.h>
#include <linux/dma-mapping.h>
#include <linux/platform_device.h>
#include <linux/ros_fastpath.h>

#include "alder_eth.h"

/*
 * Ring-id window: {first ring id, ring count, one-past-last id}.
 * Vendor memory order in edma_hw is count, start, end.
 */
struct alder_edma_ring_info {
	u32 count;		/* +0x00 */
	u32 start;		/* +0x04 */
	u32 end;		/* +0x08 = start + count */
};
static_assert(sizeof(struct alder_edma_ring_info) == 0x0c);

#define ALDER_EDMA_MAX_TX_RINGS		32
#define ALDER_EDMA_MAX_RX_RINGS		24
#define ALDER_EDMA_MAX_RXFILL_RINGS	8
#define ALDER_EDMA_RING_STATE_SIZE	0x40

/*
 * Per-ring state records, stride 0x40, all starting with the ring id.
 * The four variants below are the vendor field offsets recovered from
 * edma_hw_init_res(); they are deliberately separate structures because the
 * same byte range has a different meaning per ring type.
 */

/* txdesc: two descriptor arrays (ring + shadow), entries at +0x28. */
struct alder_edma_txdesc_ring {
	u32		index;		/* +0x00 ring id */
	u32		pad_04;
	void		*desc;		/* +0x08 first descriptor array */
	void		*shadow;	/* +0x10 second descriptor array */
	dma_addr_t	desc_dma;	/* +0x18 */
	dma_addr_t	shadow_dma;	/* +0x20 */
	u16		entries;	/* +0x28 descriptor count */
	u8		pad_2a[0x16];
};
static_assert(sizeof(struct alder_edma_txdesc_ring) == 0x40);

/* txcmpl: one descriptor array, entries at +0x18, flags byte at +0x2e. */
struct alder_edma_txcmpl_ring {
	u32		index;		/* +0x00 */
	u32		pad_04;
	void		*desc;		/* +0x08 */
	dma_addr_t	desc_dma;	/* +0x10 */
	u16		entries;	/* +0x18 */
	u8		pad_1a[0x14];
	u8		flags;		/* +0x2e (bits0-2 used by setup) */
	u8		pad_2f[0x11];
};
static_assert(sizeof(struct alder_edma_txcmpl_ring) == 0x40);

/* rxfill: one descriptor array, entries at +0x1c. */
struct alder_edma_rxfill_ring {
	u32		index;		/* +0x00 */
	u32		pad_04;
	void		*desc;		/* +0x08 */
	dma_addr_t	desc_dma;	/* +0x10 */
	u16		pad_18;
	u16		entries;	/* +0x1c */
	u8		pad_1e[0x22];
};
static_assert(sizeof(struct alder_edma_rxfill_ring) == 0x40);

/*
 * rxdesc: +0x08 points at the rxfill ring record this ring is paired with;
 * two descriptor arrays at +0x10/+0x18 with DMA addresses at +0x20/+0x28,
 * entries at +0x30.
 */
struct alder_edma_rxdesc_ring {
	u32				index;		/* +0x00 */
	u32				pad_04;
	struct alder_edma_rxfill_ring	*rxfill;	/* +0x08 */
	void				*desc;		/* +0x10 */
	void				*shadow;	/* +0x18 */
	dma_addr_t			desc_dma;	/* +0x20 */
	dma_addr_t			shadow_dma;	/* +0x28 */
	u16				entries;	/* +0x30 */
	u8				pad_32[0x0e];
};
static_assert(sizeof(struct alder_edma_rxdesc_ring) == 0x40);

union alder_edma_ring_state {
	struct alder_edma_txdesc_ring	txdesc;
	struct alder_edma_txcmpl_ring	txcmpl;
	struct alder_edma_rxfill_ring	rxfill;
	struct alder_edma_rxdesc_ring	rxdesc;
	u8				raw[ALDER_EDMA_RING_STATE_SIZE];
};

/*
 * struct alder_edma_hw - vendor global `edma_hw`, size 0x23040.
 *
 * Only the fields WP1/WP6/WP7 need across file boundaries are named.  The
 * leading 0x658 bytes and the gaps contain per-queue/per-CPU state that WP6
 * must map while porting edma_hw_init_res()/edma_session_init(); use
 * ALDER_EDMA_HW_PTR() for those by-offset accesses until they get a name.
 */
struct alder_edma_hw {
	u8		opaque_0000[0x658];
	struct platform_device *pdev;		/* +0x658 platform_get_irq/dma dev */
	u8		opaque_0660[0x8];
	void		*field_668;		/* +0x668 ring-reset table */
	u8		opaque_0670[0x22680 - 0x670];

	void		*rxfill_ring_mem;	/* +0x22680 kmalloc arrays */
	void		*rxdesc_ring_mem;	/* +0x22688 */
	void		*txdesc_ring_mem;	/* +0x22690 */
	void		*txcmpl_ring_mem;	/* +0x22698 */

	struct alder_edma_ring_info txdesc;	/* +0x226a0 */
	struct alder_edma_ring_info txcmpl;	/* +0x226ac */
	struct alder_edma_ring_info rxfill;	/* +0x226b8 */
	struct alder_edma_ring_info rxdesc;	/* +0x226c4 */

	u32		txcmpl_irq[ALDER_EDMA_MAX_TX_RINGS];	/* +0x226d0 */
	char		txcmpl_irq_name[ALDER_EDMA_MAX_TX_RINGS][32];
							/* +0x22750 */
	u32		rxfill_irq[ALDER_EDMA_MAX_RXFILL_RINGS];/* +0x22b50 */
	char		rxfill_irq_name[ALDER_EDMA_MAX_RXFILL_RINGS][32];
							/* +0x22b70 */
	u32		rxdesc_irq[ALDER_EDMA_MAX_RX_RINGS];	/* +0x22c70 */
	char		rxdesc_irq_name[ALDER_EDMA_MAX_RX_RINGS][32];
							/* +0x22cd0 */

	int		misc_irq;		/* +0x22fd0 */
	u32		field_22fd4;
	u32		field_22fd8;		/* init 1 */
	u32		field_22fdc;		/* init 1 */
	u32		field_22fe0;		/* init 3 */
	u32		field_22fe4;		/* init 0xff */
	u32		pad_22fe8;
	u32		pad_22fec;
	void		*clean_tx;		/* +0x22ff0 edma_clean_tx */
	void		*clean_rx;		/* +0x22ff8 edma_clean_rx */

	u16		tx_ring_entries;	/* +0x23000 init 0x800 */
	u16		rx_ring_entries;	/* +0x23002 init 0x800 */
	u32		field_23004;		/* +0x23004 init 0 */
	u8		flags;			/* +0x23008: bit1 error,
						 * bit3 resources, bit5 irqs
						 */
	u8		pad_23009[0x23040 - 0x23009];
};
static_assert(sizeof(struct alder_edma_hw) == 0x23040);
static_assert(offsetof(struct alder_edma_hw, pdev) == 0x658);
static_assert(offsetof(struct alder_edma_hw, txdesc_ring_mem) == 0x22690);
static_assert(offsetof(struct alder_edma_hw, txdesc) == 0x226a0);
static_assert(offsetof(struct alder_edma_hw, txcmpl_irq) == 0x226d0);
static_assert(offsetof(struct alder_edma_hw, txcmpl_irq_name) == 0x22750);
static_assert(offsetof(struct alder_edma_hw, rxfill_irq) == 0x22b50);
static_assert(offsetof(struct alder_edma_hw, rxdesc_irq) == 0x22c70);
static_assert(offsetof(struct alder_edma_hw, misc_irq) == 0x22fd0);
static_assert(offsetof(struct alder_edma_hw, clean_tx) == 0x22ff0);
static_assert(offsetof(struct alder_edma_hw, tx_ring_entries) == 0x23000);
static_assert(offsetof(struct alder_edma_hw, flags) == 0x23008);

#define ALDER_EDMA_HW_PTR(hw, off, type) \
	((type *)((u8 *)(hw) + (off)))

/* ------------------------------------------------------- DT-owned globals */

extern struct alder_edma_hw edma_hw;
extern struct device_node *alder_edma_node;	/* bss DAT_0011b2d0 */
extern struct platform_device *alder_edma_pdev;	/* bss DAT_0011b2d8 */
extern u32 alder_edma_phys;			/* bss DAT_0011b2e0 */
extern void __iomem *alder_edma_base;		/* bss DAT_0011b2e8 */
extern struct resource *alder_edma_region;	/* bss DAT_0011b2f0 */

/* --------------------------------------------------------------- entry points */

int dts_edma_of_get_data(struct resource *res);
void alder_edma_dt_cleanup(void);
int edma_module_init(void);
void edma_module_cleanup(void);
int edma_hw_init_res(struct alder_edma_hw *hw);

/* ======================================================================
 * WP6 append - EDMA leading-region map, ring-record extensions, session/
 * IRQ/NAPI API and the low-level MDIO section helpers.
 *
 * This section is additive: nothing above was changed by WP6.  Every
 * offset below was verified against the vendor instructions (alder_eth.ko
 * 7.26beta7) and is enforced with static_assert().
 *
 * Leading region of `struct alder_edma_hw` (vendor edma_hw, size 0x23040):
 *
 *   +0x0000  4 x 0x188-byte NAPI slots (vendor struct napi_struct).
 *            sizeof(struct napi_struct) == 0x1f0 on 6.18, so the port keeps
 *            the region reserved and stores NAPI in a module-private array
 *            (alder_edma_napi_ctx()).  Do not embed NAPI here.
 *   +0x0620  struct net_device *netdev[6]      (port index - 1)
 *   +0x0650  struct device_node *edma_node
 *   +0x0658  struct platform_device *edma_pdev
 *   +0x0660  u32 edma physical base (+ 4 bytes pad)
 *   +0x0668  void __iomem *edma_base (WP1 name: field_668)
 *   +0x0670  struct resource *edma_region
 *   +0x0680  RX buffer-pointer table: 4 rings x 0x800 slots x 8 bytes
 *            (index: (rxdesc ring id - rxdesc.start) * 0x800 + slot)
 *   +0x10680 TX buffer-pointer table: 4 rings x 0x800 slots x 8 bytes
 *            (tagged fp_buf value: low 48 bits address, high 16 length)
 *   +0x20680 TX per-entry port/queue byte table: 4 rings x 0x800 bytes
 *   +0x22680 four kmalloc ring-state arrays and the vendor tail (WP1).
 * ====================================================================== */

/* Session/IRQ/NAPI state bits in edma_hw.flags (+0x23008). */
#define ALDER_EDMA_FLAG_SESSION		0x01	/* init attempted */
#define ALDER_EDMA_FLAG_ERROR		0x02	/* init failed */
#define ALDER_EDMA_FLAG_PREPARED	0x04	/* NAPI enabled, IRQs unmasked */
#define ALDER_EDMA_FLAG_HW		0x08	/* ring resources allocated */
#define ALDER_EDMA_FLAG_NAPI		0x10	/* netif_napi_add() done */
#define ALDER_EDMA_FLAG_IRQ		0x20	/* IRQ lines requested */

/* ---------------------------------------------- ring-record extensions */

/*
 * WP1's four 0x40-byte overlays are correct; these accessors name the
 * vendor fields that live inside their pad bytes.
 *
 * NOTE: the setup flags byte at +0x2e belongs to the *txdesc* record (the
 * instruction at edma_hw_init_res+0x460 reads txdesc+46).  WP1's comment
 * places it on the txcmpl overlay; do not rely on txcmpl.flags.
 */
static inline u16 *alder_edma_txdesc_consumer(struct alder_edma_txdesc_ring *r)
{
	return (u16 *)((u8 *)r + 0x2a);
}

static inline u16 *alder_edma_txdesc_cached_producer(
	struct alder_edma_txdesc_ring *r)
{
	return (u16 *)((u8 *)r + 0x2c);
}

static inline u8 *alder_edma_txdesc_flags(struct alder_edma_txdesc_ring *r)
{
	return (u8 *)((u8 *)r + 0x2e);
}

static inline u8 *alder_edma_txdesc_switched(struct alder_edma_txdesc_ring *r)
{
	return (u8 *)((u8 *)r + 0x2f);
}

static inline u16 *alder_edma_rxdesc_cached_consumer(
	struct alder_edma_rxdesc_ring *r)
{
	return (u16 *)((u8 *)r + 0x32);
}

/*
 * WP1 layout defect: struct alder_edma_rxfill_ring declares
 *	u16 pad_18; u16 entries;
 * where the comment says entries is at +0x1c, but the declaration places it
 * at +0x1a.  The vendor writes the rxfill entry count at +0x1c.  The struct
 * is frozen, so use this accessor (and never rec->entries on an rxfill
 * record).  The assert proves the WP1 layout for future maintainers.
 */
static inline u16 *alder_edma_rxfill_entries(struct alder_edma_rxfill_ring *r)
{
	return (u16 *)((u8 *)r + 0x1c);
}

static_assert(offsetof(struct alder_edma_txdesc_ring, entries) == 0x28);
static_assert(offsetof(struct alder_edma_txcmpl_ring, entries) == 0x18);
static_assert(offsetof(struct alder_edma_rxfill_ring, entries) == 0x1a);
static_assert(offsetof(struct alder_edma_rxdesc_ring, rxfill) == 0x08);
static_assert(offsetof(struct alder_edma_rxdesc_ring, entries) == 0x30);

/* Descriptor entry sizes (vendor). */
#define ALDER_EDMA_TXDESC_DESC_SIZE	0x20	/* ring buffer, WP7 writes */
#define ALDER_EDMA_TXCMPL_DESC_SIZE	0x10	/* hardware completion */
#define ALDER_EDMA_RXFILL_DESC_SIZE	0x10
#define ALDER_EDMA_RXDESC_DESC_SIZE	0x20	/* hardware status */

/* ---------------------------------------------------- leading region map */

#define ALDER_EDMA_VENDOR_NAPI_STRIDE	0x188
#define ALDER_EDMA_VENDOR_NAPI_SLOTS	4
#define ALDER_EDMA_LEAD_NETDEVS		6

#define ALDER_EDMA_LEAD_NETDEV_OFF	0x620
#define ALDER_EDMA_LEAD_NODE_OFF	0x650
#define ALDER_EDMA_LEAD_PDEV_OFF	0x658
#define ALDER_EDMA_LEAD_PHYS_OFF	0x660
#define ALDER_EDMA_LEAD_BASE_OFF	0x668
#define ALDER_EDMA_LEAD_REGION_OFF	0x670

/* Buffer tables inside edma_hw (see the map above). */
#define ALDER_EDMA_RXDESC_BUF_BASE	0x680
#define ALDER_EDMA_TXDESC_BUF_BASE	0x10680
#define ALDER_EDMA_TXDESC_PORT_BASE	0x20680
#define ALDER_EDMA_BUF_SLOTS_PER_RING	0x800

struct alder_edma_hw_lead {
	u8			vendor_napi[0x620];
	struct net_device	*netdev[ALDER_EDMA_LEAD_NETDEVS];
							/* +0x620 */
	struct device_node	*node;			/* +0x650 */
	struct platform_device	*pdev;			/* +0x658 */
	u32			phys;			/* +0x660 */
	u32			pad_664;
	void __iomem		*base;			/* +0x668 */
	struct resource		*region;		/* +0x670 */
	u8			pad_678[0x680 - 0x678];
};
static_assert(sizeof(struct alder_edma_hw_lead) == 0x680);
static_assert(sizeof(struct alder_edma_hw_lead) <= sizeof(struct alder_edma_hw));
static_assert(offsetof(struct alder_edma_hw_lead, netdev) == 0x620);
static_assert(offsetof(struct alder_edma_hw_lead, node) == 0x650);
static_assert(offsetof(struct alder_edma_hw_lead, pdev) == 0x658);
static_assert(offsetof(struct alder_edma_hw_lead, phys) == 0x660);
static_assert(offsetof(struct alder_edma_hw_lead, base) == 0x668);
static_assert(offsetof(struct alder_edma_hw_lead, region) == 0x670);
/* Tie the overlay to WP1's named fields. */
static_assert(offsetof(struct alder_edma_hw, pdev) ==
	      offsetof(struct alder_edma_hw_lead, pdev));
static_assert(offsetof(struct alder_edma_hw, field_668) ==
	      offsetof(struct alder_edma_hw_lead, base));

static inline struct alder_edma_hw_lead *
alder_edma_lead(struct alder_edma_hw *hw)
{
	return (struct alder_edma_hw_lead *)(void *)hw;
}

/*
 * Buffer-table slot accessors.  ring_index is the zero-based position of
 * the record in its kmalloc ring array (rec->index - <ring>.start).
 */
static inline void **alder_edma_rxdesc_buf_slot(struct alder_edma_hw *hw,
						u32 ring_index, u32 slot)
{
	return (void **)((u8 *)hw + ALDER_EDMA_RXDESC_BUF_BASE) +
		(ring_index * ALDER_EDMA_BUF_SLOTS_PER_RING + slot);
}

static inline void **alder_edma_txdesc_buf_slot(struct alder_edma_hw *hw,
						u32 ring_index, u32 slot)
{
	return (void **)((u8 *)hw + ALDER_EDMA_TXDESC_BUF_BASE) +
		(ring_index * ALDER_EDMA_BUF_SLOTS_PER_RING + slot);
}

static inline u8 *alder_edma_txdesc_port_slot(struct alder_edma_hw *hw,
					      u32 ring_index, u32 slot)
{
	return (u8 *)hw + ALDER_EDMA_TXDESC_PORT_BASE +
		ring_index * ALDER_EDMA_BUF_SLOTS_PER_RING + slot;
}

/* ------------------------------------------------- EDMA register blocks */

/*
 * Per-ring register blocks, all at (ring id * 0x1000) + offset:
 *	txdesc  0x1004 producer, 0x1008 consumer, 0x100c entries,
 *		0x1010 IRQ enable, 0x1014 shadow address,
 *		(ring + 1) * 0x1000: descriptor base address
 *	txcmpl  0x7900c entries, 0x79010 moderation, 0x79014 producer,
 *		0x99004 IRQ status, 0x99008 coalesce/ack, 0x9900c control,
 *		(ring + 0x79) * 0x1000: descriptor base address
 *	rxfill  0x29004 producer, 0x29008 consumer, 0x2900c entries,
 *		0x29018 burst, 0x2901c IRQ enable,
 *		0x31004 IRQ status, 0x31008 ack,
 *		(ring + 0x29) * 0x1000: descriptor base address
 *	rxdesc  0x39004/0x39008 producer/consumer, 0x3900c entries,
 *		0x39014 moderation, 0x39018 IRQ enable, 0x39028 shadow,
 *		0x59004 IRQ status, 0x59008 coalesce/ack, 0x5900c control,
 *		(ring + 0x39) * 0x1000: descriptor base address
 */
#define ALDER_EDMA_TXDESC_BASE_OFF	0x1000
#define ALDER_EDMA_TXCMPL_BASE_OFF	0x79000
#define ALDER_EDMA_RXFILL_BASE_OFF	0x29000
#define ALDER_EDMA_RXDESC_BASE_OFF	0x39000

/* ------------------------------------------------------- NAPI context */

#define ALDER_EDMA_NAPI_CTX_COUNT	4

/*
 * 6.18 NAPI store (vendor kept four struct napi_struct at edma_hw+0x000;
 * 0x1f0 bytes each does not fit the vendor stride of 0x188).
 */
struct napi_struct *alder_edma_napi_ctx(unsigned int cpu);

/* --------------------------------------- session / IRQ / ring entry points */

int edma_session_init(struct alder_edma_hw *hw, struct net_device *netdev);
void edma_session_cleanup(struct alder_edma_hw *hw);
int edma_session_prepare(struct alder_edma_hw *hw);
void edma_session_unprepare(struct alder_edma_hw *hw);
void edma_hw_cleanup_res(struct alder_edma_hw *hw);

/*
 * WP7 ring workers referenced by edma_hw_init_res() (clean_tx/clean_rx
 * function pointers at +0x22ff0/+0x22ff8) and by edma_napi().
 */
int edma_clean_tx(struct alder_edma_hw *hw,
		  struct alder_edma_txcmpl_ring *ring);
unsigned int edma_clean_rx(struct alder_edma_hw *hw,
			   struct alder_edma_rxdesc_ring *ring,
			   unsigned int budget);

/* ------------------------------------- WP4/WP5 helpers consumed by WP6 */
/* Signatures must match WP4's alder_adpt_hppe.c / alder_ppe_core.c. */
int adpt_hppe_ucast_priority_class_set(u32 cls, u32 prio, u32 val);
int adpt_hppe_ucast_hash_map_set(u32 map, u32 idx, u8 val);
void ppe_release_sfp(struct switch_mac *mac);

/* ------------------------------------------- MDIO section helper API
 *
 * Vendor state shared with WP2.  WP2's mdio_init() must assign the GPIO
 * descriptors and initialise the hrtimer; its mdio_section_read/write and
 * bulk paths must call the helpers below (recovered from FUN_00105fd8,
 * FUN_00106060, FUN_00106088, FUN_001060b0, FUN_001060dc, FUN_001060e0,
 * FUN_00106110, FUN_00106180 and FUN_001061c0).
 */
#include <linux/hrtimer.h>

struct alder_mdio_section_cmd {
	u16	flags;	/* bits3-7 phy, bit1 MMD, bit2 no-data-phase */
	u16	reg;	/* address-phase register / MMD data */
	u16	data;	/* clause-22 write data continuation */
};

extern struct hrtimer alder_mdio_section_timer;	/* DAT_0013dcd8 */
extern struct alder_mdio_section_cmd *alder_mdio_section_cur;
						/* DAT_0013dd18 */
extern u32 alder_mdio_section_retry;		/* DAT_0013dd20 */
extern struct gpio_desc *alder_mdio_phy_reset_gpiod;	/* DAT_0013dcc8 */
extern struct gpio_desc *alder_mdio_switch_reset_gpiod;	/* DAT_0013dcd0 */

int alder_mdio_wait_busy(void);
void alder_mdio_phy_reset_set(int value);
void alder_mdio_switch_reset_set(int value);
int alder_mdio_lock_cmpxchg(int *lock, int expected);
void alder_mdio_lock_barrier(void);
void alder_mdio_timer_rearm(void);
void alder_mdio_cmd_data(u32 phy, u32 reg, u32 data);
void alder_mdio_cmd_addr(u32 phy, u32 reg);
void alder_mdio_cmd_exec(void);

#endif /* _ALDER_EDMA_H */
