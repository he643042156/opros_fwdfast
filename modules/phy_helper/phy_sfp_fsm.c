// SPDX-License-Identifier: GPL-2.0
/*
 * phy_sfp_fsm.c - SFP/QSFP state machine and EEPROM module probe.
 *
 * Vendor functions:
 *   0x108ebc phy_sfp_fsm_state_module_error
 *   0x10a3e8 phy_sfp_fsm_state_tx_enable
 *   0x10a420 FSM event dispatcher (used to be sfp_sm_event)
 *   0x10a6a8 phy_sfp_fsm_state_tx_ok
 *   0x10a7f0 phy_sfp_fsm_state_module_not_ready
 *   0x10a900 phy_sfp_fsm_state_module_high_power
 *   0x10ad24 module EEPROM probe
 *   0x10b308 phy_sfp_fsm_state_module_probe
 *
 * Event values and their vendor semantics:
 *   1  INSERT / state entry        2  exit / detach
 *   3  DEV_DOWN (present low)      4  DEV_UP (present high)
 *   5  attach up                   6  attach down
 *   7  TX_FAULT                    8  TX_CLEAR
 *   9  LOS_HIGH                    10 LOS_LOW
 *   11 state changed               12/13 aux input low/high
 *   14 output (tx-disable/rs) change   15 timeout
 *
 * The module-probe EEPROM parser is a direct port of the 5.6.3 vendor
 * logic, including the mode tables for copper and QSFP modules.  Where the
 * decompiler lost an argument the disassembly was consulted (see NOTES_P2).
 */
#include <linux/i2c.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/ctype.h>
#include "phy_sfp.h"

#define SFP_VENDOR_NAME_LEN	32

/* EEPROM byte helpers.  The A0 cache is at sfp->eeprom[0]; the A2 page is
 * visible at sfp->eeprom[0x80] (vendor phy_sfp+0x110).
 */
static inline u8 sfp_ee(struct phy_sfp *sfp, u32 off)
{
	return sfp->eeprom[off & 0xff];
}

/* ------------------------------------------------ module EEPROM probe */

static bool sfp_name_is_mikrotik(struct phy_sfp *sfp)
{
	char name[SFP_VENDOR_NAME_LEN + 1] = { 0 };

	sfp_get_vendor_name(sfp, name);
	return !memcmp(name, "mikrotik", 8);
}

/* Vendor quirk: modules whose A0 vendor name is one of the GPON ONUs. */
static const char * const sfp_gpon_quirk_names[] = {
	"alcatellucent3fe46541aa",
	"huaweima5671a",
	"alcatellucentg010sp",
	"zyxelpmg3000-d20b",
	"oemofs-gs-003",
	"fsgpon-onu-34-20bi",
	"oemxponst1001",
	NULL
};

/*
 * Vendor 0x10ad24: read the module EEPROM, validate checksums, apply the
 * vendor quirks and fill the supported-mode bitmap.
 */
