// SPDX-License-Identifier: GPL-2.0
/*
 * alder_adpt_hppe.c - vendor HPPE adapter layer (WP4).
 *
 * Byte-faithful port of the following RouterOS 7.26beta7 alder_eth.ko
 * functions (Ghidra addresses; image base of .text is 0x100390):
 *
 *	0x10ead8 adpt_appe_mgmtctrl_tunnel_decap_set
 *	0x10eb08 adpt_hppe_mgmtctrl_rfdb_profile_set_ex
 *	0x10eb90 adpt_hppe_mgmtctrl_ctrlpkt_profile_add
 *	0x10efb0 adpt_hppe_flow_ctrl_get
 *	0x10f0a4 adpt_hppe_flow_ctrl_set
 *	0x10f21c _adpt_appe_port_mux_mac_set
 *	0x10f2e0 adpt_hppe_port_gmac_reconfig
 *	0x10f324 adpt_hppe_port_xgmac_promiscuous_mode_set
 *	0x10f364 adpt_hppe_port_xgmac_reconfig
 *	0x10f410 adpt_hppe_port_mux_mac_type_set
 *	0x10f548 adpt_hppe_ucast_queue_base_profile_set
 *	0x10f5cc adpt_hppe_ucast_priority_class_set
 *	0x10f5fc adpt_hppe_ucast_hash_map_set
 *	0x10f628 set_qos_port_queue_map
 *	0x10f688 adpt_hppe_ring_queue_map_set
 *	0x10f6dc adpt_hppe_rss_hash_config_set
 *	0x113ec0 adpt_hppe_port_get_by_uniphy
 *
 * The register accessors at 0x10ea80 (read) and 0x10eab0 (write) are the same
 * dmb oshld / dmb oshst + dsb st sequences used by the port-MAC layer; they
 * are folded into adpt_rd()/adpt_wr() here.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/string.h>
#include <linux/etherdevice.h>

#include "alder_eth.h"
#include "alder_ppe.h"
#include "alder_uniphy.h"

/* alder_port_mac.c */
void port_mac_speed_set(u32 port_cfg, u32 speed);
void port_mac_duplex_set(u32 port_cfg, int duplex);
void port_mac_tx_status_set(u32 port_cfg, int enable);
void port_mac_tx_status_set_both(u32 port, int enable);
void port_mac_rx_status_set(u32 port_cfg, int enable);
void port_mac_rx_status_set_both(u32 port, int enable);
void port_mac_txfc_status_set(u32 port_cfg, int enable);
void port_mac_txfc_status_set_both(u32 port, int enable);
void port_mac_txfc_status_get(u32 port_cfg, u32 *out);
void port_mac_rxfc_status_set(u32 port_cfg, int enable);
void port_mac_rxfc_status_set_both(u32 port, int enable);
void port_mac_rxfc_status_get(u32 port_cfg, u32 *out);

/* WP3 clock/reset helpers */
extern void ssdk_port_mac_clock_reset(u32 port);

/* -------------------------------------------------- WP4 exported functions */

struct alder_ucast_profile;
struct alder_rfdb_profile;

void adpt_appe_mgmtctrl_tunnel_decap_set(u32 idx, u32 enable);
void adpt_hppe_mgmtctrl_rfdb_profile_set_ex(u32 idx,
					   const struct alder_rfdb_profile *p,
					   int enable);
int adpt_hppe_mgmtctrl_ctrlpkt_profile_add(const u32 *p);
int adpt_hppe_flow_ctrl_get(u32 group, u32 sel, u32 *out);
int adpt_hppe_flow_ctrl_set(u32 group, u32 sel, const u32 *in);
int _adpt_appe_port_mux_mac_set(u32 port, u32 mac_type);
int adpt_hppe_port_gmac_reconfig(u32 port);
int adpt_hppe_port_xgmac_promiscuous_mode_set(u32 port);
int adpt_hppe_port_xgmac_reconfig(u32 port);
int adpt_hppe_port_mux_mac_type_set(u32 port);
int adpt_hppe_ucast_queue_base_profile_set(struct alder_ucast_profile *p,
					   u32 base, u32 offset);
