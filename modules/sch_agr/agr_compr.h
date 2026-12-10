/* SPDX-License-Identifier: GPL-2.0 */
/*
 * agr_compr.h - RouterOS "packet packing" (agr) compression codec API.
 *
 * Recovered from the official RouterOS 7.26beta7 modules
 *   net/sched/proto_agr.ko  sha256 a6704f361283f1c3c0f9e1b35c6df320e962299b6f49d771a4d47302e975d19d
 *   net/sched/sch_agr.ko    sha256 0fcdc29a2bbb5f2fc7cfb15b8553540d4b8f5a6fe23feca9acbd2707834ee029
 * Both official modules statically link the same compression object
 * (functions init_compress/reset_compress/uninit_compress/compress_packet/
 * get_size/get_pcount/get_compressed/init_decompress/get_original_len/
 * get_oldest/decompress_packet); the two recovered modules therefore carry
 * the same codec in this file, keeping the on-wire format identical on the
 * packing (sch_agr) and de-packing (proto_agr) side.
 *
 * This file and agr_compr.c must remain byte-identical in proto_agr/ and
 * sch_agr/ (R-08 mirror check does cmp).
 */
#ifndef _AGR_COMPR_H
#define _AGR_COMPR_H

#include <linux/types.h>
#include <linux/skbuff.h>

#define AGR_HIST_MAX		8
#define AGR_DICT_SIZE		0x200

/*
 * Per-target compressor state.  The official layout is target+0x08 and is
 * 0x38 bytes: hdr 0x00, data 0x08, buf_size 0x10, off 0x14, wptr 0x18,
 * blog 0x20, skb 0x28, pcount 0x30 (see init_compress @0x1003f4,
 * reset_compress @0x1004c0, compress_packet @0x1005cc).
 */
struct agr_compr {
	void *hdr;		/* header-compression state (NULL in simple mode) */
	void *data;		/* payload-compression state (NULL unless mode & 4) */
	u32 buf_size;		/* capacity of the packing buffer ("blog") */
	u32 off;		/* bytes written so far */
	u8 *wptr;		/* packing payload area (skb->data + 0xe) */
	u32 blog;		/* buffer size requested by userspace */
	struct sk_buff *skb;	/* packing skb being filled */
	u32 pcount;		/* packets packed into the current skb */
};

/*
 * Decompressor state, allocated on the stack per packed frame.  Official
 * layout (init_decompress @0x101034, decompress_packet @0x1010a4) is
 * 0x58 bytes: len 0x00, off 0x04, data 0x08, ring[8] 0x10..0x4f,
 * count 0x50, dict_ready 0x54.
 */
struct agr_decompress_state {
	u32 len;
	u32 off;
	const u8 *data;
	struct sk_buff *ring[8];
	u32 count;
	u32 dict_ready;
};

/*
 * Global payload dictionary (official dict base: hash u16 @0x000,
 * dict[0x200] @0x002, bits u32 @0x204, mask u32 @0x208, cur u8 @0x20c).
 * The official module keeps this in .bss under a spinlock; only proto_agr
 * uses it (decompress_packet @0x1010a4).
 */
struct agr_lzw {
	u16 hash;
	u8 dict[0x200];
	u32 bits;
	u32 mask;
	u8 cur;
};

/* Packing side (sch_agr). */
int agr_init_compress(struct agr_compr *c, u32 mode, u32 blog);
int agr_reset_compress(struct agr_compr *c);
void agr_uninit_compress(struct agr_compr *c);
int agr_compress_packet(struct agr_compr *c, const u8 *iph);
u32 agr_get_size(struct agr_compr *c);
u32 agr_get_pcount(struct agr_compr *c);
struct sk_buff *agr_get_compressed(struct agr_compr *c);

/* De-packing side (proto_agr). */
void agr_init_decompress(struct agr_decompress_state *st, const u8 *data,
			 u32 len);
u32 agr_get_original_len(struct agr_decompress_state *st);
struct sk_buff *agr_get_oldest(struct agr_decompress_state *st);
int agr_decompress_packet(struct agr_decompress_state *st, struct agr_lzw *lzw,
			  struct sk_buff *skb);

#endif /* _AGR_COMPR_H */
