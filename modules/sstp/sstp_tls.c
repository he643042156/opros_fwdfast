// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * sstp_tls.c - SSTP/TLS record layer recovered from the official RouterOS
 * 7.26beta7 misc/sstp.ko (sha256 a43e9e2c9d47ce3826f567a6c0333e73d67b3b24
 * 6075b79bccb53f9be34030a1).
 *
 * Official behaviour references (REA corpus G16/rea/sstp):
 *   sstp_recv_tls_header@0x102190, sstp_socket_read@0x102318,
 *   sstp_xmit_cbc@0x102404, sstp_xmit_gcm@0x1027d0,
 *   FUN_00101c80 (CBC receive), FUN_00101998 (GCM receive),
 *   FUN_00101828 (SSTP payload dispatch), sstp_start_xmit@0x102bb0.
 *
 * Crypto adaptation for 6.18: the official module embeds OpenSSL AES/SHA1 for
 * CBC+HMAC and uses kernel crypto "gcm(aes)" for GCM.  This recovery uses the
 * kernel crypto API for all three (cbc(aes), hmac(sha1), gcm(aes)); the wire
 * format and key/IV/sequence handling are identical.  TLS 1.0/1.1 CBC uses
 * the official fixed implicit IV (no per-record chaining), reproduced as-is.
 */

#include "sstp.h"

#include <linux/mm.h>
#include <linux/vmalloc.h>
#include <linux/scatterlist.h>
#include <linux/completion.h>
#include <linux/random.h>

#define SSTP_SG_MAX	24

static inline unsigned int sstp_round_pad(unsigned int len)
{
	unsigned int rem = len & 0xf;

	return rem ? 16 - rem : 0;
}

void sstp_seq_inc(u8 seq[8])
{
	int i;

	for (i = 7; i >= 0; i--) {
		if (++seq[i] != 0)
			break;
	}
}

/*
 * Build a scatterlist over a linear kernel buffer.  The official module has
 * the same single-page assumption helper (FUN_001014e4); we extend it over
 * page boundaries and handle vmalloc/stack addresses (CONFIG_VMAP_STACK).
 */
static int sstp_sg_build(struct scatterlist *sg, int idx, const void *buf,
			 unsigned int len)
{
	unsigned long addr = (unsigned long)buf;

	while (len) {
		unsigned int off = offset_in_page(addr);
		unsigned int n = min_t(unsigned int, len, PAGE_SIZE - off);
		struct page *page;

		if (idx >= SSTP_SG_MAX)
			return -E2BIG;
		if (is_vmalloc_addr((void *)addr))
			page = vmalloc_to_page((void *)addr);
		else
			page = virt_to_page((void *)addr);
		if (!page)
			return -EFAULT;
		sg_set_page(&sg[idx], page, n, off);
		idx++;
		addr += n;
		len -= n;
	}
	return idx;
}

struct sstp_crypto_wait {
	struct completion done;
	int err;
};

static void sstp_crypto_done(void *data, int err)
{
	struct sstp_crypto_wait *w = data;

	if (err == -EINPROGRESS)
		return;
	w->err = err;
	complete(&w->done);
}

static int sstp_skcipher_run(struct crypto_skcipher *tfm, u8 *iv, u8 *data,
			     unsigned int len, bool enc)
{
	struct scatterlist sg[SSTP_SG_MAX];
	struct skcipher_request *req;
	struct sstp_crypto_wait w;
	int n, err;

	sg_init_table(sg, SSTP_SG_MAX);
	n = sstp_sg_build(sg, 0, data, len);
	if (n < 0)
		return n;
	sg_mark_end(&sg[n - 1]);

	req = skcipher_request_alloc(tfm, GFP_ATOMIC);
	if (!req)
		return -ENOMEM;
	init_completion(&w.done);
	w.err = -EINPROGRESS;
	skcipher_request_set_callback(req, 0, sstp_crypto_done, &w);
	skcipher_request_set_crypt(req, sg, sg, len, iv);
	err = enc ? crypto_skcipher_encrypt(req) : crypto_skcipher_decrypt(req);
	if (err == -EINPROGRESS) {
		wait_for_completion(&w.done);
		err = w.err;
	}
	skcipher_request_free(req);
	return err;
}

