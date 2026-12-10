// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * sstp_socket.c - session lifecycle and socket I/O for the recovered RouterOS
 * SSTP module (official misc/sstp.ko sha256 a43e9e2c...).
 *
 * Official references: sstp_socket_create@0x102bf4, sstp_socket_destroy@0x103000,
 * sstp_task_findsocket@0x10103c, sstp_data_ready@0x1017a8,
 * sstp_write_space@0x101728, sstp_socket_read@0x102318,
 * sstp_socket_write@0x102058, FUN_00101f80 (EOF notification).
 */

#include "sstp.h"

#include <linux/file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/rcupdate.h>

struct sstp_ses *sstp_find_socket(struct sstp_task *task, __u32 id)
{
	struct sstp_ses *ses;

	spin_lock_bh(&task->lock);
	list_for_each_entry(ses, &task->sockets, list) {
		if (ses->fd == (__s32)id) {
			spin_unlock_bh(&task->lock);
			return ses;
		}
	}
	spin_unlock_bh(&task->lock);
	return NULL;
}

void sstp_queue_rx(struct sstp_task *task, struct sk_buff *skb)
{
	spin_lock_bh(&task->lock);
	__skb_queue_tail(&task->rxq, skb);
	spin_unlock_bh(&task->lock);
	wake_up_interruptible(&task->readable);
}

/* Official FUN_00101f80: notify userspace about the session fd and stop. */
static void sstp_notify_closed(struct sstp_ses *ses)
{
	struct sstp_task *task = ses->task;
	struct sk_buff *skb;
	__s32 id = ses->fd;

	skb = __netdev_alloc_skb(NULL, 4, GFP_ATOMIC);
	if (skb) {
		memcpy(skb_put(skb, 4), &id, 4);
		sstp_queue_rx(task, skb);
	}
	spin_lock_bh(&task->lock);
	clear_bit(0, &ses->flags);
	spin_unlock_bh(&task->lock);
}

static void sstp_destroy_tfms(struct sstp_ses *ses)
{
	if (!IS_ERR_OR_NULL(ses->cbc_enc))
		crypto_free_skcipher(ses->cbc_enc);
	if (!IS_ERR_OR_NULL(ses->cbc_dec))
		crypto_free_skcipher(ses->cbc_dec);
	if (!IS_ERR_OR_NULL(ses->gcm_enc))
		crypto_free_aead(ses->gcm_enc);
	if (!IS_ERR_OR_NULL(ses->gcm_dec))
		crypto_free_aead(ses->gcm_dec);
	if (!IS_ERR_OR_NULL(ses->hmac_enc))
		crypto_free_shash(ses->hmac_enc);
	if (!IS_ERR_OR_NULL(ses->hmac_dec))
		crypto_free_shash(ses->hmac_dec);
}

static int sstp_init_crypto(struct sstp_ses *ses, struct sstp_ioc *ioc)
{
	int err;

	if (ioc->mode == SSTP_MODE_GCM) {
		ses->gcm_enc = crypto_alloc_aead("gcm(aes)", 0, 0);
		ses->gcm_dec = crypto_alloc_aead("gcm(aes)", 0, 0);
		if (IS_ERR(ses->gcm_enc) || IS_ERR(ses->gcm_dec)) {
			printk("sstp_socket_create: failed to allocate tfm\n");
			return -EINVAL;
		}
		err = crypto_aead_setkey(ses->gcm_enc, ioc->key_tx, 32);
		if (!err)
			err = crypto_aead_setkey(ses->gcm_dec, ioc->key_rx, 32);
		if (err) {
			printk("sstp_socket_create: crypto_aead_setkey failed\n");
			return err;
		}
		crypto_aead_setauthsize(ses->gcm_enc, SSTP_TAG_LEN);
		crypto_aead_setauthsize(ses->gcm_dec, SSTP_TAG_LEN);
		/* Official unconditionally reports in-kernel GCM. */
		ioc->flags |= 2;
	} else {
		ses->cbc_enc = crypto_alloc_skcipher("cbc(aes)", 0, 0);
		ses->cbc_dec = crypto_alloc_skcipher("cbc(aes)", 0, 0);
		if (IS_ERR(ses->cbc_enc) || IS_ERR(ses->cbc_dec)) {
			printk("sstp_socket_create: failed to allocate tfm\n");
			return -EINVAL;
		}
		err = crypto_skcipher_setkey(ses->cbc_enc, ioc->key_tx, 32);
		if (!err)
			err = crypto_skcipher_setkey(ses->cbc_dec,
						     ioc->key_rx, 32);
		if (err) {
			printk("sstp_socket_create: crypto_skcipher_setkey failed\n");
			return err;
		}
	}

	ses->hmac_enc = crypto_alloc_shash("hmac(sha1)", 0, 0);
	ses->hmac_dec = crypto_alloc_shash("hmac(sha1)", 0, 0);
	if (IS_ERR(ses->hmac_enc) || IS_ERR(ses->hmac_dec)) {
		printk("sstp_socket_create: failed to allocate hmac\n");
		return -EINVAL;
	}
	err = crypto_shash_setkey(ses->hmac_enc, ioc->hmac_tx,
				  SSTP_MAC_LEN);
	if (!err)
		err = crypto_shash_setkey(ses->hmac_dec, ioc->hmac_rx,
					  SSTP_MAC_LEN);
	return err;
}

