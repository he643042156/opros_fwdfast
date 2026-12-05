/* SPDX-License-Identifier: GPL-2.0
 *
 * ovpn.h - MikroTik RouterOS vendor ovpn.ko, recovered from REA pseudocode.
 *
 * Source of truth: official RouterOS 7.26beta7
 *   bndl/ppp/lib/modules/5.6.3/misc/ovpn.ko
 *   sha256 e5d94acc00eec860a66e099e9286069362a35178750976b7778ba70ab8ffa2d2
 *
 * Every structure below mirrors the offsets observed in the REA corpus
 * (/home/free/xg-040g-md/fwdfast_rea/work/pseudocode/
 *  bndl__ppp__lib__modules__5.6.3__misc__ovpn/).  The UAPI structures are
 * ABI and must not change; internal structures document the vendor offsets
 * in comments but are free to be laid out normally.
 *
 * User space contract (official bndl/ppp/nova/bin/ppp):
 *   fd = open("/dev/ovpn", O_RDWR)
 *   ioctl(fd, OVPN_IOC_ADD,          &struct ovpn_ioc_add)   (0x144 bytes)
 *   ioctl(fd, OVPN_IOC_DEL,          session_id)             (u32 by value)
 *   ioctl(fd, OVPN_IOC_CHANGEMSS,    &struct ovpn_ioc_mss)   (8 bytes)
 *   ioctl(fd, OVPN_IOC_CHANGEIVPROTO,&struct ovpn_ioc_ivproto)(12 bytes)
 *   ioctl(fd, OVPN_IOC_GIDLE,        &struct ovpn_ioc_gidle) (12 bytes)
 *   read(fd, buf, len)  -> [u32 session_id][u16 length_be][payload]
 */

#ifndef _OVPN_H
#define _OVPN_H

#include <linux/types.h>
#include <linux/stddef.h>
#include <linux/build_bug.h>
#include <linux/list.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/mutex.h>
#include <linux/timer.h>
#include <linux/workqueue.h>
#include <linux/ptr_ring.h>
#include <linux/atomic.h>
#include <crypto/aead.h>
#include <net/sock.h>

#define OVPN_NAME		"ovpn"
#define OVPN_MISC_MINOR		251	/* REA .data 0x104ab0: minor = 0xfb */
#define OVPN_MAX_SOCKETS	0x7fffffff

/* ioctl command numbers, REA ovpn_fioctl 0x1008ac */
#define OVPN_IOC_ADD		0x41447301	/* _IOW('s', 1, 0x144) */
#define OVPN_IOC_DEL		0x40047302	/* _IOW('s', 2, 4)  */
#define OVPN_IOC_CHANGEMSS	0x40087303	/* _IOW('s', 3, 8)  */
#define OVPN_IOC_CHANGEIVPROTO	0x400c7304	/* _IOW('s', 4, 12) */
#define OVPN_IOC_GIDLE		0x400c7305	/* _IOW('s', 5, 12) */

/* netdevice private ioctl, REA ovpn_dev_ioctl 0x10410c / ppp 0x6dc38 */
#define OVPN_DEV_IOC_STATS	0x89f0

/* ADD flags (REA ovpn_netdev_reg 0x104960, ovpn_socket_create 0x10371c) */
#define OVPN_ADD_F_TAP		BIT(0)	/* 0 = tun (ARPHRD_NONE), 1 = tap */
#define OVPN_ADD_F_ASYNC	BIT(1)	/* output: hardware/async crypto used */

/*
 * Cipher selector, REA FUN_00101a60 0x101a60 + FUN_00101fb8 0x101fb8.
 * One-hot values; the vendor tests individual bits, including a priority
 * chain for the authentication selector, so keep the same tests.
 *
 *   cipher  0x01 blowfish-cbc (16 byte key)
 *           0x02 aes-128-cbc   (16)
 *           0x04 aes-192-cbc   (24)
 *           0x08 aes-256-cbc   (32)
 *           0x10 aes-128-gcm   (16, tag 16, salt 8)
 *           0x20 aes-192-gcm   (24)
 *           0x40 aes-256-gcm   (32)
 *           0x80 none          (ecb(cipher_null))
 *   auth    0x01 sha1 (20)  0x02 md5 (16)   0x04 none (0)
 *           0x08 sha256 (32) 0x10 sha512 (64) 0x20 sha384 (48)
 *
 * Any cipher with bits 4..6 set selects gcm(aes); otherwise an
 * authenc(hmac(...),cbc(...)) transform is built.
 */