/*
 * One AEAD operation with an explicitly supplied AAD and tag length.
 * cryptlen excludes the tag (encrypt input / decrypt output length).
 */
static int sstp_aead_run(struct crypto_aead *tfm, bool enc, u8 *iv,
			 const void *aad, unsigned int alen,
			 u8 *data, unsigned int len,
			 unsigned int taglen)
{
	struct scatterlist sg[SSTP_SG_MAX];
	struct aead_request *req;
	struct sstp_crypto_wait w;
	unsigned int total = enc ? len + taglen : len;
	int n, err;

	sg_init_table(sg, SSTP_SG_MAX);
	n = sstp_sg_build(sg, 0, aad, alen);
	if (n < 0)
		return n;
	n = sstp_sg_build(sg, n, data, total);
	if (n < 0)
		return n;
	sg_mark_end(&sg[n - 1]);

	req = aead_request_alloc(tfm, GFP_ATOMIC);
	if (!req)
		return -ENOMEM;
	init_completion(&w.done);
	w.err = -EINPROGRESS;
	aead_request_set_callback(req, 0, sstp_crypto_done, &w);
	aead_request_set_ad(req, alen);
	aead_request_set_crypt(req, sg, sg, len, iv);
	err = enc ? crypto_aead_encrypt(req) : crypto_aead_decrypt(req);
	if (err == -EINPROGRESS) {
		wait_for_completion(&w.done);
		err = w.err;
	}
	aead_request_free(req);
	return err;
}

static void sstp_hmac(struct crypto_shash *tfm, const u8 *seq, const u8 *hdr,
		      const u8 *data, unsigned int len, u8 out[SSTP_MAC_LEN])
{
	SHASH_DESC_ON_STACK(desc, tfm);

	desc->tfm = tfm;
	crypto_shash_init(desc);
	crypto_shash_update(desc, seq, 8);
	crypto_shash_update(desc, hdr, 5);
	crypto_shash_update(desc, data, len);
	crypto_shash_final(desc, out);
	shash_desc_zero(desc);
}

int sstp_queue_record(struct sstp_ses *ses, struct sk_buff *rec)
{
	struct sstp_task *task = ses->task;
	bool was_empty;
	bool wake = false;

	spin_lock_bh(&ses->tx_lock);
	was_empty = skb_queue_empty(&ses->txq);
	__skb_queue_tail(&ses->txq, rec);
	spin_unlock_bh(&ses->tx_lock);

	spin_lock_bh(&task->lock);
	if (was_empty && test_bit(0, &ses->flags) &&
	    list_empty(&ses->write_node)) {
		list_add_tail(&ses->write_node, &task->write_ready);
		wake = true;
	}
	spin_unlock_bh(&task->lock);
	if (wake)
		sstp_task_wake(task);
	return 0;
}

static void sstp_put_sstp_data_header(u8 *p, u16 payload_len)
{
	/* SSTP data packet: version 0x10, reserved 0, BE16 length. */
	p[0] = 0x10;
	p[1] = 0x00;
	p[2] = payload_len >> 8;
	p[3] = payload_len & 0xff;
}

