// SPDX-License-Identifier: GPL-2.0
/*
 * agr_compr.c - RouterOS "packet packing" (agr) codec.
 *
 * Recovered from the official RouterOS 7.26beta7 net/sched modules:
 *   proto_agr.ko sha256 a6704f361283f1c3c0f9e1b35c6df320e962299b6f49d771a4d47302e975d19d
 *   sch_agr.ko   sha256 0fcdc29a2bbb5f2fc7cfb15b8553540d4b8f5a6fe23feca9acbd2707834ee029
 *
 * Function map (official proto_agr.ko / sch_agr.ko addresses; REA corpus
 * G05/rea/{proto_agr,sch_agr}/functions/0x*.c):
 *   init_compress       @0x1003f4  -> agr_init_compress
 *   reset_compress      @0x1004c0  -> agr_reset_compress
 *   uninit_compress     @0x100560  -> agr_uninit_compress
 *   compress_packet     @0x1005cc  -> agr_compress_packet
 *   get_size            @0x101000  -> agr_get_size
 *   get_pcount          @0x101008  -> agr_get_pcount
 *   get_compressed      @0x101010  -> agr_get_compressed
 *   init_decompress     @0x101034  -> agr_init_decompress
 *   get_original_len    @0x101060  -> agr_get_original_len
 *   get_oldest          @0x10109c  -> agr_get_oldest
 *   decompress_packet   @0x1010a4  -> agr_decompress_packet
 *   checksum helpers    @0x100328 (FUN_00100328), @0x100388 (FUN_00100388)
 *
 * Wire format:
 *   ETH_P 0x9000 "simple": one or more raw IPv4 packets back-to-back.
 *   ETH_P 0x9001 "compr" : records of
 *       u16 wire = ((flags << 3) | history_index) stored big-endian,
 *       u16 ip_tot_len (network order),
 *       [IP word0, id, fragoff, ttl, proto, saddr, daddr when not flagged],
 *       [IPv4 options], transport header, payload.
 *   flags (bits): 0 word0, 1 id, 2 fragoff, 3 ttl, 4 proto, 5 saddr,
 *   6 daddr, 7 sport, 8 dport, 9 checksum omitted (recompute), 10 seq,
 *   11 window, 12 payload is LZW-predicted.  Header fields are delta-coded
 *   against one of the last 8 packets of the same packed frame; the payload
 *   dictionary is reset at frame start.
 *
 * This file and agr_compr.h must remain byte-identical in proto_agr/ and
 * sch_agr/.
 */
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/skbuff.h>
#include <linux/string.h>
#include <linux/swab.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>

#include "agr_compr.h"

#define AGR_HDR_STATE_SIZE	512	/* official kmalloc-512 (kmalloc_caches[0][9]) */
#define AGR_DATA_STATE_SIZE	128	/* official kmalloc-128 (kmalloc_caches[0][7]) */

struct agr_hdr_entry {
	u16 word0;		/* ip[0..1]  */
	u16 pad0;		/* ip[2..3]  */
	u16 id;			/* ip[4..5]  */
	u16 fragoff;		/* ip[6..7]  */
	u8 ttl;			/* ip[8]     */
	u8 proto;		/* ip[9]     */
	u8 pad1[2];
	u32 saddr;		/* ip[0xc..0xf]  */
	u32 daddr;		/* ip[0x10..0x13] */
};

struct agr_hdr_state {
	struct agr_hdr_entry hist[AGR_HIST_MAX];	/* 0x000..0x09f */
	u8 trans[AGR_HIST_MAX][0x14];			/* 0x0a0..0x13f */
	u32 count;					/* 0x140 */
	u32 flags;					/* 0x144 */
	u32 best;					/* 0x148 */
};

struct agr_data_state {
	u32 dirty;		/* 0x00 */
	u32 pad0;
	u8 *dict_a;		/* 0x08 current dictionary */
	u8 *dict_b;		/* 0x10 snapshot dictionary */
	u16 hash;		/* 0x18 */
	u16 pad1;
	u32 bitcount;		/* 0x1c */
	u32 mask;		/* 0x20 */
	u8 curbyte;		/* 0x24 */
	u8 pad2[3];
	u8 *outptr;		/* 0x28 */
	u16 saved_hash;		/* 0x30 */
	u16 pad3;
	u32 saved_bitcount;	/* 0x34 */
	u32 saved_mask;		/* 0x38 */
	u8 saved_curbyte;	/* 0x3c */
	u8 pad4[3];
};