#define OVPN_CIPHER_BLOWFISH_CBC	0x01
#define OVPN_CIPHER_AES128_CBC		0x02
#define OVPN_CIPHER_AES192_CBC		0x04
#define OVPN_CIPHER_AES256_CBC		0x08
#define OVPN_CIPHER_AES128_GCM		0x10
#define OVPN_CIPHER_AES192_GCM		0x20
#define OVPN_CIPHER_AES256_GCM		0x40
#define OVPN_CIPHER_NONE		0x80
#define OVPN_CIPHER_GCM_MASK		0x70

#define OVPN_AUTH_SHA1			0x01
#define OVPN_AUTH_MD5			0x02
#define OVPN_AUTH_NONE			0x04
#define OVPN_AUTH_SHA256		0x08
#define OVPN_AUTH_SHA512		0x10
#define OVPN_AUTH_SHA384		0x20

/*
 * IV_PROTO flags (socket->iv_proto, REA 0x102c7c / 0x102770 / 0x102998).
 * ppp sends IV_PROTO=2 for P_DATA_V2 and every data path tests bit 1 of
 * the stored value, so the raw field value 0x2 means "P_DATA_V2".
 */
#define OVPN_IV_PROTO_DATA_V2		0x2
#define OVPN_PEER_ID_DEFAULT		0x00ffffff

/* Work/socket flags, REA ovpn_thread 0x100780, ovpn_socket_destroy 0x103c58 */
#define OVPN_TASK_F_WORK		BIT(0)
#define OVPN_TASK_F_SLEEP		BIT(1)
#define OVPN_SOCK_F_ACTIVE		BIT(0)	/* set at create, cleared at del */
#define OVPN_SOCK_F_DYING		BIT(1)	/* kthread ack for destroy */
#define OVPN_SOCK_F_NEWKEY		BIT(2)	/* pending crypto at +0x100 */

/* skb control block layout, REA dev_xmit 0x104570 / process_rx 0x1016ec */
struct ovpn_skb_cb {
	struct ovpn_socket	*sock;		/* skb+0x28 */
	u32			state;		/* skb+0x30: 1 busy, 2 ready, 3 err */
	u32			seq;		/* skb+0x34: packet id */
	u32			rx_key_id;	/* skb+0x38 */
	u8			opcode;		/* skb+0x3c: 6 = P_DATA_V1,
						 * 9 = P_DATA_V2 */
	u8			tx_key_id;	/* skb+0x3d */
	u8			pad[0x30 - 0x16];
};
#define OVPN_SKB_CB(skb)	((struct ovpn_skb_cb *)((skb)->cb))

#define OVPN_SKB_BUSY		1
#define OVPN_SKB_READY		2
#define OVPN_SKB_ERROR		3

/* UAPI: OVPN_IOC_ADD, 0x144 bytes (REA ppp 0x4c310 stack layout) */
struct ovpn_ioc_add {
	__u32	fd;		/* 0x00: connected UDP/TCP socket fd */
	__u32	flags;		/* 0x04: OVPN_ADD_F_* */
	__u32	auth;		/* 0x08: OVPN_AUTH_* */
	__u32	cipher;		/* 0x0c: OVPN_CIPHER_* */
	__u8	mac[6];		/* 0x10 */
	__u8	key_id;		/* 0x16: packet key id (0..7) */
	__u8	key_dir;	/* 0x17: 0/1 selects which 128-byte half
				 * of the key material is RX vs TX */
	__u32	gateway;	/* 0x18: output, IPv4 route gateway */
	__u32	ifindex;	/* 0x1c: output, route output ifindex */
	char	name[16];	/* 0x20: in: requested dev name,
				 * out: registered dev name */
	__u8	key[2][128];	/* 0x30, 0xb0: key expansion, 2 x 128 bytes.
				 * Per half: [0x00..0x3f] cipher key,
				 * [0x40..0x7f] auth key / GCM salt. */
	__u8	gateway6[16];	/* 0x130: output, IPv6 gateway */
	__u32	iv_proto;	/* 0x140: IV_PROTO value */
} __packed;

/* UAPI: OVPN_IOC_CHANGEMSS (8 bytes) */
struct ovpn_ioc_mss {
	__u32	id;		/* 0x00: session fd */
	__u32	mss;		/* 0x04 */
} __packed;