int adpt_hppe_ucast_priority_class_set(u32 cls, u32 prio, u32 val);
int adpt_hppe_ucast_hash_map_set(u32 map, u32 idx, u8 val);
void set_qos_port_queue_map(u32 queue, u32 port);
int adpt_hppe_ring_queue_map_set(u32 idx, const void *map);
int adpt_hppe_rss_hash_config_set(u32 id, const u8 *p);
u32 adpt_hppe_port_get_by_uniphy(u32 uniphy, u32 idx);

/* ------------------------------------------------------- register accessor */

static inline u32 adpt_rd(u32 off)
{
	u32 val = readl(g_ioregs.ppe_base + off);

	asm volatile("dmb oshld" ::: "memory");
	return val;
}

static inline void adpt_wr(u32 off, u32 val)
{
	asm volatile("dmb oshst" ::: "memory");
	writel(val, g_ioregs.ppe_base + off);
	asm volatile("dsb st" ::: "memory");
}

/* ------------------------------------------- management control / profiles */

/* 0x10ead8 */
void adpt_appe_mgmtctrl_tunnel_decap_set(u32 idx, u32 enable)
{
	u32 reg = (idx + 0x18400) << 2;
	u32 val = adpt_rd(reg);

	val = (val & ~1u) | (enable & 1);
	adpt_wr(reg, val);
}

/*
 * 0x10eb08.  The caller's record is { u16 field0; u32 field1; } packed at
 * byte offsets 0 and 2.  All-ones means "keep the values read from
 * hardware".
 */
struct alder_rfdb_profile {
	u16 field0;
	u32 field1;
} __packed;

void adpt_hppe_mgmtctrl_rfdb_profile_set_ex(u32 idx,
					     const struct alder_rfdb_profile *p,
					     int enable)
{
	u32 reg = (idx + 0xc600) << 3;
	u32 val[2];

	ppe_read_regs(reg, val, 8);
	if (p->field0 != 0xffff || p->field1 != 0xffffffff) {
		val[0] = swab32(p->field1);
		val[1] = (val[1] & 0xffff0000u) |
			 (u16)swab16(p->field0);
	}
	if (enable >= 0)
		val[1] = (val[1] & ~0x10000u) |
			 ((enable != 0) ? 0x10000 : 0);
	ppe_write_regs(reg, val, 8);
}

