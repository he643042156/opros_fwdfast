// SPDX-License-Identifier: GPL-2.0
/*
 * l2tp.c - RouterOS L2TP/L2TPv3 server kernel module with packet_hook
 * fast path.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 l2tp.ko (Linux 5.6.3)
 * pseudocode (module/l2tp/functions) and adapted to the patched
 * Linux 6.18.60 kernel of this build tree.
 *
 * The module owns the complete L2TP data path:
 *   - four kernel sockets (L2TPv3-over-IP proto 0x73 and UDP 1701,
 *     IPv4 and IPv6) that feed the session dispatcher,
 *   - a /dev/l2tp misc device used by the RouterOS user-space daemon
 *     to add/delete PPP and ethernet pseudowire channels, pump control
 *     packets and read queued control messages,
 *   - an l2tpethX netdev per ethernet pseudowire,
 *   - a fast-path layer that hooks ndo_fast_path_xmit on the l2tpeth and
 *     ppp devices and parses raw fp_buf frames for UDP/L2TP-IP packets.
 *
 * Function map (vendor addresses in RouterOS 7.26beta7 l2tp.ko):
 *	l2tp_open			0x1008b4
 *	l2tp_release			0x1010f0
 *	l2tp_poll			0x1011b0
 *	l2tp_read			0x1011f0
 *	l2tp_ioctl			0x1015a0
 *	l2tp_write			0x101bc8
 *	l2tp_data_ready_ip		0x1005d8
 *	l2tp_data_ready_ip6		0x1005e8
 *	l2tp_data_ready_udp4		0x100cd8
 *	l2tp_data_ready_udp6		0x100d58
 *	l2tp_lockless_rcv_ip		0x100cb0
 *	l2tp_lockless_rcv_ip6		0x100c88
 *	l2tp_lockless_rcv_udp		0x100d5c
 *	l2tp_llrcv_ip_hdr		0x101090
 *	l2tp_llrcv_udp_hdr		0x100ef0
 *	l2tp_queue_local		0x100e40 (FUN_00100e40)
 *	l2tp_add_channel		0x1038e4
 *	l2tp_add_ethchan		0x103fc8
 *	l2tp_del_channel		0x103b98
 *	l2tp_del_all			0x103d28
 *	l2tp_eth_getidle		0x104538
 *	lookup_rt			0x102cc8
 *	lookup_rt6			0x103308
 *	l2tp_xmit			0x102f30
 *	l2tp_xmit6			0x103528
 *	l2tpeth_dev_xmit		0x103100
 *	l2tpeth_dev_xmit6		0x1036e0
 *	l2tpeth_dev_setup		0x1025c8
 *	l2tpeth_dev_setup6		0x10258c
 *	l2tpeth_dev_open		0x10297c
 *	l2tpeth_dev_close		0x102948
 *	l2tpeth_dev_changemtu		0x102280
 *	l2tpeth_dev_changel2mtu	0x102270
 *	l2tpeth_get_stats64		0x102220
 *	l2tpeth_priv			0x103fc0
 *	l2tp_xmit_ip_header_prep	0x102364
 *	l2tp_xmit_udp_header_prep	0x1029b0
 *	l2tp_xmit_udp3_header_prep	0x102ab4
 *	l2tpeth_xmit_ip_header_prep	0x1023cc
 *	l2tpeth_xmit_udp3_header_prep	0x1026a0
 *	l2tp_receive			0x103e00
 *	l2tp_receive_ppp		0x102534
 *	l2tp_receive_ether		0x102be4
 *	print_cookie			0x102600 (FUN_00102600)
 *	l2tp_ch_isip4			0x102cb8
 *	udp_sock			0x1038d8
 *	l2tp_nf_hook_out		0x1028b8 (FUN_001028b8)
 *	free_rt_rcu			0x102448
 *	l2tp_build_v6_flow		0x102304 (FUN_00102304)
 *	l2tp_v6_addr_ok			0x102474 (FUN_00102474/0x1024c0)
 *	l2tp_route_refresh		0x100658 / 0x1003e8
 *	l2tp_set_mtu_from_route		0x1022a0 (FUN_001022a0)
 *	l2tp_fp_rx			0x105490
 *	l2tp_fp_fast_eth_xmit		0x104844
 *	l2tp_fp_fast_ppp_xmit		0x104be0
 *	l2tp_fp_get_stats64		0x1047c8
 *	l2tp_fp_ioctl			0x104ad8
 *	l2tp_fp_device_event		0x1052e0
 *	l2tp_chan_attached		0x1059a0
 *	l2tp_fp_init			0x1059bc
 *	l2tp_fp_exit			0x1059e0
 *	l2tp_vrf_add/del		inside l2tp_ioctl 0x1015a0
 *	l2tp_vrf_release_all		0x100d80 (FUN_00100d80)
 *	init_module			0x10f760
 *	cleanup_module			0x101eb0
 *
 * No code from the former fwdfast implementation is used.  Spots where
 * the pseudocode depends on 5.6.3-ROS kernel internals are marked with
 * "ADAPTED:" or "COMPAT:" comments; the coverage table in README.md
 * lists every function and its reconstruction status.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/if_arp.h>
#include <linux/rtnetlink.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include <linux/sched.h>
#include <linux/jiffies.h>
#include <linux/random.h>
#include <linux/capability.h>
#include <linux/fs.h>
#include <linux/spinlock.h>
#include <linux/rwlock.h>
#include <linux/list.h>
#include <linux/rcupdate.h>
#include <linux/netfilter.h>
#include <linux/tcp.h>
#include <net/net_namespace.h>
#include <net/netns/netfilter.h>
#include <net/route.h>
#include <net/ip6_route.h>
#include <net/ip6_fib.h>
#include <net/addrconf.h>
#include <net/ipv6.h>
#include <net/arp.h>
#include <net/neighbour.h>
#include <net/ip.h>
#include <net/ip6_checksum.h>
#include <net/inet_sock.h>
#include <net/udp.h>
#include <net/dst.h>
#include <net/sock.h>
#include <linux/ppp_channel.h>
#include <linux/ppp_defs.h>
#include <asm/checksum.h>

#include "fwdfast.h"

/* --------------------------------------------------------------------- */
/* vendor constants                                                      */

#define L2TP_UDP_PORT		1701
#define L2TP_UDP_PORT_BE	__constant_htons(1701)
#define L2TP_IP_PROTO		0x73	/* L2TPv3 over raw IP */

/* channel types (arg.wire_type, vendor CH+0xa4) */
#define L2TP_CH_PPP		0
#define L2TP_CH_ETHER		5

/* encap (arg.encap, vendor CH+0x88) */
#define L2TP_ENCAP_V2_UDP	0	/* L2TPv2 over UDP */
#define L2TP_ENCAP_V3_IP	1	/* L2TPv3 over IP proto 0x73 */
#define L2TP_ENCAP_V3_UDP	2	/* L2TPv3 over UDP */

/* ioctls (vendor l2tp_ioctl 0x1015a0) */
#define L2TP_IOCADD		0x40883701
#define L2TP_IOCDEL		0x40043702
#define L2TP_IOCADD_ETH		0x40883703
#define L2TP_IOCGETIDLE		0x40883704
#define L2TP_IOCVRF_ADD		0x40103705
#define L2TP_IOCVRF_DEL		0x40103706

/* RouterOS ppp ioctl extended with fast-path counters (l2tp_fp_ioctl) */
#define L2TP_PPP_IOCGETSTATS	0x89f0

#define L2TP_HLIST_SIZE		4096	/* vendor ses_table, hash & 0xfff */

/* --------------------------------------------------------------------- */
/* reconstructed vendor data structures                                  */

/*
 * struct l2tp_add_arg - the 0x88-byte ioctl argument of L2TP_IOCADD /
 * L2TP_IOCADD_ETH, copied verbatim into the channel at CH+0x40.
 * Several fields double as outputs in the copy returned to user space:
 * +0x00 result channel id, +0x04/+0x08 route gateway/MTU,
 * +0x0c..+0x4c route interface name, +0x4c ethchan MTU.
 */
struct l2tp_add_arg {
	/* 0x00 */ int		address_family;	/* AF_INET / AF_INET6 */
	/* 0x04 */ u32		local_addr4;
	/* 0x08 */ u8		local_addr6[16];
	/* 0x18 */ __be16	local_port;	/* 0 = socket default */
	/* 0x1c */ u32		remote_addr4;
	/* 0x20 */ u8		remote_addr6[16];
	/* 0x30 */ __be16	remote_port;
	/* 0x34 */ u32		remote_tunid;	/* net byte order; 16-bit for v2 */
	/* 0x38 */ u32		remote_sesid;	/* net byte order */
	/* 0x3c */ u32		local_tunid;	/* host byte order */
	/* 0x40 */ u32		local_sesid;
	/* 0x44 */ int		allow_fast_path;
	/* 0x48 */ u32		encap;
	/* 0x4c */ u8		remote_cookie[8];	/* ethchan result MTU */
	/* 0x54 */ u32		remote_cookie_size;
	/* 0x58 */ u8		local_cookie[8];
	/* 0x60 */ u32		local_cookie_size;
	/* 0x64 */ int		wire_type;		/* 5 = ethernet, 7 = ppp */
	/* 0x68 */ int		l2spec;		/* have_l2specific_layer */
	/* 0x6c */ char		ifname[16];
	/* 0x7c */ u8		mac[6];
	/* 0x82 */ u8		__pad2[2];
	/* 0x84 */ u32		vrf_ifindex;	/* socket/vrf search key */
};
/*
 * ADAPTED: the vendor layout is naturally aligned (the 5.6.3 struct is not
 * __packed); the implicit 2-byte holes after local_port (+0x1a) and
 * remote_port (+0x32) are part of the 0x88-byte ABI.  Declaring the struct
 * __packed collapsed those holes and shrank it, so no packing attribute is
 * used here.
 */

static_assert(sizeof(struct l2tp_add_arg) == 0x88);

/*
 * struct l2tpeth_stats - per-channel statistics block
 * (vendor kmem_cache _DAT_00110318, 0x38 bytes; field order follows
 * l2tpeth_get_stats64 0x102220).
 */
struct l2tpeth_stats {
	u64	tx_bytes;		/* +0x00 */
	u64	tx_packets;		/* +0x08 */
	u64	tx_dropped;		/* +0x10 */
	u64	rx_bytes;		/* +0x18 */
	u64	rx_packets;		/* +0x20 */
	u64	rx_errors;		/* +0x28 */
	u32	tx_jiffies;		/* +0x30 */
	u32	rx_jiffies;		/* +0x34 */
};

/*
 * struct l2tp_rt - cached route entry (vendor kmem_cache
 * _DAT_00110320).  The rcu head sits at +0x00 so call_rcu() can free
 * the object exactly like the vendor (FUN_0010242c / free_rt_rcu
 * 0x102448).  v4 fields +0x10..+0x2e, v6 dst at +0x30, cached v6
 * flow at +0x38.
 */
struct l2tp_rt {
	struct rcu_head		rcu;		/* +0x00 */
	struct dst_entry	*dst;		/* +0x10: IPv4 rtable */
	unsigned long		expires;	/* +0x18 */
	__be32			saddr;		/* +0x20 */
	__be32			daddr;		/* +0x24 */
	u8			ha[ETH_ALEN];	/* +0x28: gateway MAC */
	u8			ha_valid;	/* +0x2e */
	u8			_pad;
	struct dst_entry	*dst6;		/* +0x30: IPv6 dst */
	struct flowi6		fl6;		/* +0x38: cached v6 flow */
};

/*
 * struct l2tp_channel - one L2TP session / pseudowire
 * (vendor object, 0x178 bytes).  Field offsets are kept identical to
 * the vendor so every pseudocode field access translates one-to-one.
 */
struct l2tp_channel {
	u32			magic;		/* +0x00: 1 while live */
	struct ppp_channel	ppp_chan;	/* +0x08: ppp sessions */
						/* +0x20: vendor ppp_channel
						 * back-pointer extension;
						 * 6.18 has the same
						 * "opaque" ppp field */
	struct hlist_node	ses_hash;	/* +0x30: session hash */
	struct l2tp_add_arg	arg;		/* +0x40: ioctl arg copy */
	struct rcu_head		rcu;		/* +0xc8: kfree_call_rcu */
	struct fp_gre_peer	*peer;		/* +0xd8: IP id handle */
	struct l2tp_rt		*rt;		/* +0xe0: route cache */
	struct net_device	*dev;		/* +0xe8: l2tpeth netdev */
	struct l2tpeth_stats	*stats;		/* +0xf0 */
	u32			hdr_overhead;	/* +0xf8 */
	void			(*hdr_prep)(struct sk_buff *skb,
					   struct l2tp_channel *ch,
					   void *iph);		/* +0x100 */
	void			(*recv)(struct l2tp_channel *ch,
					struct sk_buff *skb);	/* +0x108 */
	struct flowi6		fl6;		/* +0x110: v6 flow template */
	struct socket		*sock;		/* +0x168 */
	u32			vrf_ifindex;	/* +0x170 */
	u32			__pad174;	/* +0x174 */
	/*
	 * Reconstruction-only extension: caches the net_device of the
	 * ppp unit this channel is attached to (replaces the vendor's
	 * walk of the private ppp structs via the CH+0x20 back-pointer,
	 * l2tp_chan_attached 0x1059a0 and the fp device-event check).
	 */
	struct net_device	*ppp_dev;
};

#define l2tp_ses_hash(session, tunnel) \
	(((u32)(session) + (u32)(tunnel)) & (L2TP_HLIST_SIZE - 1))

/* --------------------------------------------------------------------- */
/* module state (vendor .data objects)                                   */

static struct socket *l2tp_udp4_socket;		/* vendor l2tp_udp4_socket */
static struct socket *l2tp_udp6_socket;		/* vendor l2tp_udp6_socket */
static struct socket *l2tp_ip4_socket;		/* vendor l2tp_ip4_socket */
static struct socket *l2tp_ip6_socket;		/* vendor l2tp_ip6_socket */

/* vendor DAT_001060a0 rwlock guarding ses_table (0x1060a8) */
static struct hlist_head ses_table[L2TP_HLIST_SIZE];
static DEFINE_RWLOCK(l2tp_ses_lock);

/* vendor DAT_00106054 spinlock + DAT_00106040/0x6048/0x6050 queue */
static struct sk_buff_head l2tp_local_queue;
static DEFINE_SPINLOCK(l2tp_local_lock);

/* vendor DAT_00106088 waitqueue ("l2tp_waitqueue") */
static DECLARE_WAIT_QUEUE_HEAD(l2tp_waitqueue);
static int l2tp_opened;				/* vendor DAT_00106058 */

/* vendor DAT_00106078 list + DAT_00106060 rwlock: per-vrf sockets */
struct l2tp_vrf_socket {
	struct list_head	list;		/* vendor node +0x00 */
	struct socket		*sock;		/* +0x10 */
	u32			encap;		/* +0x18 */
	u32			vrf_ifindex;	/* +0x1c */
	__be16			port;		/* +0x20 */
};
static LIST_HEAD(l2tp_vrf_sockets);
static DEFINE_RWLOCK(l2tp_vrf_lock);

/* fast-path attach state (vendor DAT_0010e2d8 counter, DAT_0010e2e0 and
 * DAT_0010e0a8 ops copies, DAT_0010e308 / DAT_0010e0d0 copied flags) */
static atomic_t l2tp_fp_attached = ATOMIC_INIT(0);
static struct net_device_ops l2tpeth_fp_ops;
static bool l2tpeth_fp_ops_ready;
static struct net_device_ops l2tp_ppp_fp_ops;
static bool l2tp_ppp_fp_ops_ready;
static int (*saved_ppp_eth_ioctl)(struct net_device *dev, struct ifreq *ifr,
				  int cmd);
static void (*saved_ppp_get_stats64)(struct net_device *dev,
				     struct rtnl_link_stats64 *stats);

/* patched ppp exports (apply_kernel_support.py) */
extern netdev_tx_t ppp_start_xmit(struct sk_buff *skb,
				  struct net_device *dev);
extern void ppp_get_stats(void *ppp, struct ppp_stats *st);

/* ppp_generic exports used through the public channel API */
extern char *ppp_dev_name(struct ppp_channel *chan);

/* nf_hook_slow is exported by 6.18.60 net/netfilter/core.c; the
 * header only declares it when CONFIG_NETFILTER is on */
extern int nf_hook_slow(struct sk_buff *skb, struct nf_hook_state *state,
			const struct nf_hook_entries *e, unsigned int s);

/* --------------------------------------------------------------------- */
/* forward declarations                                                  */

static struct l2tp_rt *lookup_rt(struct l2tp_channel *ch,
				 struct net_device *self_dev);
static struct l2tp_rt *lookup_rt6(struct l2tp_channel *ch,
				   struct net_device *self_dev);
static void l2tp_receive(u32 session, u32 tunnel, struct sk_buff *skb);
static void l2tp_receive_ppp(struct l2tp_channel *ch, struct sk_buff *skb);
static void l2tp_receive_ether(struct l2tp_channel *ch, struct sk_buff *skb);
static int l2tp_del_channel(u32 id);
static void l2tp_del_all(void);
static int l2tp_add_channel(struct l2tp_add_arg *arg, struct socket *sock,
			    u32 vrf_ifindex);
static u32 l2tp_add_ethchan(struct l2tp_add_arg *arg, struct socket *sock,
			    u32 vrf_ifindex);
static struct socket *l2tp_find_socket(struct l2tp_add_arg *arg,
				       u32 *vrf_out);
static void l2tp_route_refresh(struct l2tp_add_arg *arg, u32 vrf_ifindex,
			       struct socket *sock);
static void l2tp_route_result_name(struct l2tp_add_arg *arg,
				   const char *name);
static int l2tp_eth_getidle(u32 *id);
static int l2tp_vrf_add(u32 encap, u32 vrf_ifindex, u32 local_addr);
static int l2tp_vrf_del(u32 encap, u32 vrf_ifindex, __be16 port);
static void l2tp_vrf_release_all(void);
static long l2tp_fp_rx_core(struct fp_buf *fpb);
static int l2tp_fp_device_event(struct notifier_block *nb,
				unsigned long event, void *ptr);
static netdev_tx_t l2tpeth_dev_xmit(struct sk_buff *skb,
				    struct net_device *dev);
static netdev_tx_t l2tpeth_dev_xmit6(struct sk_buff *skb,
				     struct net_device *dev);

/* --------------------------------------------------------------------- */
/* small helpers                                                         */

/* l2tpeth_priv - vendor 0x103fc0: the channel pointer stored in the
 * first word of the l2tpeth netdev private area. */
static struct l2tp_channel *l2tpeth_priv(struct net_device *dev)
{
	return *(struct l2tp_channel **)netdev_priv(dev);
}

/* udp_sock - vendor 0x1038d8: the sk of the channel socket. */
static struct sock *udp_sock(struct l2tp_channel *ch)
{
	return ch->sock->sk;
}