/* -------- checksum helpers (official FUN_00100328 / FUN_00100388) -------- */

/*
 * Ones-complement sum as computed by the official codec: each raw 16-bit
 * little-endian word is byte-swapped (i.e. interpreted as a network-order
 * word) before accumulation.
 */
static u32 agr_csum(const void *data, u32 len, u32 sum)
{
	const u8 *p = data;
	u32 i, even = len & ~1u;

	for (i = 0; i < even; i += 2) {
		u16 w = p[i] | (p[i + 1] << 8);

		w = (w >> 8) | (w << 8);
		sum += w;
		if (sum >= 0x10000)
			sum -= 0xffff;
	}
	if (even < len) {
		sum += (u32)p[even] << 8;
		if (sum >= 0x10000)
			sum -= 0xffff;
	}
	return sum;
}

/*
 * TCP/UDP checksum over the reconstructed packet, including the IPv4
 * pseudo header; returns the field value in the same byte order the official
 * code stores (swab16 of the complement, stored as a raw u16).
 * Official FUN_00100388 @0x100388.
 */
static u16 agr_l4_checksum(const u8 *ip, u32 tot_len)
{
	u32 ihl4 = (ip[0] & 0xf) * 4;
	u32 sum = agr_csum(ip + ihl4, tot_len - ihl4, 0);
	u8 pseudo[12];

	memcpy(pseudo, ip + 12, 8);		/* saddr + daddr */
	*(u16 *)(pseudo + 8) = (u16)swab16((u16)(tot_len - ihl4));
	pseudo[10] = 0;
	pseudo[11] = ip[9];
	sum = agr_csum(pseudo, 12, sum);
	return (u16)swab16((u16)~sum);
}

/* --------------------------- packing side --------------------------- */

int agr_init_compress(struct agr_compr *c, u32 mode, u32 blog)
{
	c->hdr = NULL;
	c->data = NULL;
	c->blog = blog;
	c->skb = NULL;

	if (mode == 1)
		return 1;

	c->hdr = kzalloc(AGR_HDR_STATE_SIZE, GFP_ATOMIC);
	if (!c->hdr) {
		printk("compr: unable to alloc mem for hdr compr\n");
		return 0;
	}
	if (!(mode & 4))
		return 1;

	c->data = kzalloc(AGR_DATA_STATE_SIZE, GFP_ATOMIC);
	if (c->data) {
		struct agr_data_state *ds = c->data;

		ds->dict_a = kmalloc(AGR_DICT_SIZE, GFP_ATOMIC);
		ds->dict_b = kmalloc(AGR_DICT_SIZE, GFP_ATOMIC);
		if (ds->dict_a && ds->dict_b)
			return 1;
	}
	printk("compr: unable to alloc mem for data compr\n");
	return 0;
}

int agr_reset_compress(struct agr_compr *c)
{
	if (c->skb)
		kfree_skb(c->skb);
	c->skb = __alloc_skb(c->blog + 0x10, GFP_ATOMIC, 0, NUMA_NO_NODE);
	if (!c->skb) {
		printk("compr: unable to alloc skb\n");
		return 0;
	}
	skb_put(c->skb, 0xe);
	c->buf_size = c->blog;
	c->off = 0;
	c->wptr = c->skb->data + 0xe;
	if (c->hdr)
		((struct agr_hdr_state *)c->hdr)->count = 0;
	if (c->data) {
		struct agr_data_state *ds = c->data;

		ds->dirty = 1;
		ds->outptr = NULL;
	}
	c->pcount = 0;
	return 1;
}

void agr_uninit_compress(struct agr_compr *c)
{
	if (c->hdr) {
		kfree(c->hdr);
		c->hdr = NULL;
	}
	if (c->data) {
		struct agr_data_state *ds = c->data;

		if (ds->dict_a) {
			kfree(ds->dict_a);
			ds->dict_a = NULL;
		}
		if (ds->dict_b) {
			kfree(ds->dict_b);
			ds->dict_b = NULL;
		}
		kfree(c->data);
		c->data = NULL;
	}
	if (c->skb) {
		kfree_skb(c->skb);
		c->skb = NULL;
	}
}