int sfp_sm_probe_eeprom(struct phy_sfp *sfp)
{
	u8 id, page_base, buf[0x100];
	char name[SFP_VENDOR_NAME_LEN + 1] = { 0 };
	bool sfp_like;
	int ret;
	u32 sum;
	int i;

	memset(buf, 0, sizeof(buf));

	ret = sfp_i2c_read(sfp, 0, 0, &id, 1);
	if (ret) {
		sfp->state[0] |= SFP_ST_A0_VALID;
		return ret;
	}

	if (sfp_ident_changed(id, sfp->eeprom[0])) {
		sfp_select_ops(sfp, id);
		return -EAGAIN;
	}

	sfp_like = sfp_is_sfp_like(sfp);
	page_base = sfp_like ? 0 : 0x80;

	/* Upper half for QSFP, lower half for SFP. */
	ret = sfp_i2c_read(sfp, 0, page_base, buf + page_base, 0x80);
	if (ret) {
		sfp->state[0] |= SFP_ST_A0_VALID;
		return ret;
	}
	memcpy(sfp->eeprom + page_base, buf + page_base, 0x80);

	if (!sfp_like) {
		/* QSFP: additionally read the flat lower page. */
		ret = sfp_i2c_read(sfp, 0, 0, buf, 0x80);
		if (ret) {
			sfp->state[0] |= SFP_ST_A0_VALID;
			return ret;
		}
		memcpy(sfp->eeprom, buf, 0x80);
	}

	sfp->state[0] = (sfp->state[0] & ~SFP_ST_A0_VALID) | SFP_ST_A0_PENDING;

	/* Blank module check. */
	if (!memcmp(buf + page_base, "\0\0\0", 3) &&
	    !sfp_name_is_mikrotik(sfp))
		return -EAGAIN;

	/*
	 * Vendor: for SFP-like modules with a multi-byte i2c block size,
	 * reject modules whose lower page has partially-zero chunks.
	 */
	if (sfp_like && sfp->i2c_block != 1) {
		u32 pos = 0;
		int nz = 0;

		while (pos < 0x40) {
			u32 end = pos + sfp->i2c_block;
			u32 j;
			bool zero = true;

			for (j = pos + 1; j < end && j < 0x40; j++) {
				if (sfp->eeprom[j]) {
					zero = false;
					break;
				}
			}
			if (sfp->eeprom[pos])
				nz++;
			if (!zero)
				break;
			pos = end;
		}
		if (nz > 0) {
			sfp->i2c_block = 1;
			return -EAGAIN;
		}
	}

	/* Checksums. */
	if (!sfp_ident_is_qsfpdd_family(sfp->eeprom[0])) {
		sum = 0;
		for (i = 0; i < 0x3f; i++)
			sum += buf[page_base + i];
		if (buf[page_base + 0x3f] != (sum & 0xff) &&
		    !sfp_name_is_mikrotik(sfp))
			return -EAGAIN;

		sum = 0;
		for (i = 0x40; i < 0x5f; i++)
			sum += buf[page_base + i];
		if (buf[page_base + 0x5f] != (sum & 0xff))
			memset(buf + page_base + 0x40, 0, 0x40);
	} else {
		sum = 0;
		for (i = 0; i < 0x5e; i++)
			sum += sfp_ee(sfp, 0x80 + i);
		if (sfp_ee(sfp, 0xde) != (sum & 0xff))
			memset(sfp->eeprom + 0xc0, 0, 0x40);
	}

	/* Successful checksums clear both A0 state latches. */
	sfp->state[0] = (sfp->state[0] & ~(SFP_ST_A0_PENDING |
					   SFP_ST_A0_VALID));

	/* SFP side: optional A2 diagnostic page and vendor quirks. */
	if (sfp_like) {
		if (sfp->flags & SFP_FLAG_VENDOR_QTAG) {
			sfp_get_vendor_name(sfp, name);
			for (i = 0; sfp_gpon_quirk_names[i]; i++) {
				if (!memcmp(name, sfp_gpon_quirk_names[i],
					    strlen(sfp_gpon_quirk_names[i]))) {
					sfp->state[0] |= SFP_ST_VENDOR_QUIRK;
					break;
				}
			}
		}

		sfp_get_vendor_name(sfp, name);
		if (!memcmp(name, "mikrotikds+85lc01d", 18))
			sfp_i2c_write_byte(sfp, 1, 0x73, 0x44);

		if ((sfp->eeprom[0x5c] & 0x40) &&
		    !sfp_state_has(sfp, SFP_ST_VENDOR_QUIRK)) {
			ret = sfp_i2c_read(sfp, 1, 0, sfp->eeprom + 0x80,
					   0x80);
			if (ret)
				memset(sfp->eeprom + 0x80, 0, 0x80);
		}
	}

	sfp_alloc_qbuf(sfp);

	/* QSFP/CMIS: prefetch the four paged banks. */
	if (sfp_ident_is_qsfpdd_family(sfp->eeprom[0]) && sfp->qbuf &&
	    !(sfp->eeprom[0x02] & 0x80)) {
		static const u8 pages[] = { 1, 2, 0x10, 0x11 };
		u32 p;

		for (p = 0; p < ARRAY_SIZE(pages); p++) {
			ret = sfp_i2c_set_page(sfp, pages[p]);
			if (ret)
				return ret;
			ret = sfp_i2c_read(sfp, 0, 0x80,
					   sfp->qbuf + p * 0x80, 0x80);
			sfp_i2c_set_page(sfp, 0);
			if (ret)
				return ret;
			if (pages[p] == 1) {
				u8 *q = sfp->qbuf + p * 0x80;
				u8 s = 0;

				for (i = 2; i < 0x7f; i++)
					s += q[i];
				if (q[0x7f] != s)
					return -EAGAIN;
			}
		}
	}

	/* Clear the soft "squelch" bit for modules that advertise it. */
	if (sfp_supports_feature(sfp, 0x40)) {
		u8 b;

		if (!sfp_i2c_read(sfp, 1, 0x6e, &b, 1)) {
			b &= ~0x40;
			sfp_i2c_write_byte(sfp, 1, 0x6e, b);
		}
	}

	if (!sfp_name_is_mikrotik(sfp))
		return 0;

	/* MikroTik copper modules: flag the advanced controls. */
	if (sfp_vendor_is_rj02(sfp))
		sfp->flags |= SFP_FLAG_MAC_MODE_CTRL;
	if (sfp_vendor_is_rj10(sfp))
		sfp->flags |= SFP_FLAG_RATE_MATCHING;

	if (!sfp_vendor_is_rj02(sfp)) {
		const u8 *pn;

		/* Vendor parses a "d.dd" firmware version from the PN area. */
		if (!sfp_vendor_is_rj10(sfp))
			goto no_adv;
		pn = sfp->eeprom + (sfp_is_sfp_like(sfp) ? 0 : 0x80) + 0x28;
		if (!isdigit(pn[0]) || pn[1] != '.' ||
		    !isdigit(pn[2]) || !isdigit(pn[3]))
			goto no_adv;
		{
			int major = pn[0] - '0';
			int minor = (pn[2] - '0') * 10 + (pn[3] - '0');

			if ((minor < 0x12 ||
			     (major != 2 && major != 3)) && major < 4)
				goto no_adv;
		}
	}
	sfp->flags |= SFP_FLAG_ADV_CTRL;
no_adv:
	(void)name;
	return 0;
}

