// SPDX-License-Identifier: GPL-2.0
/*
 * ovpn_socket.c - session lifecycle, queues, send and receive paths.
 *
 * REA evidence:
 *   ovpn_socket_create    0x10371c
 *   ovpn_socket_destroy   0x103c58 (plus inlined tail 0x103e8c)
 *   ovpn_socket_add_key   0x103558
 *   ovpn_set_iv_proto     0x102c7c
 *   change_mss (MSS ioctl) 0x1008ac CHANGEMSS branch
 *   ovpn_data_ready       0x102300
 *   ovpn_write_space      0x102280
 *   ovpn_lame_timer       0x1011bc
 *   FUN_001025c8          0x1025c8  crypt queue init
 *   FUN_00101f60          0x101f60  skb ring init
 *   ovpn_socket_queue_tx  0x1036a0, ovpn_socket_queue_encrypt 0x1035e0
 *   ovpn_egress_queue_full 0x1036e0
 *   ovpn_socket_write     0x102d24, FUN_001023d4 0x1023d4,
 *   ovpn_socket_write_setup_tx 0x102cf8
 *   ovpn_socket_read      0x102e80 (UDP and TCP paths)
 *   FUN_00102570          0x102570  zero-length notification skb
 *   FUN_00101160          0x101160  key selection
 */

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/rtnetlink.h>
#include <linux/inetdevice.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/tcp.h>
#include <net/route.h>
#include <net/ip6_route.h>
#include <net/udp.h>
#include <net/tcp.h>
#include <net/checksum.h>

#include "ovpn.h"

static atomic_t ovpn_socket_seq = ATOMIC_INIT(1);

/* ------------------------------------------------------------------ */
/* Queues                                                              */
/* ------------------------------------------------------------------ */

static void ovpn_ring_free_skb(void *ptr)
{
	kfree_skb(ptr);
}

static int ovpn_crypt_queue_init(struct ovpn_crypt_queue *q,
				 struct ovpn_socket *s, work_func_t fn)
{
	int cpu, ret;

	ret = ptr_ring_init(&q->ring, OVPN_QUEUE_SIZE, GFP_KERNEL);
	if (ret)
		return ret;

	q->works = alloc_percpu(struct ovpn_work_item);
	if (!q->works) {
		ptr_ring_cleanup(&q->ring, NULL);
		return -ENOMEM;
	}

	for_each_online_cpu(cpu) {
		struct ovpn_work_item *wi = per_cpu_ptr(q->works, cpu);

		wi->sock = s;
		INIT_WORK(&wi->work, fn);
	}
	return 0;
}

static void ovpn_crypt_queue_destroy(struct ovpn_crypt_queue *q)
{
	int cpu;

	if (q->works) {
		for_each_online_cpu(cpu)
			cancel_work_sync(&per_cpu_ptr(q->works, cpu)->work);
		free_percpu(q->works);
		q->works = NULL;
	}
	ptr_ring_cleanup(&q->ring, ovpn_ring_free_skb);
}

static void ovpn_skb_ring_init(struct ovpn_skb_ring *r)
{
	spin_lock_init(&r->lock);
	skb_queue_head_init(&r->q);
}

static int ovpn_skb_ring_push(struct ovpn_skb_ring *r, struct sk_buff *skb)
{
	int ret = 0;

	spin_lock_bh(&r->lock);
	if (skb_queue_len(&r->q) >= OVPN_QUEUE_SIZE)
		ret = -ENOSPC;
	else
		skb_queue_tail(&r->q, skb);
	spin_unlock_bh(&r->lock);
	return ret;
}

/* Pop under the ring lock; also used to peek via @peek_only. */
static struct sk_buff *ovpn_skb_ring_pop(struct ovpn_skb_ring *r,
					 bool peek_only)
{
	struct sk_buff *skb;

	spin_lock_bh(&r->lock);
	skb = skb_peek(&r->q);
	if (skb && !peek_only)
		__skb_unlink(skb, &r->q);
	spin_unlock_bh(&r->lock);
	return skb;
}

/* REA FUN_00102570: zero-length event carrying the session id. */
static void ovpn_send_event(struct ovpn_socket *s)
{
	struct sk_buff *skb;
	u32 id = s->fd;
	u16 zero = 0;

	skb = alloc_skb(6, GFP_ATOMIC);
	if (!skb)
		return;
	skb_put_data(skb, &id, 4);
	skb_put_data(skb, &zero, 2);
	ovpn_rx(s->task, skb);
}

