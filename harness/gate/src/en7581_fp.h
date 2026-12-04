/* SPDX-License-Identifier: GPL-2.0 */
/*
 * en7581_fp.h - internal ABI of the Airoha EN7581 fast-path backend.
 *
 * This header is the frozen internal contract for the WP2..WP5 wave that
 * follows the foundation (WP0+WP1).  Field ownership is marked per member:
 *
 *	[F]  foundation, written by en7581_main.c / en7581_dts.c /
 *	     en7581_hw.c; other WPs may read.
 *	[2]  WP2  en7581_qdma.c / en7581_ring.c
 *	[3]  WP3  en7581_txrx.c / en7581_stats.c
 *	[4]  WP4  en7581_gsw.c / en7581_switch_ops.c
 *	[5]  WP5  en7581_dp.c / en7581_phy.c
 *
 * The backend binds to the frozen recovered modules through their existing
 * headers only:
 *   switch.h      switch_type registry, alloc_switchdev(), switch_init_of(),
 *                 switch_start/stop/cleanup(), switch_tx/switch_rx_fast(),
 *                 master/port netdev ops helpers;
 *   fwdfast.h     fp_buf, skb_bin_alloc_buffer/free_buffer/request, fast_path_*.
 * It never includes phy_helper.h: the phy_helper ABI used here is the
 * struct switch_phy_ops layout already declared in switch.h plus the single
 * data symbol phy_default_ops (layout-compatible, 0x50 bytes).
 */
#ifndef _EN7581_FP_H
#define _EN7581_FP_H

#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/bitops.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/of.h>
#include <linux/of_net.h>
#include <linux/phy.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/platform_device.h>
#include <linux/reset.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/percpu.h>

#include "switch.h"
#include "fwdfast.h"
#include "en7581_regs.h"
#include "en7581_gsw_regs.h"

#define EN7581_FP_NAME			"en7581_fp"

/* Backend scale, from the design (section 8.4 / 9.4). */
#define EN7581_NUM_QDMA			2
#define EN7581_NUM_TX_RING		32
#define EN7581_NUM_RX_RING		32
#define EN7581_NUM_TX_IRQ		2
#define EN7581_NUM_IRQ_BANKS		4
#define EN7581_NUM_GDM			4

#define EN7581_TX_BUFFER_COUNT		0x800	/* power of two, switch.h */
#define EN7581_L2MTU_MAX		9198
#define EN7581_DEFAULT_L2MTU		0x640
#define EN7581_WATCHDOG_TIMEO		500	/* jiffies, same as alder */
#define EN7581_NUM_SWITCH_QUEUES	4
#define EN7581_SKB_BIN_HEADROOM		0x52

/* Switch/DTS contract: frozen switch_init_of() resolves type 51/variant 39
 * from the "rb,switch-mt7531ae" entry in switch/switch_type.c. */
#define EN7581_SWITCH_TYPE_ID		51
#define EN7581_SWITCH_TYPE_VARIANT	39

/* Resource-container compatibles (design section 10.1). */
#define EN7581_DT_ETH_COMPATIBLE	"rb,eth-en7581-fp"
#define EN7581_DT_SWITCH_COMPATIBLE	"rb,switch-mt7531ae"
#define EN7581_DT_GDM_COMPATIBLE	"airoha,eth-mac"
#define EN7581_DT_GDM_PORT_COMPATIBLE	"airoha,eth-port"

/* MDIO addresses on the GSW internal bus (design section 3). */
#define EN7581_GSW_PHY2_ADDR		10
#define EN7581_GSW_PHY3_ADDR		11
#define EN7581_GSW_PHY4_ADDR		12
#define EN7581_GDM4_PHY_ADDR		15

/* Reserved-memory window names consumed by WP2 for the HW-forward queues. */
#define EN7581_QDMA0_BUF_NAME		"qdma0-buf"
#define EN7581_QDMA1_BUF_NAME		"qdma1-buf"