/* Official sstp_socket_create@0x102bf4. */
struct sstp_ses *sstp_socket_create(struct sstp_task *task, struct sstp_ioc *ioc)
{
	struct sstp_ses *ses;
	struct socket *sock;
	int err;

	ses = kzalloc(sizeof(*ses), GFP_KERNEL);
	if (!ses)
		return NULL;

	ses->task = task;
	ses->fd = ioc->fd;
	INIT_LIST_HEAD(&ses->list);
	INIT_LIST_HEAD(&ses->read_node);
	INIT_LIST_HEAD(&ses->write_node);
	skb_queue_head_init(&ses->txq);
	spin_lock_init(&ses->tx_lock);

	memcpy(ses->iv_dec, ioc->iv_rx, 16);
	memcpy(ses->iv_enc, ioc->iv_tx, 16);
	memcpy(ses->seq_dec, ioc->seq_rx, 8);
	memcpy(ses->seq_enc, ioc->seq_tx, 8);
	ses->tls_major = ioc->tls_version >> 8;
	ses->tls_minor = ioc->tls_version & 0xff;
	ses->mode = ioc->mode;
	ses->rx_ptr = ses->hdr;
	ses->rx_left = 5;
	ses->last_rx_jif = (u32)jiffies;
	ses->last_tx_jif = (u32)jiffies;

	err = sstp_init_crypto(ses, ioc);
	if (err)
		goto err_free;

	ses->file = fget(ioc->fd);
	if (!ses->file) {
		printk("sstp socket_create: could not lookup fd %d\n", ioc->fd);
		goto err_free;
	}
	sock = sock_from_file(ses->file);
	if (!sock) {
		printk("sstp socket_create: fd %d not socket!\n", ioc->fd);
		goto err_fput;
	}
	ses->sock = sock;
	ses->sk = sock->sk;
	if (!ses->sk)
		goto err_fput;
	if (rcu_dereference_sk_user_data(ses->sk) != NULL) {
		printk("sstp socket_create: user_data set!\n");
		goto err_fput;
	}

	ses->chan.private = ses;
	ses->chan.ops = &sstp_chan_ops;
	ses->chan.hdrlen = 0;
	ses->chan.mtu = 0;
	err = ppp_register_channel(&ses->chan);
	if (err) {
		printk("sstp: failed to register ppp channel\n");
		goto err_fput;
	}
	ioc->channel = ppp_channel_index(&ses->chan);

	rcu_assign_sk_user_data(ses->sk, ses);
	ses->saved_data_ready = ses->sk->sk_data_ready;
	ses->saved_write_space = ses->sk->sk_write_space;
	WRITE_ONCE(ses->sk->sk_data_ready, sstp_data_ready);
	WRITE_ONCE(ses->sk->sk_write_space, sstp_write_space);

	spin_lock_bh(&task->lock);
	set_bit(0, &ses->flags);
	list_add_tail(&ses->list, &task->sockets);
	spin_unlock_bh(&task->lock);
	sstp_task_wake(task);
	sstp_data_ready(ses->sk);
	return ses;

err_fput:
	fput(ses->file);
	ses->file = NULL;
err_free:
	sstp_destroy_tfms(ses);
	kfree(ses);
	return NULL;
}

/*
 * Official sstp_socket_destroy@0x103000 performs a two-phase handshake with
 * the task thread (close list + flag wait).  We keep the same ordering but
 * use task->process_lock to fence against an in-flight processing pass.
 */
