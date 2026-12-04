// SPDX-License-Identifier: GPL-2.0
/*
 * phy_sfp.c - SFP/QSFP cage parsing, runtime lifecycle and state helpers.
 *
 * Vendor functions:
 *   0x108390 sfp_get_drvinfo        0x1083e4 sfp_free_gpios
 *   0x1084c4 _sfp_request_gpios     0x108648 _qsfp_request_gpios
 *   0x108718 sfp_request_gpios      0x108790 sfp_of_get
 *   0x108af0 sfp_of_init            0x108b08/0x108b28 mode bit helpers
 *   0x108b48/0x108b98/0x108bb8 ident helpers
 *   0x108c04 state_has              0x108c4c supports_feature
 *   0x108c90 output update          0x108cb4/0x108cc0/0x108ccc i2c glue
 *   0x108cdc sfp soft set           0x108dc0 apply state
 *   0x108e00 tx-disable all         0x108e40 legacy copper modes
 *   0x10905c timer                  0x109118/0x1091a4 gpio raw access
 *   0x109128/0x1091bc qsfp gpio     0x1092a0/0x1093b8 soft set
 *   0x109530 rate-match check       0x1096e0/0x109714 ident/qbuf
 *   0x109768 select ops             0x109968 mode fixup
 *   0x109a30/0x109a4c ident preds   0x109b48 qsfp ready
 *   0x109b8c timings                0x109be4 soft LOS
 *   0x109cec/0x109db4 soft get      0x109e68/0x109f4c state get/set
 *   0x10a010 qsfp family            0x10a038 qsfp present bits
 *   0x10becc phy_sfp_create         0x10c180 phy_sfp_destroy
 *   0x10c1a4 get_state              0x10c1e0 set_state
 *   0x10c304 check_state            0x10c740..0x10c780 accessors
 */
#include <linux/i2c.h>
#include <linux/i2c-mux.h>
#include <linux/gpio.h>
#include <linux/gpio/consumer.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/etherdevice.h>
#include "phy_sfp.h"

/* ------------------------------------------------------------- helpers */

const char *sfp_name(struct phy_sfp *sfp)
{
	if (sfp && sfp->phy && sfp->phy->mii.dev)
		return netdev_name(sfp->phy->mii.dev);
	return "phy_helper";
}

static bool sfp_desc_present(const struct gpio_desc *d)
{
	return d && !IS_ERR(d);
}

/* Vendor 0x108b48: QSFP family identifier (QSFP/QSFP28/QSFP-DD/QSFP56). */
bool sfp_ident_is_qsfp(u8 ident)
{
	switch (ident) {
	case SFP_ID_QSFP:
	case SFP_ID_QSFP_PLUS:
	case SFP_ID_QSFP28:
	case SFP_ID_QSFP_DD:
	case SFP_ID_QSFP56:
		return true;
	default:
		return false;
	}
}

/* Vendor 0x108b98: QSFP-DD/QSFP56/CMIS identifiers. */
bool sfp_ident_is_qsfpdd(u8 ident)
{
	return ident == SFP_ID_QSFP_DD || ident == SFP_ID_QSFP56 ||
	       ident == SFP_ID_QSFP_CMIS;
}

/* Vendor 0x109a30: QSFP/QSFP+/QSFP28. */
bool sfp_ident_is_qsfp_plus(u8 ident)
{
	return ident == SFP_ID_QSFP || ident == SFP_ID_QSFP_PLUS ||
	       ident == SFP_ID_QSFP28;
}

/* Vendor 0x1096e0 */
bool sfp_ident_is_qsfpdd_family(u8 ident)
{
	return sfp_ident_is_qsfpdd(ident) && sfp_ident_is_qsfp(ident);
}

/* Vendor 0x10a010 */
bool sfp_ident_is_qsfp_family(u8 ident)
{
	return sfp_ident_is_qsfp_plus(ident) || sfp_ident_is_qsfpdd_family(ident);
}

/* Vendor 0x109a4c */
bool sfp_is_sfp_like(struct phy_sfp *sfp)
{
	if (!sfp)
		return false;
	return !sfp_ident_is_qsfp_family(sfp->eeprom[0]);
}

/* Vendor 0x108bb8 */
int sfp_ident_changed(u8 old_ident, u8 new_ident)
{
	if (sfp_ident_is_qsfp(old_ident) != sfp_ident_is_qsfp(new_ident))
		return 1;
	return sfp_ident_is_qsfpdd(old_ident) != sfp_ident_is_qsfpdd(new_ident);
}

/* Vendor 0x108c04 */
bool sfp_state_has(struct phy_sfp *sfp, u32 mask)
{
	int i;

	if (!sfp)
		return false;
	if (!((sfp->gpio_mask | sfp->caps_mask) & mask))
		return false;
	for (i = 0; i < sfp->lanes && i < ARRAY_SIZE(sfp->state); i++)
		if (sfp->state[i] & mask)
			return true;
	return false;
}

/* Vendor 0x108c4c: EEPROM enhanced-option bit test. */
bool sfp_supports_feature(struct phy_sfp *sfp, u32 mask)
{
	if (sfp_state_has(sfp, SFP_ST_AUTONEG_OFF))
		return mask == 0x8 || mask == 0x40;
	return (mask & ~(u32)sfp->eeprom[0x5d]) == 0;
}

/* Vendor 0x109530: copper rate-matching mask test. */
bool sfp_rate_match_allowed(struct phy_sfp *sfp, u32 mask)
{
	u16 v;

	if (sfp_state_has(sfp, SFP_ST_AUTONEG_OFF))
		return mask == 0x200 || mask == 0x2;
	memcpy(&v, sfp->eeprom + 0x40, sizeof(v));
	v = swab16(v);
	return (mask & ~(u32)v) == 0;
}

/* Vendor 0x10905c */
void sfp_set_timer_ms(struct phy_sfp *sfp, u32 ms)
{
	if (sfp)
		sfp->timer = jiffies + msecs_to_jiffies(ms);
}

/* Vendor 0x108b08 with the shared link-mode bitmap at +0x20. */
static void sfp_mode_set(struct phy_sfp *sfp, unsigned int bit)
{
	phy_link_mode_set(sfp->supported, bit);
}

/* Vendor 0x108b28 */
static void sfp_mode_clear(struct phy_sfp *sfp, unsigned int bit)
{
	if (bit < 64)
		sfp->supported[0] &= ~BIT_ULL(bit);
	else if (bit < 128)
		sfp->supported[1] &= ~BIT_ULL(bit - 64);
}

/* Vendor 0x108e40: the six legacy 10M..1G copper mode bits. */
void sfp_set_legacy_modes(struct phy_sfp *sfp, bool enable)
{
	static const unsigned int bits[] = { 4, 5, 3, 2, 1, 0 };
	int i;

	for (i = 0; i < ARRAY_SIZE(bits); i++) {
		if (enable)
			sfp_mode_set(sfp, bits[i]);
		else
			sfp_mode_clear(sfp, bits[i]);
	}
}

