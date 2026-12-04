// SPDX-License-Identifier: GPL-2.0
/*
 * phy_sfp_eeprom.c - SFP/QSFP EEPROM and raw i2c access.
 *
 * Vendor functions:
 *   0x108f40 phy_sfp_eeprom_write       0x108f54 phy_sfp_eeprom_read
 *   0x109090 phy_sfp_find_i2c_mux_core  0x109284 i2c read wrapper
 *   0x1094c0 phy_qsfp_write_eeprom      0x1095ec __phy_sfp_i2c_read
 *   0x1095d0 mux deselect               0x10a5f8 __phy_sfp_i2c_write_byte
 *   0x10a9b0 qsfp page chunk read       0x10a9e8 phy_qsfp_read_eeprom
 *   0x10bd68 eeprom_read_direct         0x10bdcc eeprom_write_direct
 *   0x10c6e0 phy_sfp_read_eeprom        0x10c72c phy_sfp_write_eeprom
 *   0x10c738 phy_sfp_get_eeprom
 *
 * The vendor uses __i2c_transfer() under the adapter segment lock plus a
 * manual pca954x deselect.  Both APIs still exist in 6.18.60, so this file
 * keeps the vendor locking discipline; the only substitution is that the
 * hardcoded i2c_adapter offsets are gone (adapter->algo and lock_ops are
 * accessed through their real 6.18 members).
 */
#include <linux/i2c.h>
#include <linux/i2c-mux.h>
#include <linux/delay.h>
#include <linux/err.h>
#include "phy_sfp.h"

#define SFP_I2C_A0	0x50
#define SFP_I2C_A2	0x51

/* ------------------------------------------------------------- helpers */

/* Vendor 0x1095d0: release the pca954x channel after a raw transfer. */
void sfp_mux_deselect(struct phy_sfp *sfp)
{
	if (sfp && sfp->muxc && sfp->muxc->deselect)
		sfp->muxc->deselect(sfp->muxc, 0x10000);
}

/*
 * Vendor 0x109090: device_for_each_child() callback.  Finds a pca954x i2c
 * client whose mux core owns sfp->i2c and remembers the mux core.
 */
int sfp_find_i2c_mux_core(struct device *dev, void *data)
{
	struct phy_sfp *sfp = data;
	struct i2c_client *client;
	struct i2c_mux_core *muxc;
	int i;

	client = i2c_verify_client(dev);
	if (!client || !client->dev.driver)
		return 0;
	if (strcmp(client->dev.driver->name, "pca954x"))
		return 0;

	muxc = i2c_get_clientdata(client);
	if (!muxc)
		return 0;

	for (i = 0; i < muxc->num_adapters; i++) {
		if (muxc->adapter[i] == sfp->i2c) {
			sfp->muxc = muxc;
			return 1;
		}
	}
	return 0;
}

/*
 * Vendor 0x1095ec: raw smbus-style block read.  page 0 = 0x50 (A0),
 * page 1 = 0x51 (A2).  The offset register increments across chunks.
 */
int sfp_i2c_read(struct phy_sfp *sfp, u8 page, u8 off, void *buf, size_t len)
{
	struct i2c_adapter *adap;
	struct i2c_msg msgs[2];
	u32 chunk;
	u8 offb = off;
	int ret;

	if (!sfp || !sfp->i2c)
		return -ENODEV;
	if (!sfp->i2c_block)
		sfp->i2c_block = 0x10;

	adap = sfp->i2c;
	i2c_lock_bus(adap, I2C_LOCK_SEGMENT);
	while (len) {
		chunk = min_t(size_t, len, sfp->i2c_block);

		msgs[0].addr = (u8)(page + SFP_I2C_A0);
		msgs[0].flags = 0;
		msgs[0].len = 1;
		msgs[0].buf = &offb;
		msgs[1].addr = (u8)(page + SFP_I2C_A0);
		msgs[1].flags = I2C_M_RD;
		msgs[1].len = chunk;
		msgs[1].buf = buf;

		ret = __i2c_transfer(adap, msgs, ARRAY_SIZE(msgs));
		if (ret < 0)
			goto out;
		if (ret != ARRAY_SIZE(msgs)) {
			ret = -EIO;
			goto out;
		}
		len -= chunk;
		buf += chunk;
		offb += chunk;
	}
	ret = 0;
out:
	sfp_mux_deselect(sfp);
	i2c_unlock_bus(adap, I2C_LOCK_SEGMENT);
	return ret;
}

