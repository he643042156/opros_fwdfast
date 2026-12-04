// SPDX-License-Identifier: GPL-2.0
/*
 * phy_sfp_quirks.c - vendor module-name quirk database and mode fixups.
 *
 * Vendor functions:
 *   0x109574 vendor-name sanitiser      0x109a7c vendor name assembly
 *   0x109ab4 "mikrotiks+rj02" test      0x109b00 "mikrotiks+rj10" test
 *   0x109968 QSFP mode fixup            0x10a07c rate-select/LP-mode config
 *   0x10a288 implied lower-speed modes  0x10be48 copper link-mode write
 *
 * The name lists are the vendor .data pointer arrays at 0x11bbf8
 * (10 x 100G modules), 0x11bc50 (fsqsfp-cwdm4-100g) and 0x11bc60 (7 x
 * GPON ONU modules); the strings were recovered from .rodata.str1.1.
 */
#include <linux/ctype.h>
#include <linux/string.h>
#include "phy_sfp.h"

#define SFP_VENDOR_NAME_LEN	32

/* 0x11bbf8 */
static const char * const sfp_edge_100g_names[] = {
	"edge100gqsfp28sl10ms",
	"edgecwdm100gq28sl102",
	"edge100gqsfp2810ms",
	"edgecwdm100gq28sl103",
	"edgecwdm100gq28sl403",
	"edgecwdm25gsfp281037",
	"edgecwdm25gsfp281035",
	"edgebidi100gq2810bms",
	"oemqsfp28-100g-bd-2",
	"fsq28-100g-bx10",
	NULL
};

/* 0x11bc50 */
static const char * const sfp_fsqsfp_100g_names[] = {
	"fsqsfp-cwdm4-100g",
	NULL
};

/* Vendor 0x109574: printable, lower-cased, NUL-terminated 16-byte copy. */
static int sfp_vendor_name_copy(char *dst, const u8 *src)
{
	int i, n = 0;

	for (i = 0; i < 16; i++) {
		u8 c = src[i];

		if (!c)
			break;
		if (!isprint(c))
			continue;
		if (isupper(c))
			c = tolower(c);
		dst[n++] = c;
	}
	return n;
}

/* Vendor 0x109a7c */
void sfp_get_vendor_name(struct phy_sfp *sfp, char *dst)
{
	u32 base = sfp_is_sfp_like(sfp) ? 0 : 0x80;
	int n;

	memset(dst, 0, SFP_VENDOR_NAME_LEN + 1);
	n = sfp_vendor_name_copy(dst, sfp->eeprom + base + 0x14);
	sfp_vendor_name_copy(dst + n, sfp->eeprom + base + 0x28);
}

/* Vendor 0x109ab4 / 0x109b00 */
bool sfp_vendor_is_rj02(struct phy_sfp *sfp)
{
	char name[SFP_VENDOR_NAME_LEN + 1];

	sfp_get_vendor_name(sfp, name);
	return !memcmp(name, "mikrotiks+rj02", 14);
}

bool sfp_vendor_is_rj10(struct phy_sfp *sfp)
{
	char name[SFP_VENDOR_NAME_LEN + 1];

	sfp_get_vendor_name(sfp, name);
	return !memcmp(name, "mikrotiks+rj10", 14);
}

static bool sfp_name_in_table(struct phy_sfp *sfp,
			      const char * const *table)
{
	char name[SFP_VENDOR_NAME_LEN + 1];
	int i;

	sfp_get_vendor_name(sfp, name);
	for (i = 0; table[i]; i++) {
		if (!memcmp(name, table[i], strlen(table[i])))
			return true;
	}
	return false;
}

/* Vendor 0x109968: clear modes that the detected QSFP module cannot do. */
void sfp_qsfp_mode_fixup(struct phy_sfp *sfp)
{
	u8 b;

	if (!sfp_ident_is_qsfpdd_family(sfp->eeprom[0])) {
		if ((sfp->eeprom[0x71] & 0x70) != 0x40)
			return;
		sfp_mode_clear_public(sfp, 0x49);
		sfp_mode_clear_public(sfp, 0x59);
		sfp_mode_clear_public(sfp, 0x42);
		sfp_mode_clear_public(sfp, 0x54);
		sfp_mode_clear_public(sfp, 0x26);
		sfp_mode_clear_public(sfp, 0x3b);
		sfp_mode_clear_public(sfp, 0x22);
		return;
	}

	b = sfp->eeprom[0xd3] & 0x1f;
	if (b != 0x0c) {
		if (b > 0x0c)
			return;
		if (b == 0x01) {
			sfp_mode_clear_public(sfp, 0x49);
			sfp_mode_clear_public(sfp, 0x59);
			sfp_mode_clear_public(sfp, 0x42);
			sfp_mode_clear_public(sfp, 0x54);
			sfp_mode_clear_public(sfp, 0x26);
			sfp_mode_clear_public(sfp, 0x3b);
			sfp_mode_clear_public(sfp, 0x22);
			return;
		}
		if (b == 0x03) {
			sfp_mode_clear_public(sfp, 0x49);
			sfp_mode_clear_public(sfp, 0x18);
			return;
		}
		return;
	}

	sfp_mode_clear_public(sfp, 0x49);
	sfp_mode_clear_public(sfp, 0x59);
	sfp_mode_clear_public(sfp, 0x42);
	sfp_mode_clear_public(sfp, 0x26);
	sfp_mode_clear_public(sfp, 0x18);
}