/* l2tp_ch_isip4 - vendor 0x102cb8. */
static bool l2tp_ch_isip4(struct l2tp_channel *ch)
{
	return ch->arg.address_family != AF_INET6;
}

/* print_cookie - vendor 0x102600 (FUN_00102600). */
static void print_cookie(const char *what, const u8 *cookie, u32 size)
{
	char buf[64];
	u32 i;

	if (!size)
		return;
	if (size > 8) {
		pr_info("print_cookie: invalid cookie size %u\n", size);
		return;
	}
	memset(buf, 0, sizeof(buf));
	for (i = 0; i < size; i++)
		snprintf(buf + i * 3, 4, "%02X ", cookie[i]);
	pr_info("%s %s\n", what, buf);
}

/* FUN_0010201c - byte swap u32. */
static inline u32 l2tp_bswap32(u32 v)
{
	return ((v & 0xff00ff00U) >> 8) | ((v & 0x00ff00ffU) << 8);
}

/* FUN_00101ff8 - non-atomic counter add, protected against migration. */
static void l2tp_stat_add(long v, u64 *p)
{
	preempt_disable();
	*p += v;
	preempt_enable();
}

static void l2tp_stat_add32(long v, u32 *p)
{
	preempt_disable();
	*p += v;
	preempt_enable();
}

/* COMPAT: strlcat() was removed from the kernel; minimal equivalent. */
static size_t l2tp_strlcat(char *dst, const char *src, size_t size)
{
	size_t dlen = strnlen(dst, size);

	if (dlen == size)
		return dlen + strlen(src);
	return dlen + strscpy(dst + dlen, src, size - dlen);
}

/* fp_buf push/pull (vendor FUN_001046ec and the inline sequences in
 * l2tp_fp_rx 0x105490): the address moves and the length adjusts. */
static void fp_buf_push(struct fp_buf *fpb, u32 n)
{
	u64 addr = fpb->buf & FP_BUF_ADDR_MASK;
	u16 len = (u16)(fpb->buf >> 48);

	fpb->buf = ((addr - n) & FP_BUF_ADDR_MASK) |
		   ((u64)(u16)(len + n) << 48);
}

static void fp_buf_pull(struct fp_buf *fpb, u32 n)
{
	u64 addr = fpb->buf & FP_BUF_ADDR_MASK;
	u16 len = (u16)(fpb->buf >> 48);

	fpb->buf = ((addr + n) & FP_BUF_ADDR_MASK) |
		   ((u64)(u16)(len - n) << 48);
}

/* free_rt_rcu - vendor 0x102448; l2tp_rt_free - vendor FUN_0010242c. */
static void free_rt_rcu(struct rcu_head *rcu)
{
	struct l2tp_rt *rt = container_of(rcu, struct l2tp_rt, rcu);

	if (rt->dst)
		dst_release(rt->dst);
	if (rt->dst6)
		dst_release(rt->dst6);
	kfree(rt);
}

static void l2tp_rt_free(struct l2tp_rt *rt)
{
	if (!rt)
		return;
	call_rcu(&rt->rcu, free_rt_rcu);
}

/* channel release: kfree_call_rcu on the embedded rcu head
 * (vendor kfree_call_rcu at CH+0xc8) */
static void l2tp_ch_release(struct rcu_head *rcu)
{
	kfree(container_of(rcu, struct l2tp_channel, rcu));
}

static void l2tp_ch_free(struct l2tp_channel *ch)
{
	kvfree_call_rcu(&ch->rcu, l2tp_ch_release);
}

/*
 * ADAPTED (vendor FUN_00102044 0x102044): the pseudocode tested a
 * private skb flag byte (skb+0x86) plus a word in skb_shinfo to detect
 * frames that must not be pushed in place; reconstructed as the
 * equivalent modern conditions.
 */
static bool l2tp_skb_needs_copy(struct sk_buff *skb)
{
	return skb->encapsulation || skb_is_gso(skb);
}

/*
 * ADAPTED (vendor FUN_00104760 0x104760): "is this a TCP SYN packet"
 * read straight from the raw frame (the fast-path buffers carry no
 * skb metadata).
 */
static bool l2tp_ip_is_syn(const u8 *iph, u32 iplen)
{
	const struct iphdr *ip = (const struct iphdr *)iph;
	const struct tcphdr *th;

	if (iplen < 20 || ip->version != 4 || ip->protocol != IPPROTO_TCP)
		return false;
	if (ip->frag_off & htons(0x1fff))
		return false;
	if ((unsigned int)(ip->ihl << 2) + sizeof(*th) > iplen)
		return false;
	th = (const struct tcphdr *)(iph + (ip->ihl << 2));
	return th->syn && !th->ack;
}

/*
 * Vendor ip id allocator: FUN_00102074 (0x102074) and FUN_0010470c.
 * The gre peer handle keeps a per-CPU id slice initialised from
 * packet_hook's per_cpu_id_start; each transmit advances the id inside
 * [per_cpu_id_start[cpu], per_cpu_id_start[cpu] + per_cpu_id_count).
 *
 * ADAPTED: the vendor's fp_gre_peer carries the percpu id array at
 * +0x28; the reconstructed packet_hook (gre.c) has it at +0x30, so a
 * local mirror of that published struct is used here.
 */
struct fp_gre_peer_mirror {
	struct hlist_node hash;
	struct rcu_head rcu;
	u32 key1;
	u32 key2;
	int refcnt;
	u32 __percpu *ids;		/* packet_hook gre.c offset +0x30 */
};

static u16 l2tp_next_ip_id(struct fp_gre_peer *peer)
{
	struct fp_gre_peer_mirror *p = (struct fp_gre_peer_mirror *)peer;
	int cpu = get_cpu();
	u32 lo = *per_cpu_ptr(p->ids, cpu) + 1;
	u32 start = this_cpu_read(per_cpu_id_start);

	if (lo < start + per_cpu_id_count)
		start = lo;
	*per_cpu_ptr(p->ids, cpu) = start;
	put_cpu();
	return (u16)start;
}

/* --------------------------------------------------------------------- */
/* /dev/l2tp control device (vendor file_operations)                     */

/* l2tp_open - vendor 0x1008b4. */
static int l2tp_open(struct inode *inode, struct file *file)
{
	/* vendor: capable(0x15) == CAP_SYS_BOOT, kept verbatim */
	if (!capable(0x15)) {
		pr_info("l2tp_open: not superuser?\n");
		return -1;
	}
	if (!test_and_set_bit(0, (unsigned long *)&l2tp_opened))
		return 0;
	pr_info("l2tp_open: already open\n");
	return -EBUSY;
}

/* l2tp_release - vendor 0x1010f0 / FUN_00101150. */
static int l2tp_release(struct inode *inode, struct file *file)
{
	pr_info("l2tp_release\n");
	l2tp_del_all();
	if (test_and_clear_bit(0, (unsigned long *)&l2tp_opened)) {
		struct sk_buff *skb;

		while ((skb = skb_dequeue(&l2tp_local_queue)) != NULL) {
			pr_info("l2tp_release: dropping from queue\n");
			kfree_skb(skb);
		}
	}
	return 0;
}

/* l2tp_poll - vendor 0x1011b0.  Data queued: 0x145
 * (POLLIN|POLLRDNORM|POLLOUT|POLLWRNORM), else 0x104
 * (POLLOUT|POLLWRNORM). */
static __poll_t l2tp_poll(struct file *file, poll_table *wait)
{
	unsigned int count;

	if (wait && wait->_qproc)
		poll_wait(file, &l2tp_waitqueue, wait);

	spin_lock_bh(&l2tp_local_lock);
	count = skb_queue_len(&l2tp_local_queue);
	spin_unlock_bh(&l2tp_local_lock);

	return count ?
		(POLLIN | POLLRDNORM | POLLOUT | POLLWRNORM) :
		(POLLOUT | POLLWRNORM);
}

/*
 * l2tp_read - vendor 0x1011f0.
 * Pops one queued control packet, prefixes it with two 28-byte
 * sockaddrs (source, then destination - sockaddr_in padded to 28 for
 * IPv4, sockaddr_in6 for IPv6; the vendor copies 0x38 = 56 bytes) and
 * copies the result to user space.
 */
static ssize_t l2tp_read(struct file *file, char __user *buf, size_t count,
			 loff_t *ppos)
{
	struct sk_buff *skb;
	struct socket *srcsock;
	u8 hdr[0x38];
	const struct iphdr *iph;
	const struct udphdr *uh;
	size_t dlen;
	int ret;

	if (count < 0x10) {
		pr_info("l2tp_read: too short buffer (%d)\n", (int)count);
		return 5;		/* vendor returns literal 5 */
	}

	if (!(file->f_flags & O_NONBLOCK) &&
	    skb_queue_empty_lockless(&l2tp_local_queue)) {
		ret = wait_event_interruptible(l2tp_waitqueue,
				!skb_queue_empty_lockless(&l2tp_local_queue));
		if (ret)
			return ret;
	}

	spin_lock_bh(&l2tp_local_lock);
	skb = skb_dequeue(&l2tp_local_queue);
	spin_unlock_bh(&l2tp_local_lock);
	if (!skb) {
		pr_info("l2tp_read: no data to deliver\n");
		return -EAGAIN;
	}

	/* the originating socket was tagged at skb->cb + 8 by the
	 * parser (vendor stored it in the cb area at skb+0x28) */
	BUILD_BUG_ON(sizeof(srcsock) > sizeof(skb->cb) - 8);
	memcpy(&srcsock, skb->cb + 8, sizeof(srcsock));

	if (srcsock != l2tp_ip4_socket && srcsock != l2tp_udp4_socket &&
	    srcsock != l2tp_ip6_socket && srcsock != l2tp_udp6_socket) {
		/* ADAPTED: the vendor also walked the vrf socket list
		 * to accept packets from per-vrf sockets. */
		struct l2tp_vrf_socket *vs;
		bool found = false;

		read_lock_bh(&l2tp_vrf_lock);
		list_for_each_entry(vs, &l2tp_vrf_sockets, list) {
			if (vs->sock == srcsock) {
				found = true;
				break;
			}
		}
		read_unlock_bh(&l2tp_vrf_lock);
		if (!found) {
			pr_info("l2tp_deliver_local: could not to detect socket type\n");
			kfree_skb(skb);
			return -EFAULT;		/* vendor -0xe */
		}
	}

	/*
	 * The queued skb was pulled to the L2TP header, so the IP
	 * header sits at the stale mac_header offset and the UDP
	 * header at the transport_header offset (vendor read
	 * skb->head + skb->mac_header / + skb->transport_header).
	 */
	iph = (const struct iphdr *)(skb->head + skb->mac_header);
	uh = (const struct udphdr *)(skb->head + skb->transport_header);
	memset(hdr, 0, sizeof(hdr));

	if ((*(const u8 *)iph & 0xd0) == 0x40) {
		bool is_udp = srcsock->sk->sk_protocol == IPPROTO_UDP;
		__be16 sport = is_udp ? uh->source : 0;
		__be16 dport = is_udp ? uh->dest : 0;

		if ((*(const u8 *)iph & 0xf0) == 0x40) {
			struct sockaddr_in *sin;

			sin = (struct sockaddr_in *)hdr;
			sin->sin_family = AF_INET;
			sin->sin_port = sport;
			sin->sin_addr.s_addr = iph->saddr;
			sin = (struct sockaddr_in *)(hdr + 0x1c);
			sin->sin_family = AF_INET;
			sin->sin_port = dport;
			sin->sin_addr.s_addr = iph->daddr;
		} else {
			const struct ipv6hdr *ip6h =
				(const struct ipv6hdr *)iph;
			struct sockaddr_in6 *sin6;

			sin6 = (struct sockaddr_in6 *)hdr;
			sin6->sin6_family = AF_INET6;
			sin6->sin6_port = sport;
			sin6->sin6_addr = ip6h->saddr;
			sin6 = (struct sockaddr_in6 *)(hdr + 0x1c);
			sin6->sin6_family = AF_INET6;
			sin6->sin6_port = dport;
			sin6->sin6_addr = ip6h->daddr;
		}
	} else {
		if (net_ratelimit())
			pr_info("l2tp_deliver_local: unknown protocol version (ipv4 or ipv6 expected)\n");
		kfree_skb(skb);
		return -EFAULT;
	}

	if (copy_to_user(buf, hdr, sizeof(hdr))) {
		pr_info("l2tp_deliver_local: failed to copy sockaddr_in\n");
		kfree_skb(skb);
		return -EFAULT;
	}

	dlen = min_t(size_t, count - sizeof(hdr), skb->len);
	if (dlen < skb->len)
		pr_info("l2tp_deliver_local: delivering truncated data\n");
	if (copy_to_user(buf + sizeof(hdr), skb->data, dlen)) {
		pr_info("l2tp_deliver_local: failed to copy data (%d)\n",
			(int)dlen);
		kfree_skb(skb);
		return -EFAULT;
	}
	kfree_skb(skb);
	return sizeof(hdr) + dlen;
}

/*
 * l2tp_write - vendor 0x101bc8.
 *
 * User-space format:
 *   [u32 vrf_ifindex][u8 family][sockaddr area 0x28 (v4) / 0x40 (v6)]
 *   [packet data]
 *
 * The sockaddr area holds a sockaddr_in/sockaddr_in6 (destination
 * address, source address in sin_addr) followed by a u32 encap hint in
 * the last 8 bytes (0 = raw IP socket, nonzero = UDP socket).  The
 * packet is sent with a cmsg forcing the source address and the vrf
 * interface, like the vendor's IP_PKTINFO / IPV6_PKTINFO control data.
 */
static ssize_t l2tp_write(struct file *file, const char __user *buf,
			  size_t count, loff_t *ppos)
{
	struct sockaddr_in sa4;
	struct sockaddr_in6 sa6;
	struct socket *sock;
	struct msghdr msg = {};
	struct iov_iter iter;
	u8 cm[64];
	struct cmsghdr *cmh = (struct cmsghdr *)cm;
	struct in_pktinfo *pki;
	struct in6_pktinfo *p6i;
	u8 sarea[0x40];
	u32 vrf_ifindex;
	u8 family;
	size_t sa_len, data_len;
	bool use_udp;
	__be16 dport;
	int ret;

	if (count < 0x2d) {
		pr_info("l2tp_write: no sockaddr_in or no packet data\n");
		return -5;
	}
	if (get_user(vrf_ifindex, (u32 __user *)buf)) {
		pr_info("l2tp_write: failed to read vrf iface index\n");
		return -EFAULT;
	}
	if (get_user(family, buf + 4)) {
		pr_info("l2tp_write: failed to read proto family\n");
		return -EFAULT;
	}

	if (family == AF_INET6) {			/* '\n' == 10 */
		if (count < 0x41) {
			pr_info("l2tp_write: no sockaddr_in or no packet data (ipv6)\n");
			return -5;
		}
		sa_len = 0x40;
		data_len = count - 5 - 0x40;
	} else {
		if (count < 0x2d) {
			pr_info("l2tp_write: no sockaddr_in or no packet data\n");
			return -5;
		}
		sa_len = 0x28;
		data_len = count - 5 - 0x28;
	}
	if (copy_from_user(sarea, buf + 5, sa_len)) {
		pr_info("l2tp_write: failed to read sockaddr\n");
		return -EFAULT;
	}
	/* the u32 encap hint sits in the last 8 bytes of the area */
	use_udp = *(u32 *)(sarea + sa_len - 8) != 0;

	if (family == AF_INET6) {
		memcpy(&sa6, sarea, sizeof(sa6));
		dport = sa6.sin6_port;
	} else {
		memcpy(&sa4, sarea, sizeof(sa4));
		dport = sa4.sin_port;
		if (!sa4.sin_addr.s_addr) {
			pr_info("l2tp_write: missing source IPv4 address\n");
			return -EFAULT;		/* vendor -0xe */
		}
	}

	/* find the socket: per-vrf sockets match (vrf, destination port),
	 * otherwise the global sockets by (family, encap hint) */
	sock = NULL;
	read_lock_bh(&l2tp_vrf_lock);
	if (vrf_ifindex || dport) {
		struct l2tp_vrf_socket *vs;

		list_for_each_entry(vs, &l2tp_vrf_sockets, list) {
			if (vs->vrf_ifindex == vrf_ifindex &&
			    vs->port == dport) {
				sock = vs->sock;
				break;
			}
		}
	}
	read_unlock_bh(&l2tp_vrf_lock);
	if (!sock) {
		if (family == AF_INET6)
			sock = use_udp ? l2tp_udp6_socket : l2tp_ip6_socket;
		else
			sock = use_udp ? l2tp_udp4_socket : l2tp_ip4_socket;
	}
	if (!sock) {
		pr_info("l2tp_write: socket not found\n");
		return -EFAULT;
	}

	/* cmsg: source address + vrf ifindex (vendor IP_PKTINFO /
	 * IPV6_PKTINFO, vendor 0x101cf4 area) */
	memset(cm, 0, sizeof(cm));
	if (family == AF_INET6) {
		cmh->cmsg_len = CMSG_LEN(sizeof(*p6i));
		cmh->cmsg_level = SOL_IPV6;
		cmh->cmsg_type = IPV6_PKTINFO;
		p6i = (struct in6_pktinfo *)CMSG_DATA(cmh);
		p6i->ipi6_addr = sa6.sin6_addr;
		p6i->ipi6_ifindex = vrf_ifindex;
	} else {
		cmh->cmsg_len = CMSG_LEN(sizeof(*pki));
		cmh->cmsg_level = SOL_IP;
		cmh->cmsg_type = IP_PKTINFO;
		pki = (struct in_pktinfo *)CMSG_DATA(cmh);
		pki->ipi_spec_dst = sa4.sin_addr;
		pki->ipi_ifindex = vrf_ifindex;
	}

	iov_iter_ubuf(&iter, ITER_SOURCE, (void __user *)buf + 5 + sa_len,
		      data_len);
	if (family == AF_INET6) {
		msg.msg_name = &sa6;
		msg.msg_namelen = sizeof(sa6);
	} else {
		msg.msg_name = &sa4;
		msg.msg_namelen = sizeof(sa4);
	}
	msg.msg_control = cm;
	msg.msg_controllen = CMSG_SPACE(family == AF_INET6 ?
					 sizeof(*p6i) : sizeof(*pki));
	msg.msg_iter = iter;

	ret = sock_sendmsg(sock, &msg);
	if (ret < 0 && net_ratelimit()) {
		pr_info("l2tp_write: sock_sendmsg failed with %d (%s)\n",
			ret, use_udp ? "udp" : "ip");
	}
	return count;
}

/* --------------------------------------------------------------------- */
/* ioctls (vendor l2tp_ioctl 0x1015a0)                                   */

