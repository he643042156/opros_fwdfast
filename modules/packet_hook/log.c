// SPDX-License-Identifier: GPL-2.0
/*
 * log.c - packet_hook logging transport.
 *
 * Reconstructed from packet_hook.ko (RouterOS 7.26beta7 arm64, Linux 5.6.3):
 *	vlog_message	0x108784
 *	log_rx		0x108780
 *	log_flush	0x1089a0
 *	log_message	0x108948
 *	log_exit	0x108a40
 *	log_init	0x122e80
 *	lock/emit core	0x108930 (inlined into vlog_message)
 *	flush core	0x108a94 (inlined into log_flush)
 *
 * A message is formatted with vsnprintf() into a stack record:
 *
 *	+0x00	unsigned int topics[10]	(NULL-terminated topic id array)
 *	+0x28	u32 text_len
 *	+0x2c	char text[256]		(NUL terminated; text_len excludes NUL)
 *
 * The record is appended to a 0x400-byte skb owned by a single global state.
 * The skb is broadcast over NETLINK protocol 0x1a (26), multicast group 1,
 * after 100 jiffies or as soon as the next record does not fit.  Emission
 * runs with bottom halves disabled and the state spinlock held, and uses
 * GFP_ATOMIC for both skb allocation and the broadcast.
 *
 * The state layout matches the vendor offsets:
 *	+0x00	spinlock_t lock
 *	+0x08	struct sk_buff *skb
 *	+0x10	struct timer_list timer		(expires +0x20)
 *	+0x38	struct sock *nl_sk
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/printk.h>
#include <linux/spinlock.h>
#include <linux/skbuff.h>
#include <linux/timer.h>
#include <linux/jiffies.h>
#include <linux/netlink.h>
#include <linux/net.h>
#include <linux/numa.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <net/net_namespace.h>
#include "packet_hook.h"

#define FP_LOG_NETLINK_PROTO	26	/* vendor unit 0x1a */
#define FP_LOG_NETLINK_GROUP	1
#define FP_LOG_TOPICS_MAX	10
#define FP_LOG_TEXT_MAX		256
#define FP_LOG_HDR_LEN		(FP_LOG_TOPICS_MAX * sizeof(u32) + sizeof(u32))
#define FP_LOG_FLUSH_JIFFIES	100
#define FP_LOG_SKB_SIZE		0x400

struct fp_log_record {
	u32 topics[FP_LOG_TOPICS_MAX];
	u32 len;
	char text[FP_LOG_TEXT_MAX];
};

struct fp_log_state {
	spinlock_t lock;
	struct sk_buff *skb;
	struct timer_list timer;
	struct sock *nl_sk;
};

static struct fp_log_state fp_log;
static bool fp_log_ready;

static void fp_log_flush(struct timer_list *timer);

/*
 * ADAPTED: the vendor dispatched the accumulated skb with netlink_broadcast()
 * unconditionally; if log_init() failed to create the NETLINK 26 socket the
 * vendor would pass a NULL sock.  Discard the skb instead in that case.
 */
static void fp_log_broadcast(struct sk_buff *skb)
{
	if (fp_log.nl_sk)
		netlink_broadcast(fp_log.nl_sk, skb, 0, FP_LOG_NETLINK_GROUP,
				  GFP_ATOMIC);
	else
		kfree_skb(skb);
}

/*
 * fp_log_emit - format one record and append it to the pending skb.
 *
 * Vendor 0x108930: skb_tailroom check, flush via netlink_broadcast() and
 * timer_delete when full, __alloc_skb(0x400, GFP_ATOMIC, 0, NUMA_NO_NODE),
 * 100-jiffy timer, skb_put + memcpy of the record.
 *
 * ADAPTED: the vendor copied the topic words onto an uninitialised stack
 * record, so unused topic slots leaked stack bytes to the netlink listener;
 * the record is zeroed first here.  The vendor also dereferenced the freshly
 * allocated skb without checking for NULL.
 */
static void fp_log_emit(const unsigned int *topics, const char *fmt,
			va_list args)
{
	struct fp_log_record rec;
	struct sk_buff *skb;
	va_list aq;
	size_t text_len;
	u32 len;
	unsigned long flags;
	unsigned int i;
	void *p;

	/*
	 * ADAPTED: keep messages visible if the exported helper is ever called
	 * before log_init() has set up the timer; the vendor had no such
	 * ordering hazard because both functions live in one module.
	 */
	if (unlikely(!fp_log_ready)) {
		va_copy(aq, args);
		vprintk(fmt, aq);
		va_end(aq);
		return;
	}

	memset(&rec, 0, sizeof(rec));
	if (topics) {
		for (i = 0; i < FP_LOG_TOPICS_MAX && topics[i]; i++)
			rec.topics[i] = topics[i];
	}

	va_copy(aq, args);
	vsnprintf(rec.text, sizeof(rec.text), fmt, aq);
	va_end(aq);
	text_len = strnlen(rec.text, sizeof(rec.text));
	rec.len = (u32)text_len;
	len = FP_LOG_HDR_LEN + (u32)text_len;

	spin_lock_irqsave(&fp_log.lock, flags);
	skb = fp_log.skb;
	if (skb && skb_tailroom(skb) < len) {
		/* Vendor: del_timer() then broadcast the full accumulator. */
		timer_delete(&fp_log.timer);
		fp_log.skb = NULL;
		fp_log_broadcast(skb);
		skb = NULL;
	}
	if (!skb) {
		skb = __alloc_skb(FP_LOG_SKB_SIZE, GFP_ATOMIC, 0,
				  NUMA_NO_NODE);
		if (unlikely(!skb)) {
			spin_unlock_irqrestore(&fp_log.lock, flags);
			return;
		}
		fp_log.skb = skb;
		/* Vendor: timer.expires = jiffies + 100; add_timer(). */
		fp_log.timer.expires = jiffies + FP_LOG_FLUSH_JIFFIES;
		add_timer(&fp_log.timer);
	}
	p = skb_put(skb, len);
	memcpy(p, &rec, len);
	spin_unlock_irqrestore(&fp_log.lock, flags);
}