/* 0x10eb90 */
int adpt_hppe_mgmtctrl_ctrlpkt_profile_add(const u32 *p)
{
	u32 f[19];
	bool have_free = false;
	int free_idx = 0;
	int i, j;

	for (i = 0; i < 32; i++) {
		u32 r[3];

		memset(f, 0, sizeof(f));
		ppe_read_regs(i * 0x10 + 0x63400, r, 0xc);

		f[0] = (r[2] >> 15) & 3;
		f[1] = (r[2] >> 14) & 1;
		f[2] = (r[2] >> 13) & 1;
		f[3] = (r[2] >> 12) & 1;
		f[4] = (r[2] >> 11) & 1;
		if (r[2] & 4)
			f[5] = (r[2] >> 3) & 0xff;
		if (r[1] & 0x20000000)
			f[6] = ((r[2] & 3) << 2) | (r[1] >> 30);
		if (r[0] & 2)
			f[7] = ((r[1] & 3) << 30) | (r[0] >> 2);
		if (r[1] & 4) {
			for (j = 0; j < 11; j++)
				f[8 + j] = (r[1] >> (3 + j)) & 1;
		}

		if (r[0] & 1) {
			bool match = true;

			for (j = 0; j < 19; j++)
				if (f[j] != p[j]) {
					match = false;
					break;
				}
			if (match)
				return -1;
		} else if (!have_free) {
			have_free = true;
			free_idx = i;
		}
	}

	if (!have_free)
		return -1;

	{
		u32 out[3] = { 0, 0, 0 };
		bool any_p8_18 = false;

		out[0] = (p[7] << 2) | ((p[7] != 0) ? 2 : 0) | 1;

		for (j = 8; j <= 18; j++) {
			if (p[j]) {
				out[1] |= 1u << (3 + (j - 8));
				any_p8_18 = true;
			}
		}
		if (any_p8_18)
			out[1] |= 1u << 2;
		if (p[6])
			out[1] |= 1u << 29;
		out[1] |= (p[6] & 3) << 30;
		out[2] |= (p[6] >> 2) & 3;
		if (p[5]) {
			out[2] |= 1u << 2;
			out[2] |= (p[5] & 0xff) << 3;
		}
		if (p[4])
			out[2] |= 1u << 11;
		if (p[3])
			out[2] |= 1u << 12;
		if (p[2])
			out[2] |= 1u << 13;
		if (p[1])
			out[2] |= 1u << 14;
		out[2] |= (p[0] & 3) << 15;

		ppe_write_regs((free_idx + 0x6340) * 0x10, out, 0xc);
	}

	return 0;
}

/* ------------------------------------------------------------ flow control */

/* 0x10efb0 */
int adpt_hppe_flow_ctrl_get(u32 group, u32 sel, u32 *out)
{
	u32 val;
	u32 reg = (group + 0x8012f) << 2;

	memset(out, 0, 5 * sizeof(u32));
	val = adpt_rd(reg);

	switch (sel) {
	case 0:
		out[0] = val & 3;
		out[1] = (val >> 2) & 1;
		out[2] = (val >> 3) & 1;
		out[3] = (val >> 4) & 1;
		((u8 *)out)[16] = (val >> 5) & 1;
		break;
	case 1:
		out[0] = (val >> 6) & 3;
		out[1] = (val >> 8) & 1;
		out[2] = (val >> 9) & 1;
		out[3] = (val >> 10) & 1;
		((u8 *)out)[16] = (val >> 11) & 1;
		break;
	case 2:
		out[0] = (val >> 12) & 3;
		out[1] = (val >> 14) & 1;
		out[2] = (val >> 15) & 1;
		out[3] = (val >> 16) & 1;
		((u8 *)out)[16] = (val >> 17) & 1;
		break;
	case 3:
		out[0] = (val >> 18) & 3;
		out[1] = (val >> 20) & 1;
		out[2] = (val >> 21) & 1;
		out[3] = (val >> 22) & 1;
		((u8 *)out)[16] = (val >> 23) & 1;
		break;
	case 4:
		out[0] = (val >> 24) & 3;
		out[1] = (val >> 26) & 1;
		out[2] = (val >> 27) & 1;
		out[3] = (val >> 28) & 1;
		((u8 *)out)[16] = (val >> 29) & 1;
		break;
	default:
		return -1;
	}

	return 0;
}

