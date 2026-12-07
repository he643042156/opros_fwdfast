// SPDX-License-Identifier: GPL-2.0
/*
 * ovpn_crypto.c - key setup, data channel transform and wire framing.
 *
 * REA evidence:
 *   FUN_00101a60  0x101a60  crypto_alloc_aead + setkey/setauthsize
 *   FUN_00101fb8  0x101fb8  per-key context (RX+TX+per-CPU IV buffers)
 *   FUN_00101a58  0x101a58  crypto_destroy_tfm
 *   crypto_transform 0x101e10
 *   xmit_prep_cbc 0x102770, xmit_prep_gcm 0x102998
 *   FUN_001016ec  0x1016ec  process_rx (decrypt)
 *   FUN_00101160  0x101160  select key context by key id
 *   FUN_00101180  0x101180  digest size from auth selector
 *   FUN_00100ce0  0x100ce0  install pending key (two-generation wrapper)
 *   FUN_00100c28  0x100c28  free previous key after RCU grace period
 *
 * Wire formats (verified against OpenVPN 2.4 crypto.c, release/2.4):
 *
 * CBC (P_DATA_V1/V2 opened by opcode 6):
 *   [tcp-len?][opcode(+peerid)][HMAC authsize][IV ivsize][pid 4][ciphertext]
 *   HMAC covers IV||pid||ciphertext (opcode excluded); implemented with
 *   authenc by making the IV the AAD and putting the front HMAC field in a
 *   second scatterlist entry that physically precedes the IV while being
 *   logically last in the SG stream.
 *
 * GCM (opcode 9, or opcode 6 on the old path):
 *   [tcp-len?][opcode(+peerid)][pid 4][tag 16][ciphertext]
 *   nonce = pid(be32) || 8-byte salt from key material.
 *   AAD = 4-byte V2 header + pid for P_DATA_V2, pid only for P_DATA_V1.
 *   NOTE: OpenVPN 2.4 uses opcode+pid as AAD for P_DATA_V1.  The vendor's
 *   P_DATA_V1 GCM AAD is pid-only (REA 0x102998 V1 branch: sg0 = pkt+uVar1,
 *   uVar5 = 4).  RouterOS negotiates IV_PROTO=2 for GCM, so the V1+GCM path
 *   is not used with OpenVPN 2.4 peers.  Reproduced verbatim; see 待证.
 */

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/scatterlist.h>
#include <linux/mm.h>
#include <linux/vmalloc.h>
#include <linux/random.h>
#include <linux/cpumask.h>
#include <linux/crypto.h>
#include <crypto/aead.h>
#include <crypto/algapi.h>
#include <net/checksum.h>

#include "ovpn.h"

static u32 ovpn_cipher_key_len(u32 cipher)
{
	if (cipher & 0x3)
		return 16;
	if (cipher & 0x4)
		return 24;
	if (cipher & 0x8)
		return 32;
	if (cipher & 0x10)
		return 16;
	if (cipher & 0x20)
		return 24;
	return (cipher & 0x40) ? 32 : 0;
}

/*
 * REA FUN_00101180: digest size.  The vendor uses a priority chain, not a
 * switch, preserving it matters only for malformed user space values.
 */
static u32 ovpn_auth_len(u32 auth)
{
	if (auth & 0x2)
		return 16;		/* md5 */
	if (auth & 0x8)
		return 32;		/* sha256 */
	if (auth & 0x20)
		return 48;		/* sha384 */
	if (auth & 0x10)
		return 64;		/* sha512 */
	if (auth & 0x4)
		return 0;		/* digest_null */
	return 20;			/* sha1 */
}

static const char *ovpn_auth_alg(u32 auth)
{
	if (auth & 0x2)
		return "hmac(md5)";
	if (auth & 0x8)
		return "hmac(sha256)";
	if (auth & 0x20)
		return "hmac(sha384)";
	if (auth & 0x10)
		return "hmac(sha512)";
	if (auth & 0x4)
		return "digest_null";
	return "hmac(sha1)";
}