/* ------------------------------------------------ GPIO descriptors */

static struct gpio_desc *sfp_gpio_desc(struct phy_sfp *sfp, unsigned int bit)
{
	if (!sfp)
		return NULL;

	if (bit == SFP_GPIO_PRESENT)
		return sfp->gpio[0];

	if (sfp->gpio_kind == SFP_GPIO_FACE_QSFP) {
		switch (bit) {
		case SFP_GPIO_QSFP_RESETN:	return sfp->gpio_alt[0];
		case SFP_GPIO_QSFP_MODSELN:	return sfp->gpio_alt[1];
		case SFP_GPIO_QSFP_LPMODE:	return sfp->gpio_alt[2];
		case SFP_GPIO_QSFP_RS0:		return sfp->gpio_alt[3];
		default:			return NULL;
		}
	}

	switch (bit) {
	case SFP_GPIO_TX_DISABLE:	return sfp->gpio[1];
	case SFP_GPIO_TX_FAULT:		return sfp->gpio[2];
	case SFP_GPIO_LOS:		return sfp->gpio[3];
	case SFP_GPIO_RS0:		return sfp->gpio[4];
	case SFP_GPIO_RS1:		return sfp->gpio[5];
	default:			return NULL;
	}
}

/* Vendor 0x109118 */
static __maybe_unused int sfp_gpio_raw_get(unsigned int gpio)
{
	struct gpio_desc *desc = gpio_to_desc(gpio);

	if (!desc)
		return 0;
	return gpiod_get_raw_value_cansleep(desc);
}

/* Vendor 0x1091a4 */
static __maybe_unused void sfp_gpio_raw_set(unsigned int gpio, int value)
{
	struct gpio_desc *desc = gpio_to_desc(gpio);

	if (desc)
		gpiod_set_raw_value_cansleep(desc, value);
}

/* --------------------------------------------- per-lane state plumbing */

/* Vendor 0x108c90 */
void sfp_output_update(struct phy_sfp *sfp, u32 state0)
{
	if (!sfp)
		return;
	if (sfp->output_state == 0xffffffff)
		sfp->output_state = state0 ^ 0x3ff;
	if (sfp->gpio_kind == SFP_GPIO_FACE_QSFP)
		sfp_qsfp_gpio_state_set(sfp, state0);
	else
		sfp_gpio_state_set(sfp, state0);
}

/* Vendor 0x108dc0 */
void sfp_apply_state(struct phy_sfp *sfp, const u32 *state)
{
	if (!sfp || !state)
		return;
	if (sfp_state_has(sfp, SFP_ST_PRESENT))
		sfp_soft_set_state(sfp, state);
	sfp_output_update(sfp, state[0]);
}

/* Vendor 0x108e00 */
void sfp_set_tx_disable_all(struct phy_sfp *sfp, bool disable)
{
	int i;

	if (!sfp)
		return;
	for (i = 0; i < sfp->lanes && i < ARRAY_SIZE(sfp->state); i++) {
		if (disable)
			sfp->state[i] |= SFP_ST_TX_DISABLE;
		else
			sfp->state[i] &= ~SFP_ST_TX_DISABLE;
	}
	sfp_apply_state(sfp, sfp->state);
}

/* Vendor 0x10a038 */
void sfp_qsfp_set_present(struct phy_sfp *sfp, bool present)
{
	if (!sfp || !sfp_ident_is_qsfp_family(sfp->eeprom[0]))
		return;
	if (present)
		sfp->state[0] |= 0x140;
	else
		sfp->state[0] &= ~0x40;
	sfp_output_update(sfp, sfp->state[0]);
}

/* Vendor 0x109be4: combine the raw LOS input with module status bytes. */
bool sfp_soft_los_status(struct phy_sfp *sfp, bool raw)
{
	if (!sfp)
		return raw;
	if (sfp_state_has(sfp, SFP_ST_SPECIAL))
		return false;
	if (sfp_state_has(sfp, SFP_ST_A0_VALID))
		return false;
	if (sfp_state_has(sfp, SFP_ST_A0_PENDING))
		return true;

	if (sfp_is_sfp_like(sfp)) {
		bool a = sfp_rate_match_allowed(sfp, 0x2);
		bool b = sfp_rate_match_allowed(sfp, 0x4);
		bool c;

		if (!a && !b)
			return false;
		c = sfp_rate_match_allowed(sfp, 0x6);
		return (raw == a) && !c;
	}

	if (sfp_ident_is_qsfp_plus(sfp->eeprom[0]))
		return (sfp->eeprom[0xc3] & 0x2) ? !raw : false;

	if (sfp_ident_is_qsfpdd_family(sfp->eeprom[0]))
		return (sfp->qbuf && (sfp->qbuf[0x1e] & 0x2)) ? !raw : false;

	return false;
}

/* Vendor 0x109e68 */
u32 sfp_gpio_state_get(struct phy_sfp *sfp)
{
	u32 state = 0;
	unsigned int bit;

	for (bit = 0; bit < 10; bit++) {
		struct gpio_desc *desc;
		int raw;

		if (!(sfp->gpio_mask & BIT(bit)))
			continue;
		if (SFP_GPIO_OUTPUT_MASK & BIT(bit))
			continue;
		desc = sfp_gpio_desc(sfp, bit);
		if (!desc)
			continue;
		raw = gpiod_get_raw_value_cansleep(desc);

		if (bit == SFP_GPIO_PRESENT) {
			state |= ((sfp->gpio_pol & 1) ^ (raw == 0));
		} else if (bit == SFP_GPIO_LOS) {
			bool v = sfp_soft_los_status(sfp,
						     ((sfp->gpio_pol >> bit) & 1) != raw);

			if (v)
				state |= BIT(bit);
		} else {
			state |= (((sfp->gpio_pol >> bit) & 1) ^ raw) << bit;
		}
	}
	return state;
}

/* Vendor 0x109f4c */
void sfp_gpio_state_set(struct phy_sfp *sfp, u32 state)
{
	unsigned int bit;

	for (bit = 0; bit < 10; bit++) {
		struct gpio_desc *desc;
		u32 bitval, polbit, val;

		if (!(sfp->gpio_mask & BIT(bit)))
			continue;
		if (!(SFP_GPIO_OUTPUT_MASK & BIT(bit)))
			continue;
		if (!((sfp->output_state ^ state) & BIT(bit)))
			continue;

		bitval = (state >> bit) & 1;
		sfp->output_state = (sfp->output_state & ~BIT(bit)) |
				    (bitval << bit);
		polbit = (sfp->gpio_pol >> bit) & 1;

		if (sfp->type == 0)
			val = polbit ^ bitval;
		else if (sfp_is_sfp_like(sfp))
			val = (bitval ^ polbit ^ 1) & 1;
		else
			val = bitval ^ polbit;

		desc = sfp_gpio_desc(sfp, bit);
		if (desc)
			gpiod_set_raw_value_cansleep(desc, val & 1);
	}
}