u32 agr_get_size(struct agr_compr *c)
{
	return c->off;
}

u32 agr_get_pcount(struct agr_compr *c)
{
	return c->pcount;
}

struct sk_buff *agr_get_compressed(struct agr_compr *c)
{
	struct sk_buff *skb = c->skb;

	c->skb = NULL;
	skb_put(skb, c->off);
	return skb;
}

/*
 * Returns 1 when the packet was stored in the current packing skb, 0 when
 * the caller must flush the buffer and retry (official compress_packet).
 * Note: like the official code, bytes written before a failure stay in the
 * buffer (c->off is updated in place).
 */
int agr_compress_packet(struct agr_compr *c, const u8 *iph)
{
	struct agr_hdr_state *hs = c->hdr;
	struct agr_data_state *ds = c->data;
	u8 iproto = iph[9];
	u32 ihl4 = (iph[0] & 0xf) * 4;
	u32 minhdr;
	u32 tot;
	u32 flags, idx;
	u32 rec_off;
	u32 payload_len;

	if (iproto == 0x11)
		minhdr = ihl4 + 8;
	else if (iproto == 6)
		minhdr = ihl4 + 0x14;
	else
		minhdr = ihl4;

	if (!c->skb)
		return 0;

	tot = ntohs(*(__be16 *)(iph + 2));
	rec_off = c->off;
	payload_len = tot - minhdr;

	if (!hs) {
		/* Simple mode: the record is just the raw IPv4 packet. */
		if ((int)c->buf_size - (int)c->off < (int)minhdr)
			return 0;
		memcpy(c->wptr + c->off, iph, minhdr);
		c->off += minhdr;
	} else {
		u32 count = hs->count;

		if (count == 0) {
			u32 v15;

			v15 = ((*(u16 *)iph == 0x45) ? 1 : 0) | 4;
			if (*(u16 *)(iph + 6) != 0)
				v15 = (*(u16 *)iph == 0x45) ? 1 : 0;
			flags = v15 | 8;
			if (iph[8] != 0x3f)
				flags = v15;
			if (iproto == 6) {
				if (tot < 200)
					flags |= 0x210;
				else
					flags |= 0x10;
			} else if (iproto == 0x11 && tot < 200) {
				flags |= 0x200;
			}
			idx = 0;
		} else {
			u32 n = count > AGR_HIST_MAX ? AGR_HIST_MAX : count;
			const u8 *trans = iph + ihl4;
			u32 best_score = 0;
			u32 i;

			flags = 0;
			idx = 0;
			for (i = 0; i < n; i++) {
				struct agr_hdr_entry *e = &hs->hist[i];
				const u8 *te = hs->trans[i];
				u32 score = 0, fl = 0;

				if (e->word0 == *(u16 *)iph)
					score = 2;
				if (e->id == *(u16 *)(iph + 4))
					score += 2;
				if (e->word0 == *(u16 *)iph)
					fl |= 1;
				if (e->id == *(u16 *)(iph + 4))
					fl |= 2;
				if (e->fragoff == *(u16 *)(iph + 6))
					score += 2;
				if (e->fragoff == *(u16 *)(iph + 6))
					fl |= 4;
				if (e->ttl == iph[8])
					fl |= 8;
				if (e->ttl == iph[8])
					score += 1;
				if (iproto == e->proto) {
					u32 tscore;

					fl |= 0x10;
					if (iproto == 0x11) {
						if (*(u16 *)te == *(u16 *)trans) {
							tscore = score + 5;
							fl |= 0x90;
						} else {
							tscore = score + 3;
						}
						if (*(u16 *)(te + 2) ==
						    *(u16 *)(trans + 2))
							tscore += 2;
						if (*(u16 *)(te + 2) ==
						    *(u16 *)(trans + 2))
							fl |= 0x100;
						if (tot < 200)
							tscore += 2;
						if (tot < 200)
							fl |= 0x200;
					} else {
						tscore = score + 1;
						if (iproto == 6) {
							if (*(u16 *)te ==
							    *(u16 *)trans)
								tscore = score + 3;
							if (*(u16 *)te ==
							    *(u16 *)trans)
								fl |= 0x90;
							if (*(u16 *)(te + 2) ==
							    *(u16 *)(trans + 2))
								tscore += 2;
							if (*(u16 *)(te + 2) ==
							    *(u16 *)(trans + 2))
								fl |= 0x100;
							if (*(u32 *)(te + 4) ==
							    *(u32 *)(trans + 4))
								tscore += 4;
							if (*(u32 *)(te + 4) ==
							    *(u32 *)(trans + 4))
								fl |= 0x400;
							if (tot < 200)
								tscore += 2;
							if (tot < 200)
								fl |= 0x200;
							if (*(u16 *)(te + 0xe) ==
							    *(u16 *)(trans + 0xe))
								tscore += 2;
							if (*(u16 *)(te + 0xe) ==
							    *(u16 *)(trans + 0xe))
								fl |= 0x800;
						}
					}
					score = tscore;
				}
				if (e->saddr == *(u32 *)(iph + 0xc))
					score += 4;
				if (e->saddr == *(u32 *)(iph + 0xc))
					fl |= 0x20;
				if (e->daddr == *(u32 *)(iph + 0x10))
					score += 4;
				if (e->daddr == *(u32 *)(iph + 0x10))
					fl |= 0x40;
				if (best_score < score) {
					flags = fl;
					best_score = score;
					idx = i;
				}
			}
		}

		/* Shift the 8-entry history windows and insert this header. */
		memmove(&hs->hist[1], &hs->hist[0], 0x8c);
		memcpy(&hs->hist[0], iph, 0x14);
		memmove(&hs->trans[1], &hs->trans[0], 0x8c);
		if (iproto == 0x11)
			memcpy(hs->trans[0], iph + ihl4, 8);
		else if (iproto == 6)
			memcpy(hs->trans[0], iph + ihl4, 0x14);
		hs->count = count + 1;
		hs->flags = flags;
		hs->best = idx;

		/* Flags/index word and IPv4 total length. */
		if ((int)c->buf_size - (int)c->off < 2)
			return 0;
		{
			u16 w = (u16)(idx | (flags << 3));
			u16 bw = (u16)((w >> 8) | (w << 8));

			*(u16 *)(c->wptr + c->off) = bw;
		}
		c->off += 2;
		if ((int)c->buf_size - (int)c->off < 2)
			return 0;
		*(u16 *)(c->wptr + c->off) = *(u16 *)(iph + 2);
		c->off += 2;

		if (!(flags & 1)) {
			if ((int)c->buf_size - (int)c->off < 2)
				return 0;
			*(u16 *)(c->wptr + c->off) = *(u16 *)iph;
			c->off += 2;
		}
		if (!(flags & 2)) {
			if ((int)c->buf_size - (int)c->off < 2)
				return 0;
			*(u16 *)(c->wptr + c->off) = *(u16 *)(iph + 4);
			c->off += 2;
		}
		if (!(flags & 4)) {
			if ((int)c->buf_size - (int)c->off < 2)
				return 0;
			*(u16 *)(c->wptr + c->off) = *(u16 *)(iph + 6);
			c->off += 2;
		}
		if (!(flags & 8)) {
			if (c->buf_size == c->off)
				return 0;
			c->wptr[c->off++] = iph[8];
		}
		if (!(flags & 0x10)) {
			if (c->buf_size == c->off)
				return 0;
			c->wptr[c->off++] = iph[9];
		}
		if (!(flags & 0x20)) {
			if ((int)c->buf_size - (int)c->off < 4)
				return 0;
			*(u32 *)(c->wptr + c->off) = *(u32 *)(iph + 0xc);
			c->off += 4;
		}
		if (!(flags & 0x40)) {
			if ((int)c->buf_size - (int)c->off < 4)
				return 0;
			*(u32 *)(c->wptr + c->off) = *(u32 *)(iph + 0x10);
			c->off += 4;
		}

		/* IPv4 options and transport header. */
		if (iproto == 0x11) {
			u32 optlen = ihl4;

			if ((iph[0] & 0xf) != 5 && optlen > 0x13) {
				optlen -= 0x14;
				if ((int)c->buf_size - (int)c->off <
				    (int)optlen)
					return 0;
				memcpy(c->wptr + c->off, iph + 0x14, optlen);
				c->off += optlen;
			}
			if (!(flags & 0x80)) {
				if ((int)c->buf_size - (int)c->off < 2)
					return 0;
				*(u16 *)(c->wptr + c->off) =
					*(u16 *)(iph + ihl4);
				c->off += 2;
			}
			if (!(flags & 0x100)) {
				if ((int)c->buf_size - (int)c->off < 2)
					return 0;
				*(u16 *)(c->wptr + c->off) =
					*(u16 *)(iph + ihl4 + 2);
				c->off += 2;
			}
			if (!(flags & 0x200)) {
				if ((int)c->buf_size - (int)c->off < 2)
					return 0;
				*(u16 *)(c->wptr + c->off) =
					*(u16 *)(iph + ihl4 + 6);
				c->off += 2;
			}
		} else if (iproto == 6) {
			u32 optlen = ihl4;

			if ((iph[0] & 0xf) != 5 && optlen > 0x13) {
				optlen -= 0x14;
				if ((int)c->buf_size - (int)c->off <
				    (int)optlen)
					return 0;
				memcpy(c->wptr + c->off, iph + 0x14, optlen);
				c->off += optlen;
			}
			if ((int)c->buf_size - (int)c->off < 2)
				return 0;
			*(u16 *)(c->wptr + c->off) =
				*(u16 *)(iph + ihl4 + 0xc);
			c->off += 2;
			if (!(flags & 0x80)) {
				if ((int)c->buf_size - (int)c->off < 2)
					return 0;
				*(u16 *)(c->wptr + c->off) =
					*(u16 *)(iph + ihl4);
				c->off += 2;
			}
			if (!(flags & 0x100)) {
				if ((int)c->buf_size - (int)c->off < 2)
					return 0;
				*(u16 *)(c->wptr + c->off) =
					*(u16 *)(iph + ihl4 + 2);
				c->off += 2;
			}
			if (!(flags & 0x400)) {
				if ((int)c->buf_size - (int)c->off < 4)
					return 0;
				*(u32 *)(c->wptr + c->off) =
					*(u32 *)(iph + ihl4 + 4);
				c->off += 4;
			}
			if (iph[ihl4 + 0xd] & 0x10) {
				if ((int)c->buf_size - (int)c->off < 4)
					return 0;
				*(u32 *)(c->wptr + c->off) =
					*(u32 *)(iph + ihl4 + 8);
				c->off += 4;
			}
			if (!(flags & 0x800)) {
				if ((int)c->buf_size - (int)c->off < 2)
					return 0;
				*(u16 *)(c->wptr + c->off) =
					*(u16 *)(iph + ihl4 + 0xe);
				c->off += 2;
			}
			if (!(flags & 0x200)) {
				if ((int)c->buf_size - (int)c->off < 2)
					return 0;
				*(u16 *)(c->wptr + c->off) =
					*(u16 *)(iph + ihl4 + 0x10);
				c->off += 2;
			}
			if (iph[ihl4 + 0xd] & 0x20) {
				if ((int)c->buf_size - (int)c->off < 2)
					return 0;
				*(u16 *)(c->wptr + c->off) =
					*(u16 *)(iph + ihl4 + 0x12);
				c->off += 2;
			}
		}
	}

	if (!ds) {
		if ((int)c->buf_size - (int)c->off < (int)payload_len)
			return 0;
		memcpy(c->wptr + c->off, iph + minhdr, payload_len);
		c->off += payload_len;
	} else {
		u32 start = c->off;

		if (ds->dirty == 0) {
			memcpy(ds->dict_b, ds->dict_a, AGR_DICT_SIZE);
			ds->saved_hash = ds->hash;
			ds->saved_bitcount = ds->bitcount;
			ds->saved_mask = ds->mask;
			ds->saved_curbyte = ds->curbyte;
		} else {
			memset(ds->dict_a, 0, AGR_DICT_SIZE);
			ds->hash = 0;
			ds->bitcount = 0;
			ds->mask = 1;
			ds->curbyte = 0;
		}

		{
			const u8 *p = iph + minhdr;
			u32 left = payload_len;

			while (left) {
				if (ds->bitcount == 0) {
					ds->curbyte = 0;
					ds->outptr = c->wptr + c->off;
					c->wptr[c->off] = 0;
					if (c->buf_size == c->off)
						goto rollback;
					c->off++;
				}
				while (ds->bitcount < 8) {
					u8 b;

					if (left == 0)
						goto enc_done;
					b = *p;
					if (ds->dict_a[ds->hash] == b) {
						ds->curbyte |=
							(u8)ds->mask;
					} else {
						ds->dict_a[ds->hash] = b;
						if (c->buf_size == c->off)
							goto rollback;
						c->wptr[c->off++] = b;
					}
					left--;
					ds->hash = (ds->hash << 4 ^ b) & 0x1ff;
					ds->bitcount++;
					ds->mask <<= 1;
					p++;
				}
				if (ds->bitcount == 8) {
					*ds->outptr = ds->curbyte;
					ds->bitcount = 0;
					ds->mask = 1;
				}
			}
enc_done:
			if (ds->outptr)
				*ds->outptr = ds->curbyte;
			if (c->off - start < payload_len) {
				ds->dirty = 0;
				c->wptr[rec_off] |= 0x80;
				c->pcount++;
				return 1;
			}
		}
rollback:
		if (ds->dirty == 0) {
			u8 *tmp = ds->dict_a;

			ds->dict_a = ds->dict_b;
			ds->dict_b = tmp;
			ds->hash = ds->saved_hash;
			ds->bitcount = ds->saved_bitcount;
			ds->mask = ds->saved_mask;
			ds->curbyte = ds->saved_curbyte;
		}
		c->off = start;
		if ((int)c->buf_size - (int)c->off < (int)payload_len)
			return 0;
		memcpy(c->wptr + c->off, iph + minhdr, payload_len);
		c->off += payload_len;
	}

	c->pcount++;
	return 1;
}