/* 0x10f0a4 */
int adpt_hppe_flow_ctrl_set(u32 group, u32 sel, const u32 *in)
{
	u32 reg = (group + 0x8012f) << 2;
	u32 val = adpt_rd(reg);
	u32 f = (in[0] & 3) | ((in[1] & 1) << 2) | ((in[2] & 1) << 3) |
		((in[3] & 1) << 4) | ((((u8 *)in)[16] & 1) << 5);

	switch (sel) {
	case 0:
		val = (val & 0xffffff00u) | ((val & 0xc0u) | f);
		break;
	case 1:
		val = (val & 0xffff0000u) |
		      ((val & 0xf03fu) |
		       ((in[0] & 3) << 6) | ((in[1] & 1) << 8) |
		       ((in[2] & 1) << 9) | ((in[3] & 1) << 10) |
		       ((((u8 *)in)[16] & 1) << 11));
		break;
	case 2:
		val = (val & 0xfffc0fffu) |
		      ((in[0] & 3) << 12) | ((in[1] & 1) << 14) |
		      ((in[2] & 1) << 15) | ((in[3] & 1) << 16) |
		      ((((u8 *)in)[16] & 1) << 17);
		break;
	case 3:
		val = (val & 0xff000000u) | (val & 0xffffu) |
		      (((val >> 16) & 3) << 16) |
		      (((in[0] & 3) << 2) | ((in[1] & 1) << 4) |
		       ((in[2] & 1) << 5) | ((in[3] & 1) << 6) |
		       ((((u8 *)in)[16] & 1) << 7)) << 16;
		break;
	case 4:
		val = (val & 0x00ffffffu) |
		      (((in[0] & 3) | ((in[1] & 1) << 2) |
			((in[2] & 1) << 3) | ((in[3] & 1) << 4) |
			((((u8 *)in)[16] & 1) << 5) |
			((val >> 24) & 0xc0)) << 24);
		break;
	default:
		return -1;
	}

	adpt_wr(reg, val);
	return 0;
}

/* ----------------------------------------------------------- port mux/mac */

/* 0x10f21c */
int _adpt_appe_port_mux_mac_set(u32 port, u32 mac_type)
{
	u32 v, val;

	if (mac_type == 1)
		v = 0;
	else if (mac_type == 2)
		v = 1;
	else
		return -1;

	val = adpt_rd(0x10);

	switch (port) {
	case 6:
		val = (val & ~0x2000u) | ((v & 1) << 13);
		break;
	case 5:
		val = (val & 0xffff0000u) |
		      (((v << 12) | 0x10 | (val & 0xefefu)) & 0xffff);
		break;
	case 4:
		val = (val & ~0x800u) | ((v & 1) << 11);
		break;
	case 3:
		val = (val & ~0x400u) | ((v & 1) << 10);
		break;
	case 1:
		val = (val & ~0x100u) | ((v & 1) << 8);
		break;
	case 2:
		val = (val & ~0x200u) | ((v & 1) << 9);
		break;
	default:
		break;
	}

	adpt_wr(0x10, val);
	return 0;
}

/* 0x10f2e0 */
int adpt_hppe_port_gmac_reconfig(u32 port)
{
	u32 base = port * 0x4000 + 0x4fc000;
	u32 val;

	adpt_wr(base + 8, 0);
	val = adpt_rd(base + 0xc);
	adpt_wr(base + 0xc, val & 0xfffffeffu);
	return 0;
}

/* 0x10f324 */
int adpt_hppe_port_xgmac_promiscuous_mode_set(u32 port)
{
	u32 reg = port * 0x4000 + 0x4fc008;
	u32 val = adpt_rd(reg);

	adpt_wr(reg, (val & 0x7fffff3eu) | 0x80000081u);
	return 0;
}

/* 0x10f364 */
int adpt_hppe_port_xgmac_reconfig(u32 port)
{
	u32 reg, val;

	if (glb.port[port - 1].state != 2)
		return 0;

	adpt_hppe_port_xgmac_promiscuous_mode_set(port);

	reg = (port - 1) * 0x4000 + 0x50000c;
	val = adpt_rd(reg);
	adpt_wr(reg, (val & 0xffff0000u) | ((val & 0xfef0u) | 0x10b));

	port_mac_rxfc_status_get(port, &val);
	port_mac_rxfc_status_set(port, val);
	port_mac_txfc_status_get(port, &val);
	port_mac_txfc_status_set(port, val);
	return 0;
}