/* Vendor 0x109128 */
u32 sfp_qsfp_gpio_state_get(struct phy_sfp *sfp)
{
	u32 state = 0;
	unsigned int bit;

	for (bit = 0; bit < 10; bit++) {
		struct gpio_desc *desc;
		int raw;

		if (!(sfp->gpio_mask & BIT(bit)))
			continue;
		if (SFP_GPIO_OUTPUT_MASK & BIT(bit))
			continue;
		desc = sfp_gpio_desc(sfp, bit);
		if (!desc)
			continue;
		raw = gpiod_get_raw_value_cansleep(desc);
		state |= (((sfp->gpio_pol >> bit) & 1) ^ (raw == 0)) << bit;
	}
	return state;
}

/* Vendor 0x1091bc */
void sfp_qsfp_gpio_state_set(struct phy_sfp *sfp, u32 state)
{
	unsigned int bit;

	for (bit = 0; bit < 10; bit++) {
		struct gpio_desc *desc;
		u32 bitval, polbit, val;

		if (!(sfp->gpio_mask & BIT(bit)))
			continue;
		if (!(SFP_GPIO_OUTPUT_MASK & BIT(bit)))
			continue;
		if (!((sfp->output_state ^ state) & BIT(bit)))
			continue;

		bitval = (state >> bit) & 1;
		sfp->output_state = (sfp->output_state & ~BIT(bit)) |
				    (bitval << bit);
		polbit = (sfp->gpio_pol >> bit) & 1;

		if (bit == SFP_GPIO_QSFP_LPMODE) {
			/* Vendor handles bit 8 through gpio[+0x6c] and
			 * skips straight to bit 9.
			 */
			val = bitval ^ polbit;
			desc = sfp_gpio_desc(sfp, SFP_GPIO_QSFP_LPMODE);
		} else {
			val = (bitval ^ polbit ^ 1) & 1;
			desc = sfp_gpio_desc(sfp, bit);
		}

		if (desc)
			gpiod_set_raw_value_cansleep(desc, val & 1);
	}
}

/* ------------------------------------------- soft state (EEPROM regs) */

/* Vendor 0x108cdc */
static void sfp_soft_set_state_sfp(struct phy_sfp *sfp, const u32 *state)
{
	u32 v = state[0];
	u8 b;
	int ret;

	if (sfp_state_has(sfp, SFP_ST_A0_VALID) ||
	    sfp_state_has(sfp, SFP_ST_A0_PENDING) ||
	    sfp_state_has(sfp, SFP_ST_VENDOR_QUIRK))
		return;
	if (!sfp_supports_feature(sfp, 0x8))
		return;

	ret = sfp_i2c_read(sfp, 1, 0x6e, &b, 1);
	if (!ret) {
		u8 n = b & ~0x8;

		if (v & 0x30)
			n |= 0x8;
		sfp_i2c_write_byte(sfp, 1, 0x6e, n);
	}

	ret = sfp_i2c_read(sfp, 1, 0x76, &b, 1);
	if (!ret) {
		u8 n = b & ~0x8;

		if (v & 0x30)
			n |= 0x8;
		sfp_i2c_write_byte(sfp, 1, 0x76, n);
	}
}

static u32 sfp_lane_disable_mask(struct phy_sfp *sfp, const u32 *state)
{
	u32 mask = 0;
	u32 i;

	for (i = 0; i < sfp->lanes && i < 8; i++)
		if (state[i] & SFP_ST_TX_DISABLE)
			mask |= BIT(i);
	return mask;
}

/* Vendor 0x1093b8 */
static void sfp_soft_set_state_qsfp(struct phy_sfp *sfp, const u32 *state)
{
	u32 mask;
	u8 b;
	int ret;

	if (sfp_state_has(sfp, SFP_ST_A0_VALID) ||
	    sfp_state_has(sfp, SFP_ST_A0_PENDING))
		return;

	mask = sfp_lane_disable_mask(sfp, state);
	ret = sfp_i2c_read(sfp, 0, 0x56, &b, 1);
	if (!ret) {
		b = (b & 0xf0) | (mask & 0xf);
		ret = sfp_i2c_write_byte(sfp, 0, 0x56, b);
		if (ret)
			pr_err("phy_helper: %s: qsfp tx-disable write: %d\n",
			       sfp_name(sfp), ret);
	} else {
		pr_err("phy_helper: %s: qsfp tx-disable read: %d\n",
		       sfp_name(sfp), ret);
	}
}

/* Vendor 0x1092a0 */
static void sfp_soft_set_state_qsfpdd(struct phy_sfp *sfp, const u32 *state)
{
	u32 mask;
	u8 b;
	int ret;

	if (sfp_state_has(sfp, SFP_ST_A0_VALID) ||
	    sfp_state_has(sfp, SFP_ST_A0_PENDING) ||
	    (sfp->eeprom[0x02] & 0x80))
		return;

	mask = sfp_lane_disable_mask(sfp, state);
	ret = sfp_i2c_set_page(sfp, 0x10);
	if (!ret) {
		ret = sfp_i2c_read(sfp, 0, 0x7f, &b, 1);
		if (!ret && b == 0x10)
			ret = sfp_i2c_write_byte(sfp, 0, 0x82, mask & 0xff);
		sfp_i2c_set_page(sfp, 0);
		if (ret)
			pr_err("phy_helper: %s: qsfpdd tx-disable: %d\n",
			       sfp_name(sfp), ret);
	} else {
		pr_err("phy_helper: %s: qsfpdd page select: %d\n",
		       sfp_name(sfp), ret);
	}
}

int sfp_soft_set_state(struct phy_sfp *sfp, const u32 *state)
{
	switch (sfp->kind) {
	case SFP_KIND_SFP:
		sfp_soft_set_state_sfp(sfp, state);
		break;
	case SFP_KIND_QSFP:
		sfp_soft_set_state_qsfp(sfp, state);
		break;
	case SFP_KIND_QSFP_DD:
		sfp_soft_set_state_qsfpdd(sfp, state);
		break;
	}
	return 0;
}

/* Vendor 0x109db4 */
static int sfp_soft_get_state_sfp(struct phy_sfp *sfp, u32 *state)
{
	u8 b;
	int ret;

	if (!sfp_supports_feature(sfp, 0x20) &&
	    !sfp_supports_feature(sfp, 0x10))
		return 0;

	ret = sfp_i2c_read(sfp, 1, 0x6e, &b, 1);
	if (ret)
		return ret;

	if (sfp_supports_feature(sfp, 0x20))
		state[0] |= b & 0x4;
	if (sfp_supports_feature(sfp, 0x10) &&
	    sfp_soft_los_status(sfp, (b >> 1) & 1))
		state[0] |= SFP_ST_LOS;
	return 0;
}