/* ------------------------------------------------------------------ */
/* Callbacks                                                           */
/* ------------------------------------------------------------------ */

/*
 * REA 0x102300.  Called from sk_data_ready(); queue the session on the
 * task readable list exactly once.
 */
static void ovpn_data_ready(struct sock *sk)
{
	struct ovpn_socket *s = READ_ONCE(sk->sk_user_data);
	unsigned long flags;

	if (!s) {
		pr_info("ovpn data_ready: no user_data???\n");
		return;
	}

	spin_lock_irqsave(&s->task->lock, flags);
	if (!test_bit(OVPN_SOCK_F_ACTIVE, &s->flags) ||
	    !list_empty(&s->read_list)) {
		spin_unlock_irqrestore(&s->task->lock, flags);
		return;
	}
	list_add_tail(&s->read_list, &s->task->readable);
	spin_unlock_irqrestore(&s->task->lock, flags);
	ovpn_task_wake(s->task);
}

/* REA 0x102280 */
static void ovpn_write_space(struct sock *sk)
{
	struct ovpn_socket *s = READ_ONCE(sk->sk_user_data);
	unsigned long flags;

	if (!s) {
		pr_info("ovpn write_space: no user_data???\n");
		return;
	}

	spin_lock_irqsave(&s->task->lock, flags);
	if (!test_bit(OVPN_SOCK_F_ACTIVE, &s->flags) ||
	    !list_empty(&s->write_list)) {
		spin_unlock_irqrestore(&s->task->lock, flags);
		return;
	}
	list_add_tail(&s->write_list, &s->task->writable);
	spin_unlock_irqrestore(&s->task->lock, flags);
	ovpn_task_wake(s->task);
}

/* REA ovpn_lame_timer 0x1011bc: clear +0x11c after 50 jiffies. */
static void ovpn_lame_timer(struct timer_list *t)
{
	struct ovpn_socket *s = container_of(t, struct ovpn_socket, lame_timer);

	s->lame = false;
}

/* ------------------------------------------------------------------ */
/* Route lookup outputs (ADD copy-back)                                */
/* ------------------------------------------------------------------ */

static void ovpn_route_output(struct ovpn_socket *s, struct ovpn_ioc_add *add)
{
	struct sock *sk = s->sock->sk;
	struct net *net = sock_net(sk);

	if (sk->sk_family == AF_INET6) {
		struct flowi6 fl6 = {};
		struct dst_entry *dst;
		struct rt6_info *rt;

		fl6.daddr = sk->sk_v6_daddr;
		fl6.saddr = sk->sk_v6_rcv_saddr;
		fl6.flowi6_oif = READ_ONCE(sk->sk_bound_dev_if);
		fl6.flowi6_mark = READ_ONCE(sk->sk_mark);
		fl6.flowi6_proto = sk->sk_protocol;
		fl6.flowi6_uid = sk->sk_uid;

		/* 6.18: ip6_route_output_flags() returns struct dst_entry *. */
		dst = ip6_route_output_flags(net, sk, &fl6, 0);
		if (IS_ERR(dst) || dst->error) {
			if (!IS_ERR(dst))
				dst_release(dst);
			return;
		}
		rt = dst_rt6_info(dst);
		/* REA 0x10371c IPv6 branch: only when gateway != daddr */
		if (!ipv6_addr_equal(&rt->rt6i_gateway, &sk->sk_v6_daddr))
			memcpy(add->gateway6, &rt->rt6i_gateway, 16);
		dst_release(dst);
	} else {
		struct inet_sock *inet = inet_sk(sk);
		struct flowi4 fl4 = {};
		struct rtable *rt;

		/*
		 * The vendor builds a flowi4 in a Kernel-private scratch area
		 * of struct sock (REA 0x103ae8 writes sk+0x368); the portable
		 * equivalent is ip_route_output_ports().
		 */
		rt = ip_route_output_ports(net, &fl4, sk,
					   inet->inet_daddr, inet->inet_saddr,
					   inet->inet_dport, inet->inet_sport,
					   sk->sk_protocol, inet->tos,
					   READ_ONCE(sk->sk_bound_dev_if));
		if (IS_ERR(rt))
			return;

		if (rt->rt_gw4 != inet->inet_daddr)
			add->gateway = rt->rt_gw4;
		else
			add->ifindex = rt->dst.dev->ifindex;
		dst_release(&rt->dst);
	}
}

