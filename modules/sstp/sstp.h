/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * sstp.h - RouterOS SSTP data-plane module, recovered for Linux 6.18.60.
 *
 * Behaviour source: official RouterOS 7.26beta7
 *   bndl/ppp/lib/modules/5.6.3/misc/sstp.ko
 *   sha256 a43e9e2c9d47ce3826f567a6c0333e73d67b3b246075b79bccb53f9be34030a1
 * REA corpus: gap_fix_20261210_work/G16/rea/sstp.
 *
 * The official module is a misc char device (/dev/sstp).  Userspace (the
 * official /nova/bin/ppp) performs the SSTP/TLS handshake on a TCP socket,
 * then hands the socket fd plus the negotiated record-layer keys to the
 * kernel through the ADD ioctl.  The kernel implements the TLS record layer
 * (CBC+HMAC-SHA1, GCM, TLS 1.3 AES-GCM) and exposes the decrypted PPP stream
 * as a ppp_channel; SSTP control messages are exchanged through read()/write()
 * on /dev/sstp, tagged with the session's original fd number.
 */

#ifndef _SSTP_RECOVERED_H
#define _SSTP_RECOVERED_H

#include <linux/types.h>
#include <linux/list.h>
#include <linux/skbuff.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/sched.h>
#include <linux/kthread.h>
#include <linux/ppp_channel.h>
#include <linux/net.h>
#include <net/sock.h>
#include <crypto/aead.h>
#include <crypto/skcipher.h>
#include <crypto/hash.h>

#define SSTP_IOC_ADD		0x41047401	/* _IOWR('t', 1, 0x104) */
#define SSTP_IOC_DEL		0x40047402	/* _IOW('t', 2, int) */
#define SSTP_IOC_GIDLE		0x400c7403
#define SSTP_IOC_GW		0x400c7404

#define SSTP_MODE_GCM		0x9d		/* official cipher nid */
#define SSTP_MODE_CBC		0x1ab
#define SSTP_TLS_HDR_LEN	5
#define SSTP_TAG_LEN		16
#define SSTP_MAC_LEN		20

/*
 * Wire contract for SSTP_IOC_ADD, 0x104 bytes.  Field roles were recovered
 * from sstp_socket_create@0x102bf4 and cross-checked against the official
 * ppp binary FUN_00066efc@0x66efc (struct builder):
 *   0x00 out u32 ppp channel index
 *   0x04 in  s32 socket fd (fget, must be S_IFSOCK, sk_user_data free)
 *   0x08 in  u16 TLS version (0x0301..0x0304; memory order minor,major)
 *   0x0c in  u8[32] receive key
 *   0x2c in  u8[16] receive IV / GCM nonce salt (12 used for GCM)
 *   0x3c in  u8[20] receive HMAC-SHA1 key
 *   0x50 in  u8[0x2c] reserved
 *   0x7c in  u8[8]  receive record sequence number (big endian)
 *   0x84 in  u8[32] send key
 *   0xa4 in  u8[16] send IV / GCM nonce salt (12 used for GCM)
 *   0xb4 in  u8[20] send HMAC-SHA1 key
 *   0xc8 in  u8[0x2c] reserved
 *   0xf4 in  u8[8]  send record sequence number (big endian)
 *   0xfc in  u32 cipher mode (0x9d GCM, 0x1ab AES-256-CBC)
 *   0x100 out u32 flags (bit1 set when the kernel runs GCM)
 */
struct sstp_ioc {
	__u32	channel;
	__s32	fd;
	__u16	tls_version;
	__u8	_res0[2];
	__u8	key_rx[32];
	__u8	iv_rx[16];
	__u8	hmac_rx[20];
	__u8	_res1[0x2c];
	__u8	seq_rx[8];
	__u8	key_tx[32];
	__u8	iv_tx[16];
	__u8	hmac_tx[20];
	__u8	_res2[0x2c];
	__u8	seq_tx[8];
	__u32	mode;
	__u32	flags;
} __packed;

/* 12-byte DEL/GIDLE/GW payload. */
struct sstp_idreq {
	__u32	id;
	__u32	v1;
	__u32	v2;
};

struct sstp_task;