/* UAPI: OVPN_IOC_CHANGEIVPROTO (12 bytes) */
struct ovpn_ioc_ivproto {
	__u32	id;		/* 0x00 */
	__u32	iv_proto;	/* 0x04 */
	__u32	peer_id;	/* 0x08 */
} __packed;

/* UAPI: OVPN_IOC_GIDLE (12 bytes) */
struct ovpn_ioc_gidle {
	__u32	id;		/* 0x00 */
	__u32	idle_tx;	/* 0x04: (jiffies - last_tx) / 100 */
	__u32	idle_rx;	/* 0x08: (jiffies - last_rx) / 100 */
} __packed;

/* netdev private stats, REA ovpn_dev_ioctl 0x10410c, 0x2c bytes.
 * ppp FUN_0006dc38 reads it as four u32 at offsets 4, 0xc, 0x18, 0x20:
 * rx_bytes, rx_packets, tx_bytes, tx_packets (low 32 bits). */
struct ovpn_ioc_stats {
	__u32	pad0;		/* 0x00 */
	__u32	rx_bytes;	/* 0x04 */
	__u32	pad1;		/* 0x08 */
	__u32	rx_packets;	/* 0x0c */
	__u32	pad2[2];	/* 0x10 */
	__u32	tx_bytes;	/* 0x18 */
	__u32	pad3;		/* 0x1c */
	__u32	tx_packets;	/* 0x20 */
	__u32	pad4[2];	/* 0x24 */
} __packed;

/* ABI guards: these must match the official ppp daemon byte for byte. */
static_assert(sizeof(struct ovpn_ioc_add) == 0x144, "ovpn_ioc_add size");
static_assert(offsetof(struct ovpn_ioc_add, auth) == 0x08, "auth offset");
static_assert(offsetof(struct ovpn_ioc_add, cipher) == 0x0c, "cipher offset");
static_assert(offsetof(struct ovpn_ioc_add, mac) == 0x10, "mac offset");
static_assert(offsetof(struct ovpn_ioc_add, key_id) == 0x16, "key id offset");
static_assert(offsetof(struct ovpn_ioc_add, key_dir) == 0x17, "key dir offset");
static_assert(offsetof(struct ovpn_ioc_add, gateway) == 0x18, "gw offset");
static_assert(offsetof(struct ovpn_ioc_add, ifindex) == 0x1c, "ifindex offset");
static_assert(offsetof(struct ovpn_ioc_add, name) == 0x20, "name offset");
static_assert(offsetof(struct ovpn_ioc_add, key) == 0x30, "key offset");
static_assert(offsetof(struct ovpn_ioc_add, gateway6) == 0x130, "gw6 offset");
static_assert(offsetof(struct ovpn_ioc_add, iv_proto) == 0x140, "iv proto offset");
static_assert(sizeof(struct ovpn_ioc_mss) == 0x08, "ovpn_ioc_mss size");
static_assert(sizeof(struct ovpn_ioc_ivproto) == 0x0c, "ovpn_ioc_ivproto size");
static_assert(sizeof(struct ovpn_ioc_gidle) == 0x0c, "ovpn_ioc_gidle size");
static_assert(sizeof(struct ovpn_ioc_stats) == 0x2c, "ovpn_ioc_stats size");
static_assert(sizeof(struct ovpn_skb_cb) <= 0x30, "skb cb size");

/* ------------------------------------------------------------------ */
/* Internal structures                                                 */
/* ------------------------------------------------------------------ */

/*
 * One direction of a key context.  The vendor layout is 0x30 bytes and is
 * reproduced verbatim because many REA functions index the second entry at
 * ci+0x30 (entry0 = RX, entry1 = TX):
 *   +0x00 key id (u32)          +0x04 reqsize (crypto_aead->reqsize)
 *   +0x08 crypto_transform fn   +0x10 struct crypto_aead *
 *   +0x18 blocksize             +0x1c ivsize
 *   +0x20 authsize (tag/digest) +0x24 flags (BIT(1) = async driver)
 *   +0x28 cipher flags          +0x2c 8-byte GCM salt
 */
struct ovpn_crypto_dir {
	u32			key_id;
	u32			reqsize;	/* unused, padding for vendor offsets */
	int			(*transform)(void *src, void *dst, u32 len,
					     struct ovpn_crypto_dir *dir,
					     u8 *iv, int encrypt,
					     u32 assoclen, u32 authsize);
	struct crypto_aead	*tfm;
	u32			blocksize;
	u32			ivsize;
	u32			authsize;
	u32			flags;
	u32			cipher;
	u8			salt[8];
};