static long l2tp_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct l2tp_add_arg add;
	u32 vrf_ifindex;
	struct socket *sock;
	u32 id, tmp[4];
	int ret;

	switch (cmd) {
	case L2TP_IOCADD:
		if (copy_from_user(&add, (void __user *)arg, sizeof(add))) {
			pr_info("l2tp_ioctl: add failed to copy arg\n");
			return -EFAULT;
		}
		sock = l2tp_find_socket(&add, &vrf_ifindex);
		if (!sock) {
			pr_info("l2tp_add_channel: socket not found\n");
			return -ENOENT;
		}
		ret = l2tp_add_channel(&add, sock, vrf_ifindex);
		if (ret < 0)
			return ret;
		l2tp_route_refresh(&add, vrf_ifindex, sock);
		add.address_family = ret;
		if (copy_to_user((void __user *)arg, &add, sizeof(add))) {
			pr_info("l2tp_ioctl: add failed to write result\n");
			l2tp_del_channel(ret);
			return -EFAULT;
		}
		return 0;

	case L2TP_IOCADD_ETH:
		if (copy_from_user(&add, (void __user *)arg, sizeof(add))) {
			pr_info("l2tp_ioctl: add (eth) failed to copy arg\n");
			return -EFAULT;
		}
		sock = l2tp_find_socket(&add, &vrf_ifindex);
		if (!sock) {
			pr_info("l2tp_add_ethchan: socket not found\n");
			return -ENOENT;
		}
		ret = l2tp_add_ethchan(&add, sock, vrf_ifindex);
		if (ret < 0)
			return ret;
		l2tp_route_refresh(&add, vrf_ifindex, sock);
		add.address_family = ret;
		if (copy_to_user((void __user *)arg, &add, sizeof(add))) {
			pr_info("l2tp_ioctl: add (eth) failed to write result\n");
			l2tp_del_channel(ret);
			return -EFAULT;
		}
		return 0;

	case L2TP_IOCDEL:
		if (get_user(id, (u32 __user *)arg)) {
			pr_info("l2tp_ioctl: del failed to copy arg\n");
			return -EFAULT;
		}
		return l2tp_del_channel(id);

	case L2TP_IOCGETIDLE:
		if (copy_from_user(&add, (void __user *)arg, 0xc)) {
			pr_info("l2tp_ioctl: get idle (eth) failed to copy arg\n");
			return -EFAULT;
		}
		id = add.address_family;
		if (l2tp_eth_getidle((u32 *)&add) != 0)
			return -ENODEV;
		if (copy_to_user((void __user *)arg, &add, 0xc)) {
			pr_info("l2tp_ioctl: add (eth) failed to write result\n");
			return -EFAULT;
		}
		return 0;

	case L2TP_IOCVRF_ADD:
		if (copy_from_user(tmp, (void __user *)arg, sizeof(tmp))) {
			pr_info("l2tp_ioctl: failed to copy arg (L2TP_IOCVRF_ADD)\n");
			return -EFAULT;
		}
		ret = l2tp_vrf_add(tmp[0], tmp[1], tmp[2]);
		if (copy_to_user((void __user *)arg, tmp, 0x10))
			return -EFAULT;
		return ret;

	case L2TP_IOCVRF_DEL:
		if (copy_from_user(tmp, (void __user *)arg, sizeof(tmp))) {
			pr_info("l2tp_ioctl: failed to copy arg (L2TP_IOCVRF_DEL)\n");
			return -EFAULT;
		}
		return l2tp_vrf_del(tmp[0], tmp[1], (__force __be16)tmp[2]);

	default:
		pr_info("l2tp_ioctl: unknown ioctl %d\n", cmd);
		return -EIO;			/* vendor -5 */
	}
}

/* l2tp_eth_getidle - vendor 0x104538.
 * arg (0x0c bytes): in: [0] ethchan id; out: [1] rx idle, [2] tx idle. */
static int l2tp_eth_getidle(u32 *id)
{
	u32 sid = id[0];
	int i;
	struct l2tp_channel *found = NULL;

	read_lock_bh(&l2tp_ses_lock);
	for (i = 0; i < L2TP_HLIST_SIZE && !found; i++) {
		struct l2tp_channel *ch;

		hlist_for_each_entry(ch, &ses_table[i], ses_hash) {
			if (ch->arg.wire_type == L2TP_CH_ETHER &&
			    sid == ch->arg.local_sesid) {
				found = ch;
				break;
			}
		}
	}
	if (found) {
		id[2] = jiffies - found->stats->tx_jiffies;
		id[1] = jiffies - found->stats->rx_jiffies;
	}
	read_unlock_bh(&l2tp_ses_lock);
	if (!found) {
		pr_info("l2tp_eth_getidle: could not find channel %d\n", sid);
		return -ENODEV;
	}
	return 0;
}

static const struct file_operations l2tp_fops = {
	.owner		= THIS_MODULE,
	.open		= l2tp_open,
	.release	= l2tp_release,
	.poll		= l2tp_poll,
	.read		= l2tp_read,
	.write		= l2tp_write,
	.unlocked_ioctl = l2tp_ioctl,
};

static struct miscdevice l2tp_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "l2tp",
	.fops	= &l2tp_fops,
};

/* --------------------------------------------------------------------- */
/* socket receive path                                                   */

/*
 * l2tp_queue_local - vendor FUN_00100e40 0x100e40.
 * Control packets are queued for /dev/l2tp readers, tagged with the
 * originating socket at skb->cb + 8 (vendor skb+0x28).
 */
static void l2tp_queue_local(struct sock *sk, struct sk_buff *skb)
{
	struct socket *sock = sk->sk_socket;

	if (!sock) {
		pr_info("l2tp_queue_local: dropping, because no sk_socket\n");
		kfree_skb(skb);
		return;
	}
	memcpy(skb->cb + 8, &sock, sizeof(sock));

	spin_lock_bh(&l2tp_local_lock);
	if (l2tp_opened) {
		__skb_queue_tail(&l2tp_local_queue, skb);
		spin_unlock_bh(&l2tp_local_lock);
		wake_up_interruptible(&l2tp_waitqueue);
		return;
	}
	spin_unlock_bh(&l2tp_local_lock);
	pr_info("l2tp_queue_local: dropping, because no listener\n");
	kfree_skb(skb);
}

/*
 * l2tp_llrcv_ip_hdr - vendor 0x101090.
 * L2TPv3 over raw IP: hdr points at the 4-byte session id.
 * Returns 1 for a data packet, 0 when the packet was queued locally,
 * -1 on a short frame.
 */
static int l2tp_llrcv_ip_hdr(struct sock *sk, struct sk_buff *skb,
			     const u8 *hdr, u32 *session, u32 *tunnel,
			     int *len)
{
	*session = *(const u32 *)hdr;
	if (*session == 0) {
		/* session 0 = control (vendor: queue and stop) */
		skb_pull(skb, hdr - skb->data);
		l2tp_queue_local(sk, skb);
		return 0;
	}
	*tunnel = 0;
	*len -= 4;
	return 1;
}

/*
 * l2tp_llrcv_udp_hdr - vendor 0x100ef0.
 * hdr points at the L2TP header (the UDP header was already consumed
 * by the caller when coming from the data_ready path).  Handles
 * L2TPv2 (RFC 2661) and L2TPv3 (RFC 3931) over UDP; control packets
 * (T bit) are queued locally.
 *
 *   v2: [T|L|S|O|P (1)][Ver (1)][len?(2)][TID(2)][SID(2)][Ns/Nr?(4)]
 *   v3: [flags 00][ver 03][pad (2)][SID(4)][cookie]
 */
static int l2tp_llrcv_udp_hdr(struct sock *sk, struct sk_buff *skb,
			      const u8 *hdr, u32 *session, u32 *tunnel,
			      int *len)
{
	u32 t = *(const u32 *)hdr;
	u32 flags = t & 0xff;
	u32 ver = (t >> 8) & 0xf;
	const u8 *ids;
	int rest = *len;

	if (flags & 0x80) {			/* T bit: control packet */
		skb_pull(skb, hdr - skb->data);
		l2tp_queue_local(sk, skb);
		return 0;
	}

	if (ver - 2 > 1) {
		pr_info("l2tp_llrcv_udp_hdr: bad version %d\n", ver);
		return -1;
	}

	rest -= 2;				/* flags + ver */
	if (ver == 2) {
		if (flags & 0x40) {		/* L bit: length field */
			u16 l2len;

			if (rest < 2) {
				pr_info("l2tp_llrcv_udp_hdr: no length field\n");
				return -1;
			}
			l2len = (hdr[2] << 8) | hdr[3];
			if (skb->len - 8 < l2len) {
				pr_info("l2tp_llrcv_udp_hdr: truncated message?\n");
				return -1;
			}
			ids = hdr + 4;
			rest -= 2;
		} else {
			ids = hdr + 2;
		}
		if (rest < 4) {
			pr_info("l2tp_llrcv_udp_hdr: no ids\n");
			return -1;
		}
		*tunnel = *(const u16 *)ids;		/* BE16, raw */
		*session = *(const u16 *)(ids + 2);
		rest -= 4;
		if (flags & 0x10) {		/* S bit: Ns/Nr */
			if (rest < 4) {
				pr_info("l2tp_llrcv_udp_hdr: no seq fields\n");
				return -1;
			}
			rest -= 4;
		}
		if (flags & 0x02) {		/* O bit: offset padding */
			u16 off;
			const u8 *p = ids + (flags & 0x10 ? 8 : 4);

			if (rest < 2) {
				pr_info("l2tp_llrcv_udp_hdr: no offset size\n");
				return -1;
			}
			off = (p[0] << 8) | p[1];
			if (off > rest - 2) {
				pr_info("l2tp_llrcv_udp_hdr: padding too big\n");
				return -1;
			}
			rest -= 2 + off;
		}
	} else {
		/* L2TPv3 over UDP */
		rest -= 4;			/* flags/ver/pad */
		if (rest < 4) {
			pr_info("l2tp_llrcv_udp_hdr: no ids\n");
			return -1;
		}
		*session = *(const u32 *)(hdr + 4);
		*tunnel = 0;
		rest -= 4;
	}

	*len = rest;
	return 1;
}

/*
 * l2tp_lockless_rcv_common - vendor FUN_00100b08 0x100b08.
 * Shared body of the sk_backlog_rcv handlers: linearise, run the
 * header parser, strip the transport headers and dispatch to
 * l2tp_receive().
 */
static void l2tp_lockless_rcv_common(struct sock *sk, struct sk_buff *skb,
				     unsigned int hdroff,
				     int (*parser)(struct sock *sk,
						   struct sk_buff *skb,
						   const u8 *hdr,
						   u32 *session,
						   u32 *tunnel, int *len))
{
	u32 session = 0, tunnel = 0;
	int len, ret;

	if (skb_is_nonlinear(skb) &&
	    __pskb_pull_tail(skb, skb->data_len) == NULL)
		goto drop;

	if (skb->len < hdroff) {
		pr_info("l2tp_lockless_rcv: short frame, dropping\n");
		goto drop;
	}

	len = skb->len - hdroff;
	if ((u32)len <= 5) {
		pr_info("l2tp_lockless_rcv: short frame!\n");
		goto drop;
	}

	ret = parser(sk, skb, skb->data + hdroff, &session, &tunnel, &len);
	if (ret < 0)
		goto drop;
	if (ret == 0)
		return;			/* queued as control message */

	skb_pull(skb, skb->len - len);

	/* detach like the vendor did: orphan, drop the dst, release the
	 * conntrack reference (vendor 0x100b08 tail) */
	skb_orphan(skb);
	skb_dst_drop(skb);
	nf_reset_ct(skb);

	l2tp_receive(session, tunnel, skb);
	return;

drop:
	kfree_skb(skb);
}

/* l2tp_lockless_rcv_ip - vendor 0x100cb0 (backlog rcv, IPv4 raw). */
static int l2tp_lockless_rcv_ip(struct sock *sk, struct sk_buff *skb)
{
	l2tp_lockless_rcv_common(sk, skb, 0x14, l2tp_llrcv_ip_hdr);
	return 0;
}

/* l2tp_lockless_rcv_ip6 - vendor 0x100c88 (backlog rcv, IPv6 raw). */
static int l2tp_lockless_rcv_ip6(struct sock *sk, struct sk_buff *skb)
{
	l2tp_lockless_rcv_common(sk, skb, 0, l2tp_llrcv_ip_hdr);
	return 0;
}

/* l2tp_lockless_rcv_udp - vendor 0x100d5c (backlog rcv, UDP). */
static int l2tp_lockless_rcv_udp(struct sock *sk, struct sk_buff *skb)
{
	l2tp_lockless_rcv_common(sk, skb, 8, l2tp_llrcv_udp_hdr);
	return 0;
}

/*
 * COMPAT: the vendor called skb_recv_datagram(sk, 0, noblock=1, &err) with
 * the 5.6 signature.  6.18 folded noblock into the flags word as
 * MSG_DONTWAIT, so the same "never block" semantics is expressed there.
 */
static struct sk_buff *l2tp_dequeue_datagram(struct sock *sk, int *err)
{
	return skb_recv_datagram(sk, MSG_DONTWAIT, err);
}

/*
 * ADAPTED: the vendor called the 5.6 __skb_recv_udp(), which returned
 * datagrams with the UDP header consumed.  6.18's __skb_recv_udp()
 * keeps the header, so the dequeued skb is pulled here and the common
 * receiver runs with hdroff = 0.
 */
static struct sk_buff *l2tp_dequeue_udp(struct sock *sk, int *err)
{
	struct sk_buff *skb;
	int off = 0;

	skb = __skb_recv_udp(sk, MSG_DONTWAIT, &off, err);
	if (skb)
		__skb_pull(skb, sizeof(struct udphdr));
	return skb;
}

/* FUN_00100560 - common data_ready body: dequeue one datagram and hand
 * it to the backlog-style handler (vendor prints the error and loops
 * on anything but EAGAIN). */
static void l2tp_data_ready_common(struct sock *sk,
				    int (*recv)(struct sock *sk,
						struct sk_buff *skb),
				    struct sk_buff *(*dequeue)(struct sock *sk,
							       int *err))
{
	struct sk_buff *skb;
	int err;

	for (;;) {
		err = 0;
		skb = dequeue(sk, &err);
		if (skb) {
			recv(sk, skb);
			return;
		}
		if (err == -EAGAIN)
			break;
		/* vendor printed and looped on hard errors; a sticky
		 * sk_err would spin forever, so stop after one pass */
		pr_info("l2tp_data_ready: dequeue error %d\n", err);
		sk->sk_err = 0;
		break;
	}
	pr_info("l2tp_data_ready: EAGAIN\n");
}

/* l2tp_data_ready_ip / _ip6 - vendor 0x1005d8 / 0x1005e8. */
static void l2tp_data_ready_ip(struct sock *sk)
{
	l2tp_data_ready_common(sk, l2tp_lockless_rcv_ip,
			       l2tp_dequeue_datagram);
}

static void l2tp_data_ready_ip6(struct sock *sk)
{
	l2tp_data_ready_common(sk, l2tp_lockless_rcv_ip6,
			       l2tp_dequeue_datagram);
}

/* l2tp_data_ready_udp4 / _udp6 - vendor 0x100cd8 / 0x100d58. */
static void l2tp_data_ready_udp(struct sock *sk)
{
	l2tp_data_ready_common(sk, l2tp_lockless_rcv_udp, l2tp_dequeue_udp);
}

/* --------------------------------------------------------------------- */
/* receive dispatch (vendor l2tp_receive 0x103e00)                        */

/*
 * l2tp_receive - dispatch a parsed L2TP data packet to its channel.
 * Hash and match rule are identical to the vendor:
 *   bucket = (session + tunnel) & 0xfff
 *   match  = ch->arg.local_sesid == session &&
 *            ch->arg.local_tunid == tunnel
 * L2TPv3 cookies are verified against the channel's local cookie.
 */
static void l2tp_receive(u32 session, u32 tunnel, struct sk_buff *skb)
{
	struct l2tp_channel *ch;
	struct hlist_head *head;
	bool found = false;

	/* vendor: non-linear skbs are copied before delivery */
	if (skb_is_nonlinear(skb)) {
		struct sk_buff *nskb = skb_copy(skb, GFP_ATOMIC);

		kfree_skb(skb);
		skb = nskb;
		if (!skb)
			return;
	}

	read_lock_bh(&l2tp_ses_lock);
	head = &ses_table[l2tp_ses_hash(session, tunnel)];
	hlist_for_each_entry(ch, head, ses_hash) {
		if (ch->magic == 0)
			continue;
		if (ch->arg.local_sesid != session ||
		    ch->arg.local_tunid != tunnel)
			continue;
		found = true;

		/* cookie check for L2TPv3 (tunnel id 0) */
		if (tunnel == 0 && ch->arg.local_cookie_size) {
			u32 ck = ch->arg.local_cookie_size;

			if (skb->len < ck) {
				if (net_ratelimit())
					pr_info("handle_l2tpv3_cookie: invalid session packet received (too small), ses %u -> %u\n",
						l2tp_bswap32(ch->arg.local_sesid),
						l2tp_bswap32(ch->arg.remote_sesid));
				goto drop;
			}
			if (memcmp(skb->data, ch->arg.local_cookie, ck) != 0) {
				if (net_ratelimit())
					pr_info("handle_l2tpv3_cookie: invalid cookie for ses %u -> %u, dropping\n",
						l2tp_bswap32(ch->arg.local_sesid),
						l2tp_bswap32(ch->arg.remote_sesid));
				goto drop;
			}
			skb_pull(skb, ck);
		}
		break;
	}
	if (found) {
		read_unlock_bh(&l2tp_ses_lock);
		ch->recv(ch, skb);
		return;
	}
	read_unlock_bh(&l2tp_ses_lock);

	if (net_ratelimit()) {
		if (tunnel == 0)
			pr_info("l2tp_receive: no channel for session %u (L2TPv3)\n",
				l2tp_bswap32(session));
		else
			pr_info("l2tp_receive: no channel for %u:%u (L2TPv2)\n",
				l2tp_bswap32(session) & 0xffff,
				l2tp_bswap32(tunnel) & 0xffff);
	}
drop:
	kfree_skb(skb);
}

/* l2tp_receive_ppp - vendor 0x102534. */
static void l2tp_receive_ppp(struct l2tp_channel *ch, struct sk_buff *skb)
{
	if (skb->len > 2 && skb->data[0] == 0xff && skb->data[1] == 0x03)
		skb_pull(skb, 2);
	ppp_input(&ch->ppp_chan, skb);
}

/* l2tp_receive_ether - vendor 0x102be4. */
static void l2tp_receive_ether(struct l2tp_channel *ch, struct sk_buff *skb)
{
	struct net_device *dev = ch->dev;
	struct net *from = skb->dev ? dev_net(skb->dev) : NULL;
	struct net *to = dev_net(dev);

	skb->dev = dev;
	if (ch->arg.l2spec && skb->len > 4)
		skb_pull(skb, 4);
	skb->protocol = eth_type_trans(skb, dev);
	ch->stats->rx_jiffies = jiffies;
	skb_scrub_packet(skb, from != to);
	/* COMPAT: netif_rx_ni() was removed after 5.6; netif_rx() is the
	 * portable replacement. */
	netif_rx(skb);
	l2tp_stat_add(skb->len, &ch->stats->rx_bytes);
	l2tp_stat_add(1, &ch->stats->rx_packets);
}