/* ------------------------------------------------------------- FSM core */

static int sfp_sm_handler_state(struct phy_sfp *sfp, u32 state, u32 event);

/* Vendor 0x108ebc */
static int sfp_sm_module_error(struct phy_sfp *sfp, u32 event)
{
	switch (event) {
	case SFP_E_INSERT:
	case SFP_E_STATE_CHANGED:
		sfp->state[0] |= SFP_ST_FSM_ERROR;
		if (sfp_state_has(sfp, SFP_ST_AUTONEG_OFF)) {
			sfp->fsm = SFP_SM_MODULE_HIGH_POWER;
			return 2;
		}
		return 0;
	case SFP_E_REMOVE:
		sfp->state[0] &= ~SFP_ST_FSM_ERROR;
		return 0;
	default:
		return 1;
	}
}

/* Vendor 0x10a3e8 */
static int sfp_sm_tx_enable(struct phy_sfp *sfp, u32 event)
{
	if (event == SFP_E_INSERT) {
		sfp_set_tx_disable_all(sfp, false);
		sfp->fsm = SFP_SM_TX_OK;
		return 2;
	}
	return 1;
}

/* Vendor 0x10a6a8 */
static int sfp_sm_tx_ok(struct phy_sfp *sfp, u32 event)
{
	switch (event) {
	case SFP_E_INSERT:
		sfp_set_timer_ms(sfp, sfp->t_start_up);
		fallthrough;
	case SFP_E_STATE_CHANGED:
		if (!sfp_state_has(sfp, SFP_ST_AUTONEG_OFF) &&
		    (sfp_state_has(sfp, SFP_ST_A0_PENDING) ||
		     sfp_state_has(sfp, SFP_ST_A0_VALID))) {
			sfp->fsm = SFP_SM_MODULE_PROBE;
			return 2;
		}
		return 0;

	case SFP_E_TX_FAULT:
		if (!sfp_is_sfp_like(sfp))
			return 1;
		fallthrough;
	case SFP_E_TIMEOUT:
		if (sfp_is_sfp_like(sfp) &&
		    sfp_state_has(sfp, SFP_ST_TX_FAULT)) {
			if (sfp->probe_attempts) {
				sfp->probe_attempts--;
				usleep_range(10000, 11000);
				sfp->fsm = SFP_SM_TX_ENABLE;
				return 2;
			}
			pr_info("phy_helper: %s: module tx fault, retries exhausted\n",
				sfp_name(sfp));
		}
		sfp->state[0] |= SFP_ST_EEPROM_OK;
		return 0;

	case SFP_E_REMOVE:
		sfp->state[0] &= ~SFP_ST_EEPROM_OK;
		sfp_set_tx_disable_all(sfp, true);
		return 0;

	case SFP_E_OUTPUTS:
		sfp->fsm = SFP_SM_TX_ENABLE;
		return 2;

	default:
		return 1;
	}
}