/* -------------------------- de-packing side -------------------------- */

void agr_init_decompress(struct agr_decompress_state *st, const u8 *data,
			 u32 len)
{
	st->len = len;
	st->off = 0;
	st->data = data;
	memset(st->ring, 0, sizeof(st->ring));
	st->count = 0;
	st->dict_ready = 0;
}

u32 agr_get_original_len(struct agr_decompress_state *st)
{
	u32 v;

	if (st->off + 4 < st->len) {
		v = ntohs(*(__be16 *)(st->data + st->off + 2));
		if (v - 0x14 > 0x5c8)
			v = 0;
	} else {
		v = 0;
	}
	return v;
}

struct sk_buff *agr_get_oldest(struct agr_decompress_state *st)
{
	return st->ring[AGR_HIST_MAX - 1];
}

/*
 * Reconstruct one record.  Returns 1 on success (skb is linked into the
 * history ring) and 0 when the record is invalid (caller drops it and
 * flushes the ring).  Official decompress_packet @0x1010a4.
 */
int agr_decompress_packet(struct agr_decompress_state *st, struct agr_lzw *lzw,
			  struct sk_buff *skb)
{
	u32 off = st->off;
	u32 len = st->len;
	const u8 *data = st->data;
	u8 *base = skb->data;
	u8 *ip;
	u16 wire, v;
	u32 flags, idx;
	u32 tot, ihl4, used;
	u32 payload_len;
	long avail;

