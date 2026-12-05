// SPDX-License-Identifier: GPL-2.0
/*
 * ovpn_task.c - per-open task, kthread and socket list processing.
 *
 * REA evidence:
 *   ovpn_task_init     0x100fdc
 *   ovpn_task_cleanup  0x101068
 *   ovpn_task_findsocket 0x100fa8
 *   ovpn_thread        0x100780 (tail merged into FUN_00100bb8 0x100bb8)
 *   ovpn_task_process  0x100dc0
 *   ovpn_rx            0x100b40
 *   FUN_00102110       0x102110  task wake helper
 *
 * Task flags: BIT(0) work pending, BIT(1) kthread sleeping.
 * Socket flags: BIT(0) active, BIT(1) destroy ack, BIT(2) new key pending.
 */

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/kthread.h>
#include <linux/sched.h>
#include <linux/delay.h>
#include <linux/spinlock.h>

#include "ovpn.h"

/* REA 0x100fdc */
int ovpn_task_init(struct ovpn_task *t)
{
	INIT_LIST_HEAD(&t->sockets);
	INIT_LIST_HEAD(&t->dead);
	INIT_LIST_HEAD(&t->readable);
	INIT_LIST_HEAD(&t->writable);
	skb_queue_head_init(&t->rxq);
	init_waitqueue_head(&t->readable_wq);
	mutex_init(&t->mutex);
	spin_lock_init(&t->lock);
	t->flags = 0;
	return 0;
}

/* REA 0x100fa8: linear search over task->sockets by session id (socket fd) */
struct ovpn_socket *ovpn_task_findsocket(struct ovpn_task *t, u32 fd)
{
	struct ovpn_socket *s;

	list_for_each_entry(s, &t->sockets, list) {
		if (s->fd == fd)
			return s;
	}
	return NULL;
}

/* REA 0x101068 */
void ovpn_task_cleanup(struct ovpn_task *t)
{
	while (!list_empty(&t->sockets))
		ovpn_socket_destroy(list_first_entry(&t->sockets,
						    struct ovpn_socket, list));
}

/*
 * REA 0x102110: set WORK and wake the kthread if it is sleeping.
 * The vendor clears SLEEP and calls wake_up_process(t->thread).
 */
void ovpn_task_wake(struct ovpn_task *t)
{
	set_bit(OVPN_TASK_F_WORK, &t->flags);
	if (test_and_clear_bit(OVPN_TASK_F_SLEEP, &t->flags))
		wake_up_process(t->thread);
}

/*
 * REA 0x100b40: queue an skb for read(2) and wake poll/read waiters.
 * The vendor uses task->mutex (task+0x80) and waits on task+0x68.
 */
void ovpn_rx(struct ovpn_task *t, struct sk_buff *skb)
{
	mutex_lock(&t->mutex);
	skb_queue_tail(&t->rxq, skb);
	mutex_unlock(&t->mutex);
	wake_up_interruptible(&t->readable_wq);
}

/*
 * REA 0x100780 + 0x100bb8.  The vendor state machine is:
 *   clear WORK; process; if WORK still clear:
 *       set SLEEP; set_current_state(TASK_INTERRUPTIBLE);
 *       barrier; if WORK became set { clear SLEEP; set RUNNING; }
 *       schedule();
 */
int ovpn_thread(void *data)
{
	struct ovpn_task *t = data;

	for (;;) {
		if (kthread_should_stop())
			return 0;

		clear_bit(OVPN_TASK_F_WORK, &t->flags);
		ovpn_task_process(t);

		if (!test_bit(OVPN_TASK_F_WORK, &t->flags)) {
			set_bit(OVPN_TASK_F_SLEEP, &t->flags);
			set_current_state(TASK_INTERRUPTIBLE);
			smp_mb__after_atomic();
			if (test_bit(OVPN_TASK_F_WORK, &t->flags)) {
				clear_bit(OVPN_TASK_F_SLEEP, &t->flags);
				__set_current_state(TASK_RUNNING);
			}
			schedule();
			__set_current_state(TASK_RUNNING);
		}
	}
}

/*
 * REA 0x100dc0.  Lists are processed under task->lock, but
 * ovpn_install_crypto()/ovpn_free_old_cryptos()/read/write run with the
 * task lock dropped because they may sleep.
 */
void ovpn_task_process(struct ovpn_task *t)
{
	struct ovpn_socket *s;
	int budget = 100;
	int ret;

	spin_lock_bh(&t->lock);

	/* 1. Sockets queued for destruction: ack the handshake. */
	while (!list_empty(&t->dead)) {
		s = list_first_entry(&t->dead, struct ovpn_socket, list);
		list_del_init(&s->list);
		list_del_init(&s->read_list);
		list_del_init(&s->write_list);
		netif_tx_stop_queue(netdev_get_tx_queue(s->dev, 0));
		set_bit(OVPN_SOCK_F_DYING, &s->flags);
	}

	/* 2. Sockets with data waiting in the UDP/TCP socket. */
	while (budget > 0 && !list_empty(&t->readable)) {
		int run = min(budget, 10);

		s = list_first_entry(&t->readable, struct ovpn_socket,
				     read_list);
		list_del_init(&s->read_list);

		ovpn_install_crypto(s);
		spin_unlock_bh(&t->lock);
		ovpn_free_old_cryptos(s);
		ret = ovpn_socket_read(s, run, &budget);
		spin_lock_bh(&t->lock);

		if (ret > 0 && list_empty(&s->read_list)) {
			list_add_tail(&s->read_list, &t->readable);
			set_bit(OVPN_TASK_F_WORK, &t->flags);
		}
	}

	/* 3. Sockets with tx queue space. */
	while (budget > 0 && !list_empty(&t->writable)) {
		int run = min(budget, 10);

		s = list_first_entry(&t->writable, struct ovpn_socket,
				     write_list);
		list_del_init(&s->write_list);

		ovpn_install_crypto(s);
		spin_unlock_bh(&t->lock);
		ovpn_free_old_cryptos(s);
		ret = ovpn_socket_write(s, run, &budget);
		spin_lock_bh(&t->lock);

		if (ret > 0 && list_empty(&s->write_list)) {
			list_add_tail(&s->write_list, &t->writable);
			set_bit(OVPN_TASK_F_WORK, &t->flags);
		}
	}

	spin_unlock_bh(&t->lock);
}