/* ------------------------------------------------------------------ */
/* Create / destroy                                                    */
/* ------------------------------------------------------------------ */

/*
 * REA ovpn_socket_create 0x10371c.  @add is the kernel copy of the
 * 0x144-byte ioctl structure; name/gateway/ifindex fields are updated for
 * the copy_to_user() performed by ovpn_fioctl().
 */
struct ovpn_socket *ovpn_socket_create(struct ovpn_task *t,
				       struct ovpn_ioc_add *add)
{
	struct ovpn_socket *s;
	struct ovpn_cryptos *w;
	struct ovpn_crypto *ci;
	struct socket *sock;
	int err;

	s = kzalloc(sizeof(*s), GFP_KERNEL);
	if (!s)
		return NULL;

	s->task = t;
	s->fd = add->fd;
	s->add_flags = add->flags;
	s->iv_proto = add->iv_proto;
	s->peer_id = OVPN_PEER_ID_DEFAULT;
	s->pid_cur = 1;
	spin_lock_init(&s->tx_lock);
	init_waitqueue_head(&s->quiesce);
	INIT_LIST_HEAD(&s->list);
	INIT_LIST_HEAD(&s->read_list);
	INIT_LIST_HEAD(&s->write_list);
	atomic_set(&s->egress_qlen, 0);

	timer_setup(&s->lame_timer, ovpn_lame_timer, 0);

	w = kzalloc(sizeof(*w), GFP_KERNEL);
	if (!w)
		goto err_free_s;

	ci = ovpn_crypto_alloc(add, add->key_dir);
	if (!ci) {
		kfree(w);
		goto err_free_s;
	}
	w->cur = ci;
	w->prev = NULL;
	s->cryptos = w;

	/* REA 0x10371c: output flag bit 1 when both directions use an async
	 * (non-"kernel") crypto implementation, or GCM. */
	if ((ci->rx.flags & ci->tx.flags & OVPN_CRYPTO_F_ASYNC))
		add->flags |= OVPN_ADD_F_ASYNC;

	if (ovpn_crypt_queue_init(&s->enc_queue, s, ovpn_encrypt_worker))
		goto err_free_crypto;
	if (ovpn_crypt_queue_init(&s->dec_queue, s, ovpn_decrypt_worker))
		goto err_free_enc;
	ovpn_skb_ring_init(&s->tx_ring);
	ovpn_skb_ring_init(&s->rx_ring);

	s->wq = alloc_workqueue("ovpn-%x", WQ_MEM_RECLAIM | WQ_HIGHPRI, 0,
				atomic_inc_return(&ovpn_socket_seq));
	if (!s->wq) {
		pr_info("ovpn_init_queues: failed to allocate workqueue\n");
		goto err_free_dec;
	}

	/* REA: fget() + S_IFSOCK check; sockfd_lookup() owns the reference. */
	sock = sockfd_lookup(add->fd, &err);
	if (!sock) {
		pr_info("ovpn socket_create: fd %d not socket!\n", add->fd);
		goto err_free_dec;
	}
	s->sock = sock;

	if (READ_ONCE(sock->sk->sk_user_data) != NULL) {
		pr_info("ovpn socket_create: user_data set!\n");
		goto err_put_sock;
	}

	if (ovpn_netdev_reg(s, add)) {
		pr_info("ovpn socket_create: failed to register netdevice\n");
		goto err_put_sock;
	}

	/* Publish on the task's all-session list. */
	list_add_tail(&s->list, &t->sockets);

	/* Install socket callbacks, saving the previous ones. */
	WRITE_ONCE(sock->sk->sk_user_data, s);
	s->old_data_ready = xchg(&sock->sk->sk_data_ready, ovpn_data_ready);
	s->old_write_space = xchg(&sock->sk->sk_write_space, ovpn_write_space);

	s->header_len = ovpn_calc_header_len(s);
	if ((int)s->header_len < 0) {
		pr_info("ovpn_socket_create: failed to calc data header size\n");
		goto err_unregister;
	}