/* Vendor 0x109cec */
static int sfp_soft_get_state_qsfp(struct phy_sfp *sfp, u32 *state)
{
	u32 val;
	u32 i;
	int ret;

	if (!(sfp->eeprom[0xc3] & 0x0a))
		return -1;

	/* Vendor FUN_00109284 hardcodes page 0 (A0). */
	ret = sfp_i2c_read(sfp, 0, 0x03, &val, sizeof(val));
	if (ret)
		return ret;

	for (i = 0; i < sfp->lanes && i < 8; i++) {
		if ((val & BIT(i)) & 0xf) {
			if (sfp_soft_los_status(sfp, true))
				state[i] |= SFP_ST_LOS;
		}
		if ((sfp->eeprom[0xc3] & 0x8) &&
		    (((val >> 8) & BIT(i)) & 0xf))
			state[i] |= SFP_ST_TX_FAULT;
	}
	return 0;
}

/* Vendor 0x10ac50 */
static int sfp_soft_get_state_qsfpdd(struct phy_sfp *sfp, u32 *state)
{
	u8 rx = 0, tx = 0;
	u32 i;
	int ret;

	if (sfp->qbuf && !(sfp->qbuf[0x1d] & 1) &&
	    !((sfp->qbuf[0x1e] >> 1) & 1))
		return -1;

	ret = sfp_i2c_set_page(sfp, 0x11);
	if (!ret) {
		ret = sfp_i2c_read(sfp, 0, 0x87, &rx, 1);
		if (!ret)
			ret = sfp_i2c_read(sfp, 0, 0x93, &tx, 1);
		sfp_i2c_set_page(sfp, 0);
	}
	if (ret)
		return ret;

	for (i = 0; i < sfp->lanes && i < 8; i++) {
		if ((tx >> i) & 1)
			state[i] |= SFP_ST_LOS;
		if ((rx >> i) & 1)
			state[i] |= SFP_ST_TX_FAULT;
	}
	return 0;
}

int sfp_soft_get_state(struct phy_sfp *sfp, u32 *state)
{
	switch (sfp->kind) {
	case SFP_KIND_SFP:
		return sfp_soft_get_state_sfp(sfp, state);
	case SFP_KIND_QSFP:
		return sfp_soft_get_state_qsfp(sfp, state);
	case SFP_KIND_QSFP_DD:
		return sfp_soft_get_state_qsfpdd(sfp, state);
	}
	return -1;
}

/* ---------------------------------------------------------- DT parsing */

static const struct of_device_id sfp_of_match[] = {
	{ .compatible = "rb,sfp",	.data = (void *)0 },
	{ .compatible = "rb,qsfp",	.data = (void *)1 },
	{ .compatible = "rb,qsfpdd",	.data = (void *)2 },
	{ }
};

/*
 * 6.18 substitution: of_get_named_gpio_flags() is gone.  Use
 * fwnode_gpiod_get_index() (GPIOD_ASIS) which requests the descriptor and
 * reports the DT active-low flag through gpiod_is_active_low().  The
 * legacy GPIO number is kept for the vendor-visible sfp_of prefix.
 */
static int sfp_of_get_gpio(struct device_node *np, const char *con_id,
			   int index, struct gpio_desc **out, s32 *num,
			   u8 *polarity, bool invert_for_polarity)
{
	struct gpio_desc *desc;

	desc = fwnode_gpiod_get_index(of_fwnode_handle(np), con_id, index,
				      GPIOD_ASIS, "phy_helper-sfp");
	if (IS_ERR(desc)) {
		*out = NULL;
		*num = -1;
		*polarity = 0;
		return PTR_ERR(desc);
	}

	*out = desc;
	*num = desc_to_gpio(desc);
	*polarity = invert_for_polarity ? !gpiod_is_active_low(desc) :
					  gpiod_is_active_low(desc);
	return 0;
}

static void sfp_of_put_gpios(struct sfp_of *sfp)
{
	struct gpio_desc **descs[] = {
		&sfp->module_present_desc, &sfp->tx_disable_desc,
		&sfp->tx_fault_desc, &sfp->rx_lose_desc,
		&sfp->rate_select0_desc, &sfp->rate_select1_desc,
		&sfp->resetn_desc, &sfp->lp_mode_desc, &sfp->mod_seln_desc,
	};
	unsigned int i, j;

	/*
	 * QSFP aliases (resetn/lp-mode/mod-seln) point at the same
	 * descriptors as tx-disable/tx-fault/rx-lose; put each once.
	 */
	for (i = 0; i < ARRAY_SIZE(descs); i++) {
		struct gpio_desc *d = *descs[i];
		bool seen = false;

		if (!sfp_desc_present(d)) {
			*descs[i] = NULL;
			continue;
		}
		for (j = 0; j < i; j++)
			if (*descs[j] == d)
				seen = true;
		if (!seen)
			gpiod_put(d);
		*descs[i] = NULL;
	}
}

/* Vendor 0x108790 */
struct sfp_of *sfp_of_get(struct device_node *from)
{
	struct of_device_id const *match;
	struct device_node *np;
	struct sfp_of *sfp;
	struct i2c_adapter *adap;
	int ret;

	np = of_find_matching_node_and_match(from, sfp_of_match, &match);
	if (!np || !match) {
		pr_err("phy_helper: no SFP node found\n");
		return ERR_PTR(-ENOENT);
	}

	sfp = kzalloc(sizeof(*sfp), GFP_KERNEL);
	if (!sfp) {
		of_node_put(np);
		return ERR_PTR(-ENOMEM);
	}

	sfp->type = (u32)(uintptr_t)match->data;
	sfp->tx_disable_gpio = -1;
	sfp->tx_fault_gpio = -1;
	sfp->rx_lose_gpio = -1;
	sfp->rate_select0_gpio = -1;
	sfp->rate_select1_gpio = -1;

	ret = sfp_of_get_gpio(np, "module-present", 0,
			      &sfp->module_present_desc,
			      &sfp->module_present_gpio,
			      &sfp->module_present_polarity, true);
	if (ret) {
		pr_err("phy_helper: module-present-gpios: %d\n", ret);
		goto err;
	}

