// SPDX-License-Identifier: GPL-2.0
/*
 * mesh_notify.c - kernel -> userspace notification channel (netlink unit 25).
 *
 * Recovered from RouterOS 7.26beta7 mesh.ko (sha256 5dea8195...).
 * REA addresses:
 *   notify_sock_rx      0x101da0 (no-op input callback)
 *   notify_broadcast    0x101da4
 *   notify_alloc        0x101dc8
 *   m_notify_init       0x101e18
 *   m_notify_cleanup    0x101e90
 *   m_notify_xmit       0x101eb0
 *   m_notify_receive    0x101f18
 *   m_notify_aged_alloc 0x101fac
 *   m_notify_aged_add   0x101fb8
 *   m_notify_aged_send  0x102040
 *
 * Wire format (validated against the userspace parser nova/bin/mesh 0x18f34
 * and the group-1/group-2 sockets created at 0x1bba0):
 *
 *   +0x00 u32 mesh_ifindex   (*mesh_priv->dev->ifindex)
 *   +0x04 u32 type/reason    (flags + sub-code, see m_xmit/m_receive)
 *   +0x08 u32 port_ifindex   (0 for xmit messages, port ifindex else)
 *   +0x0c u32 frame_len
 *   +0x10 u8  frame[frame_len]
 *
 * For the aged-FDB notification type 0x0e there is no second header; the
 * message ends at +0x08 and the remainder is an array of 12-byte records:
 *   +0 u32 ifindex, +4 u8 mac[6], +10 u16 padding (vendor leaves it as-is).
 */
#include <linux/module.h>
#include <linux/netlink.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/numa.h>
#include <linux/if_ether.h>
#include <net/net_namespace.h>

#include "mesh.h"

#define MESH_NETLINK_UNIT	25
#define MESH_NETLINK_GROUPS	0x20	/* cfg.groups from REA 0x101e18 */
#define MESH_NL_GROUP_AGED	1
#define MESH_NL_GROUP_FRAME	2

static struct sock *mesh_nl_sock;

/* Vendor 0x101da0: the kernel side never consumes user messages. */
static void notify_sock_rx(struct sk_buff *skb)
{
	(void)skb;
}

static void notify_broadcast(struct sk_buff *skb, u32 group)
{
	netlink_broadcast(mesh_nl_sock, skb, 0, group, GFP_ATOMIC);
}

/*
 * Vendor 0x101dc8: allocate the message and write the generic 8-byte
 * header {mesh ifindex, type}.  Caller appends the second header and body.
 */
static struct sk_buff *notify_alloc(struct mesh_priv *priv, u32 type, int size)
{
	struct sk_buff *skb;
	__u32 *h;

	skb = __alloc_skb(size + 8, GFP_ATOMIC, 0, NUMA_NO_NODE);
	if (!skb)
		return NULL;
	h = (__u32 *)skb_put(skb, 8);
	h[0] = priv->dev->ifindex;
	h[1] = type;
	return skb;
}

int m_notify_init(void)
{
	struct netlink_kernel_cfg cfg = {
		.groups = MESH_NETLINK_GROUPS,
		.input = notify_sock_rx,
	};

	mesh_nl_sock = __netlink_kernel_create(&init_net, MESH_NETLINK_UNIT,
					       &__this_module, &cfg);
	return mesh_nl_sock ? 0 : -EIO;	/* vendor returns 0xfffffffb */
}

void m_notify_cleanup(void)
{
	if (!mesh_nl_sock)
		return;
	netlink_kernel_release(mesh_nl_sock);
	mesh_nl_sock = NULL;
}

/*
 * Vendor 0x101eb0: xmit-side event.
 *   {mesh ifindex, reason}, {0, frame_len}, frame bytes; group 2.
 */
void m_notify_xmit(struct mesh_priv *priv, u32 type, struct sk_buff *skb)
{
	struct sk_buff *msg;
	__u32 *h;
	void *dest;

	msg = notify_alloc(priv, type, skb->len + 8);
	if (!msg)
		return;
	h = (__u32 *)skb_put(msg, 8);
	h[0] = 0;
	h[1] = skb->len;
	dest = skb_put(msg, skb->len);
	memcpy(dest, skb->data, skb->len);
	notify_broadcast(msg, MESH_NL_GROUP_FRAME);
}

/*
 * Vendor 0x101f18: receive-side event.
 *   {mesh ifindex, reason}, {port ifindex, frame_len}, frame bytes.
 * Type 0x110001 goes to group 1, everything else to group 2.
 */
void m_notify_receive(struct mesh_port *port, u32 type, struct sk_buff *skb)
{
	struct sk_buff *msg;
	__u32 *h;
	void *dest;

	msg = notify_alloc(port->mesh, type, skb->len + 8);
	if (!msg)
		return;
	h = (__u32 *)skb_put(msg, 8);
	h[0] = port->dev->ifindex;
	h[1] = skb->len;
	dest = skb_put(msg, skb->len);
	memcpy(dest, skb->data, skb->len);
	notify_broadcast(msg, type == 0x110001 ?
			 MESH_NL_GROUP_AGED : MESH_NL_GROUP_FRAME);
}

/* Vendor 0x101fac: message with type 0x0e and 0x4b0 bytes of record room. */
struct sk_buff *m_notify_aged_alloc(struct mesh_priv *priv)
{
	return notify_alloc(priv, 0x0e, 0x4b0);
}

/*
 * Vendor 0x101fb8: append one 12-byte record.  Returns -1 when the skb is
 * nonlinear or full, 1 when room remains for another record, 0 otherwise.
 */
int m_notify_aged_add(struct sk_buff *skb, struct mesh_fdb_entry *e)
{
	struct mesh_aged_rec *rec;

	if (skb->data_len || skb_tailroom(skb) < 0xc)
		return -1;
	rec = (struct mesh_aged_rec *)skb_put(skb, 0xc);
	rec->ifindex = e->port ? e->port->dev->ifindex : 0;
	memcpy(rec->mac, e->mac, 6);
	/* rec->pad intentionally left untouched, as in the vendor module. */
	return skb_tailroom(skb) >= 0xc;
}

void m_notify_aged_send(struct sk_buff *skb)
{
	notify_broadcast(skb, MESH_NL_GROUP_AGED);
}