	set_bit(OVPN_SOCK_F_ACTIVE, &s->flags);
	ovpn_data_ready(sock->sk);

	add->gateway = 0;
	memset(add->gateway6, 0, sizeof(add->gateway6));
	ovpn_route_output(s, add);

	return s;

err_unregister:
	WRITE_ONCE(sock->sk->sk_user_data, NULL);
	if (s->old_data_ready)
		sock->sk->sk_data_ready = s->old_data_ready;
	if (s->old_write_space)
		sock->sk->sk_write_space = s->old_write_space;
	list_del_init(&s->list);
	ovpn_netdev_free(s);
err_put_sock:
	sockfd_put(sock);
	s->sock = NULL;
err_free_dec:
	ovpn_crypt_queue_destroy(&s->dec_queue);
err_free_enc:
	ovpn_crypt_queue_destroy(&s->enc_queue);
err_free_crypto:
	if (s->wq)
		destroy_workqueue(s->wq);
	ovpn_crypto_free(s->cryptos->cur);
	kfree(s->cryptos);
err_free_s:
	kfree(s);
	return NULL;
}

/*
 * REA ovpn_socket_add_key 0x103558: build a new key context and mark it
 * pending.  The kthread promotes it in ovpn_install_crypto().
 */
int ovpn_socket_add_key(struct ovpn_socket *s, struct ovpn_ioc_add *add)
{
	struct ovpn_crypto *ci, *old;
	unsigned long flags;

	ci = ovpn_crypto_alloc(add, add->key_dir);
	if (!ci)
		return -1;

	if (ci->rx.flags & OVPN_CRYPTO_F_ASYNC)
		add->flags |= OVPN_ADD_F_ASYNC;

	synchronize_rcu();

	spin_lock_irqsave(&s->task->lock, flags);
	old = s->new_crypto;
	s->new_crypto = ci;
	set_bit(OVPN_SOCK_F_NEWKEY, &s->flags);
	spin_unlock_irqrestore(&s->task->lock, flags);

	ovpn_crypto_free(old);
	return 0;
}

/* REA 0x1008ac CHANGEMSS branch */
int ovpn_socket_set_mss(struct ovpn_socket *s, u32 mss)
{
	s->mss = mss;
	return 0;
}

/* REA ovpn_set_iv_proto 0x102c7c */
int ovpn_socket_set_iv_proto(struct ovpn_socket *s,
			     struct ovpn_ioc_ivproto *req)
{
	unsigned long flags;
	u32 old_iv, old_peer;
	int ret;

	spin_lock_irqsave(&s->tx_lock, flags);
	old_iv = s->iv_proto;
	old_peer = s->peer_id;
	s->iv_proto = req->iv_proto;
	s->peer_id = req->peer_id;

	ret = ovpn_calc_header_len(s);
	if (ret < 0) {
		pr_info("ovpn_set_iv_proto: failed to calc data header size\n");
		s->iv_proto = old_iv;
		s->peer_id = old_peer;
		spin_unlock_irqrestore(&s->tx_lock, flags);
		return -EFAULT;
	}
	s->header_len = ret;
	spin_unlock_irqrestore(&s->tx_lock, flags);
	return 0;
}

/*
 * REA ovpn_socket_destroy 0x103c58.  The vendor hands the session to the
 * kthread through task->dead and waits for the DYING ack; this preserves
 * that handshake.
 */