/* 0x10f410 */
int adpt_hppe_port_mux_mac_type_set(u32 port)
{
	u32 uniphy, state, mode, speed;
	u8 mac_mode;

	uniphy = port_id_to_uniphy_index(port);
	if (uniphy > 2)
		return 0;
	if (port == 0)
		return 0;
	if (port > ipq->port_num)
		return 0;

	state = glb.port[port - 1].state;
	if ((u8)(state - 1) > 1)
		return 0;

	mac_mode = uniphy_mac_mode(uniphy);
	mode = mac_mode;
	if (mode == 0xff) {
		port_mac_tx_status_set_both(port, 0);
		port_mac_rx_status_set_both(port, 0);
		return 0;
	}

	port_mac_tx_status_set(port, 0);
	port_mac_rx_status_set(port, 0);

	speed = 1000;
	if (state == 2)
		speed = (mode == 0x0c || mode == 0x15) ? 2500 : 10000;

	port_mac_speed_set(port, speed);
	port_mac_duplex_set(port, 1);
	port_mac_rxfc_status_set_both(port, 0);
	port_mac_txfc_status_set_both(port, 0);

	/*
	 * Vendor condition: (mode > 0x0f && mode == 0x14) ||
	 * (mode > 0x0b && mode <= 0x0f), i.e. mode in {0xc..0xf, 0x14}.
	 */
	if ((mode > 0xf && mode == 0x14) || (mode > 0xb && mode <= 0xf)) {
		ssdk_port_mac_clock_reset(port);
		if (state == 2)
			adpt_hppe_port_xgmac_reconfig(port);
	}

	_adpt_appe_port_mux_mac_set(port, state);
	return 0;
}

/* ------------------------------------------------------- ucast queue maps */

/*
 * Vendor per-queue profile record (0x18 bytes), addressed by exact byte
 * offsets in ppe_init() as well.
 *	+0x00 u8  profile index
 *	+0x04 u32 use_base_a
 *	+0x08 u16 base_a
 *	+0x0c u32 use_base_b
 *	+0x10 u16 base_b
 *	+0x14 u32 offset
 */
struct alder_ucast_profile {
	u8	index;
	u8	pad0[3];
	u32	use_base_a;
	u16	base_a;
	u16	pad1;
	u32	use_base_b;
	u16	base_b;
	u16	pad2;
	u32	offset;
};
static_assert(sizeof(struct alder_ucast_profile) == 0x18);
static_assert(offsetof(struct alder_ucast_profile, use_base_a) == 0x04);
static_assert(offsetof(struct alder_ucast_profile, base_a) == 0x08);
static_assert(offsetof(struct alder_ucast_profile, use_base_b) == 0x0c);
static_assert(offsetof(struct alder_ucast_profile, base_b) == 0x10);
static_assert(offsetof(struct alder_ucast_profile, offset) == 0x14);

/* 0x10f548 */
int adpt_hppe_ucast_queue_base_profile_set(struct alder_ucast_profile *p,
					   u32 base, u32 offset)
{
	u32 q;

	if (p->use_base_a) {
		if (p->base_a > 0xff)
			return -1;
		q = p->base_a + 0x800;
	} else if (p->use_base_b) {
		if (p->base_b > 0xff)
			return -1;
		q = p->base_b + 0x400;
	} else {
		q = p->offset;
	}

	q += p->index * 0x100;
	adpt_wr((q + 0x81000) << 4, (offset & 0xf) | ((base & 0xff) << 4));
	return 0;
}

/* 0x10f5cc */
int adpt_hppe_ucast_priority_class_set(u32 cls, u32 prio, u32 val)
{
	u32 addr = (((cls & 0xff) << 4) | (prio & 0xff)) + 0x84200;

	adpt_wr(addr << 4, val & 0xf);
	return 0;
}

/* 0x10f5fc */
int adpt_hppe_ucast_hash_map_set(u32 map, u32 idx, u8 val)
{
	u32 addr = (((map & 0xff) << 8) | (idx & 0xff)) + 0x83000;

	adpt_wr(addr << 4, val);
	return 0;
}