static const char *ovpn_cipher_alg(u32 cipher)
{
	if (cipher & 0x1)
		return "cbc(blowfish)";
	if (cipher & 0x80)
		return "ecb(cipher_null)";
	return "cbc(aes)";
}

static void ovpn_sg_set(struct scatterlist *sg, void *addr, unsigned int len)
{
	struct page *page;

	/*
	 * REA FUN_00101678 0x101678: the module splits skb/vmalloc buffers
	 * into pages by hand.  sg_set_page() is the portable equivalent.
	 */
	if (is_vmalloc_addr(addr))
		page = vmalloc_to_page(addr);
	else
		page = virt_to_page(addr);
	sg_set_page(sg, page, len, offset_in_page(addr));
}

/*
 * REA crypto_transform 0x101e10.  assoclen is the AAD length; the SG array
 * must be arranged by the caller so that the logical stream is
 * [AAD][ciphertext][tag] while the physical layout may differ.
 */
static int ovpn_transform(struct ovpn_crypto_dir *dir, struct scatterlist *sg,
			  u32 assoclen, u32 cryptlen, u8 *iv, bool encrypt)
{
	struct aead_request *req;
	struct crypto_wait wait;
	int ret;

	req = aead_request_alloc(dir->tfm, GFP_KERNEL);
	if (!req) {
		if (net_ratelimit())
			pr_info("ovpn crypto_transform: error allocating aead request\n");
		return -ENOMEM;
	}

	crypto_init_wait(&wait);
	aead_request_set_callback(req, CRYPTO_TFM_REQ_MAY_SLEEP |
				       CRYPTO_TFM_REQ_MAY_BACKLOG,
				  crypto_req_done, &wait);
	aead_request_set_crypt(req, sg, sg, cryptlen, iv);
	aead_request_set_ad(req, assoclen);

	ret = encrypt ? crypto_aead_encrypt(req) : crypto_aead_decrypt(req);
	ret = crypto_wait_req(ret, &wait);

	aead_request_free(req);
	return ret;
}

static bool ovpn_is_gcm(const struct ovpn_crypto_dir *dir)
{
	return (dir->cipher & OVPN_CIPHER_GCM_MASK) != 0;
}

/*
 * REA FUN_00101a60: one direction.  @key_off is either 0x30 or 0xb0 inside
 * struct ovpn_ioc_add.
 */