/*
 * Vendor 0x10a288: when a high-speed mode is supported, also advertise the
 * lower-speed modes in the same family.  The chain is bit-exact with the
 * vendor constants.
 */
void sfp_link_mode_defaults(struct phy_sfp *sfp)
{
	unsigned long bit = 0;

	while (1) {
		bit = find_next_bit((unsigned long *)sfp->supported, 0x5c,
				    bit);
		if (bit > 0x5b)
			break;

		switch (bit) {
		case 0x49:
			sfp_mode_set_public(sfp, 0x42);
			fallthrough;
		case 0x42:
			sfp_mode_set_public(sfp, 0x3b);
			fallthrough;
		case 0x3b:
			sfp_mode_set_public(sfp, 0x26);
			fallthrough;
		case 0x26:
			sfp_mode_set_public(sfp, 0x36);
			fallthrough;
		case 0x36:
			if (sfp_ident_is_qsfp_family(sfp->eeprom[0]))
				sfp_mode_set_public(sfp, 0x22);
			fallthrough;
		case 0x22:
			if (sfp_ident_is_qsfp_family(sfp->eeprom[0]))
				sfp_mode_set_public(sfp, 0x18);
			sfp_mode_set_public(sfp, 0x1f);
			fallthrough;
		case 0x18:
		case 0x1f:
			sfp_mode_set_public(sfp, 0x2a);
			fallthrough;
		case 0x2a:
			sfp_mode_set_public(sfp, 0x30);
			sfp_mode_set_public(sfp, 0x2f);
			sfp_mode_set_public(sfp, 0x0f);
			sfp_mode_set_public(sfp, 0x29);
			fallthrough;
		case 0x2f:
			sfp_mode_set_public(sfp, 5);
			break;
		default:
			break;
		}
		bit++;
	}
}

/* Vendor 0x10a07c */
int sfp_rate_select_config(struct phy_sfp *sfp, bool enable)
{
	u8 b;
	u32 val;
	int ret;

	if (!sfp_ident_is_qsfp_family(sfp->eeprom[0])) {
		ret = sfp_i2c_read(sfp, 1, 0x76, &b, 1);
		if (ret)
			return ret;
		b = (b & ~0x1) | (enable ? 1 : 0);
		return sfp_i2c_write_byte(sfp, 1, 0x76, b);
	}

	if (sfp_ident_is_qsfp_plus(sfp->eeprom[0])) {
		u8 pageval, low = 0;

		ret = sfp_i2c_read(sfp, 0, 0x5d, &pageval, 1);
		if (ret)
			return ret;

		val = pageval & 0xf0;
		if (enable) {
			if (((sfp->eeprom[0x01] - 6) & 0xff) <= 2) {
				u8 type = sfp->eeprom[0x81];

				if (((type & 0x3) - 1) > 2) {
					/* compatibility scan, vendor dead-ish */
					if (sfp_name_in_table(sfp,
							      sfp_edge_100g_names))
						low = 4;
					else if (sfp_name_in_table(sfp,
								   sfp_fsqsfp_100g_names))
						low = 0;
					else
						low = 0;
				} else {
					low = (type & 0x20) ? 0x0c : 0x04;
				}
			} else {
				low = 0;
			}
			val = (val & 0xf0) | low;
			if (!(sfp->gpio_mask & BIT(SFP_GPIO_QSFP_LPMODE)))
				val |= 1;
		} else {
			val = 0;
		}
		ret = sfp_i2c_write_byte(sfp, 0, 0x5d, (u8)val);
		if (ret)
			return ret;
	}

	/* Toggle the LPMODE bit of the lane-0 state and refresh outputs. */
	if (enable)
		sfp->state[0] &= ~SFP_ST_QSFP_LPMODE;
	else
		sfp->state[0] |= SFP_ST_QSFP_LPMODE;
	sfp_output_update(sfp, sfp->state[0]);
	return 0;
}

/* Vendor 0x10be48: MikroTik copper link-mode advertisement write. */
int sfp_copper_write_link_modes(struct phy_sfp *sfp, u16 modes)
{
	u8 payload[8];
	u16 swapped = swab16(modes);
	int ret;

	if (sfp->copper_link_modes == modes && sfp->copper_write_state >= 2)
		return 0;

	sfp->copper_write_state = 1;
	sfp->copper_link_modes = modes;

	memset(payload, 0, sizeof(payload));
	payload[0] = 0xff;
	payload[4] = 0x02;
	memcpy(payload + 5, &swapped, sizeof(swapped));
	payload[7] = 0x05;

	ret = phy_sfp_eeprom_write_direct(sfp, payload, 0x2f8,
					  sizeof(payload));
	if (!ret) {
		sfp->copper_write_state = 2;
		return 0;
	}
	return -EIO;
}