/*
 * Vendor 0x10a5f8: raw single-byte write.  The vendor waits 40 ms after
 * every write (SFP EEPROM write cycle), unconditionally.
 */
int sfp_i2c_write_byte(struct phy_sfp *sfp, u8 page, u8 off, u8 val)
{
	struct i2c_adapter *adap;
	struct i2c_msg msg;
	u8 buf[2] = { off, val };
	int ret;

	if (!sfp || !sfp->i2c)
		return -ENODEV;

	adap = sfp->i2c;
	i2c_lock_bus(adap, I2C_LOCK_SEGMENT);
	msg.addr = (u8)(page + SFP_I2C_A0);
	msg.flags = 0;
	msg.len = sizeof(buf);
	msg.buf = buf;
	ret = __i2c_transfer(adap, &msg, 1);
	if (ret < 0)
		;
	else if (ret != 1)
		ret = -EIO;
	else
		ret = 0;

	usleep_range(40000, 41000);
	sfp_mux_deselect(sfp);
	i2c_unlock_bus(adap, I2C_LOCK_SEGMENT);
	return ret;
}

/* Vendor 0x109284 / 0x108ccc: page select through A0 byte 0x7f. */
int sfp_i2c_set_page(struct phy_sfp *sfp, u8 page)
{
	return sfp_i2c_write_byte(sfp, 0, 0x7f, page);
}

/* ---------------------------------------------------- SFP A0/A2 access */

/* Vendor 0x108f54 */
int sfp_sfp_eeprom_read(struct phy_sfp *sfp, void *buf, u32 off, u32 len)
{
	u32 n = len;
	u32 a2off, a2len;
	int ret = 0;
	bool diagnostics;

	if (!sfp)
		return -ENODEV;

	/* Hard upper bound: the cache is exactly one 256-byte page pair. */
	if (len > 0x100)
		len = 0x100;
	n = len;

	if (!sfp_state_has(sfp, SFP_ST_EEPROM_OK) ||
	    sfp_state_has(sfp, SFP_ST_VENDOR_QUIRK))
		goto copy;

	diagnostics = !!(sfp->eeprom[0x5c] & 0x40);

	if (len == 0x100 && off == 0) {
		n = 0x100;
	} else if (len) {
		if (off >= 0x100)
			n = 0;
		else if (off + len > 0x100)
			n = 0x100 - off;
		else
			n = len;

		if (!n)
			goto copy;

		if (off < 0x80) {
			if (n <= 0x80 - off)
				goto check_diag;
			/* Crosses into A2: read the A2 prefix. */
			a2len = n - (0x80 - off);
			ret = sfp_i2c_read(sfp, 1, 0, sfp->eeprom + 0x80,
					   a2len);
		} else {
			a2off = off - 0x80;
			ret = sfp_i2c_read(sfp, 1, a2off,
					   sfp->eeprom + off, n);
		}
	}

check_diag:
	if (diagnostics) {
		int r = sfp_i2c_read(sfp, 1, 0x38, sfp->eeprom + 0xb8,
				     0x3f);

		if (r)
			ret = r;
	}
copy:
	if (buf)
		memcpy(buf, sfp->eeprom + off, n);
	return ret;
}