static int ovpn_crypto_init_dir(struct ovpn_crypto_dir *dir,
				const struct ovpn_ioc_add *add, u32 key_off)
{
	const u8 *key = add->key[0] + (key_off - 0x30);
	u8 name[64];
	u32 cipher = add->cipher;
	u32 auth = add->auth;
	u32 keylen, authlen, authsize;
	struct crypto_aead *tfm;
	const char *drv;
	int ret;

	if (cipher & OVPN_CIPHER_GCM_MASK) {
		strscpy(name, "gcm(aes)", sizeof(name));
	} else {
		snprintf(name, sizeof(name), "authenc(%s,%s)",
			 ovpn_auth_alg(auth), ovpn_cipher_alg(cipher));
	}

	tfm = crypto_alloc_aead(name, 0, 0);
	if (IS_ERR(tfm)) {
		pr_info("ovpn init_crypto: could not allocate skcipher handle for '%s'\n",
			name);
		return -1;
	}

	/*
	 * REA 0x101a60: if cipher selector bit 2 is set and the selected
	 * implementation is a Qualcomm/inside-secure offload, retry with
	 * CRYPTO_ALG_ASYNC.  The vendor inspects crypto_alg internals; the
	 * portable form is crypto_aead_driver_name().  Exact trigger set is
	 * 待证; on EN7581 none of these drivers exist.
	 */
	drv = crypto_aead_driver_name(tfm);
	if ((cipher & 0x4) && drv &&
	    (!strcmp(drv, "qca_crypto") || !strcmp(drv, "qcrypto") ||
	     strstr(drv, "crypto_eip93") || strstr(drv, "safexcel"))) {
		crypto_free_aead(tfm);
		tfm = crypto_alloc_aead(name, 0, CRYPTO_ALG_ASYNC);
		if (IS_ERR(tfm)) {
			pr_info("ovpn init_crypto: could not allocate skcipher handle for '%s'\n",
				name);
			return -1;
		}
	}

	dir->cipher = cipher;
	authsize = (cipher & OVPN_CIPHER_GCM_MASK) ? 16 :
		   crypto_aead_authsize(tfm);

	ret = crypto_aead_setauthsize(tfm, authsize);
	if (ret) {
		pr_info("ovpn init_crypto: error setting auth tag size: %d (%s)\n",
			ret, name);
		goto err_free;
	}

	keylen = ovpn_cipher_key_len(cipher);
	authlen = ovpn_auth_len(auth);

	if (!(cipher & OVPN_CIPHER_GCM_MASK)) {
		/*
		 * authenc key blob: rtattr { len=8, type=1 }, enckeylen,
		 * auth key, cipher key.  REA 0x101a60 builds [auth][enc].
		 */
		struct {
			__be16 rta_len;
			__be16 rta_type;
			__be32 enckeylen;
		} __packed hdr = {
			.rta_len = 8,
			.rta_type = 1,
			.enckeylen = cpu_to_be32(keylen),
		};
		u8 *kbuf;
		u32 klen = sizeof(hdr) + authlen + keylen;

		kbuf = kmalloc(klen, GFP_KERNEL);
		if (!kbuf) {
			ret = -ENOMEM;
			goto err_free;
		}
		memcpy(kbuf, &hdr, sizeof(hdr));
		memcpy(kbuf + sizeof(hdr), key + 0x40, authlen);
		memcpy(kbuf + sizeof(hdr) + authlen, key, keylen);
		ret = crypto_aead_setkey(tfm, kbuf, klen);
		kfree_sensitive(kbuf);
		if (ret) {
			pr_info("ovpn init_crypto: error setting key: %d ('%s', key size %u, auth key size %u)\n",
				ret, name, keylen, authlen);
			goto err_free;
		}
	} else {
		/* GCM: implicit 8-byte salt is key material [0x40..0x47] */
		memcpy(dir->salt, key + 0x40, sizeof(dir->salt));
		ret = crypto_aead_setkey(tfm, key, keylen);
		if (ret) {
			pr_info("ovpn init_crypto: error setting key: %d ('%s', key size %u)\n",
				ret, name, keylen);
			goto err_free;
		}
	}

	dir->tfm = tfm;
	dir->transform = NULL;	/* not a function pointer in this layout */
	dir->blocksize = crypto_tfm_alg_blocksize(crypto_aead_tfm(tfm));
	dir->ivsize = crypto_aead_ivsize(tfm);
	dir->authsize = authsize;
	dir->cipher = cipher;
	dir->flags = 0;
	if (cipher & OVPN_CIPHER_GCM_MASK)
		dir->flags |= OVPN_CRYPTO_F_ASYNC;
	drv = crypto_aead_driver_name(tfm);
	if (drv && strcmp(drv, "kernel"))
		dir->flags |= OVPN_CRYPTO_F_ASYNC;

	return 0;

err_free:
	crypto_free_aead(tfm);
	return -1;
}

/*
 * REA FUN_00101fb8.  Two directions are built from complementary key
 * halves selected by add->key_dir:
 *   key_dir == 0: RX uses half 2 (0xb0), TX uses half 1 (0x30)
 *   key_dir != 0: RX uses half 1 (0x30), TX uses half 2 (0xb0)
 * Only the RX entry carries the packet key id (ci+0x00), matching REA.
 */