	if (len - off <= 1)
		goto fail;
	wire = *(u16 *)(data + off);
	off += 2;
	if (len - off <= 1)
		goto fail;

	v = swab16(wire);
	flags = (u32)v >> 3;
	idx = v & 7;

	/* IPv4 total length is always transmitted (network byte order). */
	*(u16 *)(base + 0x10) = *(u16 *)(data + off);
	off += 2;

	if (!(flags & 1)) {		/* IPv4 word0 */
		if (len - off < 2)
			goto fail;
		*(u16 *)(base + 0xe) = *(u16 *)(data + off);
		off += 2;
	}
	if (!(flags & 2)) {		/* IPv4 id */
		if (len - off < 2)
			goto fail;
		*(u16 *)(base + 0x12) = *(u16 *)(data + off);
		off += 2;
	}
	if (!(flags & 4)) {		/* IPv4 frag/offset */
		if (len - off < 2)
			goto fail;
		*(u16 *)(base + 0x14) = *(u16 *)(data + off);
		off += 2;
	}
	if (!(flags & 8)) {		/* TTL */
		if (len == off)
			goto fail;
		base[0x16] = data[off];
		off += 1;
	}
	if (!(flags & 0x10)) {		/* protocol */
		if (len == off)
			goto fail;
		base[0x17] = data[off];
		off += 1;
	}
	if (!(flags & 0x20)) {		/* source address */
		if (len - off < 4)
			goto fail;
		*(u32 *)(base + 0x1a) = *(u32 *)(data + off);
		off += 4;
	}
	if (!(flags & 0x40)) {		/* destination address */
		if (len - off < 4)
			goto fail;
		*(u32 *)(base + 0x1e) = *(u32 *)(data + off);
		off += 4;
	}