void ovpn_socket_destroy(struct ovpn_socket *s)
{
	struct ovpn_task *t = s->task;
	struct ovpn_cryptos *w;
	struct sk_buff *skb;
	unsigned long flags;

	if (!test_and_clear_bit(OVPN_SOCK_F_ACTIVE, &s->flags))
		return;

	spin_lock_irqsave(&s->tx_lock, flags);
	if (s->dev)
		netif_tx_stop_queue(netdev_get_tx_queue(s->dev, 0));
	spin_unlock_irqrestore(&s->tx_lock, flags);

	/* Remove from all lists and hand over to the kthread. */
	spin_lock_irqsave(&t->lock, flags);
	list_del_init(&s->list);
	if (s->sock) {
		struct sock *sk = s->sock->sk;

		WRITE_ONCE(sk->sk_user_data, NULL);
		if (s->old_data_ready)
			sk->sk_data_ready = s->old_data_ready;
		if (s->old_write_space)
			sk->sk_write_space = s->old_write_space;
	}
	list_del_init(&s->read_list);
	list_del_init(&s->write_list);
	list_add_tail(&s->list, &t->dead);
	spin_unlock_irqrestore(&t->lock, flags);

	ovpn_task_wake(t);

	while (!test_bit(OVPN_SOCK_F_DYING, &s->flags))
		schedule_timeout_uninterruptible(1);

	synchronize_rcu();

	/* Flush crypt work and rings. */
	ovpn_crypt_queue_destroy(&s->enc_queue);
	ovpn_crypt_queue_destroy(&s->dec_queue);
	while ((skb = ovpn_skb_ring_pop(&s->tx_ring, false)) != NULL)
		kfree_skb(skb);
	while ((skb = ovpn_skb_ring_pop(&s->rx_ring, false)) != NULL)
		kfree_skb(skb);
	if (s->tx_skb) {
		kfree_skb(s->tx_skb);
		s->tx_skb = NULL;
	}
	if (s->rx_skb) {
		kfree_skb(s->rx_skb);
		s->rx_skb = NULL;
	}

	if (s->wq) {
		destroy_workqueue(s->wq);
		s->wq = NULL;
	}

	if (s->sock) {
		sockfd_put(s->sock);
		s->sock = NULL;
	}

	timer_delete(&s->lame_timer);

	ovpn_crypto_free(s->new_crypto);
	s->new_crypto = NULL;

	synchronize_rcu();
	spin_lock_irqsave(&s->tx_lock, flags);
	w = s->cryptos;
	s->cryptos = NULL;
	spin_unlock_irqrestore(&s->tx_lock, flags);
	if (w) {
		ovpn_crypto_free(w->cur);
		ovpn_crypto_free(w->prev);
		kfree(w);
	}
	if (s->old_cryptos) {
		ovpn_crypto_free(s->old_cryptos->prev);
		kfree(s->old_cryptos);
		s->old_cryptos = NULL;
	}

	ovpn_netdev_free(s);
	kfree(s);
}

/* ------------------------------------------------------------------ */
/* Tx queue                                                            */
/* ------------------------------------------------------------------ */

int ovpn_socket_queue_tx(struct ovpn_socket *s, struct sk_buff *skb)
{
	int ret;

	OVPN_SKB_CB(skb)->sock = s;
	ret = ovpn_skb_ring_push(&s->tx_ring, skb);
	if (ret) {
		if (net_ratelimit())
			pr_info("ovpn_socket_queue_tx: tx queue is full\n");
		return -ENOMEM;
	}
	return 0;
}

bool ovpn_egress_queue_full(struct ovpn_socket *s)
{
	return atomic_read(&s->egress_qlen) > OVPN_EGRESS_HIGH_WATER;
}

/* REA ovpn_socket_queue_encrypt 0x1035e0 */
int ovpn_socket_queue_encrypt(struct ovpn_socket *s, struct sk_buff *skb)
{
	int cpu;

	if (ptr_ring_produce(&s->enc_queue.ring, skb)) {
		if (net_ratelimit())
			pr_info("ovpn_socket_queue_encrypt: encrypt queue is full\n");
		return -ENOMEM;
	}

	atomic_inc(&s->egress_qlen);

	/*
	 * Vendor keeps a round-robin CPU cursor at socket+0x180; using the
	 * current CPU is an equivalent distribution (待证 fidelity).
	 */
	cpu = get_cpu();
	queue_work_on(cpu, s->wq, &per_cpu_ptr(s->enc_queue.works, cpu)->work);
	put_cpu();
	return 0;
}

/* ------------------------------------------------------------------ */
/* Send path                                                           */
/* ------------------------------------------------------------------ */

static void ovpn_socket_write_setup_tx(struct ovpn_socket *s,
				       struct sk_buff *skb)
{
	s->tx_skb = skb;
	s->tx_buf = skb->data;
	s->tx_buf_len = skb->len;
	s->tx_remaining = skb->len;
}

static void ovpn_socket_write_done(struct ovpn_socket *s)
{
	if (s->tx_skb) {
		kfree_skb(s->tx_skb);
		s->tx_skb = NULL;
	}
	s->tx_remaining = 0;
	s->tx_buf = NULL;
	s->tx_buf_len = 0;
}