/* Official sstp_xmit_cbc@0x102404. */
static int sstp_xmit_cbc(struct sstp_ses *ses, struct sk_buff *ppp, int headers)
{
	unsigned int plen = ppp->len + (headers ? 6 : 0);
	unsigned int exp_iv = ses->tls_minor > 1 ? 16 : 0;
	unsigned int pad_fill = sstp_round_pad(plen + SSTP_MAC_LEN + 1);
	unsigned int ciph_len = plen + SSTP_MAC_LEN + 1 + pad_fill;
	struct sk_buff *rec;
	u8 *hdr, *iv, *mac;
	int err;

	rec = __netdev_alloc_skb(NULL, 5 + exp_iv + ciph_len, GFP_ATOMIC);
	if (!rec) {
		kfree_skb(ppp);
		return -ENOMEM;
	}
	hdr = skb_put(rec, 5);
	iv = NULL;
	if (exp_iv) {
		iv = skb_put(rec, exp_iv);
		memcpy(iv, ses->iv_enc, 16);
	}
	if (headers) {
		u8 *p = skb_put(rec, 4);
		u16 *q;

		sstp_put_sstp_data_header(p, plen);
		q = (u16 *)skb_put(rec, 2);
		*q = 0x03ff;		/* PPP address/control 0xff 0x03 (LE) */
	}
	memcpy(skb_put(rec, ppp->len), ppp->data, ppp->len);

	hdr[0] = 0x17;
	hdr[1] = ses->tls_major;
	hdr[2] = ses->tls_minor;
	hdr[3] = plen >> 8;
	hdr[4] = plen & 0xff;

	mac = skb_put(rec, SSTP_MAC_LEN);
	sstp_hmac(ses->hmac_enc, ses->seq_enc, hdr, rec->data + 5 + exp_iv,
		  plen, mac);

	{
		unsigned int i;
		u8 *pad = skb_put(rec, pad_fill + 1);

		for (i = 0; i <= pad_fill; i++)
			pad[i] = pad_fill;
	}

	err = sstp_skcipher_run(ses->cbc_enc, ses->iv_enc,
				rec->data + 5 + exp_iv, ciph_len, true);
	if (err) {
		printk("sstp_xmit_cbc: encrypt failed, code %d\n", err);
		kfree_skb(rec);
		kfree_skb(ppp);
		return err;
	}
	rec->data[3] = (rec->len - 5) >> 8;
	rec->data[4] = (rec->len - 5) & 0xff;
	sstp_seq_inc(ses->seq_enc);
	ses->last_tx_jif = (u32)jiffies;
	kfree_skb(ppp);
	sstp_queue_record(ses, rec);
	return 0;
}

/* Official sstp_xmit_gcm@0x1027d0. */
static int sstp_xmit_gcm(struct sstp_ses *ses, struct sk_buff *ppp, int headers)
{
	unsigned int plen = ppp->len + (headers ? 6 : 0);
	bool tls13 = ses->tls_major == 3 && ses->tls_minor == 4;
	bool implicit = ses->tls_minor < 2;
	unsigned int exp_nonce = (implicit || tls13) ? 0 : 8;
	unsigned int inner = tls13 ? 1 : 0;
	unsigned int clen = plen + inner;	/* AEAD plaintext length */
	struct sk_buff *rec;
	u8 aad[13];
	u8 nonce[12];
	u8 *hdr, *p;
	unsigned int alen;
	int err;

	rec = __netdev_alloc_skb(NULL, 5 + exp_nonce + clen + SSTP_TAG_LEN,
				 GFP_ATOMIC);
	if (!rec) {
		kfree_skb(ppp);
		return -ENOMEM;
	}
	hdr = skb_put(rec, 5);
	if (exp_nonce) {
		p = skb_put(rec, exp_nonce);
		memcpy(p, ses->iv_enc + 4, 8);
	}
	if (headers) {
		u8 *q = skb_put(rec, 4);
		u16 *r;

		sstp_put_sstp_data_header(q, plen);
		r = (u16 *)skb_put(rec, 2);
		*r = 0x03ff;
	}
	memcpy(skb_put(rec, ppp->len), ppp->data, ppp->len);
	if (tls13)
		*(u8 *)skb_put(rec, 1) = 0x17;	/* TLS 1.3 inner content type */

	hdr[0] = 0x17;
	hdr[1] = ses->tls_major;
	hdr[2] = tls13 ? 3 : ses->tls_minor;
	hdr[3] = clen >> 8;
	hdr[4] = clen & 0xff;

	if (tls13) {
		memcpy(nonce, ses->iv_enc, 12);
		{
			int i;

			for (i = 0; i < 8; i++)
				nonce[4 + i] ^= ses->seq_enc[i];
		}
		memcpy(aad, hdr, 5);
		alen = 5;
	} else {
		memcpy(nonce, ses->iv_enc, 12);
		memcpy(aad, ses->seq_enc, 8);
		memcpy(aad + 8, hdr, 5);
		alen = 13;
	}

	skb_put(rec, SSTP_TAG_LEN);
	if (tls13) {
		/* TLS 1.3 AAD is the final record header (ciphertext+tag). */
		hdr[3] = (clen + SSTP_TAG_LEN) >> 8;
		hdr[4] = (clen + SSTP_TAG_LEN) & 0xff;
		memcpy(aad, hdr, 5);
	}
	err = sstp_aead_run(ses->gcm_enc, true, nonce, aad, alen,
			    rec->data + 5 + exp_nonce, clen, SSTP_TAG_LEN);
	if (err) {
		printk("sstp_xmit_gcm: encrypt failed, code %d\n", err);
		kfree_skb(rec);
		kfree_skb(ppp);
		return err;
	}
	if (!tls13 && !implicit)
		sstp_seq_inc(ses->iv_enc + 4);	/* explicit nonce counter */
	rec->data[3] = (rec->len - 5) >> 8;
	rec->data[4] = (rec->len - 5) & 0xff;
	sstp_seq_inc(ses->seq_enc);
	ses->last_tx_jif = (u32)jiffies;
	kfree_skb(ppp);
	sstp_queue_record(ses, rec);
	return 0;
}