	if (st->count == 0) {
		/* No history within this packed frame: apply defaults. */
		if (flags & 1)
			*(u16 *)(base + 0xe) = 0x45;
		if (flags & 4)
			*(u16 *)(base + 0x14) = 0;
		if (flags & 8)
			base[0x16] = 0x3f;
		if (flags & 0x10)
			base[0x17] = 6;
	} else {
		struct sk_buff *hskb;
		u8 *hip;

		if (st->count <= idx)
			goto fail;
		hskb = st->ring[idx];
		hip = hskb->head + hskb->network_header;
		if (flags & 1)
			*(u16 *)(base + 0xe) = *(u16 *)hip;
		if (flags & 2)
			*(u16 *)(base + 0x12) = *(u16 *)(hip + 4);
		if (flags & 4)
			*(u16 *)(base + 0x14) = *(u16 *)(hip + 6);
		if (flags & 8)
			base[0x16] = *(u8 *)(hip + 8);
		if (flags & 0x10)
			base[0x17] = *(u8 *)(hip + 9);
		if (flags & 0x20)
			*(u32 *)(base + 0x1a) = *(u32 *)(hip + 0xc);
		if (flags & 0x40)
			*(u32 *)(base + 0x1e) = *(u32 *)(hip + 0x10);
	}