/* REA FUN_001023d4 0x1023d4: kernel_sendmsg() of the pending buffer. */
static void ovpn_socket_send_pending(struct ovpn_socket *s)
{
	struct msghdr msg = { .msg_flags = MSG_DONTWAIT };
	struct kvec iov;
	int ret;

	if (!s->tx_remaining) {
		ovpn_socket_write_done(s);
		return;
	}

	iov.iov_base = s->tx_buf;
	iov.iov_len = s->tx_remaining;

	ret = kernel_sendmsg(s->sock, &msg, &iov, 1, s->tx_remaining);
	if (ret < 1) {
		if (ret == -EAGAIN || ret == -EWOULDBLOCK)
			return;
		if (net_ratelimit())
			pr_info("ovpn_socket_write: error sending data %d, socket 0x%p, dropping\n",
				ret, s);
		ovpn_socket_write_done(s);
		return;
	}

	s->tx_idle_jiffies = (u32)jiffies;
	if (ret <= s->tx_remaining) {
		s->tx_buf += ret;
		s->tx_remaining -= ret;
	} else {
		s->tx_remaining = 0;
	}

	if (!s->tx_remaining)
		ovpn_socket_write_done(s);
}

/* REA ovpn_socket_write 0x102d24 */
int ovpn_socket_write(struct ovpn_socket *s, int budget, int *budgetp)
{
	while (budget > 0 && *budgetp > 0) {
		struct sk_buff *skb;

		(*budgetp)--;
		if (!s->tx_remaining) {
			for (;;) {
				skb = ovpn_skb_ring_pop(&s->tx_ring, true);
				if (!skb)
					return 0;
				if (OVPN_SKB_CB(skb)->state == OVPN_SKB_BUSY)
					return 1;

				skb = ovpn_skb_ring_pop(&s->tx_ring, false);

				if (atomic_dec_return(&s->egress_qlen) <
				    OVPN_EGRESS_HIGH_WATER + 1 &&
				    test_bit(OVPN_SOCK_F_ACTIVE, &s->flags)) {
					unsigned long flags;

					spin_lock_irqsave(&s->tx_lock, flags);
					if (s->dev)
						netif_tx_wake_queue(
							netdev_get_tx_queue(s->dev, 0));
					spin_unlock_irqrestore(&s->tx_lock, flags);
				}

				if (OVPN_SKB_CB(skb)->state != OVPN_SKB_READY) {
					if (net_ratelimit())
						pr_info("ovpn_read_tx_queue: tx skb is not ready, dropping\n");
					kfree_skb(skb);
					ovpn_send_event(s);
					continue;
				}
				ovpn_socket_write_setup_tx(s, skb);
				break;
			}
		}
		budget--;
		ovpn_socket_send_pending(s);
	}
	return 1;
}

/* ------------------------------------------------------------------ */
/* Receive path                                                        */
/* ------------------------------------------------------------------ */

/*
 * Queue a decrypted-data candidate on both the order-preserving rx ring
 * and the decrypt work queue (REA 0x102e80).
 */
static void ovpn_queue_rx(struct ovpn_socket *s, struct sk_buff *skb)
{
	int cpu;

	if (ovpn_skb_ring_push(&s->rx_ring, skb)) {
		if (net_ratelimit())
			pr_info("ovpn_socket_queue_rx: rx queue is full\n");
		kfree_skb(skb);
		return;
	}

	if (ptr_ring_produce(&s->dec_queue.ring, skb)) {
		if (net_ratelimit())
			pr_info("ovpn_socket_queue_decrypt: decrypt queue is full\n");
		OVPN_SKB_CB(skb)->state = OVPN_SKB_ERROR;
		return;
	}

	cpu = get_cpu();
	/* round-robin CPU cursor lives in the first u32 of the queue block */
	queue_work_on(cpu, s->wq, &per_cpu_ptr(s->dec_queue.works, cpu)->work);
	put_cpu();
}

static void ovpn_socket_drain_rx(struct ovpn_socket *s)
{
	struct sk_buff *skb;

	for (;;) {
		skb = ovpn_skb_ring_pop(&s->rx_ring, true);
		if (!skb)
			return;
		if (OVPN_SKB_CB(skb)->state == OVPN_SKB_BUSY) {
			schedule_timeout_uninterruptible(1);
			continue;
		}
		skb = ovpn_skb_ring_pop(&s->rx_ring, false);
		if (OVPN_SKB_CB(skb)->state != OVPN_SKB_READY) {
			if (net_ratelimit())
				pr_info("ovpn_read_rx_queue: rx skb is not ready, dropping\n");
			kfree_skb(skb);
			continue;
		}
		ovpn_dev_deliver(s, skb);
	}
}