/* Vendor 0x10a7f0 */
static int sfp_sm_module_not_ready(struct phy_sfp *sfp, u32 event)
{
	switch (event) {
	case SFP_E_TIMEOUT:
		if (sfp_is_sfp_like(sfp))
			sfp_set_tx_disable_all(sfp, true);
		sfp->fsm = SFP_SM_MODULE_PROBE;
		return 2;
	case SFP_E_INSERT:
	case SFP_E_DEV_DOWN2:
		if (sfp_state_has(sfp, SFP_ST_ATTACHED) &&
		    !sfp_qsfp_ready(sfp))
			sfp_set_tx_disable_all(sfp, false);
		break;
	case SFP_E_DEV_DOWN:
		break;
	default:
		return 1;
	}

	sfp_set_timings(sfp);
	sfp->i2c_block = sfp_ident_is_qsfpdd_family(sfp->eeprom[0]) ?
			 0x20 : 0x10;
	sfp->state[0] |= SFP_ST_A0_VALID;

	if (sfp_state_has(sfp, SFP_ST_PRESENT) &&
	    sfp_state_has(sfp, SFP_ST_ATTACHED) && !sfp_qsfp_ready(sfp)) {
		sfp_qsfp_set_present(sfp, false);
		sfp_set_timer_ms(sfp, sfp->t_init);
	}
	return 0;
}

/* Vendor 0x10a900 */
static int sfp_sm_module_high_power(struct phy_sfp *sfp, u32 event)
{
	if (event == SFP_E_INSERT) {
		if (!sfp_is_sfp_like(sfp) ||
		    sfp_rate_match_allowed(sfp, 0x200)) {
			int ret = sfp_rate_select_config(sfp, true);

			if (!ret) {
				sfp_set_timer_ms(sfp, sfp->t_wait);
				return 0;
			}
			pr_info("phy_helper: %s: rate select config: %d\n",
				sfp_name(sfp), ret);
		}
	} else if (event != SFP_E_TIMEOUT) {
		return 1;
	}
	sfp->fsm = SFP_SM_TX_ENABLE;
	return 2;
}

/* --------------------------------------------------- mode tables */

/*
 * Vendor 0x10ad24's "module-specific link mode" switches.
 *
 * QSFP modules whose upper-page byte 3 has bit 7 set are decoded from
 * upper-page byte 0x40; SFP-like modules from A2 byte 0x24.
 */
static void sfp_probe_qsfp_modes(struct phy_sfp *sfp, u32 pl)
{
	u8 enc = sfp_ee(sfp, pl + 0x40);	/* A2/upper page 0x40 */

	switch (enc) {
	case 0x00:
		break;
	case 0x01:
		sfp_mode_set_public(sfp, 0x19);
		sfp_mode_set_public(sfp, 0x2b);
		fallthrough;
	case 0x02:
		if (!sfp_is_sfp_like(sfp)) {
			sfp_mode_set_public(sfp, 0x25);
			sfp_mode_set_public(sfp, 0x21);
		}
		break;
	case 0x03:
	case 0x04:
	case 0x06:
	case 0x17:
	case 0x20:
		sfp_mode_set_public(sfp, 0x25);
		break;
	case 0x0b:
		sfp_mode_set_public(sfp, 0x26);
		fallthrough;
	case 0x0c:
	case 0x0d:
		if (!sfp_is_sfp_like(sfp))
			sfp_mode_set_public(sfp, 0x1f);
		break;
	case 0x10:
	case 0x1f:
		sfp_mode_set_public(sfp, 0x19);
		break;
	case 0x16:
	case 0x1c:
		sfp_mode_set_public(sfp, 0x0c);
		break;
	case 0x1d:
		sfp_mode_set_public(sfp, 0x30);
		break;
	case 0x1e:
		sfp_mode_set_public(sfp, 0x2f);
		break;
	case 0x45:
		sfp_mode_set_public(sfp, 0x35);
		break;
	case 0x46:
		sfp_mode_set_public(sfp, 0x3f);
		sfp_mode_set_public(sfp, 0x3a);
		break;
	case 0x40:
		sfp_mode_set_public(sfp, 0x42);
		sfp_mode_set_public(sfp, 0x3b);
		sfp_mode_set_public(sfp, 0x36);
		break;
	default:
		if (enc > 0x46 || enc == 0x44) {
			pr_info("phy_helper: %s: unsupported QSFP encoding 0x%x\n",
				sfp_name(sfp), enc);
		} else if (enc > 0x40) {
			sfp_mode_set_public(sfp, 0x3f);
			sfp_mode_set_public(sfp, 0x3a);
		} else {
			pr_info("phy_helper: %s: unsupported QSFP encoding 0x%x\n",
				sfp_name(sfp), enc);
		}
		break;
	}
}