/* Backend state bits (en7581_fp.state). */
enum en7581_fp_state {
	EN7581_STATE_DT_PARSED,		/* dts.c parsed the node tree */
	EN7581_STATE_HW,		/* resets released + FE initialized */
	EN7581_STATE_QDMA,		/* WP2 init ran */
	EN7581_STATE_GSW,		/* WP4 GSW init ran */
	EN7581_STATE_MASTER,		/* switch0 registered */
	EN7581_STATE_SWITCH_INIT,	/* switch_init_of() succeeded */
	EN7581_STATE_SWITCH_STARTED,	/* switch_start() ran outside RTNL */
	EN7581_STATE_OPEN,		/* switch0 ndo_open succeeded */
};

/* --------------------------------------------------------------- DT/CPU */

/*
 * struct en7581_dt_phy - one PHY described in DT.
 *
 * [F] parsed from the ethernet node's mdio container (or, for the interim
 * PONWRT board DT, from the switch node's mdio container).  WP4 uses
 * addr/phandle for the GSW internal PHY ops choice; WP5 uses the GDM4
 * EN8811H entry.
 */
struct en7581_dt_phy {
	struct device_node	*np;		/* [F] reference held */
	u32			addr;		/* [F] mdio reg */
	u32			devad;		/* [F] C45 devad, 0 for C22 */
	phy_interface_t		mode;		/* [F] phy-mode */
	bool			present;	/* [F] */
};

/*
 * struct en7581_gdm - one FE GDM MAC described by DT.
 *
 * [F] populated by en7581_dts.c.  WP5 creates one netdev per present GDM
 * (eth0 = GDM1, eth1 = GDM4 port 0, eth5 = GDM2 in WP8) and uses mac[] for
 * REG_FE_LAN_MAC_H; WP2 uses id for the TX descriptor FPORT and source
 * decode.
 */
struct en7581_gdm {
	u32			id;		/* [F] 1..4 (DT reg) */
	struct device_node	*np;		/* [F] reference held */
	u8			mac[ETH_ALEN];	/* [F] */
	bool			mac_valid;	/* [F] */
	bool			present;	/* [F] enabled node */
	bool			pon;		/* [F] airoha,pon-data-path */
	phy_interface_t		mode;		/* [F] */
	struct en7581_dt_phy	phy;		/* [F] resolved phy-handle */
};

/* One reserved-memory window (parsed but not mapped). */
struct en7581_memwin {
	phys_addr_t		base;		/* [F] */
	resource_size_t		size;		/* [F] */
	bool			present;	/* [F] */
};

/*
 * struct en7581_switch_cfg - the frozen switch data node.
 *
 * [F] The node is found through the ethernet node's "switch" phandle, with
 * a switch_find_node() fallback for the interim DT.  swnp is a reference.
 */
struct en7581_switch_cfg {
	struct device_node	*np;		/* [F] */
	const u32		*data;		/* [F] {id, variant} match data */
	bool			present;	/* [F] */
	void __iomem		*base;		/* [F] GSW 0x8000 window */
	resource_size_t		size;		/* [F] */
	struct resource		res;		/* [F] */
	struct reset_control	*rst;		/* [F] EN7581_GSW_RST */
	u8			mac[ETH_ALEN];	/* [F] switch node MAC/seed */
	bool			mac_valid;	/* [F] */
};

/* ---------------------------------------------------------------- rings */

/*
 * struct en7581_tx_buf - per TX descriptor bookkeeping.
 *
 * [3] The mover stores the exact tagged fp_buf word handed in by
 * packet_hook so TX completion can release the allocation base through
 * skb_bin_free_buffer(fp_buf_addr(&fpb)).  base is the skb_bin allocation
 * base (frame data starts at base + 0x40).
 */
struct en7581_tx_buf {
	struct fp_buf		fpb;		/* exact tagged word to free */
	void			*base;		/* skb_bin allocation base */
	dma_addr_t		dma;		/* dma_map_single result */
	u16			len;		/* mapped length */
	u8			port;		/* GSW source/egress port */
	u8			tpid;		/* 0/1/2 */
};

/*
 * struct en7581_tx_ring - one QDMA TX ring.
 *
 * [2] allocates; [3] enqueues/completes under lock.  ndesc is always
 * EN7581_TX_DSCP_NUM and a power of two; head/tail are free-running u16
 * indices modulo ndesc.
 */