	ip = base + 0xe;
	tot = ntohs(*(__be16 *)(base + 0x10));
	ihl4 = (ip[0] & 0xf) * 4;
	if (ihl4 > tot)
		goto fail;
	if (ihl4 > 0x14) {
		u32 optlen = ihl4 - 0x14;

		if (len - off < optlen)
			goto fail;
		memcpy(base + 0x22, data + off, optlen);
		off += optlen;
	}
	*(u16 *)(base + 0x18) = 0;
	*(u16 *)(base + 0x18) =
		(u16)swab16((u16)~agr_csum(ip, ihl4, 0));

	if (ip[9] == 0x11) {
		u8 *th = ip + ihl4;
		u16 *hist_ports = NULL;

		if (st->count > idx) {
			struct sk_buff *hskb = st->ring[idx];

			if (hskb)
				hist_ports = (u16 *)(hskb->head +
					hskb->network_header +
					((*(u8 *)(hskb->head +
					   hskb->network_header) & 0xf) * 4));
		}
		if (!(flags & 0x80)) {
			if (len - off < 2)
				goto fail;
			*(u16 *)(th + 0) = *(u16 *)(data + off);
			off += 2;
		}
		if (!(flags & 0x100)) {
			if (len - off < 2)
				goto fail;
			*(u16 *)(th + 2) = *(u16 *)(data + off);
			off += 2;
		}
		if (!(flags & 0x200)) {
			if (len - off < 2)
				goto fail;
			*(u16 *)(th + 6) = *(u16 *)(data + off);
			off += 2;
		}
		if (hist_ports) {
			if (flags & 0x80)
				*(u16 *)(th + 0) = hist_ports[0];
			if (flags & 0x100)
				*(u16 *)(th + 2) = hist_ports[1];
		}
		/* UDP length is reconstructed, never sent. */
		*(u16 *)(th + 4) = (u16)swab16((u16)(tot - ihl4));
		used = ihl4 + 8;
		if (tot < used)
			goto fail;
	} else if (ip[9] == 6) {
		u8 *th = ip + ihl4;
		u16 *hist = NULL;

		if (st->count > idx) {
			struct sk_buff *hskb = st->ring[idx];

			if (hskb)
				hist = (u16 *)(hskb->head +
					hskb->network_header +
					((*(u8 *)(hskb->head +
					   hskb->network_header) & 0xf) * 4));
		}
		if (len - off < 2)
			goto fail;
		*(u16 *)(th + 0xc) = *(u16 *)(data + off);
		off += 2;
		if (!(flags & 0x80)) {
			if (len - off < 2)
				goto fail;
			*(u16 *)(th + 0) = *(u16 *)(data + off);
			off += 2;
		}
		if (!(flags & 0x100)) {
			if (len - off < 2)
				goto fail;
			*(u16 *)(th + 2) = *(u16 *)(data + off);
			off += 2;
		}
		if (!(flags & 0x400)) {
			if (len - off < 4)
				goto fail;
			*(u32 *)(th + 4) = *(u32 *)(data + off);
			off += 4;
		}
		if (th[0xd] & 0x10) {
			if (len - off < 4)
				goto fail;
			*(u32 *)(th + 8) = *(u32 *)(data + off);
			off += 4;
		} else {
			*(u32 *)(th + 8) = 0;
		}
		if (!(flags & 0x800)) {
			if (len - off < 2)
				goto fail;
			*(u16 *)(th + 0xe) = *(u16 *)(data + off);
			off += 2;
		}
		if (!(flags & 0x200)) {
			if (len - off < 2)
				goto fail;
			*(u16 *)(th + 0x10) = *(u16 *)(data + off);
			off += 2;
		}
		if (th[0xd] & 0x20) {
			if (len - off < 2)
				goto fail;
			*(u16 *)(th + 0x12) = *(u16 *)(data + off);
			off += 2;
		} else {
			*(u16 *)(th + 0x12) = 0;
		}
		if (hist) {
			if (flags & 0x80)
				*(u16 *)(th + 0) = hist[0];
			if (flags & 0x100)
				*(u16 *)(th + 2) = hist[1];
			if (flags & 0x400)
				*(u32 *)(th + 4) = *(u32 *)(hist + 2);
			if (flags & 0x800)
				*(u16 *)(th + 0xe) = hist[7];
		}
		used = ihl4 + 0x14;
		if (tot < used)
			goto fail;
	} else {
		used = ihl4;
	}