#define OVPN_CRYPTO_F_ASYNC	BIT(1)

/*
 * Key context: RX and TX transforms plus a per-CPU array of random IV
 * buffers used by the CBC TX path (REA FUN_00101fb8 0x101fb8).
 *   entry0 (RX) at +0x00, entry1 (TX) at +0x30, per-CPU ptr at +0x68.
 */
struct ovpn_crypto {
	struct ovpn_crypto_dir	rx;
	struct ovpn_crypto_dir	tx;
	void __percpu		*ivs;	/* void * per CPU */
};

/* Two-generation key wrapper, socket+0x108 points here (REA 0x100ce0). */
struct ovpn_cryptos {
	struct ovpn_crypto	*cur;
	struct ovpn_crypto	*prev;
};

#define OVPN_QUEUE_SIZE		1024	/* vendor kvmalloc(0x2000) / 8 */
#define OVPN_EGRESS_HIGH_WATER	100	/* REA ovpn_egress_queue_full */

struct ovpn_socket;

struct ovpn_work_item {
	struct ovpn_socket	*sock;
	struct work_struct	work;
};

/* Bounded crypt queue: ptr_ring + one work item per CPU (REA 0x1025c8). */
struct ovpn_crypt_queue {
	struct ptr_ring		ring;
	struct ovpn_work_item	__percpu *works;
};

/* Bounded skb FIFO, vendor fixed 1024-entry pointer ring. */
struct ovpn_skb_ring {
	spinlock_t		lock;
	struct sk_buff_head	q;
};

/*
 * Per-open task (misc file private_data).  Vendor offsets in comments.
 */
struct ovpn_task {
	unsigned long		flags;		/* 0x00: TASK_F_* */
	struct task_struct	*thread;	/* 0x08 */
	struct list_head	sockets;	/* 0x10: all sockets */
	struct list_head	dead;		/* 0x20: destroy handshake */
	struct list_head	readable;	/* 0x30: data ready sockets */
	struct list_head	writable;	/* 0x40: write space sockets */
	struct sk_buff_head	rxq;		/* 0x50: skbs for read(2) */
	wait_queue_head_t	readable_wq;	/* 0x68 */
	struct mutex		mutex;		/* 0x80 */
	spinlock_t		lock;		/* 0xa0: list lock */
};

/*
 * Per-session socket.  Vendor offsets in comments; our layout only needs
 * to preserve field meaning.  The two list nodes read_list/write_list are
 * used by ovpn_data_ready()/ovpn_write_space().
 */
struct ovpn_socket {
	struct net_device	*dev;		/* 0x000 */
	unsigned long		flags;		/* 0x008: SOCK_F_* */
	struct ovpn_task	*task;		/* 0x010 */
	struct list_head	list;		/* 0x018 */
	struct list_head	read_list;	/* 0x028 */
	struct list_head	write_list;	/* 0x038 */

	u32			fd;		/* 0x048 */
	u32			add_flags;	/* 0x04c */
	u32			iv_proto;	/* 0x050 */
	u32			peer_id;	/* 0x054 */
	struct socket		*sock;		/* 0x060 (struct file was
						 * +0x58; sockfd_lookup owns
						 * the reference in 6.18) */
	void			(*old_data_ready)(struct sock *);	/* 0x068 */
	void			(*old_write_space)(struct sock *);	/* 0x070 */
	spinlock_t		tx_lock;	/* 0x078 */

	/* TCP stream parser state (REA 0x102e80 read_switch) */
	u8			*tcp_ptr;	/* 0x088 */
	u32			tcp_need;	/* 0x090 */
	u8			tcp_hdr[3];	/* 0x094 */
	u32			tcp_state;	/* 0x080 */
	struct sk_buff		*rx_skb;	/* 0x0a0 */

	u32			mss;		/* 0x0a8 */

	/* pending send state (REA FUN_001023d4 0x1023d4) */
	u32			tx_remaining;	/* 0x0ac */
	u8			*tx_buf;	/* 0x0b8 */
	u32			tx_buf_len;	/* 0x0cc */
	struct sk_buff		*tx_skb;	/* 0x0e8 */