/* --------------------------------------------------------------------- */
/* transmit path                                                         */

/*
 * l2tp_nf_hook_out - vendor FUN_001028b8 0x1028b8.
 * Runs the NF_INET_LOCAL_OUT hook chain (netfilter/fasttrack sees the
 * L2TP packets) and calls dst_output() when the chain accepts.
 */
static void l2tp_nf_hook_out(int family, struct net *net,
			     struct sk_buff *skb)
{
	struct nf_hook_state state = {
		.hook	= NF_INET_LOCAL_OUT,
		.pf	= family == AF_INET6 ? NFPROTO_IPV6 : NFPROTO_IPV4,
		.net	= net,
		.sk	= NULL,
		.in	= NULL,
		.out	= NULL,
		.okfn	= dst_output,
	};
	struct nf_hook_entries *e;
	int ret = 0;

	rcu_read_lock();
	if (family == AF_INET6)
		e = rcu_dereference(net->nf.hooks_ipv6[NF_INET_LOCAL_OUT]);
	else
		e = rcu_dereference(net->nf.hooks_ipv4[NF_INET_LOCAL_OUT]);
	if (e && e->num_hook_entries)
		ret = nf_hook_slow(skb, &state, e, 0);
	rcu_read_unlock();
	if (ret != 1)
		return;				/* consumed or dropped */
	dst_output(net, NULL, skb);
}

/*
 * lookup_rt - vendor 0x102cc8.
 * Caches one IPv4 route per channel for 100 jiffies, resolving the
 * gateway MAC through the ARP table so the fast xmit can write the
 * Ethernet header directly.
 *
 * ADAPTED: the vendor walked the neighbour hash by hand
 * (FUN_00102114 with arp_hashfn/neigh_key_eq32); the exported
 * neigh_lookup() does the same under the table lock.
 */
static struct l2tp_rt *lookup_rt(struct l2tp_channel *ch,
				 struct net_device *self_dev)
{
	struct l2tp_rt *rt = ch->rt;

	for (;;) {
		if (!rt)
			goto fresh;
		if (time_before(jiffies, rt->expires + 100) && rt->dst &&
		    dst_check(rt->dst, 0) == rt->dst)
			return rt;
		rt = xchg(&ch->rt, NULL);
		if (!rt)
			goto fresh;
		l2tp_rt_free(rt);
fresh:
	{
		struct flowi4 fl4 = {
			.flowi4_oif	= ch->vrf_ifindex,
			.saddr		= ch->arg.local_addr4,
			.daddr		= ch->arg.remote_addr4,
			.flowi4_proto	= ch->arg.encap == L2TP_ENCAP_V3_IP ?
						L2TP_IP_PROTO : IPPROTO_UDP,
		};
		struct rtable *rtable;
		struct neighbour *n = NULL;
		u32 key;

		if (ch->arg.encap != L2TP_ENCAP_V3_IP) {
			__be16 sport = ch->arg.local_port;

			if (!sport)
				sport = inet_sk(udp_sock(ch))->inet_sport;
			fl4.fl4_sport = sport;
			fl4.fl4_dport = ch->arg.remote_port;
		}

		rtable = ip_route_output_flow(&init_net, &fl4,
					      udp_sock(ch));
		if (IS_ERR_OR_NULL(rtable)) {
			if (net_ratelimit())
				pr_info("lookup_rt: xfrm_lookup error\n");
			return NULL;
		}
		if (rtable->dst.dev == self_dev) {
			pr_info("l2tp: routed back to self\n");
			dst_release(&rtable->dst);
			return NULL;
		}

		rt = kmalloc(sizeof(*rt), GFP_ATOMIC);
		if (!rt) {
			if (net_ratelimit())
				pr_info("lookup_rt: out of memory! \n");
			dst_release(&rtable->dst);
			return NULL;
		}
		memset(rt, 0, sizeof(*rt));
		rt->dst = &rtable->dst;
		rt->saddr = fl4.saddr;
		rt->daddr = fl4.daddr;
		rt->expires = jiffies;

		/* resolve the gateway MAC unless the output device is
		 * point-to-point (vendor 0x102e00 area) */
		if (rtable->dst.dev &&
		    !(rtable->dst.dev->flags &
		      (IFF_LOOPBACK | IFF_POINTOPOINT))) {
			key = rt->daddr;
			n = neigh_lookup(&arp_tbl, &key, rtable->dst.dev);
			if (n && (n->nud_state & 0xda)) {
				n->used = jiffies;
				rt->ha_valid = 1;
				ether_addr_copy(rt->ha, n->ha);
			}
			if (n)
				neigh_release(n);
		}

		/* publish; free whatever a concurrent lookup installed */
		l2tp_rt_free(xchg(&ch->rt, rt));
		return rt;
	}
	}
}

/*
 * lookup_rt6 - vendor 0x103308.
 * Same caching for IPv6; the flow template built at add-channel time
 * (l2tp_build_v6_flow) is reused so the kernel-selected source
 * address is captured in rt->fl6.
 */
static struct l2tp_rt *lookup_rt6(struct l2tp_channel *ch,
				   struct net_device *self_dev)
{
	struct l2tp_rt *rt = ch->rt;

	for (;;) {
		if (!rt)
			goto fresh;
		if (rt->dst6 && time_before(jiffies, rt->expires + 100) &&
		    dst_check(rt->dst6, 0) == rt->dst6)
			return rt;
		rt = xchg(&ch->rt, NULL);
		if (!rt)
			goto fresh;
		l2tp_rt_free(rt);
fresh:
	{
		struct dst_entry *dst;
		struct neighbour *n = NULL;
		struct flowi6 fl6 = ch->fl6;
		const void *key;

		if (ch->arg.encap != L2TP_ENCAP_V3_IP)
			fl6.uli.ports.sport =
				inet_sk(udp_sock(ch))->inet_sport;

		dst = ip6_dst_lookup_flow(sock_net(udp_sock(ch)),
					  udp_sock(ch), &fl6, NULL);
		if (IS_ERR_OR_NULL(dst)) {
			if (net_ratelimit())
				pr_info("lookup_rt6: xfrm_lookup error\n");
			return NULL;
		}
		if (dst->dev == self_dev) {
			pr_info("lookup_rt6: routed back to self (ipv6)\n");
			dst_release(dst);
			return NULL;
		}

		rt = kmalloc(sizeof(*rt), GFP_ATOMIC);
		if (!rt) {
			if (net_ratelimit())
				pr_info("lookup_rt6: out of memory! \n");
			dst_release(dst);
			return NULL;
		}
		memset(rt, 0, sizeof(*rt));
		rt->dst6 = dst;
		rt->fl6 = fl6;		/* kernel-updated source address */
		rt->expires = jiffies;

		/* neighbour key: the route gateway when present, else the
		 * channel's remote address (vendor 0x1033a4 area) */
		if (dst->dev) {
			struct rt6_info *rt6 = dst_rt6_info(dst);

			if (rt6 && !ipv6_addr_any(&rt6->rt6i_gateway))
				key = &rt6->rt6i_gateway;
			else
				key = &ch->fl6.daddr;
			n = neigh_lookup(&nd_tbl, key, dst->dev);
			if (n) {
				n->used = jiffies;
				rt->ha_valid = 1;
				ether_addr_copy(rt->ha, n->ha);
			}
			if (n)
				neigh_release(n);
		}

		l2tp_rt_free(xchg(&ch->rt, rt));
		return rt;
	}
	}
}

/* --------------------------------------------------------------------- */
/* L2TP header builders (vendor *_header_prep functions)                 */

/*
 * l2tp_xmit_ip_header_prep - vendor 0x102364.
 * L2TPv3 over IP proto 0x73 for PPP channels:
 *   [remote session id (4)][remote cookie][PPP HDLC ff 03]
 */
static void l2tp_xmit_ip_header_prep(struct sk_buff *skb,
				     struct l2tp_channel *ch, void *iph)
{
	u32 *p = l2tp_ch_isip4(ch) ? (u32 *)((u8 *)iph + 0x14)
				   : (u32 *)((u8 *)iph + 0x28);

	*p = ch->arg.remote_sesid;
	if (!ch->arg.remote_cookie_size) {
		*(u16 *)(p + 1) = 0x03ff;		/* ff 03 */
		return;
	}
	memcpy(p + 1, ch->arg.remote_cookie, ch->arg.remote_cookie_size);
	*(u16 *)((u8 *)(p + 1) + (ch->arg.remote_cookie_size & ~3)) = 0x03ff;
}

/*
 * l2tpeth_xmit_ip_header_prep - vendor 0x1023cc.
 * Same for ethernet pseudowires, plus the optional 4-byte offset word
 * after the cookie.
 */
static void l2tpeth_xmit_ip_header_prep(struct sk_buff *skb,
					struct l2tp_channel *ch, void *iph)
{
	u32 *p = l2tp_ch_isip4(ch) ? (u32 *)((u8 *)iph + 0x14)
				   : (u32 *)((u8 *)iph + 0x28);
	u32 *dest = p + 1;

	*p = ch->arg.remote_sesid;
	if (ch->arg.remote_cookie_size) {
		memcpy(dest, ch->arg.remote_cookie,
		       ch->arg.remote_cookie_size);
		dest = (u32 *)((u8 *)dest +
			       (ch->arg.remote_cookie_size & ~3));
	}
	if (ch->arg.l2spec)
		*dest = 0;
}

/* UDP checksum over [udp header .. end of data] (shared by preps). */
static __be16 l2tp_udp_csum(struct sk_buff *skb, struct l2tp_channel *ch,
			    void *iph)
{
	u32 udplen = skb->len - (l2tp_ch_isip4(ch) ? 0x14 : 0x28);
	void *udp = (u8 *)iph + (l2tp_ch_isip4(ch) ? 0x14 : 0x28);
	__wsum sum;

	sum = csum_partial(udp, udplen, 0);
	if (l2tp_ch_isip4(ch)) {
		u32 csum = csum_tcpudp_nofold(((struct iphdr *)iph)->saddr,
					      ((struct iphdr *)iph)->daddr,
					      udplen, IPPROTO_UDP, sum);
		return ~csum_fold(csum);
	}
	return csum_ipv6_magic(&((struct ipv6hdr *)iph)->saddr,
			       &((struct ipv6hdr *)iph)->daddr,
			       udplen, IPPROTO_UDP, sum);
}

/*
 * l2tp_xmit_udp_header_prep - vendor 0x1029b0.
 * L2TPv2 over UDP for PPP channels:
 *   [UDP][hdr 00 02][TID(2)][SID(2)][HDLC ff 03]
 */
static void l2tp_xmit_udp_header_prep(struct sk_buff *skb,
				      struct l2tp_channel *ch, void *iph)
{
	u8 *udp = (u8 *)iph + (l2tp_ch_isip4(ch) ? 0x14 : 0x28);
	__be16 sport = ch->arg.local_port;
	u32 udplen = skb->len - (l2tp_ch_isip4(ch) ? 0x14 : 0x28);

	if (!sport)
		sport = inet_sk(udp_sock(ch))->inet_sport;
	*(u16 *)udp = sport;
	*(u16 *)(udp + 2) = ch->arg.remote_port;
	*(u16 *)(udp + 4) = htons(udplen);
	*(u32 *)(udp + 6) = 0x02000000;		/* csum 0 + hdr 00 02 */
	*(u16 *)(udp + 10) = ch->arg.remote_tunid & 0xffff;
	*(u16 *)(udp + 12) = ch->arg.remote_sesid & 0xffff;
	*(u16 *)(udp + 14) = 0x03ff;
	*(u16 *)(udp + 6) = l2tp_udp_csum(skb, ch, iph);
}

/*
 * l2tp_xmit_udp3_header_prep - vendor 0x102ab4.
 * L2TPv3 over UDP for PPP channels:
 *   [UDP][flags 00 ver 03][SID(4)][remote cookie][HDLC ff 03]
 */
static void l2tp_xmit_udp3_header_prep(struct sk_buff *skb,
				       struct l2tp_channel *ch, void *iph)
{
	u8 *udp = (u8 *)iph + (l2tp_ch_isip4(ch) ? 0x14 : 0x28);
	__be16 sport = ch->arg.local_port;
	u32 udplen = skb->len - (l2tp_ch_isip4(ch) ? 0x14 : 0x28);
	u8 *p;

	if (!sport)
		sport = inet_sk(udp_sock(ch))->inet_sport;
	*(u16 *)udp = sport;
	*(u16 *)(udp + 2) = ch->arg.remote_port;
	*(u16 *)(udp + 4) = htons(udplen);
	*(u32 *)(udp + 6) = 0x03000000;		/* csum 0 + flags 00 ver 03 */
	*(u32 *)(udp + 12) = ch->arg.remote_sesid;
	p = udp + 16;
	if (ch->arg.remote_cookie_size) {
		memcpy(p, ch->arg.remote_cookie, ch->arg.remote_cookie_size);
		p += ch->arg.remote_cookie_size & ~1;
	}
	*(u16 *)p = 0x03ff;
	*(u16 *)(udp + 6) = l2tp_udp_csum(skb, ch, iph);
}

/*
 * l2tpeth_xmit_udp3_header_prep - vendor 0x1026a0.
 * L2TPv3 over UDP for ethernet pseudowires (the optional offset word
 * replaces the PPP HDLC header).
 */
static void l2tpeth_xmit_udp3_header_prep(struct sk_buff *skb,
					  struct l2tp_channel *ch, void *iph)
{
	u8 *udp = (u8 *)iph + (l2tp_ch_isip4(ch) ? 0x14 : 0x28);
	u32 udplen = skb->len - (l2tp_ch_isip4(ch) ? 0x14 : 0x28);
	u8 *p;

	*(u16 *)udp = inet_sk(udp_sock(ch))->inet_sport;
	*(u16 *)(udp + 2) = ch->arg.remote_port;
	*(u16 *)(udp + 4) = htons(udplen);
	*(u32 *)(udp + 6) = 0x03000000;
	*(u32 *)(udp + 12) = ch->arg.remote_sesid;
	p = udp + 16;
	if (ch->arg.remote_cookie_size) {
		memcpy(p, ch->arg.remote_cookie, ch->arg.remote_cookie_size);
		p += ch->arg.remote_cookie_size & ~1;
	}
	if (ch->arg.l2spec)
		*(u32 *)p = 0;
	*(u16 *)(udp + 6) = l2tp_udp_csum(skb, ch, iph);
}

/* --------------------------------------------------------------------- */
/* ppp channel transmit (vendor l2tp_xmit 0x102f30 / l2tp_xmit6 0x103528) */

static int l2tp_xmit(struct ppp_channel *chan, struct sk_buff *skb);
static int l2tp_xmit6(struct ppp_channel *chan, struct sk_buff *skb);

static const struct ppp_channel_ops l2tp_ppp_ops4 = {
	.start_xmit	= l2tp_xmit,
};

static const struct ppp_channel_ops l2tp_ppp_ops6 = {
	.start_xmit	= l2tp_xmit6,
};

/* l2tp_xmit - vendor 0x102f30: L2TP xmit for IPv4 tunnels. */
static int l2tp_xmit(struct ppp_channel *chan, struct sk_buff *skb)
{
	struct l2tp_channel *ch = chan->private;
	struct l2tp_rt *rt;
	struct iphdr *iph;
	u32 overhead;

	if (ch->magic == 0) {
		pr_info("l2tp_xmit: channel not linked\n");
		goto drop;
	}

	/* ADAPTED (vendor FUN_00102198 0x102198): the vendor attempted a
	 * fallback through an xfrm dst on the skb when the route lookup
	 * failed; the reconstruction drops the frame instead.  The
	 * vendor's ppp_get_device() self-check is approximated with the
	 * cached ch->ppp_dev. */
	rt = lookup_rt(ch, ch->ppp_dev);
	if (!rt)
		goto drop;

	overhead = ch->hdr_overhead;
	if (overhead > skb_headroom(skb) || l2tp_skb_needs_copy(skb) ||
	    refcount_read(&skb->users) != 1) {
		struct sk_buff *nskb = skb_realloc_headroom(skb, overhead);

		if (!nskb) {
			pr_info("l2tp: failed to expand buffer\n");
			goto drop;
		}
		if (skb->sk)
			skb_set_owner_w(nskb, skb->sk);
		consume_skb(skb);
		skb = nskb;
	}

	skb_scrub_packet(skb, true);
	skb_push(skb, overhead);
	memset(skb->cb, 0, sizeof(skb->cb));
	skb_dst_set_noref(skb, rt->dst);
	skb->protocol = htons(ETH_P_IP);
	skb_reset_network_header(skb);

	iph = (struct iphdr *)skb->data;
	memset(iph, 0, sizeof(*iph));
	iph->version = 4;
	iph->ihl = 5;
	iph->tot_len = htons(skb->len);
	iph->ttl = 0x40;
	iph->protocol = ch->arg.encap == L2TP_ENCAP_V3_IP ?
			L2TP_IP_PROTO : IPPROTO_UDP;
	iph->saddr = rt->saddr;
	iph->daddr = rt->daddr;
	iph->id = ch->peer ? l2tp_next_ip_id(ch->peer) : 0;
	ip_send_check(iph);

	ch->hdr_prep(skb, ch, iph);

	l2tp_nf_hook_out(AF_INET, dev_net(rt->dst->dev), skb);
	return 0;

drop:
	kfree_skb(skb);
	return 0;
}

/* l2tp_xmit6 - vendor 0x103528: L2TP xmit for IPv6 tunnels. */
static int l2tp_xmit6(struct ppp_channel *chan, struct sk_buff *skb)
{
	struct l2tp_channel *ch = chan->private;
	struct l2tp_rt *rt;
	struct ipv6hdr *ip6h;
	u32 overhead;

	if (ch->magic == 0) {
		pr_info("l2tp_xmit: channel not linked\n");
		goto drop;
	}

	rt = lookup_rt6(ch, ch->ppp_dev);
	if (!rt)
		goto drop;

	overhead = ch->hdr_overhead + 0x14;
	if (overhead > skb_headroom(skb) || l2tp_skb_needs_copy(skb) ||
	    refcount_read(&skb->users) != 1) {
		struct sk_buff *nskb = skb_realloc_headroom(skb, overhead);

		if (!nskb) {
			pr_info("l2tp: failed to expand buffer\n");
			goto drop;
		}
		if (skb->sk)
			skb_set_owner_w(nskb, skb->sk);
		consume_skb(skb);
		skb = nskb;
	}

	skb_scrub_packet(skb, true);
	skb_push(skb, overhead);
	memset(skb->cb, 0, sizeof(skb->cb));
	skb_dst_set_noref(skb, rt->dst6);
	skb->protocol = htons(ETH_P_IPV6);
	skb_reset_network_header(skb);

	ip6h = (struct ipv6hdr *)skb->data;
	memset(ip6h, 0, sizeof(*ip6h));
	ip6h->version = 6;
	*(u16 *)&ip6h->flow_lbl[0] = (u16)ch->arg.local_sesid;
	ip6h->nexthdr = ch->arg.encap == L2TP_ENCAP_V3_IP ?
			L2TP_IP_PROTO : IPPROTO_UDP;
	ip6h->hop_limit = 0x40;
	/* source address as selected by the route lookup and cached in
	 * rt->fl6 (vendor read the same cached flow at rt+0x70) */
	memcpy(&ip6h->saddr, &rt->fl6.saddr, sizeof(ip6h->saddr));
	memcpy(&ip6h->daddr, &rt->fl6.daddr, sizeof(ip6h->daddr));
	ip6h->payload_len = htons(skb->len - sizeof(*ip6h));

	ch->hdr_prep(skb, ch, ip6h);

	l2tp_nf_hook_out(AF_INET6, dev_net(rt->dst6->dev), skb);
	return 0;

drop:
	kfree_skb(skb);
	return 0;
}