	payload_len = tot - used;
	avail = (long)((skb->head + skb->end) - skb->data - 0xe) -
		(long)used;
	if ((long)payload_len > avail)
		goto fail;

	{
		u8 *out = base + 0xe + used;

		if (!(flags & 0x1000)) {
			/* Raw payload. */
			if (payload_len > len - off)
				goto fail;
			memcpy(out, data + off, payload_len);
			off += payload_len;
		} else {
			u32 left = payload_len;
			u8 *start = out;
			u8 *outp = out;

			if (!st->dict_ready) {
				lzw->hash = 0;
				memset(lzw->dict, 0, AGR_DICT_SIZE);
				lzw->bits = 0;
				lzw->mask = 1;
				lzw->cur = 0;
				st->dict_ready = 1;
			}
			while (left) {
				if (lzw->bits == 0) {
					if (off == len)
						break;
					lzw->cur = data[off++];
					lzw->mask = 1;
				}
				while (lzw->bits < 8) {
					if (left == 0)
						goto lzw_done;
					if ((lzw->cur & lzw->mask) == 0) {
						if (off == len)
							goto lzw_done;
						*outp = data[off];
						lzw->dict[lzw->hash] =
							data[off];
						off++;
					} else {
						*outp = lzw->dict[lzw->hash];
					}
					left--;
					lzw->hash = (lzw->hash << 4 ^
						     *outp) & 0x1ff;
					lzw->bits++;
					lzw->mask <<= 1;
					outp++;
				}
				if (lzw->bits == 8) {
					lzw->bits = 0;
					lzw->mask = 1;
				}
			}
lzw_done:
			if (payload_len != (u32)(outp - start))
				goto fail;
		}
	}

	/* Checksum recomputation for records that omit it (flags bit 9). */
	if (ip[9] == 0x11 && (flags & 0x200)) {
		u16 *th = (u16 *)(ip + ihl4 + 6);

		*th = 0;
		*th = agr_l4_checksum(ip, tot);
	} else if (ip[9] == 6 && (flags & 0x200)) {
		u16 *th = (u16 *)(ip + ihl4 + 0x10);

		*th = 0;
		*th = agr_l4_checksum(ip, tot);
	}

	memmove(&st->ring[1], &st->ring[0], sizeof(st->ring[0]) * 7);
	st->ring[0] = skb;
	st->count++;
	skb->network_header = (u16)((base + 0xe) - skb->head);
	skb->transport_header = (u16)(skb->data - skb->head + ihl4);
	st->off = off;
	return 1;

fail:
	st->off = off;
	return 0;
}