/* Vendor 0x108f40 */
int sfp_sfp_eeprom_write(struct phy_sfp *sfp, void *buf, u32 off, u32 len)
{
	if (!sfp || !buf || !len)
		return -EINVAL;
	/* The vendor programming model writes one byte at a time. */
	return sfp_i2c_write_byte(sfp, off > 0x7f ? 1 : 0, off & 0x7f,
				  *(u8 *)buf);
}

/* --------------------------------------------------- QSFP page access */

static u8 sfp_qbuf_bank(u32 page)
{
	switch (page) {
	case 1:		return 0;
	case 2:		return 1;
	case 0x10:	return 2;
	case 0x11:	return 3;
	default:	return 0;
	}
}

/* Vendor 0x10a9b0: refill one chunk of the current page bank. */
int sfp_qsfp_page_read(struct phy_sfp *sfp, u32 start, u32 end)
{
	u32 bank = sfp_qbuf_bank(sfp->page) * 0x80;

	if (!sfp->qbuf)
		return -EINVAL;
	return sfp_i2c_read(sfp, 0, (u8)(start - 0x80),
			    sfp->qbuf + bank + start, end - start);
}

/* Vendor 0x10a9e8 */
int sfp_qsfp_eeprom_read(struct phy_sfp *sfp, void *buf, u32 off, u32 len)
{
	int ret = 0;

	if (!sfp || !sfp_state_has(sfp, SFP_ST_EEPROM_OK))
		return 0;

	if (off == 0x80 && len == 0x80) {
		u32 page;

		if (!buf)
			return -EINVAL;

		if (!sfp_ident_is_qsfpdd_family(sfp->eeprom[0])) {
			if (!sfp->qbuf) {
				memset(buf, 0, 0x80);
				return 0;
			}

			page = sfp->page;
			if (page == 1 || page == 2) {
				/* Cached bank, no page-select dance. */
			} else if (page == 0x10) {
				ret = sfp_i2c_set_page(sfp, 0x11);
				if (ret)
					goto out;
				ret = sfp_qsfp_page_read(sfp, 2, 3);
				if (ret)
					goto out;
				{
					int r = sfp_i2c_set_page(sfp, 0);

					if (!ret)
						ret = r;
				}
			} else if (page == 0x11) {
				ret = sfp_i2c_set_page(sfp, 0x11);
				if (ret)
					goto out;
				ret = sfp_qsfp_page_read(sfp, 4, 10);
				if (ret)
					goto out;
				ret = sfp_qsfp_page_read(sfp, 0x13, 0x15);
				if (ret)
					goto out;
				ret = sfp_qsfp_page_read(sfp, 0x1a, 0x4a);
				if (ret)
					goto out;
				{
					int r = sfp_i2c_set_page(sfp, 0);

					if (!ret)
						ret = r;
				}
			} else {
				ret = sfp_i2c_set_page(sfp, 0);
				if (!ret)
					ret = sfp_i2c_read(sfp, 0, 0x80, buf,
							   0x80);
				/* Vendor calls set_page(0) once more. */
				sfp_i2c_set_page(sfp, 0);
				return ret;
			}
			memcpy(buf,
			       sfp->qbuf + sfp_qbuf_bank(sfp->page) * 0x80, 0x80);
			return ret;
		}
		/* QSFP-DD / CMIS: refresh the flat lower page. */
		goto full;
	}

	if ((len == 0x100 && off == 0) || len == 0) {
full:
		ret = sfp_i2c_read(sfp, 0, 0, sfp->eeprom, 8);
		if (sfp_ident_is_qsfp_plus(sfp->eeprom[0])) {
			ret = sfp_i2c_read(sfp, 0, 0x16, sfp->eeprom + 0x16,
					   0x3a - 0x16);
			if (!ret && sfp_ident_is_qsfp_plus(sfp->eeprom[0]))
				ret = sfp_i2c_read(sfp, 0, 0x56,
						   sfp->eeprom + 0x56, 0x0e);
		} else {
			ret = sfp_i2c_read(sfp, 0, 0x0e, sfp->eeprom + 0x0e,
					   0x1a - 0x0e);
		}
		if (buf)
			memcpy(buf, sfp->eeprom + off, len);
		return ret;
	}

	if (!len)
		return ret;
	return sfp_i2c_read(sfp, 0, (u8)off, buf, len);
out:
	return ret;
}