static void sfp_probe_sfp_modes(struct phy_sfp *sfp, u32 pl)
{
	u8 enc = sfp_ee(sfp, pl + 0x24);	/* A0 byte 0x24 */

	switch (enc) {
	case 0x00:
	case 0x03:
	case 0x04:
	case 0x06:
	case 0x10:
	case 0x17:
	case 0x1f:
	case 0x20:
		break;
	case 0x01:
	case 0x02:
		if (sfp_is_sfp_like(sfp))
			sfp_mode_set_public(sfp, 0x25);
		break;
	case 0x0b:
	case 0x0c:
	case 0x0d:
		if (sfp_is_sfp_like(sfp))
			sfp_mode_set_public(sfp, 0x1f);
		break;
	case 0x16:
	case 0x1c:
		sfp_mode_set_public(sfp, 0x0c);
		break;
	case 0x1d:
		sfp_mode_set_public(sfp, 0x30);
		break;
	case 0x1e:
		sfp_mode_set_public(sfp, 0x2f);
		break;
	case 0x40:
		sfp_mode_set_public(sfp, 0x36);
		break;
	case 0x45:
	case 0x46:
		sfp_mode_set_public(sfp, 0x35);
		break;
	default:
		if (enc > 0x46 || enc == 0x44) {
			pr_info("phy_helper: %s: unsupported SFP encoding 0x%x\n",
				sfp_name(sfp), enc);
		} else if (enc > 0x40) {
			sfp_mode_set_public(sfp, 0x35);
		} else {
			pr_info("phy_helper: %s: unsupported SFP encoding 0x%x\n",
				sfp_name(sfp), enc);
		}
		break;
	}
}

/*
 * Vendor 0x10b308: shared mode parsing.  pl is the EEPROM base used for
 * this module (A0 for QSFP, A2 for SFP).
 */