/* --------------------------------------------------------------------- */
/* l2tpeth netdev (vendor l2tpeth_* functions)                           */

static int l2tpeth_dev_open(struct net_device *dev);
static int l2tpeth_dev_close(struct net_device *dev);
static void l2tpeth_get_stats64(struct net_device *dev,
				struct rtnl_link_stats64 *stats);

static int l2tpeth_dev_changemtu(struct net_device *dev, int new_mtu)
{
	/* vendor: (mtu - 68) < 0xfbd, i.e. 68..4096 */
	if ((u32)(new_mtu - 0x44) >= 0xfbd)
		return -EINVAL;
	dev->mtu = new_mtu;
	return 0;
}

/*
 * l2tpeth_dev_changel2mtu - vendor 0x102270: the RouterOS netdev
 * framework calls this private op to set l2mtu (dev+0x22c) = 0xffff.
 * 6.18 has no such callback; kept for coverage and called from setup.
 */
static int l2tpeth_dev_changel2mtu(struct net_device *dev, int new_mtu)
{
	dev->l2mtu = 0xffff;
	return 0;
}

static const struct net_device_ops l2tpeth_netdev_ops = {
	.ndo_start_xmit		= l2tpeth_dev_xmit,
	.ndo_open		= l2tpeth_dev_open,
	.ndo_stop		= l2tpeth_dev_close,
	.ndo_get_stats64	= l2tpeth_get_stats64,
	.ndo_change_mtu		= l2tpeth_dev_changemtu,
};

static const struct net_device_ops l2tpeth_netdev_ops6 = {
	.ndo_start_xmit		= l2tpeth_dev_xmit6,
	.ndo_open		= l2tpeth_dev_open,
	.ndo_stop		= l2tpeth_dev_close,
	.ndo_get_stats64	= l2tpeth_get_stats64,
	.ndo_change_mtu		= l2tpeth_dev_changemtu,
};

/* l2tpeth_dev_setup / _setup6 - vendor 0x1025c8 / 0x10258c. */
static void l2tpeth_dev_setup(struct net_device *dev)
{
	ether_setup(dev);
	dev->netdev_ops = &l2tpeth_netdev_ops;
	dev->flags |= IFF_MULTICAST;		/* vendor |= 0x1000 */
	dev->needs_free_netdev = 1;		/* vendor dev+0x494 */
}

static void l2tpeth_dev_setup6(struct net_device *dev)
{
	ether_setup(dev);
	dev->netdev_ops = &l2tpeth_netdev_ops6;
	dev->flags |= IFF_MULTICAST;
	dev->needs_free_netdev = 1;
}

/* l2tpeth_dev_open / _close - vendor 0x10297c / 0x102948 (the vendor
 * toggled the first tx queue's XOFF bit at dev->_tx[0]+0x90). */
static int l2tpeth_dev_open(struct net_device *dev)
{
	netif_tx_start_all_queues(dev);
	return 0;
}

static int l2tpeth_dev_close(struct net_device *dev)
{
	netif_tx_stop_all_queues(dev);
	return 0;
}

/* l2tpeth_get_stats64 - vendor 0x102220. */
static void l2tpeth_get_stats64(struct net_device *dev,
				struct rtnl_link_stats64 *stats)
{
	struct l2tp_channel *ch = l2tpeth_priv(dev);
	const struct l2tpeth_stats *st = ch ? ch->stats : NULL;

	if (!st)
		return;
	stats->tx_bytes		= st->tx_bytes;
	stats->tx_packets	= st->tx_packets;
	stats->tx_dropped	= st->tx_dropped;
	stats->rx_bytes		= st->rx_bytes;
	stats->rx_packets	= st->rx_packets;
	stats->rx_errors	= st->rx_errors;
}

/* l2tpeth_dev_xmit - vendor 0x103100 (IPv4 tunnels). */
static netdev_tx_t l2tpeth_dev_xmit(struct sk_buff *skb,
				    struct net_device *dev)
{
	struct l2tp_channel *ch = l2tpeth_priv(dev);
	struct l2tp_rt *rt;
	u32 overhead;

	if (!ch || ch->magic == 0) {
		pr_info("l2tpeth_dev_xmit_skb: channel not linked\n");
		goto drop;
	}

	rt = lookup_rt(ch, ch->dev);
	if (!rt)
		goto drop;

	overhead = ch->hdr_overhead;
	if (overhead + 0x80 > skb_headroom(skb) || l2tp_skb_needs_copy(skb) ||
	    refcount_read(&skb->users) != 1) {
		struct sk_buff *nskb =
			skb_realloc_headroom(skb, overhead + 0x80);

		if (!nskb) {
			pr_info("l2tpeth_dev_xmit_skb: failed to expand buffer\n");
			goto drop;
		}
		if (skb->sk)
			skb_set_owner_w(nskb, skb->sk);
		consume_skb(skb);
		skb = nskb;
	}

	skb_scrub_packet(skb, true);
	skb_push(skb, overhead);
	memset(skb->cb, 0, sizeof(skb->cb));
	skb_dst_set_noref(skb, rt->dst);
	skb->protocol = htons(ETH_P_IP);
	skb_reset_network_header(skb);

	{
		struct iphdr *iph = (struct iphdr *)skb->data;

		memset(iph, 0, sizeof(*iph));
		iph->version = 4;
		iph->ihl = 5;
		iph->tot_len = htons(skb->len);
		iph->ttl = 0x40;
		iph->protocol = ch->arg.encap == L2TP_ENCAP_V3_IP ?
				L2TP_IP_PROTO : IPPROTO_UDP;
		iph->saddr = rt->saddr;
		iph->daddr = rt->daddr;
		iph->id = ch->peer ? l2tp_next_ip_id(ch->peer) : 0;
		ip_send_check(iph);
		ch->hdr_prep(skb, ch, iph);
	}

	ch->stats->tx_jiffies = jiffies;
	l2tp_nf_hook_out(AF_INET, dev_net(rt->dst->dev), skb);
	l2tp_stat_add(skb->len, &ch->stats->tx_bytes);
	l2tp_stat_add(1, &ch->stats->tx_packets);
	return NETDEV_TX_OK;

drop:
	kfree_skb(skb);
	if (ch && ch->stats)
		l2tp_stat_add(1, &ch->stats->tx_dropped);
	return NETDEV_TX_OK;
}

/* l2tpeth_dev_xmit6 - vendor 0x1036e0 (IPv6 tunnels). */
static netdev_tx_t l2tpeth_dev_xmit6(struct sk_buff *skb,
				     struct net_device *dev)
{
	struct l2tp_channel *ch = l2tpeth_priv(dev);
	struct l2tp_rt *rt;
	u32 overhead;

	if (!ch || ch->magic == 0) {
		pr_info("l2tpeth_dev_xmit_skb: channel not linked\n");
		goto drop;
	}

	rt = lookup_rt6(ch, ch->dev);
	if (!rt)
		goto drop;

	overhead = ch->hdr_overhead;
	if (overhead + 0x80 > skb_headroom(skb) || l2tp_skb_needs_copy(skb) ||
	    refcount_read(&skb->users) != 1) {
		struct sk_buff *nskb =
			skb_realloc_headroom(skb, overhead + 0x80);

		if (!nskb) {
			pr_info("l2tpeth_dev_xmit_skb: failed to expand buffer\n");
			goto drop;
		}
		if (skb->sk)
			skb_set_owner_w(nskb, skb->sk);
		consume_skb(skb);
		skb = nskb;
	}

	skb_scrub_packet(skb, true);
	skb_push(skb, overhead);
	memset(skb->cb, 0, sizeof(skb->cb));
	skb_dst_set_noref(skb, rt->dst6);
	skb->protocol = htons(ETH_P_IPV6);
	skb_reset_network_header(skb);

	{
		struct ipv6hdr *ip6h = (struct ipv6hdr *)skb->data;

		memset(ip6h, 0, sizeof(*ip6h));
		ip6h->version = 6;
		*(u16 *)&ip6h->flow_lbl[0] = (u16)ch->arg.local_sesid;
		ip6h->nexthdr = ch->arg.encap == L2TP_ENCAP_V3_IP ?
				L2TP_IP_PROTO : IPPROTO_UDP;
		ip6h->hop_limit = 0x40;
		memcpy(&ip6h->saddr, &rt->fl6.saddr, sizeof(ip6h->saddr));
		memcpy(&ip6h->daddr, &rt->fl6.daddr, sizeof(ip6h->daddr));
		ip6h->payload_len = htons(skb->len - sizeof(*ip6h));
		ch->hdr_prep(skb, ch, ip6h);
	}

	ch->stats->tx_jiffies = jiffies;
	l2tp_nf_hook_out(AF_INET6, dev_net(rt->dst6->dev), skb);
	l2tp_stat_add(skb->len, &ch->stats->tx_bytes);
	l2tp_stat_add(1, &ch->stats->tx_packets);
	return NETDEV_TX_OK;

drop:
	kfree_skb(skb);
	if (ch && ch->stats)
		l2tp_stat_add(1, &ch->stats->tx_dropped);
	return NETDEV_TX_OK;
}

/* --------------------------------------------------------------------- */
/* channel management                                                    */

/* l2tp_build_v6_flow - vendor FUN_00102304 0x102304: pre-build the
 * flowi6 template from the channel arg (vendor CH+0x110). */
static void l2tp_build_v6_flow(struct l2tp_channel *ch)
{
	struct flowi6 *fl6 = &ch->fl6;

	memset(fl6, 0, sizeof(*fl6));
	fl6->flowi6_proto = ch->arg.encap == L2TP_ENCAP_V3_IP ?
			     L2TP_IP_PROTO : IPPROTO_UDP;
	memcpy(&fl6->daddr, ch->arg.remote_addr6, sizeof(fl6->daddr));
	memcpy(&fl6->saddr, ch->arg.local_addr6, sizeof(fl6->saddr));
	if (ch->arg.encap != L2TP_ENCAP_V3_IP)
		fl6->uli.ports.dport = ch->arg.remote_port;
}

/* l2tp_v6_addr_ok - vendor FUN_00102474/0x1024c0: reject multicast and
 * v4-mapped addresses. */
static int l2tp_v6_addr_ok(const struct in6_addr *a)
{
	int type = ipv6_addr_type(a);

	if (type & IPV6_ADDR_MAPPED) {
		pr_info("l2tp_add_channel: IPv6 mapped IPv4 addresses are not supported\n");
		return 0;
	}
	if (type & IPV6_ADDR_MULTICAST) {
		pr_info("l2tp_add_channel: multicast IPv6 addresses are not supported\n");
		return 0;
	}
	return 1;
}

/*
 * l2tp_route_refresh - vendor FUN_00100658 (v4) / FUN_001003e8 (v6):
 * after adding a channel the ioctl's arg copy is refreshed with the
 * route result: gateway (or MTU) and the output interface name.
 */
static void l2tp_route_refresh(struct l2tp_add_arg *arg, u32 vrf_ifindex,
			       struct socket *sock)
{
	if (arg->address_family == AF_INET6) {
		struct flowi6 fl6 = {};
		struct dst_entry *dst;

		fl6.flowi6_proto = arg->encap == L2TP_ENCAP_V3_IP ?
				   L2TP_IP_PROTO : IPPROTO_UDP;
		memcpy(&fl6.daddr, arg->remote_addr6, sizeof(fl6.daddr));
		memcpy(&fl6.saddr, arg->local_addr6, sizeof(fl6.saddr));
		if (arg->encap != L2TP_ENCAP_V3_IP) {
			__be16 sport = arg->local_port;

			if (!sport && sock)
				sport = inet_sk(sock->sk)->inet_sport;
			fl6.uli.ports.sport = sport;
			fl6.uli.ports.dport = arg->remote_port;
		}
		dst = ip6_dst_lookup_flow(&init_net, sock ? sock->sk : NULL,
					  &fl6, NULL);
		if (!IS_ERR_OR_NULL(dst)) {
			if (dst->dev) {
				/* ADAPTED: the vendor composed the
				 * RouterOS interface name from four
				 * netdev string fields (dev+0x138..0x150)
				 * joined with '%'; dev->name is used. */
				l2tp_route_result_name(arg, dst->dev->name);
			}
			/* result: route MTU (vendor read dev+0x6f0) */
			*(u32 *)&arg->local_addr6[0] = dst_mtu(dst);
			dst_release(dst);
		}
		return;
	}

	{
		struct flowi4 fl4 = {
			.flowi4_oif	= vrf_ifindex,
			.saddr		= arg->local_addr4,
			.daddr		= arg->remote_addr4,
			.flowi4_proto	= arg->encap == L2TP_ENCAP_V3_IP ?
						L2TP_IP_PROTO : IPPROTO_UDP,
		};
		struct rtable *rt;
		__be16 sport = arg->local_port;

		if (!sport && sock)
			sport = inet_sk(sock->sk)->inet_sport;
		if (arg->encap != L2TP_ENCAP_V3_IP) {
			fl4.fl4_sport = sport;
			fl4.fl4_dport = arg->remote_port;
		}
		rt = ip_route_output_flow(&init_net, &fl4,
					  sock ? sock->sk : NULL);
		if (IS_ERR_OR_NULL(rt))
			return;
		if (rt->dst.dev) {
			l2tp_route_result_name(arg, rt->dst.dev->name);
			if (rt->rt_gw4 && rt->rt_gw4 != arg->remote_addr4)
				arg->local_addr4 = rt->rt_gw4;
			else
				*(u32 *)&arg->local_addr6[0] =
					dst_mtu(&rt->dst);
		}
		dst_release(&rt->dst);
	}
}

/*
 * The route result area is documented in the arg layout comment: the
 * interface name occupies arg+0x0c..+0x4c (0x38 bytes, clipped to 0x40 by
 * the copy) and therefore deliberately runs past the 16-byte
 * local_addr6 member into the port/tunnel fields.  Doing the zeroing and
 * copy through a char pointer keeps that vendor behaviour explicit
 * instead of tripping FORTIFY's per-member field size check.
 */
static void l2tp_route_result_name(struct l2tp_add_arg *arg, const char *name)
{
	char *out = (char *)arg + offsetof(struct l2tp_add_arg, local_addr6) + 4;

	memset(out, 0, 0x38);
	l2tp_strlcat(out, name, 0x40);
}

/* l2tp_set_mtu_from_route - vendor FUN_001022a0 0x1022a0: derive the
 * l2tpeth MTU from the route MTU minus the L2TP overhead (14) and the
 * cookie size difference between the two directions. */
static void l2tp_set_mtu_from_route(struct net_device *dev,
				    struct l2tp_channel *ch,
				    struct dst_entry *dst, u32 min_mtu)
{
	unsigned int mtu = dst_mtu(dst);
	int adjusted;

	if (mtu < min_mtu)
		return;
	adjusted = mtu - ch->hdr_overhead - ETH_HLEN;
	if (ch->arg.local_cookie_size > ch->arg.remote_cookie_size)
		adjusted += (int)(ch->arg.remote_cookie_size -
				  ch->arg.local_cookie_size);
	dev->mtu = adjusted;
}

/*
 * l2tp_add_channel - vendor 0x1038e4.
 * Registers a PPP channel over one L2TP session.
 */
static int l2tp_add_channel(struct l2tp_add_arg *arg, struct socket *sock,
			    u32 vrf_ifindex)
{
	struct l2tp_channel *ch;
	bool isv6 = arg->address_family == AF_INET6;
	u32 overhead;
	int ret;

	if (!sock) {
		pr_info("l2tp_add_channel: socket not found\n");
		return -ENOENT;
	}

	ch = kzalloc(sizeof(*ch), GFP_KERNEL);
	if (!ch) {
		pr_info("l2tp_add_channel: failed to alloc\n");
		return -ENOMEM;
	}
	ch->magic = 1;
	ch->arg = *arg;

	if ((ch->arg.remote_cookie_size & ~3) &&
	    ch->arg.remote_cookie_size != 8) {
		pr_info("l2tp_add_channel: invalid remote cookie size %d\n",
			ch->arg.remote_cookie_size);
		goto bad_arg;
	}
	if ((ch->arg.local_cookie_size & ~3) &&
	    ch->arg.local_cookie_size != 8) {
		pr_info("l2tp_add_channel: invalid local cookie size %d\n",
			ch->arg.local_cookie_size);
		goto bad_arg;
	}

	ch->sock = sock;
	ch->vrf_ifindex = vrf_ifindex;
	ch->ppp_chan.private = ch;
	ch->ppp_chan.ops = isv6 ? &l2tp_ppp_ops6 : &l2tp_ppp_ops4;
	/* vendor hdrlen (CH+0x1c): 0xa6 v4 / 0xba v6 */
	ch->ppp_chan.hdrlen = isv6 ? 0xba : 0xa6;
	ch->ppp_chan.mtu = 1500;

	if (isv6) {
		l2tp_build_v6_flow(ch);
		if (!l2tp_v6_addr_ok(&ch->fl6.daddr) ||
		    !l2tp_v6_addr_ok(&ch->fl6.saddr)) {
			kfree(ch);
			return -EINVAL;
		}
	} else {
		struct l2tp_rt *rt = lookup_rt(ch, NULL);

		if (rt)
			ch->peer = gre_peer_handle_get(rt->saddr, rt->daddr);
	}

	ret = ppp_register_channel(&ch->ppp_chan);
	if (ret) {
		pr_info("l2tp_add_channel: failed to register\n");
		if (ch->peer)
			gre_peer_handle_put(ch->peer);
		kfree(ch);
		return ret;
	}

	ch->hdr_prep = ch->arg.encap == L2TP_ENCAP_V3_IP ?
		       l2tp_xmit_ip_header_prep :
		       (ch->arg.encap == L2TP_ENCAP_V3_UDP ?
			l2tp_xmit_udp3_header_prep :
			l2tp_xmit_udp_header_prep);
	ch->recv = l2tp_receive_ppp;

	/* header overhead (vendor CH+0xf8, set from arg fields):
	 *   v3 over IP:  ip (20/40) + SID 4 + cookie + HDLC 2 (+6)
	 *   v3 over UDP: ip + 0x10 + cookie + 2
	 *   v2 over UDP: ip + 0x10 (no cookie) */
	overhead = isv6 ? 0x28 : 0x14;
	if (ch->arg.encap == L2TP_ENCAP_V3_IP)
		overhead += ch->arg.remote_cookie_size + 6;
	else if (ch->arg.encap == L2TP_ENCAP_V3_UDP)
		overhead += 0x10 + ch->arg.remote_cookie_size + 2;
	else
		overhead += 0x10;
	ch->hdr_overhead = overhead;

	write_lock_bh(&l2tp_ses_lock);
	hlist_add_head(&ch->ses_hash,
		       &ses_table[l2tp_ses_hash(arg->local_sesid,
						arg->local_tunid)]);
	write_unlock_bh(&l2tp_ses_lock);

	pr_info("l2tp_add_channel: added ppp channel %u:%u -> %d\n",
		l2tp_bswap32(ch->arg.remote_sesid),
		l2tp_bswap32(ch->arg.local_sesid),
		ppp_channel_index(&ch->ppp_chan));
	return ppp_channel_index(&ch->ppp_chan);

bad_arg:
	kfree(ch);
	return -EINVAL;
}