/* Vendor 0x1094c0 */
int sfp_qsfp_eeprom_write(struct phy_sfp *sfp, void *buf, u32 off, u32 len)
{
	int ret;

	if (!sfp || !buf)
		return -EINVAL;

	if (off == 0x7f) {
		sfp->page = *(u8 *)buf;
		return 0;
	}

	ret = sfp_i2c_write_byte(sfp, 0, (u8)off, *(u8 *)buf);
	if (!ret)
		ret = sfp_i2c_read(sfp, 0, (u8)off,
				   sfp->eeprom + (off & 0xff), len);
	return ret;
}

/* ------------------------------------------------ direct ethtool access */

/* Vendor 0x10bd68 */
int phy_sfp_eeprom_read_direct(struct phy_sfp *sfp, void *buf, u32 off,
			       u32 len)
{
	struct i2c_adapter *adap;
	struct i2c_msg msgs[2];
	u8 offb = (u8)off;
	int ret;

	if (!sfp || !buf || !sfp->i2c)
		return -ENODEV;

	adap = sfp->i2c;
	msgs[0].addr = (u8)(SFP_I2C_A0 + (off > 0x1ff));
	msgs[0].flags = 0;
	msgs[0].len = 1;
	msgs[0].buf = &offb;
	msgs[1].addr = msgs[0].addr;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = len;
	msgs[1].buf = buf;

	ret = i2c_transfer(adap, msgs, ARRAY_SIZE(msgs));
	if (ret < 0)
		return ret;
	if (ret != ARRAY_SIZE(msgs))
		return -EIO;
	return 0;
}

/* Vendor 0x10bdcc */
int phy_sfp_eeprom_write_direct(struct phy_sfp *sfp, void *buf, u32 off,
				u32 len)
{
	struct i2c_msg msg;
	u8 tmp[0x101];
	int ret;

	if (!sfp || !sfp->i2c)
		return -ENODEV;
	if (len > 0x100)
		return -EINVAL;

	tmp[0] = (u8)off;
	if (buf)
		memcpy(tmp + 1, buf, len);

	msg.addr = (u8)(SFP_I2C_A0 + (off > 0x1ff));
	msg.flags = 0;
	msg.len = len + 1;
	msg.buf = tmp;

	ret = i2c_transfer(sfp->i2c, &msg, 1);
	if (ret < 0)
		return ret;
	if (ret != 1)
		return -EIO;
	return 0;
}

/* ------------------------------------------- vendor dispatch wrappers */

/* Vendor 0x10c6e0 */
int phy_sfp_read_eeprom(struct phy_sfp *sfp, void *buf, u32 off, u32 len)
{
	if (!sfp)
		return -ENODEV;
	if (sfp_state_has(sfp, SFP_ST_A0_VALID))
		return -6;	/* vendor -ENXIO */
	if (sfp->kind == SFP_KIND_SFP)
		return sfp_sfp_eeprom_read(sfp, buf, off, len);
	return sfp_qsfp_eeprom_read(sfp, buf, off, len);
}

/* Vendor 0x10c72c */
int phy_sfp_write_eeprom(struct phy_sfp *sfp, void *buf, u32 off, u32 len)
{
	if (!sfp)
		return -ENODEV;
	if (sfp->kind == SFP_KIND_SFP)
		return sfp_sfp_eeprom_write(sfp, buf, off, len);
	return sfp_qsfp_eeprom_write(sfp, buf, off, len);
}

/* Vendor 0x10c738 */
void *phy_sfp_get_eeprom(struct phy_sfp *sfp)
{
	return sfp ? sfp->eeprom : NULL;
}