int sstp_xmit_record(struct sstp_ses *ses, struct sk_buff *skb, int headers)
{
	if (ses->mode == SSTP_MODE_GCM)
		return sstp_xmit_gcm(ses, skb, headers);
	return sstp_xmit_cbc(ses, skb, headers);
}

/*
 * Official sstp_recv_tls_header@0x102190.  Returns 1 when the record skeleton
 * was allocated and the payload can be received, 0 on a protocol error.
 */
int sstp_recv_header(struct sstp_ses *ses)
{
	u8 *hdr = ses->hdr;
	unsigned int len, minlen, partial_len;
	struct sk_buff *skb;
	u8 *p;

	if (hdr[0] != 0x17) {
		printk("sstp: recvd packet with bad type %d\n", hdr[0]);
		return 0;
	}
	if (hdr[1] != ses->tls_major ||
	    hdr[2] != (ses->tls_minor == 4 ? 3 : ses->tls_minor)) {
		printk("sstp: recvd packet with bad version %d.%d\n",
		       hdr[1], hdr[2]);
		return 0;
	}
	len = ((unsigned int)hdr[3] << 8) | hdr[4];
	minlen = ses->tls_minor == 4 ? 0x11 : 0x1c;
	if (len < minlen) {
		printk("sstp: recvd too small packet len=%d\n", len);
		return 0;
	}

	partial_len = ses->partial ? ses->partial->len : 0;
	skb = __netdev_alloc_skb(NULL, len + 8 + partial_len, GFP_ATOMIC);
	if (!skb) {
		printk("sstp: failed to alloc skb\n");
		return 0;
	}
	skb_reserve(skb, 3);
	if (partial_len)
		skb_reserve(skb, partial_len);
	p = skb_put(skb, SSTP_TLS_HDR_LEN);
	memcpy(p, hdr, SSTP_TLS_HDR_LEN);
	ses->rx_ptr = skb_put(skb, len);
	ses->rx_left = len;
	ses->rx_skb = skb;
	return 1;
}

