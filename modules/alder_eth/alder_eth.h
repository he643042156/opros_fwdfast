/* SPDX-License-Identifier: GPL-2.0 */
/*
 * alder_eth.h - shared definitions for the ported MikroTik alder_eth.ko
 *
 * Vendor: RouterOS 7.26beta7, Linux 5.6.3, arm64, "Qualcomm ipq95xx
 * (Alder and Bells) NSS Driver".  Target: Linux 6.18.60, board
 * XG-040G-MD (IPQ9574 / Alder).
 *
 * WP1 owns this header.  The layout notes below were recovered from the
 * vendor module's .data/.bss use and from the Ghidra pseudocode dump; every
 * structure that had a recoverable vendor extent carries a size assert so a
 * later WP cannot silently slide an offset.
 *
 * Address-space reminder (Ghidra image base 0x100000):
 *	.text          0x100390 + nm offset
 *	.rodata        0x115828 + nm offset
 *	.data          0x1180a8 + nm offset
 *	.bss           0x11ab40 + nm offset
 */
#ifndef _ALDER_ETH_H
#define _ALDER_ETH_H

#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/sizes.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/of_address.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio.h>
#include <linux/gpio/consumer.h>
#include <linux/ioport.h>
#include <linux/ktime.h>
#include <linux/netdevice.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/workqueue.h>

#include "alder_compat.h"

struct switch_mac;
struct alder_edma_hw;

/* ------------------------------------------------------------ board bits */

/*
 * g_board_info bits.  The low bits come from the vendor's hardware-config
 * table (get_hcfg(0x17,0) row); the two high bits are detected from the
 * machine compatible.  0x01000000 is set at runtime when MDIO reports PHY id
 * 0x4dd180 (Qualcomm Manhattan port).
 */
#define ALDER_BOARD_AL6006		0x00000001u
#define ALDER_BOARD_AL6011		0x00000002u
#define ALDER_BOARD_AL660		0x00000004u
#define ALDER_BOARD_CRS830		0x00000008u
#define ALDER_BOARD_MA53		0x00000400u
#define ALDER_BOARD_MA53M		0x00000800u
#define ALDER_BOARD_NAPA_MASK		0x00000c00u	/* ma53 | ma53m */
#define ALDER_BOARD_ANY			0x00008000u
#define ALDER_BOARD_RT_MANHATTAN_PORT	0x01000000u
#define ALDER_BOARD_IPQ9574		0x10000000u
#define ALDER_BOARD_IPQ5332		0x20000000u
#define ALDER_BOARD_PLATFORM_MASK	0x30000000u

/*
 * Board-bit aliases used by the hardware code.  Kept next to the table bits
 * so a reader can map an "if (g_board_info & X)" back to the row.
 */
#define ALDER_BOARD_MV88X3540_PORT6	ALDER_BOARD_AL6006	/* bit0 */
#define ALDER_BOARD_QCA81XX_PORT6	ALDER_BOARD_AL660	/* bit2 */
#define ALDER_BOARD_AIROHA_PORTS14	ALDER_BOARD_CRS830	/* bit3 */
#define ALDER_BOARD_MDIO_RESET_GPIO	ALDER_BOARD_MA53M	/* bit11 */

/* Vendor init progress flags, bss DAT_0011abb4. */
#define ALDER_INIT_PLATFORM		0x00100000u
#define ALDER_INIT_EDMA			0x01000000u
#define ALDER_INIT_MDIO			0x10000000u

/* ------------------------------------------------------- platform descriptor */

/*
 * struct alder_ipq_desc - per-platform constants template.
 *
 * Vendor .data objects: alder at .data+0x08 (ipq_get_alder 0x100950),
 * miami at .data+0x30 (ipq_get_miami 0x100960).  Both are 0x28 bytes.  The
 * global `ipq` pointer (bss+0x20) is re-selected after board detection.
 *
 * The field names follow the observed use:
 *	+0x00  uniphy count; uniphy_init() loops uniphy_mac_mode_init(0..n-1)
 *	+0x04  1-based port count; bounds data-plane array, port loops and all
 *	       mdio port-id helpers.  Vendor values: alder 6, miami 2.
 *	+0x08  ppe_init loop bound (0..N-1); exact SSDK meaning not recovered
 *	+0x0c  boundary used with +0x10 to classify a port range; exact
 *	       meaning not recovered (alder 13, miami 9)
 *	+0x10  second boundary (alder 8, miami 8)
 *	+0x14  default frame length written to PPE 0x600290 (alder 0x60e,
 *	       miami 0x168)
 *	+0x18  max rxdesc ring id      (alder 24, miami 16)
 *	+0x1c  max rxfill ring id      (alder 8,  miami 8)
 *	+0x20  max txcmpl ring id      (alder 32, miami 24)
 *	+0x24  max txdesc ring id      (alder 32, miami 24)
 */