struct ovpn_crypto *ovpn_crypto_alloc(const struct ovpn_ioc_add *add,
				      u8 key_dir)
{
	struct ovpn_crypto *ci;
	u32 rx_off = key_dir ? 0x30 : 0xb0;
	u32 tx_off = key_dir ? 0xb0 : 0x30;
	int cpu;

	ci = kzalloc(sizeof(*ci), GFP_KERNEL);
	if (!ci)
		return NULL;

	if (ovpn_crypto_init_dir(&ci->rx, add, rx_off))
		goto err_free_ci;
	if (ovpn_crypto_init_dir(&ci->tx, add, tx_off))
		goto err_free_rx;

	ci->rx.key_id = add->key_id;

	ci->ivs = alloc_percpu(void *);
	if (!ci->ivs)
		goto err_free_tx;

	for_each_online_cpu(cpu) {
		void *iv = kmalloc(ci->rx.ivsize, GFP_KERNEL);
		void **slot;

		if (!iv) {
			/* REA leaks the partial array on OOM; clean up here */
			goto err_free_ivs;
		}
		get_random_bytes(iv, ci->rx.ivsize);
		slot = per_cpu_ptr(ci->ivs, cpu);
		*slot = iv;
	}

	return ci;

err_free_ivs:
	for_each_online_cpu(cpu) {
		void **slot = per_cpu_ptr(ci->ivs, cpu);

		kfree(*slot);
	}
	free_percpu(ci->ivs);
err_free_tx:
	crypto_free_aead(ci->tx.tfm);
err_free_rx:
	crypto_free_aead(ci->rx.tfm);
err_free_ci:
	kfree(ci);
	return NULL;
}

/* REA FUN_00101a58 / ovpn_free_cryptos 0x1034a8 */
void ovpn_crypto_free(struct ovpn_crypto *ci)
{
	int cpu;

	if (!ci)
		return;

	if (ci->rx.tfm)
		crypto_free_aead(ci->rx.tfm);
	if (ci->tx.tfm)
		crypto_free_aead(ci->tx.tfm);

	if (ci->ivs) {
		for_each_online_cpu(cpu) {
			void **slot = per_cpu_ptr(ci->ivs, cpu);

			kfree(*slot);
		}
		free_percpu(ci->ivs);
	}
	kfree(ci);
}

void ovpn_free_cryptos(struct ovpn_crypto *ci)
{
	ovpn_crypto_free(ci);
}

/* REA FUN_00101160: wrapper[0] unless its key id differs and wrapper[1]
 * exists with the received id. */
static struct ovpn_crypto *ovpn_crypto_lookup(struct ovpn_socket *s, u32 keyid)
{
	struct ovpn_cryptos *c = READ_ONCE(s->cryptos);

	if (!c || !c->cur)
		return NULL;
	if (c->cur->rx.key_id != keyid) {
		if (!c->prev)
			return NULL;
		if (c->prev->rx.key_id != keyid)
			return NULL;
		return c->prev;
	}
	return c->cur;
}

/* REA FUN_00100ce0: promote pending crypto into the two-generation wrapper. */
void ovpn_install_crypto(struct ovpn_socket *s)
{
	struct ovpn_cryptos *w, *old;
	unsigned long flags;

	if (!test_and_clear_bit(OVPN_SOCK_F_NEWKEY, &s->flags))
		return;

	mod_timer(&s->lame_timer, jiffies + 50);

	w = kmalloc(sizeof(*w), GFP_KERNEL);
	if (!w)
		return;

	spin_lock_irqsave(&s->tx_lock, flags);
	old = s->cryptos;
	w->cur = s->new_crypto;
	w->prev = old ? old->cur : NULL;
	s->cryptos = w;
	s->pid_old = s->pid_cur;
	s->new_crypto = NULL;
	s->old_cryptos = old;
	s->lame = true;
	s->pid_cur = 1;
	spin_unlock_irqrestore(&s->tx_lock, flags);
}

/* REA FUN_00100c28 */
void ovpn_free_old_cryptos(struct ovpn_socket *s)
{
	struct ovpn_cryptos *old;
	unsigned long flags;

	spin_lock_irqsave(&s->tx_lock, flags);
	old = s->old_cryptos;
	s->old_cryptos = NULL;
	spin_unlock_irqrestore(&s->tx_lock, flags);

	if (!old)
		return;

	synchronize_rcu();
	ovpn_crypto_free(old->prev);
	kfree(old);
}

/*
 * REA FUN_00101318: reserve header_len bytes and CBC PKCS#7 style padding.
 * Returns the padded plaintext length or a negative error.
 */