static int sstp_recv_cbc(struct sstp_ses *ses)
{
	struct sk_buff *skb = ses->rx_skb;
	unsigned int skip, pad, plain_len;
	u8 rhdr[5], mac[SSTP_MAC_LEN];
	u8 *iv;
	int err;

	ses->last_rx_jif = (u32)jiffies;
	skip = 5;
	iv = ses->iv_dec;
	if (ses->tls_minor > 1) {
		if (skb->len < 16) {
			printk("sstp recvd too short packet %d\n", skb->len);
			return 0;
		}
		skip = 5 + 16;
		iv = skb->data + 5;
	}
	err = sstp_skcipher_run(ses->cbc_dec, iv, skb->data + skip,
				skb->len - skip, false);
	if (err) {
		printk("sstp recv_cbc: decrypt failed, code %d\n", err);
		return 0;
	}
	pad = skb->data[skb->len - 1] + 1;
	if (skb->len < pad + skip) {
		printk("sstp recvd packet with too big padding %d out of %d\n",
		       pad, skb->len);
		return 0;
	}
	skb_trim(skb, skb->len - pad);
	if (skb->len < (skip == 5 ? 0x19 : 0x29)) {
		printk("sstp recvd packet without MAC signature len=%d\n",
		       skb->len);
		return 0;
	}
	plain_len = skb->len - SSTP_MAC_LEN - skip;
	rhdr[0] = 0x17;
	rhdr[1] = ses->tls_major;
	rhdr[2] = ses->tls_minor;
	rhdr[3] = plain_len >> 8;
	rhdr[4] = plain_len & 0xff;
	sstp_hmac(ses->hmac_dec, ses->seq_dec, rhdr, skb->data + skip,
		  plain_len, mac);
	if (memcmp(skb->data + skip + plain_len, mac, SSTP_MAC_LEN)) {
		printk("sstp recvd packet with bad MAC\n");
		return 0;
	}
	skb_trim(skb, skb->len - SSTP_MAC_LEN);
	sstp_seq_inc(ses->seq_dec);
	skb_pull(skb, skip);

	ses->rx_skb = NULL;
	ses->rx_ptr = ses->hdr;
	ses->rx_left = 5;
	if (ses->partial) {
		memcpy(skb_push(skb, ses->partial->len), ses->partial->data,
		       ses->partial->len);
		kfree_skb(ses->partial);
		ses->partial = NULL;
	}
	return sstp_dispatch(ses, skb);
}

static int sstp_recv_gcm(struct sstp_ses *ses)
{
	struct sk_buff *skb = ses->rx_skb;
	bool tls13 = ses->tls_major == 3 && ses->tls_minor == 4;
	bool implicit = ses->tls_minor < 2;
	unsigned int exp_nonce = (implicit || tls13) ? 0 : 8;
	unsigned int skip, cryptlen;
	u8 aad[13];
	u8 nonce[12];
	u8 rhdr[5];
	int err;

	if (skb->len < 0x10) {
		printk("sstp recvd too short packet %d\n", skb->len);
		return 0;
	}
	ses->last_rx_jif = (u32)jiffies;

	if (tls13) {
		memcpy(nonce, ses->iv_dec, 12);
		{
			int i;

			for (i = 0; i < 8; i++)
				nonce[4 + i] ^= ses->seq_dec[i];
		}
		err = sstp_aead_run(ses->gcm_dec, false, nonce, skb->data, 5,
				    skb->data + 5, skb->len - 5,
				    SSTP_TAG_LEN);
		if (err) {
			printk("sstp_recv_packet_gcm: tls 1.3: decrypt failed, code %d\n",
			       err);
			return 0;
		}
		skb_trim(skb, skb->len - SSTP_TAG_LEN);
		if (((u8 *)skb->data)[skb->len - 1] != 0x17) {
			printk("sstp_recv_packet_gcm: tls1.3 unexpected inner type %d\n",
			       skb->data[skb->len - 1]);
			return 0;
		}
		skb_trim(skb, skb->len - 1);
		skip = 5;
	} else {
		skip = 5 + exp_nonce;
		if (skb->len < skip) {
			printk("sstp recvd too short packet %d\n", skb->len);
			return 0;
		}
		memcpy(nonce, ses->iv_dec, 12);
		if (exp_nonce)
			memcpy(nonce + 4, skb->data + 5, 8);
		cryptlen = skb->len - skip;	/* includes tag for decrypt */
		rhdr[0] = 0x17;
		rhdr[1] = ses->tls_major;
		rhdr[2] = ses->tls_minor;
		rhdr[3] = (cryptlen - SSTP_TAG_LEN) >> 8;
		rhdr[4] = (cryptlen - SSTP_TAG_LEN) & 0xff;
		memcpy(aad, ses->seq_dec, 8);
		memcpy(aad + 8, rhdr, 5);
		err = sstp_aead_run(ses->gcm_dec, false, nonce, aad, 13,
				    skb->data + skip, cryptlen, SSTP_TAG_LEN);
		if (err) {
			printk("sstp_recv_packet_gcm: decrypt failed, code %d\n",
			       err);
			return 0;
		}
		skb_trim(skb, skb->len - SSTP_TAG_LEN);
	}
	sstp_seq_inc(ses->seq_dec);
	skb_pull(skb, skip);

	ses->rx_skb = NULL;
	ses->rx_ptr = ses->hdr;
	ses->rx_left = 5;
	if (ses->partial) {
		memcpy(skb_push(skb, ses->partial->len), ses->partial->data,
		       ses->partial->len);
		kfree_skb(ses->partial);
		ses->partial = NULL;
	}
	return sstp_dispatch(ses, skb);
}