struct alder_ipq_desc {
	u32 uniphy_num;
	u32 port_num;
	u32 field_08;
	u32 field_0c;
	u32 field_10;
	u32 frame_len;
	u32 rxdesc_ring_max;
	u32 rxfill_ring_max;
	u32 txcmpl_ring_max;
	u32 txdesc_ring_max;
};
static_assert(sizeof(struct alder_ipq_desc) == 0x28);

/* ----------------------------------------------------------- per-port state */

/*
 * struct alder_port_info - one 8-byte vendor per-port record.
 *
 * Vendor array: glb+0x18, indexed by (port_id - 1), port ids 1..6.
 *	+0  s32 link/speed snapshot (initialised -1)
 *	+4  u8  port state / mac-mode class (0, 1 or 2)
 *	+5  u8  MDIO PHY address (initialised 0xff; -1 means "no PHY")
 *	+6  u8  flags: bit0 trunk port, bit1 SFP, bits4-5 mux/mode
 *	+7  pad
 */
struct alder_port_info {
	union {
		struct {
			s32 link;
			u8 state;
			u8 phy_addr;
			u8 flags;
			u8 pad_07;
		};
		u64 raw;
	};
};
static_assert(sizeof(struct alder_port_info) == 0x8);

/* ------------------------------------------------------- global driver state */

/*
 * struct alder_glb - vendor global `glb` (.bss offset 0x28, size 0x48).
 *
 * The vendor overlaps the header fields with a 7-entry per-port array that
 * starts at +0x10: entry 0 aliases bm_tick_mode/acl_rfs and is not used as a
 * port, entries 1..6 are the per-port records and are addressed as
 * glb.port[port_id-1].  This is intentional vendor layout (the module-init
 * loop initialises six slots starting at +0x10), so it is reproduced with a
 * union and documented instead of "cleaned up".
 */
struct alder_glb {
	struct clk		*cmn_ahb_clk;	/* +0x00 */
	u8			switch_mac_mode[3];	/* +0x08: mode, mode1, mode2 */
	u8			pad_0b;
	u8			tm_tick_mode;	/* +0x0c */
	u8			pad_0d[3];
	union {
		struct {
			u8	bm_tick_mode;	/* +0x10 */
			u8	pad_11[3];
			u8	acl_rfs;	/* +0x14 */
			u8	pad_15[3];
		};
		struct alder_port_info port_zero;	/* +0x10 alias */
	};
	struct alder_port_info	port[6];	/* +0x18: ports 1..6 */
};
static_assert(sizeof(struct alder_glb) == 0x48);
static_assert(offsetof(struct alder_glb, cmn_ahb_clk) == 0x00);
static_assert(offsetof(struct alder_glb, switch_mac_mode) == 0x08);
static_assert(offsetof(struct alder_glb, tm_tick_mode) == 0x0c);
static_assert(offsetof(struct alder_glb, port_zero) == 0x10);
static_assert(offsetof(struct alder_glb, port) == 0x18);

/* --------------------------------------------------------- ioremap handles */

/*
 * struct alder_ioregs - vendor global `g_ioregs` (.bss offset 0x78, 0x58 B).
 *
 * Recovered from uniphy_init(), mdio_init() and the PPE accessors:
 *	+0x00  PPE/ess-switch physical base and size; +0x10 ioremap VA
 *	+0x18  ess-uniphy physical base and size; +0x28 ioremap VA
 *	+0x30  MDIO ioremap VA
 *	+0x38  nsscc physical base and size; +0x48 ioremap VA
 *	+0x50  constant 0x01800000 set by uniphy_init (GCC-ish window)
 *
 * The physical/size fields are written with 64-bit stores even though the
 * DT value is a 32-bit cell; the upper halves stay zero.
 */