/*
 * l2tp_add_ethchan - vendor 0x103fc8.
 * Creates an l2tpethX netdev for an ethernet pseudowire.
 *
 * The ethchan argument carries the session/tunnel ids in host byte
 * order; the vendor byte-swaps them into the channel so all internal
 * comparisons see the same raw big-endian values the packets carry,
 * and returns the host-order id to user space.
 */
static u32 l2tp_add_ethchan(struct l2tp_add_arg *arg, struct socket *sock,
			    u32 vrf_ifindex)
{
	struct l2tp_channel *ch;
	struct net_device *dev;
	bool isv6 = arg->address_family == AF_INET6;
	u32 overhead, ret;
	int err, i;
	struct l2tp_channel *c;

	if (!sock) {
		pr_info("l2tp_add_ethchan: socket not found\n");
		return -ENOENT;
	}
	if (!arg->ifname[0]) {
		pr_info("l2tp_add_ethchan: ifname not set\n");
		return -EINVAL;
	}

	/* refuse duplicate names (vendor 0x104050 area) */
	write_lock_bh(&l2tp_ses_lock);
	for (i = 0; i < L2TP_HLIST_SIZE; i++) {
		hlist_for_each_entry(c, &ses_table[i], ses_hash) {
			if (c->arg.wire_type == L2TP_CH_ETHER && c->dev &&
			    !strncmp(c->dev->name, arg->ifname, 16)) {
				pr_info("l2tp_add_ethchan: device with name '%s' already exists (ses %u)\n",
					arg->ifname,
					l2tp_bswap32(c->arg.local_sesid));
				write_unlock_bh(&l2tp_ses_lock);
				return -EEXIST;
			}
		}
	}
	write_unlock_bh(&l2tp_ses_lock);

	ch = kzalloc(sizeof(*ch), GFP_KERNEL);
	if (!ch) {
		pr_info("l2tp_add_ethchan: failed to alloc\n");
		return -ENOMEM;
	}
	ch->arg = *arg;

	if ((ch->arg.remote_cookie_size & ~3) &&
	    ch->arg.remote_cookie_size != 8) {
		pr_info("l2tp_add_ethchan: invalid remote cookie size %d\n",
			ch->arg.remote_cookie_size);
		goto bad_arg;
	}
	if ((ch->arg.local_cookie_size & ~3) &&
	    ch->arg.local_cookie_size != 8) {
		pr_info("l2tp_add_ethchan: invalid local cookie size %d\n",
			ch->arg.local_cookie_size);
		goto bad_arg;
	}

	ch->stats = kzalloc(sizeof(*ch->stats), GFP_KERNEL);
	if (!ch->stats) {
		pr_info("l2tp_add_ethchan: failed to alloc stats\n");
		goto bad_arg;
	}
	ch->stats->tx_jiffies = jiffies;
	ch->stats->rx_jiffies = jiffies;

	dev = alloc_netdev_mqs(sizeof(void *), arg->ifname, NET_NAME_USER,
			       isv6 ? l2tpeth_dev_setup6 : l2tpeth_dev_setup,
			       1, 1);
	if (!dev) {
		pr_info("l2tp_add_ethchan: failed to allocate netdev\n");
		goto bad_arg;
	}

	ch->dev = dev;
	ch->sock = sock;
	ch->vrf_ifindex = vrf_ifindex;
	ch->hdr_prep = ch->arg.encap == L2TP_ENCAP_V3_IP ?
		       l2tpeth_xmit_ip_header_prep :
		       l2tpeth_xmit_udp3_header_prep;
	ch->recv = l2tp_receive_ether;

	/* header overhead (vendor):
	 *   v3 over IP:  ip (20/40) + SID 4 + cookie
	 *   UDP:         ip + 12 + cookie + 4 + [offset word 4] */
	overhead = isv6 ? 0x28 : 0x14;
	if (ch->arg.encap == L2TP_ENCAP_V3_IP)
		overhead += ch->arg.remote_cookie_size + 4;
	else
		overhead += 0xc + ch->arg.remote_cookie_size + 4 +
			    (ch->arg.l2spec ? 4 : 0);
	ch->hdr_overhead = overhead;

	/* store the ids in the raw big-endian form used by the data path
	 * (vendor byte-swaps the ethchan ids at 0x104180) */
	ch->arg.remote_sesid = l2tp_bswap32(arg->remote_sesid);
	ch->arg.local_sesid = l2tp_bswap32(arg->local_sesid);
	ch->arg.remote_tunid = l2tp_bswap32(arg->remote_tunid);
	ch->arg.local_tunid = l2tp_bswap32(arg->local_tunid);

	if (isv6) {
		l2tp_build_v6_flow(ch);
		if (!l2tp_v6_addr_ok(&ch->fl6.daddr) ||
		    !l2tp_v6_addr_ok(&ch->fl6.saddr)) {
			free_netdev(dev);
			kfree(ch->stats);
			kfree(ch);
			return -EINVAL;
		}
	}

	*(struct l2tp_channel **)netdev_priv(dev) = ch;
	eth_hw_addr_set(dev, (const u8 *)"\xff\xff\xff\xff\xff\xff");
	if ((arg->mac[0] | arg->mac[1] | arg->mac[2] | arg->mac[3] |
	     arg->mac[4] | arg->mac[5]) != 0 &&
	    !(arg->mac[0] & 1)) {
		eth_hw_addr_set(dev, arg->mac);
	} else {
		const char *what = memcmp(arg->mac,
					  "\x00\x00\x00\x00\x00\x00", 6) ?
				   "invalid" : "empty";

		pr_info("l2tpeth_set_mac_address: %s mac address, setting random hwaddr\n",
			what);
		eth_hw_addr_random(dev);
	}

	dev->needed_headroom += (u16)ch->hdr_overhead + 0x8e;
	dev_net_set(dev, &init_net);
	l2tpeth_dev_changel2mtu(dev, 0);
	dev->min_mtu = 0;
	dev->max_mtu = 0xffff;

	err = register_netdev(dev);
	if (err < 0) {
		pr_info("l2tp_add_ethchan: failed to register netdev '%s' ses %u (%d)\n",
			arg->ifname, arg->local_sesid, err);
		free_netdev(dev);
		goto bad_arg;
	}

	ch->magic = 1;
	if (isv6) {
		struct l2tp_rt *rt = lookup_rt6(ch, NULL);

		if (rt && rt->dst6)
			l2tp_set_mtu_from_route(dev, ch, rt->dst6, 0x500);
	} else {
		struct l2tp_rt *rt = lookup_rt(ch, NULL);

		if (rt) {
			ch->peer = gre_peer_handle_get(rt->saddr, rt->daddr);
			if (rt->dst)
				l2tp_set_mtu_from_route(dev, ch, rt->dst,
							0x44);
		}
	}

	/* result: MTU at arg+0x4c (vendor 0x1043a4) */
	*(u32 *)&arg->remote_cookie[0] = dev->mtu;

	write_lock_bh(&l2tp_ses_lock);
	hlist_add_head(&ch->ses_hash,
		       &ses_table[l2tp_ses_hash(ch->arg.local_sesid,
						ch->arg.local_tunid)]);
	write_unlock_bh(&l2tp_ses_lock);

	if (net_ratelimit()) {
		pr_info("l2tp_add_ethchan: added %s channel l2tpv3 sessid %u -> %u, %s\n",
			dev->name,
			l2tp_bswap32(ch->arg.local_sesid),
			l2tp_bswap32(ch->arg.remote_sesid),
			ch->arg.encap == L2TP_ENCAP_V3_IP ? "ip" : "udp");
		print_cookie("    local cookie", ch->arg.local_cookie,
			     ch->arg.local_cookie_size);
		print_cookie("    remote cookie", ch->arg.remote_cookie,
			     ch->arg.remote_cookie_size);
	}
	/* return the host-order session id (vendor returns the
	 * byte-swapped stored value) */
	ret = l2tp_bswap32(ch->arg.local_sesid);
	return ret;

bad_arg:
	kfree(ch->stats);
	kfree(ch);
	return -EINVAL;
}

/* l2tp_del_channel - vendor 0x103b98. */
static int l2tp_del_channel(u32 id)
{
	int i;

	write_lock_bh(&l2tp_ses_lock);
	for (i = 0; i < L2TP_HLIST_SIZE; i++) {
		struct l2tp_channel *ch;
		struct hlist_node *n;

		hlist_for_each_entry_safe(ch, n, &ses_table[i], ses_hash) {
			if (ch->magic == 0)
				continue;
			if (ch->arg.wire_type == L2TP_CH_ETHER &&
			    id == l2tp_bswap32(ch->arg.local_sesid)) {
				ch->magic = 0;
				hlist_del(&ch->ses_hash);
				write_unlock_bh(&l2tp_ses_lock);
				if (net_ratelimit())
					pr_info("l2tp_del_channel: unreg net dev %s (l2tpv3 sessid %u -> %u) \n",
						ch->dev->name,
						l2tp_bswap32(ch->arg.local_sesid),
						l2tp_bswap32(ch->arg.remote_sesid));
				unregister_netdev(ch->dev);
				if (ch->peer)
					gre_peer_handle_put(ch->peer);
				l2tp_rt_free(ch->rt);
				kfree(ch->stats);
				l2tp_ch_free(ch);
				if (net_ratelimit())
					pr_info("l2tp_del_channel: unregistered ether channel %d\n",
						id);
				return 0;
			}
			if (ch->arg.wire_type != L2TP_CH_ETHER &&
			    ppp_channel_index(&ch->ppp_chan) == (int)id) {
				ch->magic = 0;
				hlist_del(&ch->ses_hash);
				write_unlock_bh(&l2tp_ses_lock);
				ppp_unregister_channel(&ch->ppp_chan);
				if (ch->peer)
					gre_peer_handle_put(ch->peer);
				l2tp_rt_free(ch->rt);
				kfree(ch->stats);
				l2tp_ch_free(ch);
				if (net_ratelimit())
					pr_info("l2tp_del_channel: unregistered ppp channel %d\n",
						id);
				return 0;
			}
		}
	}
	write_unlock_bh(&l2tp_ses_lock);
	pr_info("l2tp_del_channel: could not find channel %d\n", id);
	return -ENODEV;
}

/* l2tp_del_all - vendor 0x103d28. */
static void l2tp_del_all(void)
{
	for (;;) {
		struct l2tp_channel *victim = NULL;
		struct hlist_node *n;
		int i;

		write_lock_bh(&l2tp_ses_lock);
		for (i = 0; i < L2TP_HLIST_SIZE && !victim; i++) {
			struct l2tp_channel *ch;

			hlist_for_each_entry_safe(ch, n, &ses_table[i],
						  ses_hash) {
				if (ch->magic) {
					victim = ch;
					break;
				}
			}
		}
		if (!victim) {
			write_unlock_bh(&l2tp_ses_lock);
			return;
		}
		victim->magic = 0;
		hlist_del(&victim->ses_hash);
		write_unlock_bh(&l2tp_ses_lock);

		if (victim->arg.wire_type == L2TP_CH_ETHER) {
			if (net_ratelimit())
				pr_info("l2tp_del_ethchannel: unreg net dev %s \n",
					victim->dev->name);
			unregister_netdev(victim->dev);
		} else {
			ppp_unregister_channel(&victim->ppp_chan);
			if (net_ratelimit())
				pr_info("l2tp_del_all: unregistered channel\n");
		}
		if (victim->peer)
			gre_peer_handle_put(victim->peer);
		l2tp_rt_free(victim->rt);
		kfree(victim->stats);
		l2tp_ch_free(victim);
	}
}

/* --------------------------------------------------------------------- */
/* socket selection (vendor FUN_00100a20 0x100a20)                        */

/*
 * l2tp_find_socket - finds the socket for a new channel: the global
 * raw/UDP socket matching (family, encap) unless a vrf or a custom
 * port is requested, in which case the per-vrf socket table is
 * searched on (encap, vrf, port).  Returns the socket and stores its
 * vrf ifindex in *vrf_out.
 */
static struct socket *l2tp_find_socket(struct l2tp_add_arg *arg,
					u32 *vrf_out)
{
	__be16 port = arg->local_port;

	if (!port)
		port = L2TP_UDP_PORT_BE;

	if (!arg->vrf_ifindex && port == L2TP_UDP_PORT_BE) {
		struct socket *sock;

		if (arg->encap == L2TP_ENCAP_V3_IP)
			sock = arg->address_family == AF_INET6 ? l2tp_ip6_socket
						       : l2tp_ip4_socket;
		else
			sock = arg->address_family == AF_INET6 ? l2tp_udp6_socket
						       : l2tp_udp4_socket;
		*vrf_out = 0;
		return sock;
	} else {
		struct l2tp_vrf_socket *vs;
		struct socket *sock = NULL;

		read_lock_bh(&l2tp_vrf_lock);
		list_for_each_entry(vs, &l2tp_vrf_sockets, list) {
			if (vs->encap == arg->encap &&
			    vs->vrf_ifindex == arg->vrf_ifindex &&
			    vs->port == port) {
				*vrf_out = vs->vrf_ifindex;
				sock = vs->sock;
				break;
			}
		}
		read_unlock_bh(&l2tp_vrf_lock);
		return sock;
	}
}

/* --------------------------------------------------------------------- */
/* fast path (packet_hook integration)                                   */

/*
 * l2tp_fp_rx - vendor 0x105490.
 * Registered for IP protocols 0x11 (UDP) and 0x73 (L2TPv3-over-IP).
 * The vendor handler received the raw fast-path buffer directly; the
 * published packet_hook ABI hands ipproto handlers an skb, so the
 * frame is mirrored into an fp_buf before the vendor logic runs.
 * Returns 1 when the packet was consumed (delivered through the fast
 * path), 0 to let the stack continue with the skb.
 */
static int l2tp_fp_rx(struct sk_buff *skb)
{
	struct fp_buf fpb;
	void *buf;
	long ret;

	if (skb->len == 0 || skb->len > 0xffff)
		return 0;

	buf = skb_bin_alloc_buffer(GFP_ATOMIC);
	if (!buf)
		return 0;
	if (skb_copy_bits(skb, 0, buf, skb->len) < 0) {
		skb_bin_free_buffer(buf);
		return 0;
	}
	fp_buf_set(&fpb, buf, skb->len);

	ret = l2tp_fp_rx_core(&fpb);
	if (ret == -1) {
		kfree_skb(skb);
		return 1;
	}
	skb_bin_free_buffer(buf);
	return 0;
}

/*
 * l2tp_fp_rx_core - the vendor 0x105490 body.
 *
 * Frame layout: [ethernet(14)][IPv4 or IPv6][UDP?][L2TP].
 * On a session match the buffer is pulled to the payload and
 * dispatched through fast_path_rx_noinvalidate_nostats() to the
 * l2tpeth device or the bound ppp device; -1 is returned then.
 */