int sstp_recv_record(struct sstp_ses *ses)
{
	if (ses->mode == SSTP_MODE_GCM)
		return sstp_recv_gcm(ses);
	return sstp_recv_cbc(ses);
}

/*
 * Official FUN_00101828: split/assemble SSTP data and control messages.
 * Data messages (byte 1 == 0) go to ppp_input after stripping the 4-byte
 * SSTP header and optional PPP address/control bytes.  Control messages keep
 * their SSTP header and are tagged with the socket fd for userspace read().
 */
int sstp_dispatch(struct sstp_ses *ses, struct sk_buff *skb)
{
	for (;;) {
		u8 *d = skb->data;
		unsigned int len = skb->len;
		unsigned int plen;
		int control;
		struct sk_buff *rest = NULL;

		if (len < 4) {
			if (ses->partial) {
				printk("sstp recvd double small packets\n");
				kfree_skb(skb);
				return 0;
			}
			ses->partial = skb;
			return 1;
		}
		if (d[0] != 0x10) {
			printk("sstp recvd packet with bad sstp version %x\n",
			       d[0]);
			kfree_skb(skb);
			return 0;
		}
		plen = ((unsigned int)d[2] << 8) | d[3];
		if (len < plen) {
			if (ses->partial) {
				printk("sstp recvd double small packets\n");
				kfree_skb(skb);
				return 0;
			}
			ses->partial = skb;
			return 1;
		}
		control = d[1];
		if (len != plen) {
			rest = __netdev_alloc_skb(NULL, len - plen, GFP_ATOMIC);
			if (!rest) {
				kfree_skb(skb);
				return 0;
			}
			memcpy(skb_put(rest, len - plen), skb->data + plen,
			       len - plen);
			skb_trim(skb, plen);
		}
		if (!control) {
			skb_pull(skb, 4);
			if (skb->len >= 2 && ((u8 *)skb->data)[0] == 0xff &&
			    ((u8 *)skb->data)[1] == 0x03)
				skb_pull(skb, 2);
			ppp_input(&ses->chan, skb);
		} else {
			u32 id = ses->fd;
			u8 *p = skb_push(skb, 4);

			memcpy(p, &id, 4);
			sstp_queue_rx(ses->task, skb);
		}
		if (!rest)
			return 1;
		skb = rest;
	}
}

/* Official sstp_start_xmit@0x102bb0. */
static int sstp_start_xmit(struct ppp_channel *chan, struct sk_buff *skb)
{
	struct sstp_ses *ses = chan->private;

	/* Official: refuse while more than 9 records are queued. */
	if (skb_queue_len(&ses->txq) > 9)
		return 0;
	sstp_xmit_record(ses, skb, 1);
	return 1;
}

const struct ppp_channel_ops sstp_chan_ops = {
	.start_xmit = sstp_start_xmit,
};