static int ovpn_prep_buffer(struct ovpn_socket *s, struct ovpn_crypto *ci,
			    struct sk_buff *skb, u8 **pkt)
{
	u32 blocksize = ci->tx.blocksize;
	u32 pad = 0, len = skb->len;
	u8 *tail;

	if (skb_headroom(skb) < s->header_len) {
		if (net_ratelimit())
			pr_info("xmit_prep_buffer: insufficient headroom %u (%d required)\n",
				skb_headroom(skb), s->header_len);
		return -1;
	}

	if (blocksize > 1) {
		pad = blocksize - ((len + 4) & (blocksize - 1));
		if (skb_tailroom(skb) < pad) {
			if (net_ratelimit())
				pr_info("xmit_prep_buffer: insufficient tailroom %u (%d required)\n",
					skb_tailroom(skb), pad);
			return -1;
		}
		tail = skb_put(skb, pad);
		memset(tail, pad, pad);	/* REA 0x101318: value == length */
	}

	skb_push(skb, s->header_len);
	*pkt = skb->data;
	return pad + len;
}

/* Build the 4-byte P_DATA_V2 header, REA FUN_00102540 0x102540. */
static void ovpn_make_v2_header(u8 *p, u32 peer_id, struct sk_buff *skb)
{
	u32 v = (peer_id & 0xffffff) |
		((u32)(OVPN_SKB_CB(skb)->tx_key_id & 7) | 0x48) << 24;

	*(__be32 *)p = cpu_to_be32(v);
}

/* REA xmit_prep_cbc 0x102770 */
static int ovpn_xmit_prep_cbc(struct ovpn_socket *s, struct sk_buff *skb,
			      struct ovpn_crypto *ci)
{
	struct ovpn_crypto_dir *d = &ci->tx;
	unsigned int hop = (s->iv_proto & 2) ? 4 : 1;
	unsigned int tcp = (s->sock->type == SOCK_STREAM) ? 2 : 0;
	unsigned int prefix = hop + tcp;
	unsigned int ivlen = d->ivsize;
	unsigned int authlen = d->authsize;
	struct scatterlist sg[2];
	u8 *pkt, *dst, *iv;
	u32 plain, len;
	int cpu, ret;

	plain = ovpn_prep_buffer(s, ci, skb, &pkt);
	if ((int)plain < 0)
		return -1;

	if (tcp) {
		u16 l = htons(skb->len - 2);

		memcpy(pkt, &l, 2);
	}

	if (!(s->iv_proto & 2))
		pkt[prefix - hop] = (OVPN_SKB_CB(skb)->tx_key_id & 7) | 0x30;
	else
		ovpn_make_v2_header(pkt + prefix - 4, s->peer_id, skb);

	dst = pkt + prefix + authlen;	/* IV starts here */
	cpu = get_cpu();
	iv = *(void **)per_cpu_ptr(ci->ivs, cpu);
	memcpy(dst, iv, ivlen);
	put_cpu();

	/* packet id is part of the encrypted payload, big endian */
	*(__be32 *)(dst + ivlen) = cpu_to_be32(OVPN_SKB_CB(skb)->seq);

	sg_init_table(sg, 2);
	ovpn_sg_set(&sg[0], dst, ivlen + plain + 4);
	ovpn_sg_set(&sg[1], pkt + prefix, authlen);

	/*
	 * Logical SG stream: [IV aad][pid+plaintext][front tag].
	 * assoclen = ivlen, cryptlen = plain+4.  authenc writes the tag into
	 * sg[1], which physically sits before the IV (OpenVPN wire format).
	 *
	 * The cipher IV argument MUST be the per-CPU scratch buffer @iv, not
	 * the on-wire copy @dst: skcipher_walk aliases walk->iv to req->iv
	 * (kernel 6.18 crypto/skcipher.c:50,81) and cbc writes the final
	 * chaining value back into it (crypto/cbc.c:22-24,47).  Passing @dst
	 * would clobber the transmitted IV after it was copied, so the peer
	 * would decrypt with a different IV and corrupt the first plaintext
	 * block (observed at Boot #51: pid garbage + unknown IP version).
	 * The vendor does exactly this: REA xmit_prep_cbc 0x102770 copies the
	 * per-CPU buffer to the wire, then passes the buffer pointer (uVar13)
	 * as the transform IV, not __dest.
	 */
	len = ivlen + plain + 4;
	ret = ovpn_transform(d, sg, ivlen, plain + 4, iv, true);
	if (ret) {
		if (net_ratelimit())
			pr_info("ovpn xmit_prep: encrypt error %d %s\n", ret,
				ret == -EBADMSG ? "(EBADMSG)" : "");
		return -1;
	}
	(void)len;
	return 0;
}