static long l2tp_fp_rx_core(struct fp_buf *fpb)
{
	u8 *frame = fp_buf_addr(fpb);
	unsigned int len = fp_buf_len(fpb);
	u8 *lt;			/* L2TP header (UDP start for UDP encap) */
	unsigned int lt_off;
	unsigned int min_len;		/* vendor uVar16 */
	unsigned int pay_off;		/* payload/cookie offset */
	u32 session, tunnel;
	u8 proto, ver;
	bool isv4;
	struct l2tp_channel *ch, *found = NULL;

	if (len < 0x22)
		return 0;

	ver = frame[0x0e] >> 4;
	if (ver == 6) {
		if (len < 0x36)
			return 0;
		proto = frame[0x14];		/* ip6 nexthdr */
		lt_off = 0xe + 0x28;
		isv4 = false;
	} else {
		proto = frame[0x17];		/* iph protocol */
		lt_off = 0xe + 0x14;
		isv4 = true;
	}
	lt = frame + lt_off;

	if (proto == L2TP_IP_PROTO) {
		/* L2TPv3 over raw IP: [SID(4)][cookie] */
		min_len = lt_off + 8;
		if (len < min_len)
			return 0;
		session = *(u32 *)lt;
		if (!session)
			return 0;
		tunnel = 0;
		pay_off = lt_off + 4;
	} else {
		u32 t = *(u32 *)(lt + 8);	/* L2TP hdr after UDP */
		u32 lver;

		min_len = lt_off + 0x12;
		if (len < min_len)
			return 0;
		if (t & 0x80)			/* T bit: control packet */
			return 0;
		lver = (t >> 8) & 0xf;
		if (lver - 2 > 1)
			return 0;
		if (lver == 2) {
			unsigned int ids_off;

			if (t & 0x40) {		/* L bit: length field */
				min_len += 2;
				if (len < min_len)
					return 0;
				if (len < (u32)(((lt[10] << 8) | lt[11])) + 0x2a)
					return 0;
				ids_off = 4;
			} else {
				ids_off = 2;
			}
			tunnel = *(u16 *)(lt + ids_off);
			session = *(u16 *)(lt + ids_off + 2);
			pay_off = lt_off + 8 + ids_off + 4;
			if (t & 0x10) {		/* S bit: Ns/Nr */
				min_len += 4;
				pay_off += 4;
				if (len < min_len)
					return 0;
			}
			if (t & 0x02) {		/* O bit: offset padding */
				u16 off;
				u8 *p = frame + pay_off;

				if (pay_off + 2 > len)
					return 0;
				off = (p[0] << 8) | p[1];
				min_len += off + 2;
				pay_off += off + 2;
				if (len < min_len)
					return 0;
			}
		} else {
			/* L2TPv3 over UDP:
			 * [flags 00][ver 03][pad (2)][SID(4)][cookie] */
			min_len = lt_off + 0x14;
			if (len < min_len)
				return 0;
			session = *(u32 *)(lt + 12);
			tunnel = 0;
			pay_off = lt_off + 0x10;
		}
	}

	read_lock_bh(&l2tp_ses_lock);
	hlist_for_each_entry(ch, &ses_table[l2tp_ses_hash(session, tunnel)],
			     ses_hash) {
		if (ch->magic == 0)
			continue;
		if (ch->arg.local_sesid == session &&
		    ch->arg.local_tunid == tunnel) {
			found = ch;
			break;
		}
	}
	if (!found || !found->arg.allow_fast_path)
		goto not_handled;
	ch = found;

	/* L2TPv3 cookie check (vendor: tunnel == 0) */
	if (tunnel == 0 && ch->arg.local_cookie_size) {
		u32 ck = ch->arg.local_cookie_size;

		min_len += ck;
		if (len < min_len)
			goto not_handled;
		if (memcmp(frame + pay_off, ch->arg.local_cookie, ck))
			goto not_handled;
		pay_off += ck & ~1;
	}

	if (ch->arg.wire_type == L2TP_CH_ETHER) {
		struct net_device *dev = ch->dev;
		u32 pull;

		if (!(dev->flags & IFF_UP))
			goto not_handled;
		pull = pay_off;
		if (ch->arg.l2spec)
			pull += 4;
		if (pull > len)
			goto not_handled;
		{
			u8 *inner = frame + pull;

			/* IPv4 SYN falls back to the slow path so
			 * conntrack sees it (vendor FUN_00104760) */
			if ((inner[0] & 0xf0) == 0x40 &&
			    l2tp_ip_is_syn(inner + 0xe, len - 0xe - pull))
				goto not_handled;
			/* source address check (vendor compares the raw
			 * 4 bytes at frame+0x1a against CH+0x5c) */
			if (ch->arg.remote_addr4 !=
			    *(u32 *)(frame + 0x1a))
				goto not_handled;
		}
		fp_buf_pull(fpb, pull);
		if (dev->fp.stats) {
			struct fp_dev_pcpu_stats *st =
				this_cpu_ptr(dev->fp.stats);

			l2tp_stat_add32(1, &st->fp_rx_packet);
			l2tp_stat_add32(fp_buf_len(fpb) - 0xe,
					&st->fp_rx_byte);
		}
		ch->stats->rx_jiffies = jiffies;
		read_unlock_bh(&l2tp_ses_lock);
		fast_path_rx_noinvalidate_nostats(dev, fpb);
		return -1;
	} else {
		u16 proto16, etype;
		u8 *p = frame + pay_off;
		u32 pull;
		struct net_device *pppdev = ch->ppp_dev;

		if (pay_off + 4 > len)
			goto not_handled;
		if (*(u16 *)p == 0x03ff) {	/* PPP HDLC ff 03 present */
			p += 2;
			/* pay_off stays: the pull covers HDLC+proto
			 * (vendor 0x1058f8 leaves uVar16 unchanged) */
		} else {
			pay_off -= 2;
		}
		proto16 = *(u16 *)p;
		switch (proto16) {
		case 0x2100:			/* 0x0021 IPv4 */
			if (l2tp_ip_is_syn(p + 2, len - pay_off - 2))
				goto not_handled;
			etype = 0x0008;		/* htons(ETH_P_IP) */
			break;
		case 0x5700:			/* 0x0057 IPv6 */
			etype = 0xdd86;		/* htons(ETH_P_IPV6) */
			break;
		case 0x8102:			/* 0x0281 MPLS unicast */
			etype = 0x4788;
			break;
		case 0x8302:			/* 0x0283 MPLS multicast */
			etype = 0x4888;
			break;
		default:
			goto not_handled;
		}

		/* source address and remote port checks */
		if (isv4) {
			if (ch->arg.remote_addr4 !=
			    *(u32 *)(frame + 0x1a))
				goto not_handled;
		} else {
			if (memcmp(ch->arg.remote_addr6, frame + 0xe + 8, 16))
				goto not_handled;
		}
		if (proto != L2TP_IP_PROTO &&
		    ch->arg.remote_port != *(u16 *)lt)
			goto not_handled;

		/* ADAPTED: the vendor verified the bound ppp unit through
		 * private ppp structs (ppp->flags, per-protocol fast-path
		 * allow bits, MLPPP state at ppp+0x64..0xa8); the
		 * reconstruction checks the cached ppp device. */
		if (!pppdev || !(pppdev->flags & IFF_UP))
			goto not_handled;

		/* pull so the new ethernet header overwrites the tail
		 * of the L2TP headers (vendor 0x105940) */
		pull = pay_off + 4 - 0xe;
		if (pull > len)
			goto not_handled;
		fp_buf_pull(fpb, pull);
		{
			u8 *nf = fp_buf_addr(fpb);

			/* destination = ppp device address, source = the
			 * original sender MAC (vendor 0x105920) */
			memcpy(nf + 6, frame + 6, 6);
			memcpy(nf, pppdev->dev_addr, 6);
			*(u16 *)(nf + 12) = etype;
		}
		if (pppdev->fp.stats) {
			struct fp_dev_pcpu_stats *st =
				this_cpu_ptr(pppdev->fp.stats);

			l2tp_stat_add32(1, &st->fp_rx_packet);
			l2tp_stat_add32(fp_buf_len(fpb) - 0xe,
					&st->fp_rx_byte);
		}
		read_unlock_bh(&l2tp_ses_lock);
		fast_path_rx_noinvalidate_nostats(pppdev, fpb);
		return -1;
	}

not_handled:
	read_unlock_bh(&l2tp_ses_lock);
	return 0;
}

/*
 * l2tp_fp_fast_eth_xmit - vendor 0x104844, installed as
 * ndo_fast_path_xmit on l2tpeth devices.
 * Pushes the IPv4 + L2TP header in front of the frame and dispatches
 * through fast_path_tx() on the route's output device.
 *
 * The vendor only attaches this handler to IPv4-encapped l2tpeth
 * devices (the device-event check matches l2tpeth_dev_xmit, the IPv4
 * xmit), so only the IPv4 branch exists, like in the vendor module.
 */
static int l2tp_fp_fast_eth_xmit(struct net_device *dev, struct fp_buf *fpb)
{
	struct l2tp_channel *ch = l2tpeth_priv(dev);
	u8 *frame = fp_buf_addr(fpb);
	unsigned int len = fp_buf_len(fpb);
	u32 payload = len - 0xe;
	struct l2tp_rt *rt;
	u32 base, ck, hdr_len;
	u8 *p;
	struct net_device *rtdev;

	if (*(u16 *)(frame + 0xc) == 0x0008 &&
	    l2tp_ip_is_syn(frame + 0xe, payload))
		goto slow;
	if (len < 0x32)
		goto slow;
	if (!ch || ch->magic == 0)
		goto slow;
	if (!ch->arg.allow_fast_path)
		goto slow;
	rt = lookup_rt(ch, dev);
	if (!rt || !(rt->ha_valid & 1) || !rt->dst)
		goto slow;

	/* header length (vendor 0x104960): the pushed bytes are the
	 * whole new header; the incoming ethernet header stays in
	 * place as the pseudowire payload. */
	base = ch->arg.l2spec ? 0x32 : 0x2e;
	ck = ch->arg.remote_cookie_size;
	if (ch->arg.encap == L2TP_ENCAP_V3_UDP)
		hdr_len = base + ck + 4;
	else
		hdr_len = base + ck - 8;
	if (len < hdr_len)
		goto slow;

	rtdev = rt->dst->dev;
	if (rtdev->fp.stats) {
		struct fp_dev_pcpu_stats *st = this_cpu_ptr(rtdev->fp.stats);

		l2tp_stat_add32(1, &st->fp_tx_packet);
		l2tp_stat_add32(payload, &st->fp_tx_byte);
	}
	ch->stats->tx_jiffies = jiffies;

	fp_buf_push(fpb, hdr_len);
	frame = fp_buf_addr(fpb);

	/* ethernet header: gateway MAC / route device address */
	memcpy(frame + 6, rtdev->dev_addr, 6);
	memcpy(frame, rt->ha, 6);
	*(u16 *)(frame + 12) = 0x0008;

	/* IPv4 header */
	p = frame + 0xe;
	*(u16 *)p = 0x0045;
	*(u16 *)(p + 2) = htons(fp_buf_len(fpb));
	*(u16 *)(p + 4) = ch->peer ? l2tp_next_ip_id(ch->peer) : 0;
	*(u16 *)(p + 6) = 0;
	p[8] = 0x40;
	p[9] = ch->arg.encap == L2TP_ENCAP_V3_UDP ?
		IPPROTO_UDP : L2TP_IP_PROTO;
	*(u32 *)(p + 12) = rt->saddr;
	*(u32 *)(p + 16) = rt->daddr;
	ip_send_check((struct iphdr *)p);

	if (ch->arg.encap == L2TP_ENCAP_V3_UDP) {
		__be16 sport = ch->arg.local_port;
		u8 *udp = frame + 0x22;

		if (!sport)
			sport = inet_sk(udp_sock(ch))->inet_sport;
		*(u16 *)udp = sport;
		*(u16 *)(udp + 2) = ch->arg.remote_port;
		*(u16 *)(udp + 4) = htons(fp_buf_len(fpb) - 0x22);
		*(u32 *)(udp + 6) = 0x03000000;	/* csum 0 + ver 03 */
		*(u32 *)(udp + 0xc) = ch->arg.remote_sesid;
		p = frame + 0x32;
	} else {
		*(u32 *)(frame + 0x22) = ch->arg.remote_sesid;
		p = frame + 0x26;
	}
	if (ck)
		memcpy(p, ch->arg.remote_cookie, ck);
	p += ck;
	if (ch->arg.l2spec)
		*(u32 *)p = 0;

	fast_path_tx(rtdev, fpb);
	return 1;

slow:
	return fast_path_tx_slow(dev, fpb);
}

/*
 * l2tp_fp_fast_ppp_xmit - vendor 0x104be0, installed as
 * ndo_fast_path_xmit on ppp devices whose channel is an L2TP channel.
 *
 * Incoming frame: [ethernet(14)][IP packet] (packet_hook TX format).
 * The new headers overwrite the last 14 bytes before the PPP payload,
 * exactly like the vendor push (total header - 14).
 *
 * ADAPTED: the vendor branched on private ppp netdev fields for
 * MLPPP member selection, per-protocol fast-path permissions and
 * ppp compression state (dev+0x8f8/0x914/0x918/0x928/0x984);
 * 6.18 does not expose them, so the frame is always emitted as a
 * single-link uncompressed PPP session.
 */
static int l2tp_fp_fast_ppp_xmit(struct net_device *dev, struct fp_buf *fpb)
{
	struct l2tp_channel *ch = NULL, *c;
	u8 *frame = fp_buf_addr(fpb);
	unsigned int len = fp_buf_len(fpb);
	u32 payload = len - 0xe;
	u16 etype, pppproto;
	u32 ck, hdr_len;
	struct l2tp_rt *rt;
	struct net_device *rtdev;
	u16 udpproto;
	int i;

	if (len < 0x22)
		goto slow;
	if (*(u16 *)(frame + 0xc) == 0x0008) {
		if (l2tp_ip_is_syn(frame + 0xe, payload))
			goto slow;
	} else if (*(u16 *)(frame + 0xc) == 0xdd86 && payload > 0x3b &&
		   frame[0x14] == IPPROTO_TCP &&
		   ((*(u16 *)(frame + 0x42) >> 9) & 1)) {
		/* IPv6 TCP SYN (vendor 0x104c88) */
		goto slow;
	}

	/* find the L2TP channel bound to this ppp device */
	read_lock_bh(&l2tp_ses_lock);
	for (i = 0; i < L2TP_HLIST_SIZE && !ch; i++) {
		hlist_for_each_entry(c, &ses_table[i], ses_hash) {
			if (c->magic && c->ppp_dev == dev) {
				ch = c;
				break;
			}
		}
	}
	read_unlock_bh(&l2tp_ses_lock);
	if (!ch || !ch->arg.allow_fast_path)
		goto slow;

	/* the push amount (vendor 0x104d94): total header minus the 14
	 * ethernet bytes it overwrites */
	ck = ch->arg.remote_cookie_size;
	udpproto = ch->arg.encap == L2TP_ENCAP_V3_IP ? 0x73 : 0x11;
	if (ch->arg.encap == L2TP_ENCAP_V3_IP)
		hdr_len = 0x26 - 10 + ck;
	else if (ch->arg.encap == L2TP_ENCAP_V3_UDP)
		hdr_len = 0x26 + 2 + ck;
	else
		hdr_len = 0x26;		/* L2TPv2, no cookie */

	switch (*(u16 *)(frame + 0xc)) {
	case 0x0008:
		pppproto = 0x2100;		/* 0x0021 */
		etype = 0x0008;
		break;
	case 0xdd86:
		pppproto = 0x5700;		/* 0x0057 */
		etype = 0xdd86;
		break;
	case 0x4788:
		pppproto = 0x8102;		/* 0x0281 */
		etype = 0x4788;
		break;
	case 0x4888:
		pppproto = 0x8302;		/* 0x0283 */
		etype = 0x4888;
		break;
	default:
		goto slow;
	}

	if (ch->arg.address_family == AF_INET6) {
		hdr_len += 0x14;
		if (len < hdr_len)
			goto slow;
		rt = lookup_rt6(ch, dev);
		if (!rt || !(rt->ha_valid & 1) || !rt->dst6 ||
		    !rt->dst6->dev)
			goto slow;
		if (rt->dst6->dev->mtu < payload + hdr_len)
			goto slow;
		rtdev = rt->dst6->dev;
	} else {
		if (len < hdr_len || dev->mtu < payload + hdr_len)
			goto slow;
		rt = lookup_rt(ch, dev);
		if (!rt || !(rt->ha_valid & 1) || !rt->dst)
			goto slow;
		rtdev = rt->dst->dev;
	}

	if (rtdev->fp.stats) {
		struct fp_dev_pcpu_stats *st = this_cpu_ptr(rtdev->fp.stats);

		l2tp_stat_add32(1, &st->fp_tx_packet);
		l2tp_stat_add32(payload, &st->fp_tx_byte);
	}

	fp_buf_push(fpb, hdr_len);
	frame = fp_buf_addr(fpb);

	/* ethernet + IP headers */
	memcpy(frame + 6, rtdev->dev_addr, 6);
	memcpy(frame, rt->ha, 6);
	if (ch->arg.address_family == AF_INET6) {
		struct ipv6hdr *ip6h = (struct ipv6hdr *)(frame + 0xe);

		*(u16 *)(frame + 12) = 0xdd86;
		memset(ip6h, 0, sizeof(*ip6h));
		ip6h->version = 6;
		*(u16 *)&ip6h->flow_lbl[0] = (u16)ch->arg.local_sesid;
		ip6h->nexthdr = udpproto;
		ip6h->hop_limit = 0x40;
		memcpy(&ip6h->saddr, &rt->fl6.saddr, sizeof(ip6h->saddr));
		memcpy(&ip6h->daddr, &rt->fl6.daddr, sizeof(ip6h->daddr));
		ip6h->payload_len = htons(fp_buf_len(fpb) - 0xe -
					  sizeof(*ip6h));
	} else {
		struct iphdr *iph = (struct iphdr *)(frame + 0xe);

		*(u16 *)(frame + 12) = 0x0008;
		memset(iph, 0, sizeof(*iph));
		iph->version = 4;
		iph->ihl = 5;
		iph->tot_len = htons(fp_buf_len(fpb) - 0xe);
		iph->ttl = 0x40;
		iph->protocol = udpproto;
		iph->saddr = rt->saddr;
		iph->daddr = rt->daddr;
		iph->id = ch->peer ? l2tp_next_ip_id(ch->peer) : 0;
		ip_send_check(iph);
	}

	/* L2TP + PPP headers; the tail overwrites the incoming ethernet
	 * header (vendor 0x104f9c) */
	{
		u8 *lt = frame + (ch->arg.address_family == AF_INET6 ?
				  0xe + 0x28 : 0xe + 0x14);
		u8 *pp;

		if (ch->arg.encap == L2TP_ENCAP_V3_IP) {
			*(u32 *)lt = ch->arg.remote_sesid;
			pp = lt + 4;
			if (ck) {
				memcpy(pp, ch->arg.remote_cookie, ck);
				pp += ck;
			}
			*(u16 *)pp = 0x03ff;		/* HDLC ff 03 */
			*(u16 *)(pp + 2) = pppproto;
		} else {
			__be16 sport = inet_sk(udp_sock(ch))->inet_sport;
			u32 ip_len = ch->arg.address_family == AF_INET6 ?
				     0x28 : 0x14;
			u8 *udp = lt;

			*(u16 *)udp = sport;
			*(u16 *)(udp + 2) = ch->arg.remote_port;
			*(u16 *)(udp + 4) = htons(fp_buf_len(fpb) - 0xe -
						 ip_len);
			if (ch->arg.encap == L2TP_ENCAP_V3_UDP) {
				*(u32 *)(udp + 6) = 0x03000000;
				*(u32 *)(udp + 0xc) = ch->arg.remote_sesid;
				pp = udp + 0x10;
				if (ck) {
					memcpy(pp, ch->arg.remote_cookie, ck);
					pp += ck;
				}
			} else {
				*(u32 *)(udp + 6) = 0x02000000;
				*(u16 *)(udp + 0xa) =
					ch->arg.remote_tunid & 0xffff;
				*(u16 *)(udp + 0xc) =
					ch->arg.remote_sesid & 0xffff;
				pp = udp + 0xe;
			}
			*(u16 *)pp = 0x03ff;
			*(u16 *)(pp + 2) = pppproto;

			/* UDP checksum (vendor 0x1050ec) */
			{
				u32 udplen = fp_buf_len(fpb) - 0xe - ip_len;
				__wsum sum = csum_partial(udp, udplen, 0);
				__be16 csum;

				if (ch->arg.address_family == AF_INET6) {
					struct ipv6hdr *ip6h =
						(struct ipv6hdr *)(frame + 0xe);

					csum = csum_ipv6_magic(&ip6h->saddr,
							       &ip6h->daddr,
							       udplen,
							       IPPROTO_UDP,
							       sum);
				} else {
					struct iphdr *iph =
						(struct iphdr *)(frame + 0xe);
					u32 c = csum_tcpudp_nofold(iph->saddr,
								   iph->daddr,
								   udplen,
								   IPPROTO_UDP,
								   sum);

					csum = ~csum_fold(c);
				}
				*(u16 *)(udp + 6) = csum;
			}
		}
	}

	fast_path_tx(rtdev, fpb);
	return 1;

slow:
	return fast_path_tx_slow(dev, fpb);
}

/*
 * l2tp_fp_get_stats64 - vendor 0x1047c8, installed as ndo_get_stats64
 * on ppp devices carrying an L2TP channel.
 */
static void l2tp_fp_get_stats64(struct net_device *dev,
				struct rtnl_link_stats64 *stats)
{
	struct rtnl_link_stats64 pppst;

	fast_path_get_stats64(dev, stats);