struct en7581_tx_ring {
	struct en7581_qdma_desc	*desc;		/* coherent ring */
	dma_addr_t		desc_dma;
	struct en7581_tx_buf	*bufs;
	u16			ndesc;
	u16			head;		/* producer */
	u16			tail;		/* consumer */
	u32			queued;
	spinlock_t		lock;
};

/*
 * struct en7581_rx_buf - per RX descriptor bookkeeping.
 *
 * [3] base is the skb_bin_alloc_buffer() result; the frame is DMA-mapped
 * from base + EN7581_RX_DATA_OFFSET (0x40).  The port tag for GSW frames is
 * written at base + 0x3f before switch_rx_fast().
 */
#define EN7581_RX_DATA_OFFSET	0x40
#define EN7581_RX_TAG_OFFSET	0x3f

struct en7581_rx_buf {
	void			*base;
	dma_addr_t		dma;
	u16			map_len;
};

/*
 * struct en7581_rx_ring - one QDMA RX ring.
 *
 * [2] allocates/fills; [3] polls.  napi is registered on the backend's
 * dummy napi_dev, one per RX ring, exactly like the upstream driver.
 */
struct en7581_rx_ring {
	struct en7581_qdma_desc	*desc;
	dma_addr_t		desc_dma;
	struct en7581_rx_buf	*bufs;
	u16			ndesc;
	u16			head;
	u16			tail;
	struct napi_struct	napi;
	bool			napi_added;
};

/* TX completion queue (2 per QDMA, 4-byte ring index entries). */
struct en7581_tx_irq {
	u32			*q;
	dma_addr_t		dma;
	u32			size;
	struct napi_struct	napi;
	bool			napi_added;
};

/*
 * struct en7581_qdma - one QDMA block (qdma0 = LAN, qdma1 = PON/WP8).
 *
 * [2] owns allocation/IRQ/NAPI; [3] owns the movers.  irqmask mirrors the
 * last value written to REG_INT_ENABLE(bank, reg).
 */
struct en7581_qdma {
	struct en7581_fp	*fp;
	void __iomem		*base;
	struct en7581_rx_ring	rx[EN7581_NUM_RX_RING];
	struct en7581_tx_ring	tx[EN7581_NUM_TX_RING];
	struct en7581_tx_irq	tx_irq[EN7581_NUM_TX_IRQ];
	u32			irqmask[EN7581_NUM_IRQ_BANKS][5];
};

/* ------------------------------------------------------- resource owner */

/*
 * struct en7581_fp - the backend's single per-board instance.
 *
 * One EN7581 per system; en7581_fp points at the probe-created object and
 * is cleared on remove.  Lock order: fp->gsw_lock protects indirect GSW
 * register sequences; each ring has its own lock; fp->lock protects
 * lifecycle flags only.
 */
struct en7581_fp {
	struct device		*dev;		/* [F] platform device */
	struct platform_device	*pdev;		/* [F] */

	void __iomem		*fe_base;	/* [F] FE window */
	struct resource		fe_res;		/* [F] */
	void __iomem		*qdma_base[EN7581_NUM_QDMA];	/* [F] */
	struct resource		qdma_res[EN7581_NUM_QDMA];	/* [F] */
	struct en7581_memwin	qdma_buf[EN7581_NUM_QDMA];	/* [F] */

	struct reset_control_bulk_data rsts[3];		/* [F] fe/pdma/qdma */
	struct reset_control_bulk_data xsi_rsts[4];	/* [F] hsi/xfp */

	struct en7581_switch_cfg sw;		/* [F] */
	struct en7581_gdm	gdm[EN7581_NUM_GDM];	/* [F] */
	struct en7581_dt_phy	mdio_phys[EN7581_GSW_NUM_PHYS + 4]; /* [F] */
	unsigned int		nr_mdio_phys;	/* [F] */