/*
 * 0x10f628.  Per-port queue bitmap used by the vendor QoS/VLAN paths
 * (vendor .bss at 0x13ddfc, 8 rows x 10 u32 = 300 bits).
 */
static u32 qos_port_queue_map[8][10];

void set_qos_port_queue_map(u32 queue, u32 port)
{
	u32 bit = 1u << (queue & 0x1f);
	u32 word = queue >> 5;
	u32 r;

	qos_port_queue_map[port][word] |= bit;
	for (r = 0; r < 8; r++) {
		if (r != port)
			qos_port_queue_map[r][word] &= ~bit;
	}
}

/* 0x10f688 */
int adpt_hppe_ring_queue_map_set(u32 idx, const void *map)
{
	u32 tmp[10];

	if (idx >= 0x10)
		return -1;

	memcpy(tmp, map, 0x28);
	ppe_write_regs((idx + 0x10a80) << 6, tmp, 0x28);
	return 0;
}

/* 0x10f6dc */
int adpt_hppe_rss_hash_config_set(u32 id, const u8 *p)
{
	u32 a[5];
	u32 tmp[11];
	u32 v, i;
	u64 q;

	memset(tmp, 0, sizeof(tmp));

	if (id < 2) {
		v = (get_unaligned_le32(p) & 0x1fffff) |
		    ((get_unaligned_le32(p + 4) & 1) << 28);
		adpt_wr(0xb4380, v);
		adpt_wr(0xb4384, get_unaligned_le32(p + 8));

		a[0] = p[12] & 0x1f;
		a[1] = p[16] & 0x1f;
		a[2] = p[20] & 0x1f;
		a[3] = p[22] & 0x1f;
		a[4] = p[21] & 0x1f;
		ppe_write_regs(0xb4390, a, 5 * sizeof(u32));

		for (i = 0; i < 5; i++)
			adpt_wr(0xb43b0 + i * 4,
				(p[0x17 + i] & 0x1f) |
				((p[0x1c + i] & 0x1f) << 5));
	}

	if ((id & ~2u) == 0) {
		v = (get_unaligned_le32(p) & 0x1fffff) |
		    ((get_unaligned_le32(p + 4) & 1) << 28);
		adpt_wr(0xb4318, v);
		adpt_wr(0xb431c, get_unaligned_le32(p + 8));

		for (i = 0; i < 4; i++) {
			tmp[i] = p[12 + i] & 0x1f;
			tmp[4 + i] = p[16 + i] & 0x1f;
		}
		q = ((u64)(p[22] & 0x1f) << 32) | (p[20] & 0x1f);
		memcpy(&tmp[8], &q, sizeof(q));
		tmp[10] = p[21] & 0x1f;

		ppe_write_regs(0xb4320, tmp, 11 * sizeof(u32));

		for (i = 0; i < 5; i++)
			adpt_wr(0xb4350 + i * 4,
				(p[0x17 + i] & 0x1f) |
				((p[0x1c + i] & 0x1f) << 5));
	}

	return 0;
}

/* --------------------------------------------------------- uniphy mapping */

/*
 * 0x113ec0.  Returns the 1-based port id for (uniphy index, port index within
 * the uniphy), or 0 when the pair is not wired.
 */
u32 adpt_hppe_port_get_by_uniphy(u32 uniphy, u32 idx)
{
	u32 board = g_board_info;

	if (board & ALDER_BOARD_IPQ5332) {
		if (uniphy == 0)
			return 1;
		return (uniphy == 1) ? 2 : 0;
	}

	if (uniphy == 0) {
		if (idx == 4)
			return 5;
		if (idx > 4)
			return board & ALDER_BOARD_IPQ5332;
		if (idx == 3)
			return 4;
		if (idx == 0)
			return 1;
		return (idx == 1) ? 2 : 0;
	}

	if (uniphy == 1)
		return 5;
	if (uniphy == 2)
		return 6;
	return 0;
}