	if (sfp->type == 0) {
		ret = sfp_of_get_gpio(np, "tx-disable", 0,
				      &sfp->tx_disable_desc,
				      &sfp->tx_disable_gpio,
				      &sfp->tx_disable_polarity, false);
		if (ret) {
			pr_err("phy_helper: tx-disable-gpios: %d\n", ret);
			goto err;
		}
		sfp->resetn_desc = sfp->tx_disable_desc;

		ret = sfp_of_get_gpio(np, "tx-fault", 0,
				      &sfp->tx_fault_desc,
				      &sfp->tx_fault_gpio,
				      &sfp->tx_fault_polarity, false);
		if (ret) {
			pr_err("phy_helper: tx-fault-gpios: %d\n", ret);
			goto err;
		}
		sfp->lp_mode_desc = sfp->tx_fault_desc;

		ret = sfp_of_get_gpio(np, "rx-lose", 0,
				      &sfp->rx_lose_desc,
				      &sfp->rx_lose_gpio,
				      &sfp->rx_lose_polarity, false);
		if (ret) {
			pr_err("phy_helper: rx-lose-gpios: %d\n", ret);
			goto err;
		}
		sfp->mod_seln_desc = sfp->rx_lose_desc;

		ret = sfp_of_get_gpio(np, "rate-select", 0,
				      &sfp->rate_select0_desc,
				      &sfp->rate_select0_gpio,
				      &sfp->rate_select0_polarity, false);
		if (ret)
			sfp->rate_select0_gpio = -1;
		ret = sfp_of_get_gpio(np, "rate-select", 1,
				      &sfp->rate_select1_desc,
				      &sfp->rate_select1_gpio,
				      &sfp->rate_select1_polarity, false);
		if (ret)
			sfp->rate_select1_gpio = -1;
	} else {
		ret = sfp_of_get_gpio(np, "resetn", 0,
				      &sfp->resetn_desc,
				      &sfp->tx_disable_gpio,
				      &sfp->resetn_polarity, false);
		if (ret) {
			pr_err("phy_helper: resetn-gpios: %d\n", ret);
			goto err;
		}
		sfp->tx_disable_desc = sfp->resetn_desc;

		ret = sfp_of_get_gpio(np, "lp-mode", 0,
				      &sfp->lp_mode_desc,
				      &sfp->tx_fault_gpio,
				      &sfp->lp_mode_polarity, false);
		if (ret) {
			pr_err("phy_helper: lp-mode-gpios: %d\n", ret);
			goto err;
		}
		sfp->tx_fault_desc = sfp->lp_mode_desc;

		ret = sfp_of_get_gpio(np, "mod-seln", 0,
				      &sfp->mod_seln_desc,
				      &sfp->rx_lose_gpio,
				      &sfp->mod_seln_polarity, false);
		if (ret) {
			pr_err("phy_helper: mod-seln-gpios: %d\n", ret);
			goto err;
		}
		sfp->rx_lose_desc = sfp->mod_seln_desc;
	}

	{
		struct device_node *bus;

		bus = of_parse_phandle(np, "i2c-bus", 0);
		if (!bus) {
			pr_err("phy_helper: missing i2c-bus phandle\n");
			ret = -ENODEV;
			goto err;
		}
		adap = of_get_i2c_adapter_by_node(bus);
		of_node_put(bus);
		if (!adap) {
			pr_err("phy_helper: i2c-bus adapter not found\n");
			ret = -ENXIO;
			goto err;
		}
		sfp->i2c_nr = adap->nr;
		i2c_put_adapter(adap);
	}

	sfp_request_gpios(sfp);
	return sfp;

err:
	sfp_of_put_gpios(sfp);
	of_node_put(np);
	kfree(sfp);
	return ERR_PTR(ret);
}
EXPORT_SYMBOL(sfp_of_get);

/* Vendor 0x108af0 */
struct sfp_of *sfp_of_init(void)
{
	struct sfp_of *sfp;

	sfp = sfp_of_get(NULL);
	if (IS_ERR(sfp))
		return NULL;
	return sfp;
}
EXPORT_SYMBOL(sfp_of_init);

/* --------------------------------------------------------- GPIO setup */

/*
 * Vendor sfp_request_gpios() requested the legacy GPIO numbers, so it works
 * even when a consumer built sfp_of by hand or called sfp_free_gpios() and
 * later re-requested.  Re-acquire the descriptor by number when needed.
 */
static struct gpio_desc *sfp_gpio_reacquire(struct gpio_desc **slot, s32 num,
					    const char *label)
{
	struct gpio_desc *desc;

	if (sfp_desc_present(*slot))
		return *slot;
	if (num < 0)
		return NULL;
	/*
	 * 6.18 does not export gpiod_request(); the legacy gpio_request()
	 * is the exported equivalent and exactly what the vendor used.
	 */
	if (gpio_request(num, label))
		return NULL;
	desc = gpio_to_desc(num);
	if (!desc) {
		gpio_free(num);
		return NULL;
	}
	*slot = desc;
	return desc;
}

/* Vendor 0x1084c4 */
static void sfp_request_gpios_sfp(struct sfp_of *sfp)
{
	if (sfp_desc_present(sfp->tx_disable_desc)) {
		gpiod_direction_output_raw(sfp->tx_disable_desc, 0);
		gpiod_set_consumer_name(sfp->tx_disable_desc, "sfp tx disable");
	}
	if (sfp_desc_present(sfp->tx_fault_desc)) {
		gpiod_direction_input(sfp->tx_fault_desc);
		gpiod_set_consumer_name(sfp->tx_fault_desc, "sfp tx fault");
	}
	if (sfp_desc_present(sfp->rx_lose_desc)) {
		gpiod_direction_input(sfp->rx_lose_desc);
		gpiod_set_consumer_name(sfp->rx_lose_desc, "sfp rx lose");
	}
	if (sfp_desc_present(sfp->rate_select0_desc)) {
		gpiod_direction_output_raw(sfp->rate_select0_desc, 0);
		gpiod_set_consumer_name(sfp->rate_select0_desc, "sfp rate sel");
	}
	if (sfp_desc_present(sfp->rate_select1_desc)) {
		gpiod_direction_output_raw(sfp->rate_select1_desc, 0);
		gpiod_set_consumer_name(sfp->rate_select1_desc, "sfp rate sel");
	}
}

/* Vendor 0x108648 */
static void sfp_request_gpios_qsfp(struct sfp_of *sfp)
{
	if (sfp_desc_present(sfp->resetn_desc)) {
		gpiod_direction_output_raw(sfp->resetn_desc, 0);
		gpiod_set_consumer_name(sfp->resetn_desc, "qsfp resetn");
	}
	if (sfp_desc_present(sfp->lp_mode_desc)) {
		gpiod_direction_output_raw(sfp->lp_mode_desc, 0);
		gpiod_set_consumer_name(sfp->lp_mode_desc, "qsfp lp mode");
	}
	if (sfp_desc_present(sfp->mod_seln_desc)) {
		gpiod_direction_output_raw(sfp->mod_seln_desc, 1);
		gpiod_set_consumer_name(sfp->mod_seln_desc, "qsfp module selectn");
	}
}