	struct net_device	*master;	/* [F] switch0 */
	struct switch_mac	*mac;		/* [F] netdev_priv(master) */
	struct net_device	*eth_gdm[EN7581_NUM_GDM]; /* [5] eth0 (GDM1), eth1 (GDM4) */
	/*
	 * [5] eth5 = GDM2, WP8-lite PON netdev.  Deliberately kept out of
	 * eth_gdm[]: en7581_update_fp_stats() walks that array and would bind
	 * packet_hook fast-path stats to a port that has no data path
	 * (MERGE_DESIGN 3.3 item 1).
	 */
	struct net_device	*pon_dev;

	struct en7581_qdma	qdma[EN7581_NUM_QDMA];	/* [2] */

	struct mutex		lock;		/* [F] lifecycle */
	spinlock_t		gsw_lock;	/* [4] indirect regs/MDIO */
	spinlock_t		mdio_lock;	/* [4] C22/C45 IAC */

	unsigned long		state;		/* [F] enum en7581_fp_state */
	unsigned long		stats_stamp;	/* [3] jiffies throttle */

	/*
	 * [C1] Port-mirroring state (type->set_mirror / set_mirror_port).
	 * Bitmaps of the user ports whose PCR currently carries PORT_RX_MIR
	 * or PORT_TX_MIR; guarded by gsw_lock.  Kept here so the state
	 * survives across 0x89F5 ioctls and mirrors the upstream
	 * mt7530_priv.mirror_rx/mirror_tx bookkeeping.
	 */
	u32			mirror_rx;
	u32			mirror_tx;

	struct device_node	*napi_node;	/* [2] dummy napi netdev */
};

extern struct en7581_fp *en7581_fp;

/* ------------------------------------------------------------- regmaps */

static inline u32 en7581_fe_rr(struct en7581_fp *fp, u32 off)
{
	return readl(fp->fe_base + off);
}

static inline void en7581_fe_wr(struct en7581_fp *fp, u32 off, u32 val)
{
	writel(val, fp->fe_base + off);
}

static inline u32 en7581_fe_rmw(struct en7581_fp *fp, u32 off, u32 mask,
				u32 val)
{
	val |= en7581_fe_rr(fp, off) & ~mask;
	en7581_fe_wr(fp, off, val);
	return val;
}

static inline u32 en7581_fe_get(struct en7581_fp *fp, u32 off, u32 mask)
{
	return FIELD_GET(mask, en7581_fe_rr(fp, off));
}

static inline u32 en7581_qdma_rr(struct en7581_qdma *q, u32 off)
{
	return readl(q->base + off);
}

static inline void en7581_qdma_wr(struct en7581_qdma *q, u32 off, u32 val)
{
	writel(val, q->base + off);
}

static inline u32 en7581_qdma_rmw(struct en7581_qdma *q, u32 off, u32 mask,
				  u32 val)
{
	val |= en7581_qdma_rr(q, off) & ~mask;
	en7581_qdma_wr(q, off, val);
	return val;
}

/* Raw GSW window access; callers hold fp->gsw_lock for read-modify-write. */
static inline u32 en7581_gsw_rr(struct en7581_fp *fp, u32 off)
{
	return readl(fp->sw.base + off);
}

static inline void en7581_gsw_wr(struct en7581_fp *fp, u32 off, u32 val)
{
	writel(val, fp->sw.base + off);
}

static inline u32 en7581_gsw_rmw(struct en7581_fp *fp, u32 off, u32 mask,
				 u32 val)
{
	val |= en7581_gsw_rr(fp, off) & ~mask;
	en7581_gsw_wr(fp, off, val);
	return val;
}

/* ---------------------------------------------------- foundation (WP1) */

/* en7581_main.c */
int en7581_master_open(struct net_device *dev);
int en7581_master_stop(struct net_device *dev);
int en7581_master_change_l2mtu(struct net_device *dev, int new_l2mtu);
int en7581_master_siocdevprivate(struct net_device *dev, struct ifreq *ifr,
				 void __user *data, int cmd);
int en7581_master_eth_ioctl(struct net_device *dev, struct ifreq *ifr,
			    int cmd);
void en7581_init_port_stats(struct switch_mac *mac);
void en7581_update_fp_stats(struct switch_mac *mac);