struct alder_ioregs {
	u64			ppe_phys;	/* +0x00 */
	u64			ppe_size;	/* +0x08 */
	void __iomem		*ppe_base;	/* +0x10 */
	u64			uniphy_phys;	/* +0x18 */
	u64			uniphy_size;	/* +0x20 */
	void __iomem		*uniphy_base;	/* +0x28 */
	void __iomem		*mdio_base;	/* +0x30 */
	u64			nsscc_phys;	/* +0x38 */
	u64			nsscc_size;	/* +0x40 */
	void __iomem		*nsscc_base;	/* +0x48 */
	u32			field_50;	/* +0x50 = 0x01800000 */
	u32			pad_54;
};
static_assert(sizeof(struct alder_ioregs) == 0x58);
static_assert(offsetof(struct alder_ioregs, ppe_base) == 0x10);
static_assert(offsetof(struct alder_ioregs, uniphy_base) == 0x28);
static_assert(offsetof(struct alder_ioregs, mdio_base) == 0x30);
static_assert(offsetof(struct alder_ioregs, nsscc_base) == 0x48);

/* ---------------------------------------------------- data-plane load queue */

/*
 * One entry of the deferred data-plane array allocated by
 * dts_load_data_planes_delayed().  Vendor stride 0x18:
 *	+0x00 struct platform_device *
 *	+0x08 struct device_node * (NULL once consumed)
 *	+0x10 void *switch-core match data passed to nss_data_plane_init()
 */
struct alder_dp_entry {
	struct platform_device	*pdev;
	struct device_node	*node;
	void			*data;
};
static_assert(sizeof(struct alder_dp_entry) == 0x18);

/* --------------------------------------------------------------- globals */

extern const struct alder_ipq_desc alder_ipq_alder;
extern const struct alder_ipq_desc alder_ipq_miami;
extern const struct alder_ipq_desc *ipq;	/* vendor symbol `ipq` */
extern struct alder_glb glb;			/* vendor symbol `glb` */
extern struct alder_ioregs g_ioregs;		/* vendor symbol `g_ioregs` */
extern u32 g_board_info;			/* vendor `g_board_info` */
extern u32 alder_init_flags;			/* bss DAT_0011abb4 */
extern int mdio_mahattan_phy_addr;		/* vendor symbol */
extern int netinstall;				/* module parameter */
extern const char *g_str_null;			/* points at "(Null)" */

extern struct alder_dp_entry *alder_dp_entries;	/* bss DAT_0011ac18 */
extern struct delayed_work alder_dp_load_work;	/* bss DAT_0011ac20 */
extern bool alder_dp_work_initialized;		/* guards exit-time cancel */

/* --------------------------------------------------------- board detection */

/*
 * Replacement for vendor get_hcfg(0x17, 0) (absent from 6.18).
 * Resolution order: module parameter hw_config > DT property on the
 * ess-switch node ("mikrotik,hw-config", then "routeros,hw-config") >
 * machine default ("any" for ipq9574, "ma53m" for ipq5332).
 */
const char *alder_board_hw_config(void);
const struct alder_ipq_desc *ipq_get_alder(void);
const struct alder_ipq_desc *ipq_get_miami(void);

/* ----------------------------------------------------------------- utils */

/*
 * Vendor helper_dump_regs descriptor (int *param_1 in the pseudocode).
 * Fields, all 32-bit unless noted:
 *	+0x00 display base address (added to the running offset)
 *	+0x04 first offset fed to the read callback
 *	+0x08 stride between registers (0 => 4)
 *	+0x0c number of registers to dump
 *	+0x10 u32 (*read)(u32 offset)
 *	+0x18 int (*print)(void *ctx, const char *fmt, ...)
 *	+0x20 print context
 * The optional second argument is a u64 options word: bit0 selects a custom
 * registers-per-line count, taken from bits 32..39 (0 => 8).
 */
struct alder_dump_desc {
	u32	base;
	u32	start;
	u32	step;
	u32	count;
	u32	(*read)(u32 offset);
	int	(*print)(void *ctx, const char *fmt, ...);
	void	*ctx;
};
static_assert(sizeof(struct alder_dump_desc) == 0x28);

char *helper_vstrcat(char *buf, int *remaining, const char *fmt, va_list ap)
	__printf(3, 0);