/* Vendor 0x108718 */
void sfp_request_gpios(struct sfp_of *sfp)
{
	int ret;

	if (!sfp)
		return;

	sfp_gpio_reacquire(&sfp->module_present_desc,
			   sfp->module_present_gpio, "sfp module present");
	if (sfp->type == 0) {
		sfp_gpio_reacquire(&sfp->tx_disable_desc,
				   sfp->tx_disable_gpio, "sfp tx disable");
		sfp_gpio_reacquire(&sfp->tx_fault_desc,
				   sfp->tx_fault_gpio, "sfp tx fault");
		sfp_gpio_reacquire(&sfp->rx_lose_desc,
				   sfp->rx_lose_gpio, "sfp rx lose");
		sfp_gpio_reacquire(&sfp->rate_select0_desc,
				   sfp->rate_select0_gpio, "sfp rate sel");
		sfp_gpio_reacquire(&sfp->rate_select1_desc,
				   sfp->rate_select1_gpio, "sfp rate sel");
		sfp->resetn_desc = sfp->tx_disable_desc;
		sfp->lp_mode_desc = sfp->tx_fault_desc;
		sfp->mod_seln_desc = sfp->rx_lose_desc;
	} else {
		sfp_gpio_reacquire(&sfp->resetn_desc, sfp->tx_disable_gpio,
				   "qsfp resetn");
		sfp_gpio_reacquire(&sfp->lp_mode_desc, sfp->tx_fault_gpio,
				   "qsfp lp mode");
		sfp_gpio_reacquire(&sfp->mod_seln_desc, sfp->rx_lose_gpio,
				   "qsfp module selectn");
		sfp->tx_disable_desc = sfp->resetn_desc;
		sfp->tx_fault_desc = sfp->lp_mode_desc;
		sfp->rx_lose_desc = sfp->mod_seln_desc;
	}

	if (sfp_desc_present(sfp->module_present_desc)) {
		ret = gpiod_direction_input(sfp->module_present_desc);
		if (ret)
			pr_err("phy_helper: gpio_request %d: %d\n",
			       sfp->module_present_gpio, ret);
		else
			gpiod_set_consumer_name(sfp->module_present_desc,
						"sfp module present");
	}

	if (sfp->type == 0)
		sfp_request_gpios_sfp(sfp);
	else if (sfp->type == 1)
		sfp_request_gpios_qsfp(sfp);

	if (sfp->platform_dev) {
		ret = platform_device_register(sfp->platform_dev);
		if (ret)
			pr_err("phy_helper: platform_device_register: %d\n",
			       ret);
	}
}
EXPORT_SYMBOL(sfp_request_gpios);

/* Vendor 0x1083e4 */
void sfp_free_gpios(struct sfp_of *sfp)
{
	if (!sfp)
		return;

	sfp_of_put_gpios(sfp);
	if (sfp->platform_dev) {
		platform_device_unregister(sfp->platform_dev);
		sfp->platform_dev = NULL;
	}
}
EXPORT_SYMBOL(sfp_free_gpios);

/* Vendor 0x108390 */
u32 sfp_get_drvinfo(struct phy *phy)
{
	/*
	 * The vendor argument is the sfp_of pointer (the consumer stores it
	 * in phy->sfp_of); the frozen prototype calls it "struct phy *".
	 */
	struct sfp_of *sfp = (struct sfp_of *)phy;
	u32 v;

	if (!sfp)
		return 0;

	v = (sfp->module_present_gpio > 0) ? 2 : 0;
	if (sfp->rx_lose_gpio >= 1)
		v |= 4;
	if (sfp->rate_select0_gpio < 1 && sfp->rate_select1_gpio < 1)
		v |= 0x10;
	else
		v |= 0x30;
	if (sfp->tx_fault_gpio >= 1)
		v |= 8;
	return v;
}
EXPORT_SYMBOL(sfp_get_drvinfo);

/* ------------------------------------------------------- ops selection */

/* Vendor 0x109714 */
bool sfp_alloc_qbuf(struct phy_sfp *sfp)
{
	if (!sfp)
		return false;
	if (sfp->qbuf)
		return true;
	/*
	 * ADAPTED: the vendor only allocates for identifiers 0x18/0x1e.
	 * All QSFP paged reads index this buffer, so allocate it for every
	 * QSFP-family identifier instead of leaving a NULL dereference.
	 */
	if (!sfp_ident_is_qsfp(sfp->eeprom[0]))
		return true;
	sfp->qbuf = kzalloc(4 * 0x80, GFP_KERNEL);
	return sfp->qbuf != NULL;
}

/* Vendor 0x109768 */
void sfp_select_ops(struct phy_sfp *sfp, u8 ident)
{
	bool qsfp = sfp_ident_is_qsfp(ident);
	bool qsfpdd = sfp_ident_is_qsfpdd(ident);
	bool qs_face = (sfp->type != 0) && qsfp;
	u32 mask = 1;

	if (!qsfp)
		sfp->kind = SFP_KIND_SFP;
	else if (qsfpdd)
		sfp->kind = SFP_KIND_QSFP_DD;
	else
		sfp->kind = SFP_KIND_QSFP;

	sfp->gpio_kind = qs_face ? SFP_GPIO_FACE_QSFP : SFP_GPIO_FACE_SFP;

	if (qs_face) {
		if (sfp_desc_present(sfp->gpio_alt[0]))
			mask |= BIT(SFP_GPIO_QSFP_RESETN);
		if (sfp_desc_present(sfp->gpio_alt[1]))
			mask |= BIT(SFP_GPIO_QSFP_MODSELN);
		if (sfp_desc_present(sfp->gpio_alt[2]))
			mask |= BIT(SFP_GPIO_QSFP_LPMODE);
		if (sfp_desc_present(sfp->gpio_alt[3]))
			mask |= BIT(SFP_GPIO_QSFP_RS0);
	} else {
		if (sfp_desc_present(sfp->gpio[1]))
			mask |= BIT(SFP_GPIO_TX_DISABLE);
		if (sfp_desc_present(sfp->gpio[2]))
			mask |= BIT(SFP_GPIO_TX_FAULT);
		if (sfp_desc_present(sfp->gpio[3]))
			mask |= BIT(SFP_GPIO_LOS);
		if (sfp_desc_present(sfp->gpio[4]))
			mask |= BIT(SFP_GPIO_RS0);
		if (sfp_desc_present(sfp->gpio[5]))
			mask |= BIT(SFP_GPIO_RS1);
		/* Vendor quirk for DT-QSFP ports with an SFP identifier. */
		if (sfp->type != 0 && sfp_desc_present(sfp->gpio_alt[1]))
			mask |= BIT(SFP_GPIO_QSFP_MODSELN);
	}

	sfp->gpio_mask = mask;
	sfp->state_mask = 0x30430;
	sfp->caps_mask = 0x3fdf2;
	sfp->output_state = 0xffffffff;
	sfp->eeprom[0] = ident;
	sfp_alloc_qbuf(sfp);
}

/* Vendor 0x109b8c */
void sfp_set_timings(struct phy_sfp *sfp)
{
	if (!sfp_is_sfp_like(sfp)) {
		sfp->t_init = SFP_T_INIT_QSFP;
		sfp->t_start_up = SFP_T_START_UP_SLOW;
		return;
	}

	sfp->t_start_up = SFP_T_START_UP;
	sfp->t_wait = SFP_T_WAIT;
	sfp->t_init = SFP_T_INIT_SFP;
	if (sfp_rate_match_allowed(sfp, 0x400))
		sfp->t_start_up = SFP_T_START_UP_RM;
}

/* Vendor 0x109b48 */
bool sfp_qsfp_ready(struct phy_sfp *sfp)
{
	if (!sfp)
		return false;
	if (sfp->type != 1 && sfp->type != 2)
		return false;
	if (!sfp_is_sfp_like(sfp))
		return false;
	return !(sfp->state[0] & SFP_ST_ATTACHED);
}