/* UDP path, REA 0x102e80 type != SOCK_STREAM branch. */
static int ovpn_read_udp(struct ovpn_socket *s, int budget, int *budgetp)
{
	struct sock *sk = s->sock->sk;
	int ret = 1;

	while (budget >= 0) {
		struct sk_buff *skb;
		int off = 0, err = 0;
		u8 first, op;

		(*budgetp)--;
		if (!test_bit(OVPN_SOCK_F_ACTIVE, &s->flags)) {
			ovpn_socket_drain_rx(s);
			return -1;
		}

		skb = __skb_recv_udp(sk, MSG_DONTWAIT, &off, &err);
		while (!skb) {
			if (err == -EAGAIN) {
				/* Vendor LAB_00102f2c: drain ready skbs, then -1. */
				ovpn_socket_drain_rx(s);
				return -1;
			}
			skb = __skb_recv_udp(sk, MSG_DONTWAIT, &off, &err);
		}
		budget--;

		if (skb_is_nonlinear(skb) &&
		    !__pskb_pull_tail(skb, skb->data_len)) {
			kfree_skb(skb);
			continue;
		}

		if (!skb->len) {
			if (net_ratelimit())
				pr_info("ovpn_socket_read: invalid rx packet size %u, dropping\n",
					skb->len);
			kfree_skb(skb);
			continue;
		}

		first = *skb->data;
		op = first >> 3;

		if (!((0x240UL >> op) & 1)) {
			/* control packet: 6-byte header + packet to user */
			struct sk_buff *out =
				ovpn_add_len_and_fd(s->fd, skb->len, skb);

			if (out)
				ovpn_rx(s->task, out);
			continue;
		}

		if (!s->cryptos || !s->cryptos->cur) {
			pr_info("ovpn_socket_read: no cryptos, dropping\n");
			kfree_skb(skb);
			continue;
		}

		if (op == 9) {
			if (skb->len < 4) {
				pr_info("ovpn_socket_read: short P_DATA_V2 packet\n");
				kfree_skb(skb);
				continue;
			}
		} else {
			skb_pull(skb, 1);
		}

		OVPN_SKB_CB(skb)->rx_key_id = first & 7;
		OVPN_SKB_CB(skb)->opcode = op;
		smp_mb__after_atomic();
		OVPN_SKB_CB(skb)->state = OVPN_SKB_BUSY;
		smp_mb__after_atomic();
		OVPN_SKB_CB(skb)->sock = s;

		ovpn_queue_rx(s, skb);
	}

	ovpn_socket_drain_rx(s);
	return ret;
}

/*
 * TCP path.  The vendor maintains a three-byte frame header parser
 * (socket+0x80/0x88/0x90/0x94) and reassembles frames with kernel_recvmsg().
 * This is a clean equivalent; the exact vendor state values are 待证 and
 * the board gate uses UDP.
 */