struct sstp_ses {
	unsigned long		flags;		/* bit0 active, bit1 close-ack */
	struct sstp_task	*task;
	struct ppp_channel	chan;
	struct list_head	list;		/* task->sockets */
	struct list_head	read_node;	/* task->read_ready */
	struct list_head	write_node;	/* task->write_ready */
	struct rcu_head		rcu;

	__s32			fd;
	struct file		*file;
	struct socket		*sock;
	struct sock		*sk;
	void			(*saved_data_ready)(struct sock *sk);
	void			(*saved_write_space)(struct sock *sk);

	/* send queue of encrypted TLS records (official +0xb0) */
	struct sk_buff_head	txq;
	spinlock_t		tx_lock;	/* official +0xc4 */
	struct sk_buff		*tx_cur;	/* official +0x100 */
	u32			tx_off;		/* official +0xf8 */

	/* TLS record receive state (official +0xd0..+0x100) */
	u8			hdr[SSTP_TLS_HDR_LEN];	/* official +0xdc */
	u8			*rx_ptr;	/* official +0xd0 */
	u32			rx_left;	/* official +0xd8 */
	struct sk_buff		*rx_skb;	/* official +0xe8 */
	struct sk_buff		*partial;	/* official +0xf0 */

	u8			tls_major;	/* official +0x108 */
	u8			tls_minor;	/* official +0x109 */

	u32			mode;		/* official +0x368 */

	/* crypto context (official +0x10c/+0x22c key schedules, GCM tfms) */
	struct crypto_skcipher	*cbc_enc;
	struct crypto_skcipher	*cbc_dec;
	struct crypto_aead	*gcm_enc;	/* official +0x358 */
	struct crypto_aead	*gcm_dec;	/* official +0x360 */
	struct crypto_shash	*hmac_enc;
	struct crypto_shash	*hmac_dec;
	u8			iv_enc[16];	/* official +0x320 */
	u8			iv_dec[16];	/* official +0x200 */
	u8			seq_enc[8];	/* official +0x344 */
	u8			seq_dec[8];	/* official +0x224 */

	u32			last_rx_jif;	/* official +0x354 */
	u32			last_tx_jif;	/* official +0x350 */
};

struct sstp_task {
	unsigned long		flags;		/* bit0 work, bit1 sleeping */
	struct task_struct	*thread;
	struct list_head	sockets;
	struct list_head	closing;
	struct list_head	read_ready;
	struct list_head	write_ready;
	struct sk_buff_head	rxq;		/* messages to userspace */
	wait_queue_head_t	readable;
	struct mutex		read_mutex;	/* official t->mutex at +0x80 */
	struct mutex		process_lock;	/* our thread-pass/teardown fence */
	spinlock_t		lock;		/* list/rxq lock */
};

extern const struct ppp_channel_ops sstp_chan_ops;

/* sstp_main.c */
void sstp_task_wake(struct sstp_task *task);
int sstp_task_init(struct sstp_task *task);
void sstp_task_cleanup(struct sstp_task *task);
int sstp_task_run(struct sstp_task *task);

/* sstp_socket.c */
struct sstp_ses *sstp_socket_create(struct sstp_task *task, struct sstp_ioc *ioc);
void sstp_socket_destroy(struct sstp_ses *ses);
struct sstp_ses *sstp_find_socket(struct sstp_task *task, __u32 id);
int sstp_socket_read(struct sstp_ses *ses, int limit, int *budget);
int sstp_socket_write(struct sstp_ses *ses, int limit, int *budget);
void sstp_data_ready(struct sock *sk);
void sstp_write_space(struct sock *sk);
void sstp_queue_rx(struct sstp_task *task, struct sk_buff *skb);

/* sstp_tls.c */
struct sk_buff *sstp_build_ppp_frame(struct sk_buff *ppp, int headers);
int sstp_xmit_record(struct sstp_ses *ses, struct sk_buff *skb, int headers);
int sstp_recv_header(struct sstp_ses *ses);
int sstp_recv_record(struct sstp_ses *ses);
void sstp_seq_inc(u8 seq[8]);
int sstp_queue_record(struct sstp_ses *ses, struct sk_buff *rec);
int sstp_dispatch(struct sstp_ses *ses, struct sk_buff *skb);

#endif /* _SSTP_RECOVERED_H */