/* --------------------------------------------------------- lifecycle */

/* Vendor 0x10becc */
struct phy_sfp *phy_sfp_create(struct sfp_of *sfp_of, struct phy *phy)
{
	struct phy_sfp *sfp;
	struct i2c_adapter *adap;
	struct device *parent;
	u32 caps, lanes, pol = 0;
	u8 ident;

	if (!sfp_of || !phy)
		return ERR_PTR(-EINVAL);

	sfp = kzalloc(1024, GFP_KERNEL);
	if (!sfp)
		return ERR_PTR(-ENOMEM);

	adap = i2c_get_adapter(sfp_of->i2c_nr);
	if (!adap || !adap->algo ||
	    !(i2c_get_functionality(adap) & I2C_FUNC_I2C)) {
		if (adap)
			i2c_put_adapter(adap);
		kfree(sfp);
		return ERR_PTR(-EINVAL);
	}

	sfp->i2c = adap;
	sfp->adapter_nr = sfp_of->i2c_nr;
	device_for_each_child(&adap->dev, sfp, sfp_find_i2c_mux_core);

	parent = adap->dev.parent;
	if (parent && parent->driver &&
	    !strcmp(parent->driver->name, "i2c_designware"))
		sfp->flags |= SFP_FLAG_VENDOR_QTAG;

	sfp->phy = phy;
	sfp->type = sfp_of->type;
	sfp->state_mask = 0x30430;

	if (sfp->type == 0) {
		sfp->lanes = 1;
		sfp->gpio[0] = sfp_of->module_present_desc;
		sfp->gpio[1] = sfp_of->tx_disable_desc;
		sfp->gpio[2] = sfp_of->tx_fault_desc;
		sfp->gpio[3] = sfp_of->rx_lose_desc;
		sfp->gpio[4] = sfp_of->rate_select0_desc;
		sfp->gpio[5] = sfp_of->rate_select1_desc;
		sfp->gpio_alt[0] = sfp_of->resetn_desc;
		sfp->gpio_alt[1] = sfp_of->mod_seln_desc;
		sfp->gpio_alt[2] = sfp_of->lp_mode_desc;
		sfp->gpio_alt[3] = sfp_of->rate_select0_desc;

		pol = (u32)sfp_of->module_present_polarity |
		      (u32)sfp_of->tx_disable_polarity << SFP_GPIO_TX_DISABLE |
		      (u32)sfp_of->tx_fault_polarity << SFP_GPIO_TX_FAULT |
		      (u32)sfp_of->rx_lose_polarity << SFP_GPIO_LOS |
		      (u32)sfp_of->rate_select0_polarity << SFP_GPIO_RS0 |
		      (u32)sfp_of->rate_select1_polarity << SFP_GPIO_RS1;
		ident = 2;
	} else {
		caps = phy_get_capabilities(phy);
		lanes = (caps >> 18) & 0xf;
		if (!lanes)
			lanes = sfp->type == 2 ? 8 : 4;
		sfp->lanes = lanes > 8 ? 8 : lanes;

		sfp->gpio[0] = sfp_of->module_present_desc;
		sfp->gpio[1] = sfp_of->resetn_desc;
		sfp->gpio[2] = sfp_of->lp_mode_desc;
		sfp->gpio[3] = sfp_of->mod_seln_desc;
		sfp->gpio[4] = sfp_of->rate_select0_desc;
		sfp->gpio[5] = NULL;
		sfp->gpio_alt[0] = sfp_of->resetn_desc;
		sfp->gpio_alt[1] = sfp_of->mod_seln_desc;
		sfp->gpio_alt[2] = sfp_of->lp_mode_desc;
		sfp->gpio_alt[3] = sfp_of->rate_select0_desc;

		pol = (u32)sfp_of->module_present_polarity |
		      (u32)sfp_of->resetn_polarity << 1 |
		      (u32)sfp_of->resetn_polarity << SFP_GPIO_QSFP_RESETN |
		      (u32)sfp_of->lp_mode_polarity << 4 |
		      (u32)sfp_of->lp_mode_polarity << SFP_GPIO_QSFP_LPMODE |
		      (u32)sfp_of->mod_seln_polarity << SFP_GPIO_QSFP_MODSELN |
		      (u32)sfp_of->rate_select0_polarity << SFP_GPIO_QSFP_RS0;
		ident = sfp->type == 1 ? SFP_ID_QSFP : SFP_ID_QSFP_DD;
	}

	sfp->gpio_pol = pol;
	sfp_select_ops(sfp, ident);
	/* Vendor FUN_00108e00(sfp, 0): assert TX_DISABLE until probe. */
	sfp_set_tx_disable_all(sfp, true);
	sfp_qsfp_set_present(sfp, true);

	if (sfp->type != 0) {
		sfp->state[0] |= 0x80;
		sfp_output_update(sfp, sfp->state[0]);
		usleep_range(4000, 4100);
	}

	sfp->fsm = SFP_SM_MODULE_NOT_READY;
	sfp_sm_event(sfp, SFP_E_INSERT);
	return sfp;
}

/* Vendor 0x10c180 */
void phy_sfp_destroy(struct phy_sfp *sfp)
{
	if (!sfp)
		return;
	if (sfp->i2c)
		i2c_put_adapter(sfp->i2c);
	kfree(sfp->qbuf);
	kfree(sfp);
}

/* ------------------------------------------------ state get/set/check */

/* Vendor 0x10c1a4 */
void phy_sfp_get_state(struct phy_sfp *sfp, u32 *state)
{
	u32 i;

	if (!sfp || !state)
		return;
	for (i = 0; i < sfp->lanes && i < 8; i++)
		state[i] = (sfp->gpio_mask | sfp->caps_mask) & sfp->state[i];
}

/* Vendor 0x10c1e0 */
bool phy_sfp_set_state(struct phy_sfp *sfp, const u32 *state)
{
	u32 changed[8] = { 0 };
	bool ev_outputs = false, ev_state = false;
	u32 i;
	bool any = false;

	if (!sfp || !state)
		return false;

	for (i = 0; i < sfp->lanes && i < 8; i++) {
		u32 d = (sfp->state[i] ^ state[i]) & sfp->state_mask;

		changed[i] = d;
		if (!d)
			continue;
		sfp->state[i] = (sfp->state[i] & ~sfp->state_mask) |
				(state[i] & sfp->state_mask);
		any = true;
	}

	for (i = 0; i < sfp->lanes && i < 8; i++) {
		u32 d = changed[i];

		if (d & SFP_ST_ATTACHED) {
			if (!(state[i] & SFP_ST_ATTACHED))
				sfp_sm_event(sfp, SFP_E_DEV_UP2);
			else
				sfp_sm_event(sfp, SFP_E_DEV_DOWN2);
		}
		if (d & 0x30) {
			ev_outputs = true;
			ev_state = ((d & 0x20030) == 0) || ev_state;
		} else if (d) {
			ev_state = ((d & 0x20030) == 0) || ev_state;
		}
	}

	if (ev_outputs)
		sfp_sm_event(sfp, SFP_E_OUTPUTS);
	if (ev_state)
		sfp_sm_event(sfp, SFP_E_STATE_CHANGED);
	return any;
}