/* REA xmit_prep_gcm 0x102998 */
static int ovpn_xmit_prep_gcm(struct ovpn_socket *s, struct sk_buff *skb,
			      struct ovpn_crypto *ci)
{
	struct ovpn_crypto_dir *d = &ci->tx;
	unsigned int hop = (s->iv_proto & 2) ? 4 : 1;
	unsigned int tcp = (s->sock->type == SOCK_STREAM) ? 2 : 0;
	unsigned int prefix = hop + tcp;
	unsigned int tag = d->authsize;
	unsigned int aadlen;
	struct scatterlist sg[3];
	u8 iv[12];
	u8 *pkt, *aad, *dst;
	u32 plain;
	int ret;

	plain = ovpn_prep_buffer(s, ci, skb, &pkt);
	if ((int)plain < 0)
		return -1;

	if (tcp) {
		u16 l = htons(skb->len - 2);

		memcpy(pkt, &l, 2);
	}

	if (!(s->iv_proto & 2))
		pkt[prefix - hop] = (OVPN_SKB_CB(skb)->tx_key_id & 7) | 0x30;
	else
		ovpn_make_v2_header(pkt + prefix - 4, s->peer_id, skb);

	*(__be32 *)(pkt + prefix) = cpu_to_be32(OVPN_SKB_CB(skb)->seq);

	memcpy(iv, pkt + prefix, 4);
	memcpy(iv + 4, d->salt, 8);

	if (s->iv_proto & 2) {
		/*
		 * EX-OVPN-TCP-GCM-AAD-02: exclude the 2-byte TCP length
		 * prefix from the AEAD AAD (REA 0x102998: for V2 the vendor
		 * computes aad = skb->data + (prefix - hop) = skb->data + tcp
		 * and SG0 length 8).
		 */
		aad = pkt + tcp;	/* header + pid, after TCP framing */
		aadlen = 8;
	} else {
		aad = pkt + prefix;	/* pid only (vendor quirk, see 待证) */
		aadlen = 4;
	}

	/*
	 * Physical: [aad][tag][ciphertext]; logical SG stream:
	 * [aad][ciphertext][tag] so the tag lands in the middle field.
	 */
	dst = aad + aadlen + tag;
	sg_init_table(sg, 3);
	ovpn_sg_set(&sg[0], aad, aadlen);
	ovpn_sg_set(&sg[1], dst, plain);
	ovpn_sg_set(&sg[2], aad + aadlen, tag);

	ret = ovpn_transform(d, sg, aadlen, plain, iv, true);
	if (ret) {
		if (net_ratelimit())
			pr_info("ovpn xmit_prep: encrypt error %d %s\n", ret,
				ret == -EBADMSG ? "(EBADMSG)" : "");
		return -1;
	}
	return 0;
}

/* Worker entry points, REA ovpn_encrypt_worker 0x102ba8 */
void ovpn_encrypt_worker(struct work_struct *work)
{
	struct ovpn_work_item *wi = container_of(work, struct ovpn_work_item,
						 work);
	struct ovpn_socket *s = wi->sock;
	struct sk_buff *skb;
	unsigned long flags;

	while ((skb = ptr_ring_consume(&s->enc_queue.ring)) != NULL) {
		int ret = ovpn_encrypt_one(s, skb);

		OVPN_SKB_CB(skb)->state = ret < 0 ? OVPN_SKB_ERROR :
						    OVPN_SKB_READY;
		smp_mb__after_atomic();

		spin_lock_irqsave(&s->task->lock, flags);
		if (test_bit(OVPN_SOCK_F_ACTIVE, &s->flags) &&
		    list_empty(&s->write_list)) {
			list_add_tail(&s->write_list, &s->task->writable);
			ovpn_task_wake(s->task);
		}
		spin_unlock_irqrestore(&s->task->lock, flags);
	}
}