/* en7581_dts.c */
int en7581_dts_parse(struct en7581_fp *fp);
void en7581_dts_cleanup(struct en7581_fp *fp);

/* en7581_hw.c */
int en7581_hw_reset(struct en7581_fp *fp);
int en7581_fe_init(struct en7581_fp *fp);
int en7581_hw_init(struct en7581_fp *fp);
void en7581_hw_cleanup(struct en7581_fp *fp);
void en7581_gdm_set_fwd_cfg(struct en7581_fp *fp, u32 gdm, u32 pse_port);
void en7581_gdm_set_frame_size(struct en7581_fp *fp, u32 gdm, u32 frame_len);
int en7581_gdm_set_mac(struct en7581_fp *fp, u32 gdm, const u8 *addr);

/* --------------------------------------------------- WP2..WP5 entry points */
/*
 * Each symbol below has exactly one strong definition in the owning WP's
 * translation unit; the interim weak WIP stubs were removed in the
 * canonical assembly.
 *
 * WP2 (qdma/rings)
 */
int en7581_qdma_init(struct en7581_fp *fp);
void en7581_qdma_cleanup(struct en7581_fp *fp);
int en7581_qdma_start(struct en7581_fp *fp);
void en7581_qdma_stop(struct en7581_fp *fp);

/* WP3 (movers/stats) */
int en7581_tx_skb(struct net_device *dev, struct sk_buff *skb);
int en7581_tx_fast(struct net_device *dev, struct fp_buf *fpb);
int en7581_tx_commit(struct net_device *dev);
void en7581_stats_update(struct switch_mac *mac);

/* WP4 (GSW/switch ops) */
int en7581_gsw_init(struct en7581_fp *fp);
void en7581_gsw_cleanup(struct en7581_fp *fp);
int en7581_gsw_mdio_read(struct en7581_fp *fp, int phy, int reg);
void en7581_gsw_mdio_write(struct en7581_fp *fp, int phy, int reg, int val);
/* WP12-D: bridge-matrix port audit and read-only debugfs observability. */
void en7581_gsw_validate_ports(struct switch_mac *mac);
void en7581_gsw_debugfs_init(struct en7581_fp *fp);
void en7581_gsw_debugfs_exit(void);
/* QEMU-only seam (wp12c4 MDB gate); never called on the board path. */
void en7581_gsw_qemu_set_fp(struct en7581_fp *fp);


/* WP5 (data plane/phy) */
int en7581_dp_init(struct en7581_fp *fp);
void en7581_dp_cleanup(struct en7581_fp *fp);
int en7581_dp_open(struct en7581_fp *fp);
void en7581_dp_stop(struct en7581_fp *fp);
int en7581_phy_init(struct en7581_fp *fp);
void en7581_phy_cleanup(struct en7581_fp *fp);

/*
 * WP8-lite: register the GDM2 PON netdev eth5 (carrier permanently off, no
 * QDMA1/GDM2 data path).  The caller must hold RTNL; en7581_probe() calls
 * this after switch_init_of() so eth0/eth1 and the switch ports eth2..eth4
 * already own their names.  Returns 0 when the PON node is absent (one
 * warning, Ethernet fast path continues) and an error only for a real
 * failure (name collision, allocation/registration).
 */
int en7581_dp_create_pon(struct en7581_fp *fp);

/* ------------------------------------------------------------- WP4 ABI */

/*
 * The switch_type instance and its queue map.  WP0 ships a weak skeleton
 * instance (id 51) so switch_init_of() can resolve the family before WP4
 * lands; WP4 replaces it with the fully populated strong instance.
 * en7581_queue_map is a strong foundation definition (five 16-byte
 * records: {port,queue} x4 then the 0xffff sentinel record).
 */
extern struct switch_type en7581_switch_type;
extern const u16 en7581_queue_map[];

/* phy_helper data symbol consumed by the switch_phy_ops default chain.
 * struct switch_phy_ops and struct phy_ops are both 0x50 bytes with
 * base/default_ops in the first slot (switch.h documents the equivalence),
 * so the strong reference is type-compatible.
 */
extern struct switch_phy_ops phy_default_ops;

#endif /* _EN7581_FP_H */