/* Vendor 0x10c304 */
void phy_sfp_check_state(struct phy_sfp *sfp)
{
	u32 cur[8] = { 0 }, soft[8] = { 0 }, changed[8] = { 0 };
	int ret = -1;
	u32 i;

	if (!sfp)
		return;

	if (sfp->gpio_kind == SFP_GPIO_FACE_QSFP)
		cur[0] = sfp_qsfp_gpio_state_get(sfp);
	else
		cur[0] = sfp_gpio_state_get(sfp);
	if (sfp_state_has(sfp, SFP_ST_EEPROM_OK)) {
		ret = sfp_soft_get_state(sfp, soft);
		if (!ret)
			for (i = 0; i < sfp->lanes && i < 8; i++)
				cur[i] |= soft[i];
	}

	changed[0] = sfp->state[0] ^ cur[0];
	if (!ret)
		for (i = 0; i < sfp->lanes && i < 8; i++)
			changed[i] = sfp->state[i] ^ cur[i];

	for (i = 0; i < sfp->lanes && i < 8; i++)
		sfp->state[i] = (sfp->state[i] & sfp->caps_mask) | cur[i];

	if (changed[0] & SFP_ST_PRESENT)
		sfp_sm_event(sfp, SFP_E_DEV_DOWN +
			     ((cur[0] & 1) ? 0 : 1));

	for (i = 0; i < sfp->lanes && i < 8; i++) {
		u32 d = changed[i];

		if (d & SFP_ST_TX_FAULT)
			sfp_sm_event(sfp, SFP_E_TX_FAULT +
				     ((cur[i] & SFP_ST_TX_FAULT) ? 0 : 1));
		if (d & SFP_ST_LOS)
			sfp_sm_event(sfp, SFP_E_LOS_HIGH +
				     ((cur[i] & SFP_ST_LOS) ? 0 : 1));
	}

	if (changed[0] & SFP_ST_QSFP_RS0)
		sfp_sm_event(sfp, SFP_E_AUX_LOW +
			     ((cur[0] & SFP_ST_QSFP_RS0) ? 0 : 1));

	if (sfp->timer && time_after(jiffies, sfp->timer)) {
		sfp->timer = 0;
		sfp_sm_event(sfp, SFP_E_TIMEOUT);
	}

	if (!sfp->work_stamp ||
	    time_after(jiffies, sfp->work_stamp + 100)) {
		sfp->work_stamp = jiffies;

		if ((sfp->flags & SFP_FLAG_MAC_MODE_CTRL) &&
		    sfp_state_has(sfp, SFP_ST_AUTONEG_OFF) &&
		    (sfp_state_has(sfp, SFP_ST_A0_VALID) ||
		     sfp_state_has(sfp, SFP_ST_A0_PENDING)) &&
		    sfp->probe_attempts) {
			sfp->probe_attempts--;
			sfp_sm_probe_eeprom(sfp);
		}

		if ((sfp->flags & SFP_FLAG_MAC_MODE_CTRL) &&
		    sfp_state_has(sfp, SFP_ST_EEPROM_OK)) {
			u16 raw, v;
			int r = sfp_i2c_read(sfp, 1, 0x78, &raw,
					     sizeof(raw));

			if (!r) {
				v = swab16(raw);
				if ((v & 0xc00) == 0xc00) {
					u32 nib = v >> 14;
					u32 speed;

					if (nib == 3) {
						u32 x = (v >> 2) & 3;

						speed = x == 1 ? 2500 :
							x == 2 ? 5000 : 10000;
					} else {
						speed = nib == 1 ? 100 :
							nib == 2 ? 1000 : 10;
					}
					if ((sfp->copper_speed > 0x9c3) !=
					    (speed > 0x9c3))
						sfp->copper_speed_changed = 1;
					sfp->copper_speed = speed;
				}
			}
		}
	}

	/* Copper link-mode advertisement state machine. */
	if (!(sfp->flags & SFP_FLAG_ADV_CTRL) ||
	    !sfp_state_has(sfp, SFP_ST_EEPROM_OK))
		return;

	switch (sfp->copper_write_state) {
	case 1:
		sfp_copper_write_link_modes(sfp, sfp->copper_link_modes);
		break;
	case 2: {
		u8 payload[8] = { 0xff, 0x00, 0x00, 0x00, 0x04, 0x00,
				  0x00, 0x05 };

		if (!phy_sfp_eeprom_write_direct(sfp, payload, 0x2f8,
						 sizeof(payload)))
			sfp->copper_write_state = 3;
		break;
	}
	case 3: {
		u8 buf[8];
		int r = phy_sfp_eeprom_read_direct(sfp, buf, 0x2f8,
						   sizeof(buf));

		if (r || buf[0])
			break;
		if (buf[4] == 4) {
			u16 modes;

			memcpy(&modes, buf + 5, sizeof(modes));
			modes = swab16(modes);
			sfp->copper_write_state =
				(modes == sfp->copper_link_modes) ? 4 : 1;
		} else {
			sfp->copper_write_state = 2;
		}
		break;
	}
	default:
		break;
	}
}

/* ---------------------------------------------- exported accessors */

/* Vendor 0x10c740 */
void phy_sfp_get_supported(struct phy_sfp *sfp, u64 *modes)
{
	if (!sfp || !modes)
		return;
	modes[0] = sfp->supported[0];
	modes[1] = sfp->supported[1];
}

/* Vendor 0x10c74c */
u32 phy_sfp_get_copper_speed(struct phy_sfp *sfp)
{
	return sfp ? sfp->copper_speed : 0;
}

/* Vendor 0x10c754 */
bool phy_sfp_copper_adjust_mac_mode(struct phy_sfp *sfp)
{
	u8 v;

	if (!sfp)
		return false;
	v = sfp->copper_speed_changed;
	sfp->copper_speed_changed = 0;
	return v;
}

/* Vendor 0x10c764 */
void phy_sfp_copper_set_link_modes(struct phy_sfp *sfp, u32 modes)
{
	if (!sfp)
		return;
	sfp_copper_write_link_modes(sfp, (u16)modes);
}

/* Vendor 0x10c768/0x10c774/0x10c780 */
bool phy_sfp_has_mac_mode_ctrl(struct phy_sfp *sfp)
{
	return sfp && (sfp->flags & SFP_FLAG_MAC_MODE_CTRL);
}

bool phy_sfp_has_adv_ctrl(struct phy_sfp *sfp)
{
	return sfp && (sfp->flags & SFP_FLAG_ADV_CTRL);
}

bool phy_sfp_has_rate_matching(struct phy_sfp *sfp)
{
	return sfp && (sfp->flags & SFP_FLAG_RATE_MATCHING);
}