void sstp_socket_destroy(struct sstp_ses *ses)
{
	struct sstp_task *task = ses->task;
	struct sk_buff *skb;

	spin_lock_bh(&task->lock);
	if (!list_empty(&ses->list))
		list_del_init(&ses->list);
	if (!list_empty(&ses->read_node))
		list_del_init(&ses->read_node);
	if (!list_empty(&ses->write_node))
		list_del_init(&ses->write_node);
	clear_bit(0, &ses->flags);
	spin_unlock_bh(&task->lock);

	/* Wait out a processing pass that already picked this session. */
	mutex_lock(&task->process_lock);
	mutex_unlock(&task->process_lock);

	if (ses->sk) {
		WRITE_ONCE(ses->sk->sk_data_ready, ses->saved_data_ready);
		WRITE_ONCE(ses->sk->sk_write_space, ses->saved_write_space);
		rcu_assign_sk_user_data(ses->sk, NULL);
	}
	ppp_unregister_channel(&ses->chan);

	spin_lock_bh(&ses->tx_lock);
	while ((skb = __skb_dequeue(&ses->txq)) != NULL)
		kfree_skb(skb);
	spin_unlock_bh(&ses->tx_lock);
	kfree_skb(ses->tx_cur);
	kfree_skb(ses->rx_skb);
	kfree_skb(ses->partial);
	if (ses->file)
		fput(ses->file);
	sstp_destroy_tfms(ses);
	kfree(ses);
}

/* Official sstp_data_ready@0x1017a8. */
void sstp_data_ready(struct sock *sk)
{
	struct sstp_ses *ses = rcu_dereference_sk_user_data(sk);
	struct sstp_task *task;
	bool wake = false;

	if (!ses) {
		printk("sstp data_ready: no user_data???\n");
		return;
	}
	task = ses->task;
	spin_lock_bh(&task->lock);
	if (test_bit(0, &ses->flags) && list_empty(&ses->read_node)) {
		list_add_tail(&ses->read_node, &task->read_ready);
		wake = true;
	}
	spin_unlock_bh(&task->lock);
	if (wake)
		sstp_task_wake(task);
}

/* Official sstp_write_space@0x101728. */
void sstp_write_space(struct sock *sk)
{
	struct sstp_ses *ses = rcu_dereference_sk_user_data(sk);
	struct sstp_task *task;
	bool wake = false;

	if (!ses) {
		printk("sstp write_space: no user_data???\n");
		return;
	}
	task = ses->task;
	spin_lock_bh(&task->lock);
	if (test_bit(0, &ses->flags) && list_empty(&ses->write_node)) {
		list_add_tail(&ses->write_node, &task->write_ready);
		wake = true;
	}
	spin_unlock_bh(&task->lock);
	if (wake)
		sstp_task_wake(task);
}

/* Official sstp_socket_read@0x102318. */
int sstp_socket_read(struct sstp_ses *ses, int limit, int *budget)
{
	struct msghdr msg;
	struct kvec vec;
	int n, ret;

	for (;;) {
		if (ses->rx_left == 0) {
			if (!ses->rx_skb)
				ret = sstp_recv_header(ses);
			else
				ret = sstp_recv_record(ses);
			if (ret == 0) {
				sstp_notify_closed(ses);
				return 0;
			}
			limit--;
			(*budget)--;
			if (limit < 1)
				return ret;
		}
		memset(&msg, 0, sizeof(msg));
		msg.msg_flags = MSG_DONTWAIT;
		vec.iov_base = ses->rx_ptr;
		vec.iov_len = ses->rx_left;
		n = kernel_recvmsg(ses->sock, &msg, &vec, 1, ses->rx_left,
				   MSG_DONTWAIT);
		if (n < 0)
			return n;
		if (n == 0) {
			sstp_notify_closed(ses);
			return 0;
		}
		ses->rx_ptr += n;
		ses->rx_left -= n;
	}
}

/* Official sstp_socket_write@0x102058. */
int sstp_socket_write(struct sstp_ses *ses, int limit, int *budget)
{
	struct msghdr msg;
	struct kvec vec;
	int n;

	for (;;) {
		if (!ses->tx_cur) {
			spin_lock_bh(&ses->tx_lock);
			ses->tx_cur = __skb_dequeue(&ses->txq);
			spin_unlock_bh(&ses->tx_lock);
			if (!ses->tx_cur) {
				ppp_output_wakeup(&ses->chan);
				return 0;
			}
			ses->tx_off = 0;
			limit--;
			(*budget)--;
			if (limit < 1)
				return 1;
		}
		memset(&msg, 0, sizeof(msg));
		msg.msg_flags = MSG_DONTWAIT;
		vec.iov_base = ses->tx_cur->data + ses->tx_off;
		vec.iov_len = ses->tx_cur->len - ses->tx_off;
		n = kernel_sendmsg(ses->sock, &msg, &vec, 1, vec.iov_len);
		if (n < 1) {
			if (n != -EAGAIN)
				printk("sstp socket_write: err %d\n", n);
			return n;
		}
		ses->tx_off += n;
		if (ses->tx_off == ses->tx_cur->len) {
			kfree_skb(ses->tx_cur);
			ses->tx_cur = NULL;
		}
	}
}