char *helper_strcat(char *buf, int *remaining, const char *fmt, ...)
	__printf(3, 4);
const char *helper_switch_id_str(u32 id, int *found);
char *helper_port_config_str(u16 cfg, char *buf, u32 buflen);
char *helper_str_rtrim(char *str);
void helper_gpio_reset(unsigned long gpio, int value);
unsigned long helper_get_boottime_mks(void);
struct resource *helper_request_mem_region(resource_size_t start,
					   resource_size_t size,
					   const char *name);
int helper_dump_regs(struct alder_dump_desc *desc, const u64 *opts);

/* ------------------------------------------------------- device-tree helpers */

/*
 * Vendor dts_of_* wrappers.  flags bit0 = quiet (suppress diagnostics),
 * bit2 (property helpers only) = require a non-zero property length.
 * All property readers return 0 on success and a negative errno on failure.
 */
int dts_of_machine_is_compatible(u32 flags, const char *compat);
struct device_node *dts_of_find_node_by_name(u32 flags, const char *name);
struct device_node *dts_of_find_node_by_name_ex(u32 flags,
						struct device_node *from,
						const char *name);
struct platform_device *dts_of_find_device_by_node(u32 flags,
						   struct device_node *node);
struct property *dts_of_find_property(u32 flags, struct device_node *node,
				      const char *name, int *len);
void *dts_of_get_property(u32 flags, struct device_node *node,
			  const char *name, int *len);
struct clk *dts_of_clk_get_by_name(u32 flags, struct device_node *node,
				   const char *name);
int dts_of_property_read_u8(u32 flags, struct device_node *node,
			    const char *name, u8 *out);
int dts_of_property_read_u8_array(u32 flags, struct device_node *node,
				  const char *name, u8 *out, size_t count);
int dts_of_property_read_u32(u32 flags, struct device_node *node,
			     const char *name, u32 *out);
int dts_of_property_read_u32_array(u32 flags, struct device_node *node,
				   const char *name, u32 *out, size_t count);
int dts_of_address_to_resource(u32 flags, struct device_node *node, int index,
			       struct resource *res);
int dts_of_read_property_value(struct device_node *node, const char *name,
			       u32 default_value, u32 *out);
int dts_of_read_property_bytes(struct device_node *node, const char *name,
			       u8 *buf, size_t count);
void __iomem *dts_of_iomap(u32 flags, struct device_node *node, int index);
int dts_get_value_from_handle(struct device_node *node, const char *prop);
const char *dts_node_name_or_null(struct device_node *node);

const char *dts_get_data_plane_port_name(struct device_node *node);
struct device_node *dts_get_data_plane_port(struct device_node *parent,
					    struct device_node *prev,
					    const char **name_out,
					    u32 *reg_out);

/* ---------------------------------------------------------- data-plane load */

void dts_load_data_planes_delayed(struct platform_device *pdev);
/* Vendor has no argument; the workqueue passes struct work_struct *. */
void dp_load_work_fun(struct work_struct *work);
void alder_dp_load_schedule(int immediate);

/* -------------------------------------------------------- scheduler tables */

struct alder_sched_cfg;		/* defined in alder_ppe.h */
int ssdk_bootup_shceduler_cfg_get(struct alder_sched_cfg *cfg);
u32 alder_bswap32(u32 value);
int ssdk_read_port_id(struct device_node *node, u32 *port_id);
void ssdk_dt_parse_l0_queue_cfg(u8 port_id, struct device_node *node,
				const char *queue_prop,
				const char *loop_pri_prop,
				struct alder_sched_cfg *cfg);

/* --------------------------------------------------------- EDMA DT parsing */

struct resource;		/* include/linux/ioport.h already provides it */
int dts_edma_of_get_data(struct resource *res);
void alder_edma_dt_cleanup(void);

/* ------------------------------------- later work-package entry points (WP2-7) */

int mdio_init(void);
void mdio_cleanup(void);
int mdio_addr_fixup(void);
int mdio_scan_devices(void);
int mdio_get_phy_id_by_index(int index, int phy_id);
int uniphy_init(void);
int ppe_init(void);
int edma_module_init(void);
void edma_module_cleanup(void);
int nss_data_plane_init(struct platform_device *pdev,
			struct device_node *node, void *data);

#endif /* _ALDER_ETH_H */