static void sfp_probe_modes(struct phy_sfp *sfp, u32 pl)
{
	u32 b3, b6, b8, bc;
	bool high;
	u32 lo = 0, hi = 0, nominal = 0;

	if (sfp_is_sfp_like(sfp))
		high = !!(sfp_ee(sfp, pl + 8) & 0xc);
	else
		high = ((sfp_ee(sfp, pl + 0x13) >> 4) - 10) < 6;
	b3 = sfp_ee(sfp, pl + 3);
	b6 = sfp_ee(sfp, pl + 6);
	b8 = sfp_ee(sfp, pl + 8);
	bc = sfp_ee(sfp, pl + 0xc);

	if (bc) {
		u32 v = sfp_ee(sfp, pl + 0x42);

		if (bc == 0xff) {
			if (v) {
				nominal = v * 0xfa;
				lo = nominal - sfp_ee(sfp, pl + 0x43) *
						 nominal / 100;
				hi = nominal + sfp_ee(sfp, pl + 0x43) *
						 nominal / 100;
			}
		} else {
			nominal = bc * 100;
			hi = nominal + v * bc;
			lo = nominal - sfp_ee(sfp, pl + 0x43) * bc;
			if (lo == hi) {
				lo = hi;
				if (b8 & 0x4)
					lo = 0;
			}
		}
	}

	if (b3 & 0x10)
		sfp_mode_set_public(sfp, 0x2b);
	if (b3 & 0x20)
		sfp_mode_set_public(sfp, 0x2b);
	if (b3 & 0x40)
		sfp_mode_set_public(sfp, 0x2b);
	if (sfp_is_sfp_like(sfp) && (b3 & 0x80))
		sfp_mode_set_public(sfp, 0x2b);
	if (b6 & 0x07)
		sfp_mode_set_public(sfp, 0x29);
	if (b6 & 0x08)
		sfp_set_legacy_modes(sfp, true);
	if ((b6 & 0x30) || bc == 1) {
		sfp_mode_set_public(sfp, 0x5a);
		sfp_mode_set_public(sfp, 0x5b);
	}
	if (b6 > 0x3f && lo < 0x515 && hi > 0x4af)
		sfp_mode_set_public(sfp, 0x29);
	if ((b8 & 0x0c) && nominal) {
		if (lo < 0x2ee1 && hi > 0x283b)
			sfp_mode_set_public(sfp, 0x2a);
		if (lo < 0xc81 && hi > 0xc1b)
			sfp_mode_set_public(sfp, 0x0f);
		if (lo < 0x515 && hi > 0x4af)
			sfp_mode_set_public(sfp, 0x29);
	}
	if ((b8 & 0x04) && (sfp_ee(sfp, pl + 0x3c) & 0x01))
		sfp_mode_set_public(sfp, 0x2a);
	if ((b8 & 0x08) && (sfp_ee(sfp, pl + 0x3c) & 0x05))
		sfp_mode_set_public(sfp, 0x2a);

	/* Module encoding switches. */
	if (!sfp_is_sfp_like(sfp)) {
		if (!((s8)sfp_ee(sfp, 0x83) < 0))
			goto common;
		sfp_probe_qsfp_modes(sfp, pl);
	} else {
		sfp_probe_sfp_modes(sfp, pl);
	}

common:
	if (sfp_ee(sfp, pl + 0xa) & 0x15) {
		if (sfp_ee(sfp, pl + 0xc) > 0x1e)
			sfp_mode_set_public(sfp, 0x0f);
		if (sfp_ee(sfp, pl + 0xc) > 0x0b)
			sfp_mode_set_public(sfp, 0x29);
	}
	if (find_next_bit((unsigned long *)sfp->supported, 0x5c, 0) == 0x5c &&
	    sfp_ee(sfp, pl + 0xb) == 1 && lo < 0x515 && nominal &&
	    hi > 0x4af)
		sfp_mode_set_public(sfp, 0x29);

	/* Autoneg, Pause, Asym_Pause. */
	sfp_mode_set_public(sfp, 6);
	sfp_mode_set_public(sfp, 0xd);
	sfp_mode_set_public(sfp, 0xe);

	{
		u8 *pn = sfp->eeprom + pl + 0x28;
		u16 oui;

		memcpy(&oui, sfp->eeprom + pl + 0x14, sizeof(oui));
		if (!memcmp(pn, "SP7041-E", 8)) {
			sfp_mode_clear_public(sfp, 4);
			sfp_mode_clear_public(sfp, 5);
		} else if (!memcmp(pn, "XS+31LC10D", 10)) {
			sfp_mode_set_public(sfp, 0x21);
		} else if (oui == 0x5346 && sfp_ee(sfp, pl + 2) == 0 &&
			   !memcmp(pn, "SFP-GB-GE-T", 11)) {
			sfp_set_legacy_modes(sfp, false);
			sfp_mode_set_public(sfp, 0x29);
		} else if (!memcmp(pn, "SFP-2.5G-T", 10)) {
			sfp_mode_set_public(sfp, 0x2f);
		} else if (!memcmp(pn, "SFP-10/25GSR-85", 15)) {
			sfp_mode_set_public(sfp, 0x21);
		}
	}

	bc = sfp_ee(sfp, pl + 0xc);
	if (bc) {
		if (bc > 0xf9)
			sfp_mode_set_public(sfp, high ? 0x1f : 0x21);
		if (bc > 0x19)
			sfp_mode_set_public(sfp, high ? 0x2a : 0x2b);
		if (bc == 1) {
			sfp_mode_set_public(sfp, 0x5a);
			sfp_mode_set_public(sfp, 0x5b);
			sfp_mode_set_public(sfp, 0x0a);
		}
	}

	if (sfp_ident_is_qsfp_plus(sfp->eeprom[0])) {
		u8 v = sfp_ee(sfp, 0x83);	/* A2/upper page byte 3 */
		u8 w = sfp_ee(sfp, 0x86);

		if (v & 0x01)
			sfp_mode_set_public(sfp, 0x19);
		if (v & 0x02)
			sfp_mode_set_public(sfp, 0x19);
		if (v & 0x04)
			sfp_mode_set_public(sfp, 0x19);
		if (v & 0x08)
			sfp_mode_set_public(sfp, 0x18);
		if (v & 0x10)
			sfp_mode_set_public(sfp, 0x2b);
		if (v & 0x20)
			sfp_mode_set_public(sfp, 0x2b);
		if (v & 0x40)
			sfp_mode_set_public(sfp, 0x2b);
		if (w & 0x07)
			sfp_mode_set_public(sfp, 0x29);
		if (w & 0x08)
			sfp_mode_set_public(sfp, 0x05);

		switch (sfp->eeprom[0]) {
		case SFP_ID_QSFP_PLUS:
		case SFP_ID_QSFP56:
			sfp_mode_set_public(sfp, high ? 0x18 : 0x19);
			break;
		case SFP_ID_QSFP28:
			if (high) {
				sfp_mode_set_public(sfp, 0x26);
				sfp_mode_set_public(sfp, 0x18);
			} else {
				sfp_mode_set_public(sfp, 0x25);
			}
			break;
		default:
			break;
		}
	}

	/* MikroTik S+RJ10 copper module. */
	{
		u64 oui;
		u8 *pn = sfp->eeprom + pl + 0x28;

		memcpy(&oui, sfp->eeprom + pl + 0x14, sizeof(oui));
		if (oui == 0x6b69546f726b694dULL &&
		    !memcmp(pn, "S+RJ10", 6)) {
			sfp->supported[0] = 0;
			sfp->supported[1] = 0;
			sfp_mode_set_public(sfp, 0x0c);
			sfp_mode_set_public(sfp, 0x30);
			sfp_mode_set_public(sfp, 0x2f);
			sfp_set_legacy_modes(sfp, true);
		}
	}

	/* High-speed mode propagation. */
	{
		bool hs = high;
		unsigned long bit = 0;

		for (bit = 0; bit < 0x5c; bit++) {
			if (!test_bit(bit, (unsigned long *)sfp->supported))
				continue;
			if (bit < 0x3c)
				hs |= !!(0x84184448100003fULL >>
					 (bit & 0x3f) & 1);
			else
				hs = (bit == 0x42) || hs;
		}

		if (!hs) {
			if (!(sfp->supported[1] & BIT_ULL(27)))
				sfp_mode_set_public(sfp, 0x29);
			if (sfp_ident_is_qsfp_family(sfp->eeprom[0]) &&
			    (sfp->eeprom[0x71] & 0x70) == 0x40) {
				sfp_mode_clear_public(sfp, 0x46);
				sfp_mode_clear_public(sfp, 0x56);
				sfp_mode_clear_public(sfp, 0x3f);
				sfp_mode_clear_public(sfp, 0x51);
				sfp_mode_clear_public(sfp, 0x25);
				sfp_mode_clear_public(sfp, 0x3a);
				sfp_mode_clear_public(sfp, 0x28);
				sfp_mode_clear_public(sfp, 0x19);
			}
		} else {
			sfp_link_mode_defaults(sfp);
			if (sfp_ident_is_qsfp_family(sfp->eeprom[0]))
				sfp_qsfp_mode_fixup(sfp);
		}
	}
}