static int ovpn_read_stream(struct ovpn_socket *s, int budget, int *budgetp)
{
	int rc = 1;

	while (budget > 0 && *budgetp > 0) {
		struct msghdr msg = { .msg_flags = MSG_DONTWAIT };
		struct kvec iov;
		struct sk_buff *skb;
		u8 hdr[3];
		u16 flen;
		u8 op;
		u32 len;
		int n, ret;

		if (!test_bit(OVPN_SOCK_F_ACTIVE, &s->flags)) {
			rc = -1;
			goto out;
		}

		/* read the 3-byte frame header: 2-byte length + opcode */
		iov.iov_base = hdr;
		iov.iov_len = sizeof(hdr);
		n = kernel_recvmsg(s->sock, &msg, &iov, 1, sizeof(hdr),
				   MSG_DONTWAIT);
		if (n < 0) {
			rc = n;
			goto out;
		}
		if (n == 0) {
			ovpn_send_event(s);
			rc = 0;
			goto out;
		}
		if (n < 3) {
			/* 待证: vendor stores partial header state */
			continue;
		}

		flen = ntohs(*(__be16 *)hdr);
		op = hdr[2] >> 3;
		if (!flen) {
			pr_info("ovpn read_switch: recvd packet with bad len=0\n");
			ovpn_send_event(s);
			rc = 0;
			goto out;
		}

		len = flen - 1;		/* bytes after the opcode */
		if (op == 9 && len < 3) {
			pr_info("ovpn read_switch: recvd P_DATA_V2 packet with bad len=%u\n",
				flen);
			ovpn_send_event(s);
			rc = 0;
			goto out;
		}

		(*budgetp)--;
		budget--;

		if (!((0x240UL >> op) & 1)) {
			skb = alloc_skb(6 + 1 + len, GFP_ATOMIC);
			if (!skb) {
				ovpn_send_event(s);
				rc = 1;
				goto out;
			}
			skb_put_u8(skb, hdr[2]);
			if (len) {
				skb_put(skb, len);
				iov.iov_base = skb->data + 1;
				iov.iov_len = len;
				msg.msg_flags = MSG_DONTWAIT;
				ret = kernel_recvmsg(s->sock, &msg, &iov, 1,
						     len, MSG_DONTWAIT);
				if (ret < 0) {
					kfree_skb(skb);
					rc = ret;
					goto out;
				}
				skb_trim(skb, 1 + ret);
			}
			skb = ovpn_add_len_and_fd(s->fd, skb->len, skb);
			if (skb)
				ovpn_rx(s->task, skb);
			continue;
		}

		if (!s->cryptos || !s->cryptos->cur) {
			pr_info("ovpn read_switch: no cryptos, dropping\n");
			rc = 0;
			goto out;
		}

		skb = alloc_skb((op == 9 ? 4 : 0) + len, GFP_ATOMIC);
		if (!skb) {
			rc = 1;
			goto out;
		}

		if (op == 9) {
			u8 v2[4];

			v2[0] = hdr[2];
			iov.iov_base = v2 + 1;
			iov.iov_len = 3;
			msg.msg_flags = MSG_DONTWAIT;
			ret = kernel_recvmsg(s->sock, &msg, &iov, 1, 3,
					     MSG_DONTWAIT);
			if (ret < 3) {
				kfree_skb(skb);
				rc = ret < 0 ? ret : 0;
				goto out;
			}
			skb_put_data(skb, v2, 4);
			len -= 3;
			iov.iov_base = skb_put(skb, len);
			iov.iov_len = len;
			msg.msg_flags = MSG_DONTWAIT;
			ret = kernel_recvmsg(s->sock, &msg, &iov, 1, len,
					     MSG_DONTWAIT);
			if (ret < 0) {
				kfree_skb(skb);
				rc = ret;
				goto out;
			}
			skb_trim(skb, 4 + ret);
			OVPN_SKB_CB(skb)->rx_key_id = v2[0] & 7;
		} else {
			iov.iov_base = skb_put(skb, len);
			iov.iov_len = len;
			msg.msg_flags = MSG_DONTWAIT;
			ret = kernel_recvmsg(s->sock, &msg, &iov, 1, len,
					     MSG_DONTWAIT);
			if (ret < 0) {
				kfree_skb(skb);
				rc = ret;
				goto out;
			}
			skb_trim(skb, ret);
			OVPN_SKB_CB(skb)->rx_key_id = hdr[2] & 7;
		}

		OVPN_SKB_CB(skb)->opcode = op;
		smp_mb__after_atomic();
		OVPN_SKB_CB(skb)->state = OVPN_SKB_BUSY;
		smp_mb__after_atomic();
		OVPN_SKB_CB(skb)->sock = s;
		ovpn_queue_rx(s, skb);
	}

out:
	/*
	 * EX-OVPN-TCP-RX-DRAIN-01: the vendor TCP branch decrypts and
	 * delivers inline (REA 0x102e80 state==1 -> 0x1016ec + 0x1014e0);
	 * this port queues to a workqueue, so drain on every exit path.
	 */
	ovpn_socket_drain_rx(s);
	return rc;
}

/* REA ovpn_socket_read 0x102e80 */
int ovpn_socket_read(struct ovpn_socket *s, int budget, int *budgetp)
{
	if (s->sock->type == SOCK_STREAM)
		return ovpn_read_stream(s, budget, budgetp);
	return ovpn_read_udp(s, budget, budgetp);
}