	u32			pid_cur;	/* 0x0f8 */
	struct ovpn_crypto	*new_crypto;	/* 0x100 */
	struct ovpn_cryptos	*cryptos;	/* 0x108 */
	struct ovpn_cryptos	*old_cryptos;	/* 0x110 */
	u32			header_len;	/* 0x118 */
	bool			lame;		/* 0x11c */
	u32			pid_old;	/* 0x120 */
	struct timer_list	lame_timer;	/* 0x128 */

	u32			tx_idle_jiffies;	/* 0x150 */
	u32			rx_idle_jiffies;	/* 0x154 */

	struct ovpn_crypt_queue	enc_queue;	/* 0x180 */
	struct ovpn_crypt_queue	dec_queue;	/* 0x2c0 */
	struct ovpn_skb_ring	tx_ring;	/* 0x400 */
	struct ovpn_skb_ring	rx_ring;	/* 0x500 */

	struct workqueue_struct	*wq;		/* 0x608 */
	atomic_t		egress_qlen;	/* 0x4c0 */
	atomic_t		inflight;	/* quiesce counter (6.18 port) */
	wait_queue_head_t	quiesce;
};

static inline struct ovpn_socket *netdev_priv_sock(struct net_device *dev)
{
	return *(struct ovpn_socket **)netdev_priv(dev);
}

/* ovpn_main.c */
extern struct file_operations ovpn_fops;

/* ovpn_file.c */
struct ovpn_socket;
long ovpn_fioctl(struct file *filp, unsigned int cmd, unsigned long arg);
ssize_t ovpn_read(struct file *filp, char __user *buf, size_t count,
		  loff_t *ppos);
__poll_t ovpn_poll(struct file *filp, struct poll_table_struct *wait);
int ovpn_fopen(struct inode *inode, struct file *filp);
int ovpn_frelease(struct inode *inode, struct file *filp);

/* ovpn_task.c */
int ovpn_task_init(struct ovpn_task *t);
void ovpn_task_cleanup(struct ovpn_task *t);
void ovpn_task_wake(struct ovpn_task *t);
void ovpn_task_process(struct ovpn_task *t);
int ovpn_thread(void *data);
struct ovpn_socket *ovpn_task_findsocket(struct ovpn_task *t, u32 fd);
void ovpn_rx(struct ovpn_task *t, struct sk_buff *skb);

/* ovpn_socket.c */
struct ovpn_socket *ovpn_socket_create(struct ovpn_task *t,
				       struct ovpn_ioc_add *add);
int ovpn_socket_add_key(struct ovpn_socket *s, struct ovpn_ioc_add *add);
void ovpn_socket_destroy(struct ovpn_socket *s);
int ovpn_socket_set_iv_proto(struct ovpn_socket *s,
			     struct ovpn_ioc_ivproto *req);
int ovpn_socket_set_mss(struct ovpn_socket *s, u32 mss);
int ovpn_socket_read(struct ovpn_socket *s, int budget, int *budgetp);
int ovpn_socket_write(struct ovpn_socket *s, int budget, int *budgetp);
int ovpn_socket_queue_tx(struct ovpn_socket *s, struct sk_buff *skb);
int ovpn_socket_queue_encrypt(struct ovpn_socket *s, struct sk_buff *skb);
bool ovpn_egress_queue_full(struct ovpn_socket *s);
int ovpn_netdev_reg(struct ovpn_socket *s, struct ovpn_ioc_add *add);
void ovpn_netdev_free(struct ovpn_socket *s);

/* ovpn_crypto.c */
struct ovpn_crypto *ovpn_crypto_alloc(const struct ovpn_ioc_add *add,
				      u8 key_dir);
void ovpn_crypto_free(struct ovpn_crypto *ci);
void ovpn_free_cryptos(struct ovpn_crypto *ci); /* alias, vendor name */
int ovpn_encrypt_one(struct ovpn_socket *s, struct sk_buff *skb);
int ovpn_decrypt_one(struct ovpn_socket *s, struct sk_buff *skb);
void ovpn_encrypt_worker(struct work_struct *work);
void ovpn_decrypt_worker(struct work_struct *work);
int ovpn_calc_header_len(struct ovpn_socket *s);
void ovpn_install_crypto(struct ovpn_socket *s);
void ovpn_free_old_cryptos(struct ovpn_socket *s);

/* ovpn_netdev.c */
void ovpn_dev_deliver(struct ovpn_socket *s, struct sk_buff *skb);
struct sk_buff *ovpn_add_len_and_fd(u32 id, u32 len, struct sk_buff *skb);

#endif /* _OVPN_H */