int ovpn_encrypt_one(struct ovpn_socket *s, struct sk_buff *skb)
{
	struct ovpn_crypto *ci;

	ci = ovpn_crypto_lookup(s, OVPN_SKB_CB(skb)->tx_key_id);
	if (!ci || !ci->tx.tfm)
		return -1;
	if (ovpn_is_gcm(&ci->tx))
		return ovpn_xmit_prep_gcm(s, skb, ci);
	return ovpn_xmit_prep_cbc(s, skb, ci);
}

/* REA ovpn_decrypt_worker 0x102210 */
void ovpn_decrypt_worker(struct work_struct *work)
{
	struct ovpn_work_item *wi = container_of(work, struct ovpn_work_item,
						 work);
	struct ovpn_socket *s = wi->sock;
	struct sk_buff *skb;

	while ((skb = ptr_ring_consume(&s->dec_queue.ring)) != NULL) {
		int ret = ovpn_decrypt_one(s, skb);

		OVPN_SKB_CB(skb)->state = ret < 0 ? OVPN_SKB_ERROR :
						    OVPN_SKB_READY;
		smp_mb__after_atomic();
	}
}

/*
 * REA FUN_001016ec: decrypt one packet.  Returns 0 on success, -1 on drop.
 */
int ovpn_decrypt_one(struct ovpn_socket *s, struct sk_buff *skb)
{
	struct ovpn_skb_cb *cb = OVPN_SKB_CB(skb);
	struct ovpn_crypto *ci;
	struct ovpn_crypto_dir *d;
	unsigned int hdr, ivlen, authsize, blocksize, aadlen, minlen;
	struct scatterlist sg[3];
	u8 iv[12];
	u8 *data, *tagp, *ct;
	u32 len = skb->len;
	int ret;

	ci = ovpn_crypto_lookup(s, cb->rx_key_id);
	if (!ci) {
		if (net_ratelimit())
			pr_info("ovpn: rcvd packet with bad key_id %u (current %u, lame %u), dropping\n",
				cb->rx_key_id,
				s->cryptos && s->cryptos->cur ?
					s->cryptos->cur->rx.key_id : 0,
				s->cryptos && s->cryptos->prev ?
					s->cryptos->prev->rx.key_id : 99);
		return -1;
	}

	d = &ci->rx;
	ivlen = d->ivsize;
	authsize = d->authsize;
	blocksize = d->blocksize;
	hdr = (cb->opcode != 6) ? 4 : 0;
	data = skb->data;

	if (ovpn_is_gcm(d)) {
		minlen = hdr + 5 + authsize;
		if (len < minlen) {
			if (net_ratelimit())
				pr_info("ovpn process_rx: short packet (%u), dropping\n",
					len);
			return -1;
		}

		memcpy(iv, data + hdr, 4);
		memcpy(iv + 4, d->salt, 8);

		if (cb->opcode == 6) {
			/* V1: skb starts at pid */
			aadlen = 4;
			sg_init_table(sg, 3);
			ovpn_sg_set(&sg[0], data, 4);
			ovpn_sg_set(&sg[1], data + 4 + authsize,
				    len - 4 - authsize);
			ovpn_sg_set(&sg[2], data + 4, authsize);
			/*
			 * aead cryptlen includes the authentication tag: the
			 * SG stream is [pid aad][ciphertext][tag] and the API
			 * expects assoclen + cryptlen to cover the whole
			 * stream (include/crypto/aead.h:507-510).  The vendor
			 * passes param_3-assoclen with param_3 = skb->len
			 * (REA FUN_001016ec 0x1016ec V1 branch), i.e. tag
			 * included.  The previous len-4-authsize made authenc/
			 * gcm look for the tag inside the ciphertext, which
			 * always yields -EBADMSG.
			 */
			ret = ovpn_transform(d, sg, 4, len - 4, iv, false);
		} else {
			aadlen = 8;
			sg_init_table(sg, 3);
			ovpn_sg_set(&sg[0], data, 8);
			ovpn_sg_set(&sg[1], data + 8 + authsize,
				    len - 8 - authsize);
			ovpn_sg_set(&sg[2], data + 8, authsize);
			/* tag included, see comment above; REA 0x1016ec V2 */
			ret = ovpn_transform(d, sg, 8, len - 8, iv, false);
		}
		if (ret) {
			if (net_ratelimit())
				pr_info("ovpn_process_rx: decrypt error %d %s\n",
					ret, ret == -EBADMSG ? "(EBADMSG)" : "");
			return -1;
		}
		skb_pull(skb, hdr);
		skb_pull(skb, authsize);
	} else {
		minlen = authsize + hdr + blocksize + ivlen;
		if (len < minlen) {
			if (net_ratelimit())
				pr_info("ovpn process_rx: short packet (%u), dropping\n",
					len);
			return -1;
		}

		/*
		 * Physical CBC layout: [hdr][tag][IV][pid][ciphertext].
		 * SG stream: [IV aad][tag? no] -> sg0 starts after the front
		 * tag and covers IV+pid+ciphertext; sg1 is the front tag and
		 * is logically last.
		 */
		tagp = data + hdr;
		ct = tagp + authsize;
		sg_init_table(sg, 2);
		ovpn_sg_set(&sg[0], ct, len - hdr - authsize);
		ovpn_sg_set(&sg[1], tagp, authsize);

		/*
		 * CBC: SG stream is [IV aad][pid+ciphertext+pad][tag];
		 * aead cryptlen includes the tag (API), and the vendor's
		 * crypto_transform receives param_3 = len-hdr and
		 * assoclen = blocksize (REA 0x1016ec CBC branch), hence
		 * cryptlen = len - hdr - ivlen.  Passing one authsize less
		 * made authenc read the tag from inside the ciphertext and
		 * return -EBADMSG on every frame (Boot #51).
		 */
		ret = ovpn_transform(d, sg, ivlen,
				     len - hdr - ivlen,
				     ct, false);
		if (ret) {
			if (net_ratelimit())
				pr_info("ovpn_process_rx: decrypt error %d %s\n",
					ret, ret == -EBADMSG ? "(EBADMSG)" : "");
			return -1;
		}
		skb_pull(skb, hdr);
		skb_pull(skb, authsize + ivlen);
	}

	/* CBC padding check: last byte holds the padding length. */
	if (blocksize > 1) {
		len = skb->len;
		if ((len & (blocksize - 1)) || len < blocksize) {
			if (net_ratelimit())
				pr_info("ovpn: recvd bad size packet %d\n", len);
			return -1;
		}
		{
			u32 pad = skb->data[len - 1];

			if (pad > blocksize) {
				pr_info("ovpn: recvd bad padding %u len=%d\n",
					pad, len);
				return -1;
			}
			__skb_trim(skb, len - pad);
		}
	}

	if (skb->len > 3) {
		skb_pull(skb, 4);	/* remove packet id */
		s->rx_idle_jiffies = (u32)jiffies;
		return 0;
	}

	pr_info("ovpn: recvd too small packet %d\n", skb->len);
	return -1;
}

/* REA FUN_00102720 / FUN_001026d8 */
int ovpn_calc_header_len(struct ovpn_socket *s)
{
	struct ovpn_crypto_dir *d;
	unsigned int base, tcp;

	if (!s->cryptos || !s->cryptos->cur ||
	    !s->cryptos->cur->tx.tfm)
		return -EINVAL;

	d = &s->cryptos->cur->tx;
	base = (s->iv_proto & 2) ? 4 : 1;
	tcp = (s->sock->type == SOCK_STREAM) ? 2 : 0;

	if (ovpn_is_gcm(d))
		return base + tcp + d->authsize + 4;
	return base + tcp + d->authsize + d->ivsize + 4;
}