/* Vendor 0x10b308 */
static int sfp_sm_module_probe(struct phy_sfp *sfp, u32 event)
{
	u64 old_ident;
	int ret;
	u8 retries;

	if (event == SFP_E_INSERT) {
		sfp->probe_attempts = 3;
		sfp->retries = 0x5a;
		sfp->retry_delay_ms = 1000;
	} else if (event != SFP_E_TIMEOUT) {
		return 1;
	}

	old_ident = 0;
	memcpy(&old_ident, sfp->eeprom, sizeof(old_ident));

	ret = sfp_sm_probe_eeprom(sfp);
	retries = --sfp->retries;
	if (ret < 0) {
		if (sfp_ident_changed((u8)old_ident, sfp->eeprom[0])) {
			sfp_set_tx_disable_all(sfp, true);
			sfp->fsm = SFP_SM_MODULE_NOT_READY;
			return 2;
		}
		goto retry;
	}
	if (ret != 0)
		goto retry;

	/*
	 * Success: parse the module capabilities.
	 *
	 *   plain SFP          -> shared parser over the A0 cache
	 *   QSFP/QSFP+/QSFP28  -> shared parser over the A2/upper page
	 *   QSFP-DD/QSFP56     -> device-technology switch below
	 */
	if (sfp_is_sfp_like(sfp)) {
		sfp_probe_modes(sfp, 0x00);
		goto timings;
	}

	if (!sfp_ident_is_qsfpdd_family(sfp->eeprom[0])) {
		sfp_probe_modes(sfp, 0x80);
		goto timings;
	}

	{
		bool high = ((sfp_ee(sfp, 0x93) >> 4) - 10) < 6;
		u8 tech;

		if (((sfp_ee(sfp, 0xd4) - 10) & 0xff) < 6)
			sfp_mode_set_public(sfp, 0x49);
		else
			high = (((sfp_ee(sfp, 0x55) - 3) & 0xff) < 3);

		tech = sfp_ee(sfp, 0x56);
		if (tech == SFP_ID_QSFP28) {
			if (high) {
				sfp_mode_set_public(sfp, 0x26);
				goto do_defaults;
			}
			sfp_mode_set_public(sfp, 0x46);
			goto timings;
		}
		if (tech > SFP_ID_QSFP28) {
			if (!high)
				goto timings;
			goto do_defaults;
		}
		if (tech == SFP_ID_QSFP_PLUS) {
			if (high) {
				sfp_mode_set_public(sfp, 0x3b);
				goto do_defaults;
			}
			sfp_mode_set_public(sfp, 0x3a);
			goto timings;
		}
		if (tech == 0x0f) {
			if (high) {
				sfp_mode_set_public(sfp, 0x42);
				goto do_defaults;
			}
			sfp_mode_set_public(sfp, 0x3f);
			goto timings;
		}
		if (!high)
			goto timings;
		goto do_defaults;
	}

do_defaults:
	sfp_link_mode_defaults(sfp);
	sfp_qsfp_mode_fixup(sfp);
timings:
	sfp_set_timings(sfp);

	sfp->fsm = SFP_SM_MODULE_HIGH_POWER;
	return 2;

retry:
	if (!sfp_state_has(sfp, SFP_ST_AUTONEG_OFF)) {
		if (retries) {
			sfp_set_timer_ms(sfp, sfp->retry_delay_ms);
			return 0;
		}
		pr_info("phy_helper: %s: module probe failed: %d\n",
			sfp_name(sfp), ret);
		sfp->fsm = SFP_SM_MODULE_ERROR;
		return 2;
	}

	sfp->fsm = SFP_SM_MODULE_HIGH_POWER;
	return 2;
}