/*
 * Vendor log_flush (0x1089a0 -> 0x108a94): take the state lock, cancel the
 * pending timer, broadcast the accumulated skb (if any) and clear it.
 * timer_delete() is 6.18's name for the vendor's del_timer(); deleting the
 * currently running timer is a no-op because it is already unhashed.
 */
static void fp_log_flush(struct timer_list *timer)
{
	struct sk_buff *skb;
	unsigned long flags;

	spin_lock_irqsave(&fp_log.lock, flags);
	timer_delete(&fp_log.timer);
	skb = fp_log.skb;
	if (skb) {
		fp_log.skb = NULL;
		fp_log_broadcast(skb);
	}
	spin_unlock_irqrestore(&fp_log.lock, flags);
}

/* Vendor 0x108780: the receive callback ignores everything.  The netlink
 * core consumes the skb after this returns. */
static void fp_log_rx(struct sk_buff *skb)
{
}

/*
 * ADAPTED: the vendor vlog_message() took (topics, fmt, va_list_ptr) and
 * this tree's ABI declares (fmt, va_list).  Emit with an empty topic block
 * and keep the exported symbol/signature used by the rest of the module.
 */
void vlog_message(const char *fmt, va_list args)
{
	fp_log_emit(NULL, fmt, args);
}
EXPORT_SYMBOL_GPL(vlog_message);

/*
 * ADAPTED: vendor log_message(topics, fmt, ...) passes the topic array as
 * the first argument, while this tree's in-kernel bridge resolves the same
 * exported symbol and calls it as log_message("%pV", &vaf) (plain format
 * first).  A topic array starts with a small id, so its first byte is NUL or
 * a control value; a format string starts with printable ASCII.  Use that to
 * accept both call forms.
 */
static bool fp_log_first_arg_is_format(const char *arg)
{
	u8 c;

	if ((unsigned long)arg < PAGE_SIZE)
		return false;
	if (copy_from_kernel_nofault(&c, arg, 1))
		return false;
	return c >= 0x20 && c != 0x7f;
}

void log_message(const char *fmt, ...)
{
	const unsigned int *topics = (const unsigned int *)fmt;
	const char *real_fmt = fmt;
	va_list args;

	va_start(args, fmt);
	if (!fp_log_first_arg_is_format(fmt)) {
		real_fmt = va_arg(args, const char *);
		fp_log_emit(topics, real_fmt, args);
	} else {
		fp_log_emit(NULL, real_fmt, args);
	}
	va_end(args);
}
/*
 * Vendor exports log_message from the normal (non-GPL) symbol table.
 * S-1 (wp12s11r5): 6.18 __symbol_get() rejects non-GPLONLY exports
 * (kernel/module/main.c:1442-1456), while the built-in bridge2 fast path
 * must resolve this symbol at runtime (net/bridge/fast_path.c:170,
 * BR2_SYM_GET(log_message)).  The official 5.6.3 __symbol_get() performed
 * no license check, so the vendor plain export resolved there.  Export as
 * GPL here so symbol_get(log_message) succeeds exactly as on the official
 * binary; all in-tree importers are GPL modules.
 */
EXPORT_SYMBOL_GPL(log_message);

/*
 * Vendor 0x122e80: timer_setup(log_flush), then NETLINK 0x1a with log_rx as
 * the input callback.  Returns -EINVAL when the netlink socket cannot be
 * created (main.c ignores the result and keeps the batching path alive).
 */
int log_init(void)
{
	struct netlink_kernel_cfg cfg = {
		.input = fp_log_rx,
	};

	spin_lock_init(&fp_log.lock);
	fp_log.skb = NULL;
	fp_log.nl_sk = NULL;
	timer_setup(&fp_log.timer, fp_log_flush, 0);
	fp_log_ready = true;

	fp_log.nl_sk = netlink_kernel_create(&init_net, FP_LOG_NETLINK_PROTO,
					     &cfg);
	if (!fp_log.nl_sk)
		return -EINVAL;
	return 0;
}

/*
 * Vendor 0x108a40: netlink_kernel_release(), del_timer_sync(), kfree_skb().
 *
 * ADAPTED: the vendor released the netlink socket before synchronising the
 * flush timer, leaving a window where the timer could broadcast through the
 * freed socket.  Stop the timer first, then release the socket and drop any
 * pending accumulator.  timer_delete_sync() is 6.18's del_timer_sync().
 */
void log_exit(void)
{
	struct sk_buff *skb;
	unsigned long flags;

	timer_delete_sync(&fp_log.timer);

	spin_lock_irqsave(&fp_log.lock, flags);
	skb = fp_log.skb;
	fp_log.skb = NULL;
	spin_unlock_irqrestore(&fp_log.lock, flags);

	if (fp_log.nl_sk) {
		netlink_kernel_release(fp_log.nl_sk);
		fp_log.nl_sk = NULL;
	}
	if (skb)
		kfree_skb(skb);
}

/*
 * Vendor addresses implemented in this file:
 *	vlog_message	0x108784
 *	log_rx		0x108780
 *	log_flush	0x1089a0
 *	log_message	0x108948
 *	log_exit	0x108a40
 *	log_init	0x122e80
 *	lock/emit core	0x108930
 *	flush core	0x108a94
 */