	/* vendor added the private ppp->stats64 counters and then
	 * overwrote the error counters from dev->stats; the original
	 * ppp_get_stats64 computes the same sums */
	if (saved_ppp_get_stats64) {
		memset(&pppst, 0, sizeof(pppst));
		saved_ppp_get_stats64(dev, &pppst);
		stats->rx_packets += pppst.rx_packets;
		stats->tx_packets += pppst.tx_packets;
		stats->rx_bytes += pppst.rx_bytes;
		stats->tx_bytes += pppst.tx_bytes;
	}
	stats->rx_errors = dev->stats.rx_errors;
	stats->tx_errors = dev->stats.tx_errors;
	stats->rx_dropped = dev->stats.rx_dropped;
	stats->tx_dropped = dev->stats.tx_dropped;
	stats->rx_length_errors = dev->stats.rx_length_errors;
}

/*
 * l2tp_fp_ioctl - vendor 0x104ad8, installed as ndo_eth_ioctl on ppp
 * devices carrying an L2TP channel.  The RouterOS ppp stats ioctl
 * 0x89f0 returns ppp_stats extended with the fast-path counters.
 */
static int l2tp_fp_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd)
{
	struct ppp_stats st;

	if (cmd != L2TP_PPP_IOCGETSTATS)
		return saved_ppp_eth_ioctl ?
			saved_ppp_eth_ioctl(dev, ifr, cmd) : -EOPNOTSUPP;

	fast_path_update_stats(dev);
	ppp_get_stats(netdev_priv(dev), &st);
	st.p.ppp_ipackets += (u32)READ_ONCE(dev->fp.fp_rx_packet);
	st.p.ppp_ibytes += (u32)READ_ONCE(dev->fp.fp_rx_byte);
	st.p.ppp_opackets += (u32)READ_ONCE(dev->fp.fp_tx_packet);
	st.p.ppp_obytes += (u32)READ_ONCE(dev->fp.fp_tx_byte);
	if (copy_to_user(ifr->ifr_data, &st, sizeof(st)))
		return -EFAULT;
	return 0;
}

/* vendor pattern: register the ipproto handlers once the first device
 * attaches, remove them when the last one detaches. */
static void l2tp_fp_register_protos(void)
{
	pr_info("registering l2tp fp\n");
	fast_path_register_ipproto(0x11, l2tp_fp_rx);
	fast_path_register_ipproto(0x73, l2tp_fp_rx);
}

static void l2tp_fp_unregister_protos(void)
{
	pr_info("unregistering l2tp fp\n");
	fast_path_unregister_ipproto(0x11);
	fast_path_unregister_ipproto(0x73);
}

/*
 * l2tp_ppp_attach - vendor FUN_00105228 0x105228 (the netdev-notifier
 * half of l2tp_fp_device_event): installs the fast-path ops on a ppp
 * device that carries an L2TP channel.
 */
static void l2tp_ppp_attach(struct net_device *dev)
{
	struct net_device_ops *ops = (struct net_device_ops *)dev->netdev_ops;

	if (ops->ndo_fast_path_xmit)
		return;

	if (!l2tp_ppp_fp_ops_ready) {
		l2tp_ppp_fp_ops = *ops;
		l2tp_ppp_fp_ops.ndo_fast_path_xmit = l2tp_fp_fast_ppp_xmit;
		l2tp_ppp_fp_ops.ndo_eth_ioctl = l2tp_fp_ioctl;
		l2tp_ppp_fp_ops.ndo_get_stats64 = l2tp_fp_get_stats64;
		saved_ppp_eth_ioctl = ops->ndo_eth_ioctl;
		saved_ppp_get_stats64 = ops->ndo_get_stats64;
		l2tp_ppp_fp_ops_ready = true;
	}
	dev->netdev_ops = &l2tp_ppp_fp_ops;

	if (atomic_inc_return(&l2tp_fp_attached) == 1)
		l2tp_fp_register_protos();
}

/*
 * l2tp_fp_device_event - vendor 0x1052e0.
 * NETDEV_REGISTER: hook l2tpeth devices (ndo_start_xmit ==
 * l2tpeth_dev_xmit, IPv4 only, like the vendor) and ppp devices that
 * carry an L2TP channel; NETDEV_UNREGISTER: undo the ppp hook.
 *
 * ADAPTED: the vendor detected "our ppp device" by walking the
 * private ppp->channels list and comparing chan->ops->start_xmit with
 * l2tp_xmit/l2tp_xmit6.  The reconstruction matches ppp device names
 * against ppp_dev_name() of the registered L2TP ppp channels and
 * caches the mapping in ch->ppp_dev for l2tp_fp_rx / xmit.
 */
static int l2tp_fp_device_event(struct notifier_block *nb,
				unsigned long event, void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);

	switch (event) {
	case NETDEV_UNREGISTER:
		if (dev->netdev_ops &&
		    dev->netdev_ops->ndo_fast_path_xmit ==
					l2tp_fp_fast_ppp_xmit) {
			if (atomic_dec_return(&l2tp_fp_attached) == 0)
				l2tp_fp_unregister_protos();
			write_lock_bh(&l2tp_ses_lock);
			{
				int i;
				struct l2tp_channel *ch;

				for (i = 0; i < L2TP_HLIST_SIZE; i++) {
					hlist_for_each_entry(ch, &ses_table[i],
							     ses_hash) {
						if (ch->ppp_dev == dev)
							ch->ppp_dev = NULL;
					}
				}
			}
			write_unlock_bh(&l2tp_ses_lock);
		}
		break;

	case NETDEV_REGISTER:
		if (!dev->netdev_ops)
			break;
		if (dev->netdev_ops->ndo_start_xmit == l2tpeth_dev_xmit) {
			if (dev->netdev_ops->ndo_fast_path_xmit)
				break;
			if (!l2tpeth_fp_ops_ready) {
				l2tpeth_fp_ops = *dev->netdev_ops;
				l2tpeth_fp_ops.ndo_fast_path_xmit =
					l2tp_fp_fast_eth_xmit;
				l2tpeth_fp_ops_ready = true;
			}
			dev->netdev_ops = &l2tpeth_fp_ops;
			if (atomic_inc_return(&l2tp_fp_attached) == 1)
				l2tp_fp_register_protos();
		} else if (dev->netdev_ops->ndo_start_xmit ==
			   ppp_start_xmit) {
			/* find one of our channels bound to this ppp unit */
			struct l2tp_channel *ch = NULL;
			int i;

			write_lock_bh(&l2tp_ses_lock);
			for (i = 0; i < L2TP_HLIST_SIZE && !ch; i++) {
				struct l2tp_channel *c;

				hlist_for_each_entry(c, &ses_table[i],
						     ses_hash) {
					if (c->magic == 0 ||
					    c->arg.wire_type == L2TP_CH_ETHER ||
					    !c->ppp_chan.ppp)
						continue;
					{
						char *nm =
							ppp_dev_name(&c->ppp_chan);

						if (nm && !strcmp(nm,
								  dev->name)) {
							c->ppp_dev = dev;
							ch = c;
							break;
						}
					}
				}
			}
			write_unlock_bh(&l2tp_ses_lock);
			if (ch)
				l2tp_ppp_attach(dev);
		}
		break;
	}
	return NOTIFY_DONE;
}

static struct notifier_block l2tp_fp_notifier = {
	.notifier_call = l2tp_fp_device_event,
};

/*
 * l2tp_chan_attached - vendor 0x1059a0: kernel callback fired when a
 * ppp channel attaches to a unit in the vendor's patched
 * ppp_generic.  6.18 has no such callback; the reconstruction
 * performs the attach from the NETDEV_REGISTER path instead (see
 * l2tp_fp_device_event).  Kept as the documented no-op.
 */
static void __maybe_unused l2tp_chan_attached(struct l2tp_channel *ch)
{
	if (!ch->ppp_chan.ppp)
		return;
	/* nothing else to do here: ppp_dev_name() is matched when the
	 * ppp netdev registers (l2tp_fp_device_event) */
}

/* l2tp_fp_init / l2tp_fp_exit - vendor 0x1059bc / 0x1059e0. */
static int l2tp_fp_init(void)
{
	return register_netdevice_notifier(&l2tp_fp_notifier);
}

static void l2tp_fp_exit(void)
{
	unregister_netdevice_notifier(&l2tp_fp_notifier);
}

/* --------------------------------------------------------------------- */
/* vrf socket ioctls (vendor L2TP_IOCVRF_ADD / DEL inside l2tp_ioctl)    */

/*
 * l2tp_vrf_add - vendor L2TP_IOCVRF_ADD path (0x1017dc area).
 * arg: {u32 encap, u32 vrf_ifindex, u32 local_addr}.
 * Creates a socket bound to the vrf interface (raw IP proto 0x73 or
 * UDP), optionally connected to the given peer address, and adds it to
 * the per-vrf table.
 */
static int l2tp_vrf_add(u32 encap, u32 vrf_ifindex, u32 local_addr)
{
	struct socket *sock = NULL;
	struct sockaddr_in sa;
	struct l2tp_vrf_socket *vs;
	int err;

	/* refuse duplicates on (encap, vrf) (vendor 0x1018a8 area) */
	read_lock_bh(&l2tp_vrf_lock);
	list_for_each_entry(vs, &l2tp_vrf_sockets, list) {
		if (vs->encap == encap && vs->vrf_ifindex == vrf_ifindex) {
			read_unlock_bh(&l2tp_vrf_lock);
			return 0;
		}
	}
	read_unlock_bh(&l2tp_vrf_lock);

	if (encap == L2TP_ENCAP_V3_IP)
		err = sock_create(AF_INET, SOCK_RAW, L2TP_IP_PROTO, &sock);
	else
		err = sock_create(AF_INET, SOCK_DGRAM, 0, &sock);
	if (err) {
		pr_info("l2tp_add_vrf_socket: failed to create socket (%d)\n",
			err);
		goto fail;
	}

	lock_sock(sock->sk);
	if (vrf_ifindex)
		sock->sk->sk_bound_dev_if = vrf_ifindex;
	release_sock(sock->sk);
	sock->sk->sk_rcvbuf = 0xa20;
	if (encap != L2TP_ENCAP_V3_IP) {
		sock->sk->sk_data_ready = l2tp_data_ready_udp;
		sock->sk->sk_backlog_rcv = l2tp_lockless_rcv_udp;
	} else {
		sock->sk->sk_data_ready = l2tp_data_ready_ip;
		sock->sk->sk_backlog_rcv = l2tp_lockless_rcv_ip;
	}

	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	if (encap != L2TP_ENCAP_V3_IP)
		sa.sin_port = L2TP_UDP_PORT_BE;
	err = kernel_bind(sock, (struct sockaddr_unsized *)&sa, sizeof(sa));
	if (err) {
		pr_info("l2tp_add_vrf_socket: socket setup failed (%d)\n", err);
		goto fail;
	}
	if (local_addr) {
		/* vendor connected the UDP socket to the peer address so
		 * only that peer's packets are received */
		memset(&sa, 0, sizeof(sa));
		sa.sin_family = AF_INET;
		sa.sin_port = L2TP_UDP_PORT_BE;
		sa.sin_addr.s_addr = local_addr;
		kernel_connect(sock, (struct sockaddr *)&sa, sizeof(sa), 0);
	}

	vs = kmalloc(sizeof(*vs), GFP_KERNEL);
	if (!vs) {
		pr_info("l2tp_add_vrf_socket: out of memory\n");
		goto fail;
	}
	vs->sock = sock;
	vs->encap = encap;
	vs->vrf_ifindex = vrf_ifindex;
	vs->port = inet_sk(sock->sk)->inet_sport;

	write_lock_bh(&l2tp_vrf_lock);
	list_add_tail(&vs->list, &l2tp_vrf_sockets);
	write_unlock_bh(&l2tp_vrf_lock);
	return 0;

fail:
	if (sock)
		sock_release(sock);
	pr_info("l2tp_ioctl: failed to add vrf socket");
	return -EFAULT;			/* vendor -0xe */
}

/* l2tp_vrf_del - vendor L2TP_IOCVRF_DEL path (0x101604 area). */
static int l2tp_vrf_del(u32 encap, u32 vrf_ifindex, __be16 port)
{
	struct l2tp_vrf_socket *vs;

	write_lock_bh(&l2tp_vrf_lock);
	list_for_each_entry(vs, &l2tp_vrf_sockets, list) {
		if (vs->encap == encap && vs->vrf_ifindex == vrf_ifindex &&
		    vs->port == port) {
			list_del_init(&vs->list);
			write_unlock_bh(&l2tp_vrf_lock);
			sock_release(vs->sock);
			kfree(vs);
			return 0;
		}
	}
	write_unlock_bh(&l2tp_vrf_lock);
	pr_info("l2tp_ioctl: failed to remove vrf socket (port %u, vrf %d)",
		ntohs(port), vrf_ifindex);
	return -EFAULT;
}

/* l2tp_vrf_release_all - vendor FUN_00100d80. */
static void l2tp_vrf_release_all(void)
{
	struct l2tp_vrf_socket *vs, *n;

	write_lock_bh(&l2tp_vrf_lock);
	list_for_each_entry_safe(vs, n, &l2tp_vrf_sockets, list) {
		list_del_init(&vs->list);
		sock_release(vs->sock);
		kfree(vs);
	}
	write_unlock_bh(&l2tp_vrf_lock);
}

/* --------------------------------------------------------------------- */
/* module init / exit                                                    */

/*
 * init_module - vendor 0x10f760.
 * Creates the four L2TP sockets, binds them and registers the misc
 * device and the fast-path notifier.
 */
static int __init l2tp_init(void)
{
	struct sockaddr_in sa4;
	struct sockaddr_in6 sa6;
	int err;

	pr_info("l2tp_init\n");

	skb_queue_head_init(&l2tp_local_queue);

	err = misc_register(&l2tp_misc);
	if (err) {
		pr_info("l2tp: failed to register char device\n");
		return err;
	}

	if (sock_create(AF_INET, SOCK_RAW, L2TP_IP_PROTO, &l2tp_ip4_socket) ||
	    sock_create(AF_INET6, SOCK_RAW, L2TP_IP_PROTO, &l2tp_ip6_socket) ||
	    sock_create(AF_INET, SOCK_DGRAM, 0, &l2tp_udp4_socket) ||
	    sock_create(AF_INET6, SOCK_DGRAM, 0, &l2tp_udp6_socket)) {
		pr_info("l2tp_init_socket: failed to create socket\n");
		goto err_socks;
	}

	pr_info("l2tp_init_socket: socket created\n");

	l2tp_udp4_socket->sk->sk_rcvbuf = 0xa20;
	l2tp_udp6_socket->sk->sk_rcvbuf = 0xa20;
	l2tp_ip4_socket->sk->sk_reuse = 1;
	l2tp_ip4_socket->sk->sk_rcvbuf = 0xa20;
	l2tp_ip6_socket->sk->sk_reuse = 1;
	l2tp_ip6_socket->sk->sk_rcvbuf = 0xa20;
	/* vendor: the udp6 socket gets IPV6_V6ONLY so [::]:1701 and
	 * 0.0.0.0:1701 can coexist */
	l2tp_udp6_socket->sk->sk_ipv6only = 1;

	memset(&sa4, 0, sizeof(sa4));
	sa4.sin_family = AF_INET;
	sa4.sin_port = L2TP_UDP_PORT_BE;
	err = kernel_bind(l2tp_udp4_socket, (struct sockaddr_unsized *)&sa4,
			  sizeof(sa4));
	if (err)
		goto err_bind;

	memset(&sa6, 0, sizeof(sa6));
	sa6.sin6_family = AF_INET6;
	sa6.sin6_port = L2TP_UDP_PORT_BE;
	err = kernel_bind(l2tp_udp6_socket, (struct sockaddr_unsized *)&sa6,
			  sizeof(sa6));
	if (err)
		goto err_bind;

	/* raw IP sockets bind to the wildcard address (vendor local_58) */
	memset(&sa4, 0, sizeof(sa4));
	sa4.sin_family = AF_INET;
	err = kernel_bind(l2tp_ip4_socket, (struct sockaddr_unsized *)&sa4,
			  sizeof(sa4));
	if (err)
		goto err_bind;

	memset(&sa6, 0, sizeof(sa6));
	sa6.sin6_family = AF_INET6;
	err = kernel_bind(l2tp_ip6_socket, (struct sockaddr_unsized *)&sa6,
			  sizeof(sa6));
	if (err)
		goto err_bind;

	pr_info("l2tp_init_socket: sockets bound\n");

	l2tp_udp4_socket->sk->sk_data_ready = l2tp_data_ready_udp;
	l2tp_udp4_socket->sk->sk_backlog_rcv = l2tp_lockless_rcv_udp;
	l2tp_udp6_socket->sk->sk_data_ready = l2tp_data_ready_udp;
	l2tp_udp6_socket->sk->sk_backlog_rcv = l2tp_lockless_rcv_udp;
	l2tp_ip4_socket->sk->sk_data_ready = l2tp_data_ready_ip;
	l2tp_ip4_socket->sk->sk_backlog_rcv = l2tp_lockless_rcv_ip;
	l2tp_ip6_socket->sk->sk_data_ready = l2tp_data_ready_ip6;
	l2tp_ip6_socket->sk->sk_backlog_rcv = l2tp_lockless_rcv_ip6;

	l2tp_fp_init();
	return 0;

err_bind:
	pr_info("l2tp_init_socket: bind failed (%d)\n", err);
err_socks:
	if (l2tp_udp4_socket)
		sock_release(l2tp_udp4_socket);
	if (l2tp_udp6_socket)
		sock_release(l2tp_udp6_socket);
	if (l2tp_ip4_socket)
		sock_release(l2tp_ip4_socket);
	if (l2tp_ip6_socket)
		sock_release(l2tp_ip6_socket);
	l2tp_udp4_socket = NULL;
	l2tp_udp6_socket = NULL;
	l2tp_ip4_socket = NULL;
	l2tp_ip6_socket = NULL;
	misc_deregister(&l2tp_misc);
	return -EIO;
}

/*
 * cleanup_module - vendor 0x101eb0.
 * ADAPTED: l2tp_del_all() runs before the sockets are released so no
 * channel survives the module (the vendor leaked them here).
 */
static void __exit l2tp_exit(void)
{
	pr_info("l2tp_exit\n");
	l2tp_fp_exit();
	l2tp_del_all();
	/* ADAPTED: the vendor never unregistered the ipproto handlers
	 * from the eth device path (its counter only decrements for
	 * ppp devices); force-remove them here so packet_hook holds no
	 * dangling pointers after rmmod. */
	if (atomic_xchg(&l2tp_fp_attached, 0))
		l2tp_fp_unregister_protos();
	if (l2tp_udp4_socket)
		sock_release(l2tp_udp4_socket);
	if (l2tp_udp6_socket)
		sock_release(l2tp_udp6_socket);
	if (l2tp_ip4_socket)
		sock_release(l2tp_ip4_socket);
	if (l2tp_ip6_socket)
		sock_release(l2tp_ip6_socket);
	l2tp_vrf_release_all();
	misc_deregister(&l2tp_misc);
}

module_init(l2tp_init);
module_exit(l2tp_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS L2TP/L2TPv3 tunnel with packet_hook fast path");