/* ------------------------------------------------ state dispatcher */

static int sfp_sm_handler_state(struct phy_sfp *sfp, u32 state, u32 event)
{
	switch (state) {
	case SFP_SM_MODULE_NOT_READY:
		return sfp_sm_module_not_ready(sfp, event);
	case SFP_SM_MODULE_PROBE:
		return sfp_sm_module_probe(sfp, event);
	case SFP_SM_MODULE_HIGH_POWER:
		return sfp_sm_module_high_power(sfp, event);
	case SFP_SM_TX_ENABLE:
		return sfp_sm_tx_enable(sfp, event);
	case SFP_SM_TX_OK:
		return sfp_sm_tx_ok(sfp, event);
	case SFP_SM_MODULE_ERROR:
		return sfp_sm_module_error(sfp, event);
	default:
		return 1;
	}
}

/*
 * Vendor 0x10a420.  Returns after running the state-entry/exit loop until
 * the machine settles (handler return != 2).
 */
void sfp_sm_event(struct phy_sfp *sfp, u32 event)
{
	u32 entry_state;
	int ret;

	if (!sfp)
		return;

	entry_state = sfp->fsm;
	ret = sfp_sm_handler_state(sfp, entry_state, event);
	if (ret != 1)
		goto run;

	if (event == SFP_E_OUTPUTS) {
		if (sfp_is_sfp_like(sfp))
			sfp_apply_state(sfp, sfp->state);
		return;
	}

	if (event != SFP_E_TIMEOUT && (event & ~2u) != SFP_E_DEV_UP)
		return;

	/* Timeout or a present/attach transition: re-evaluate the module. */
	if (sfp_state_has(sfp, SFP_ST_PRESENT)) {
		if (sfp_state_has(sfp, SFP_ST_ATTACHED)) {
			if (!sfp_is_sfp_like(sfp))
				return;
		}
	} else {
		u8 ident;

		if (sfp->type == 1)
			ident = SFP_ID_QSFP;
		else if (sfp->type == 2)
			ident = SFP_ID_QSFP_DD;
		else
			ident = 2;
		sfp_select_ops(sfp, ident);
		if (sfp_state_has(sfp, SFP_ST_ATTACHED) &&
		    !sfp_qsfp_ready(sfp))
			goto common;
		goto common_no_tx;
	}

common:
	sfp_set_tx_disable_all(sfp, true);
common_no_tx:
	if (sfp_state_has(sfp, SFP_ST_PRESENT) &&
	    (!sfp_is_sfp_like(sfp) || sfp_rate_match_allowed(sfp, 0x200)))
		sfp_rate_select_config(sfp, false);

	if (!sfp_state_has(sfp, SFP_ST_ATTACHED))
		sfp->work_stamp = 0;

	sfp_qsfp_set_present(sfp, true);
	sfp->state[0] &= ~0xb800;

	{
		u8 b4 = sfp_ident_is_qsfpdd_family(sfp->eeprom[0]) ?
			(sfp->eeprom[0x02] & 0x80) : 0;

		memset(sfp->eeprom + 1, 0, 0xff);
		sfp->eeprom[0x02] = b4;
	}

	sfp->supported[0] = 0;
	sfp->supported[1] = 0;
	sfp->flags &= ~(SFP_FLAG_ADV_CTRL | SFP_FLAG_MAC_MODE_CTRL |
			SFP_FLAG_RATE_MATCHING);
	sfp->copper_speed = 0;
	sfp->copper_speed_changed = 0;
	sfp->copper_link_modes = 0;
	sfp->copper_write_state = 0;
	sfp->fsm = SFP_SM_MODULE_NOT_READY;
	ret = 2;

run:
	while (ret == 2) {
		sfp->timer = 0;
		sfp_sm_handler_state(sfp, entry_state, SFP_E_REMOVE);
		entry_state = sfp->fsm;
		ret = sfp_sm_handler_state(sfp, entry_state, SFP_E_INSERT);
	}
}
