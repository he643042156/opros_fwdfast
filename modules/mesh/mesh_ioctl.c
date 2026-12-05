// SPDX-License-Identifier: GPL-2.0
/*
 * mesh_ioctl.c - SIOCDEVPRIVATE ioctl front ends and the 16 io_* commands.
 *
 * Recovered from RouterOS 7.26beta7 mesh.ko (sha256 5dea8195...).
 * REA addresses:
 *   mesh_dummy_ioctl   0x1007d0   (0x89f5 add iface / 0x89f6 del iface)
 *   io_port_setcfg     0x100a44
 *   io_setcfg          0x100a64
 *   mesh_update_port_flags 0x1009fc
 *   io_port_add        0x100b68
 *   io_port_del        0x100d1c
 *   io_fdb_getcfg      0x100db8
 *   io_fdb_setcfg      0x100e30
 *   io_fdb_del         0x100ee8
 *   io_fdb_add         0x100f88
 *   io_rexmit          0x1010bc
 *   io_forward_local   0x10115c
 *   io_tx_slave        0x1011e8
 *   io_receive_local   0x101300
 *   io_flood_request   0x101380
 *   io_send            0x10147c
 *   io_flood           0x101550
 *   io_rereceive       0x1016c4
 *   mesh_ioctl         0x101770   (dispatch table DAT_00102cf0)
 *
 * The vendor writes a 14-byte Ethernet header (dst ff:ff:ff:ff:ff:ff, src =
 * mesh interface MAC, host-order EtherType 0xab9a) and reserves 16 bytes of
 * headroom for locally generated control frames; the same helpers are used
 * here.  The vendor's raw skb field writes map to the standard helpers:
 *   0x101009cc -> skb_reset_mac_header()
 *   0x10100ca0 -> skb_set_network_header(skb, ETH_HLEN)
 *   0x10100cb4 -> __alloc_skb(size, GFP_ATOMIC, 0, NUMA_NO_NODE)
 *   0x101010a8 -> local_bh_disable() / 0x10100a74 -> local_bh_enable()
 */
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/jiffies.h>
#include <linux/time.h>
#include <linux/numa.h>
#include <linux/string.h>
#include <linux/rcupdate.h>
#include <net/net_namespace.h>

#include "mesh.h"

static int io_port_setcfg(struct mesh_priv *priv, struct net_device *dev,
			  void *data, u32 len, u32 *out, u32 outlen);
static int io_setcfg(struct mesh_priv *priv, struct net_device *dev,
		     void *data, u32 len, u32 *out, u32 outlen);
static int io_port_add(struct mesh_priv *priv, struct net_device *dev,
		       void *data, u32 len, u32 *out, u32 outlen);
static int io_fdb_getcfg(struct mesh_priv *priv, struct net_device *dev,
			 void *data, u32 len, u32 *out, u32 outlen);
static int io_fdb_setcfg(struct mesh_priv *priv, struct net_device *dev,
			 void *data, u32 len, u32 *out, u32 outlen);
static int io_fdb_del(struct mesh_priv *priv, struct net_device *dev,
		      void *data, u32 len, u32 *out, u32 outlen);
static int io_fdb_add(struct mesh_priv *priv, struct net_device *dev,
		      void *data, u32 len, u32 *out, u32 outlen);
static int io_rexmit(struct mesh_priv *priv, struct net_device *dev,
		     void *data, u32 len, u32 *out, u32 outlen);
static int io_forward_local(struct mesh_priv *priv, struct net_device *dev,
			    void *data, u32 len, u32 *out, u32 outlen);
static int io_tx_slave(struct mesh_priv *priv, struct net_device *dev,
		       void *data, u32 len, u32 *out, u32 outlen);
static int io_receive_local(struct mesh_priv *priv, struct net_device *dev,
			    void *data, u32 len, u32 *out, u32 outlen);
static int io_flood_request(struct mesh_priv *priv, struct net_device *dev,
			    void *data, u32 len, u32 *out, u32 outlen);
static int io_send(struct mesh_priv *priv, struct net_device *dev,
		   void *data, u32 len, u32 *out, u32 outlen);
static int io_flood(struct mesh_priv *priv, struct net_device *dev,
		    void *data, u32 len, u32 *out, u32 outlen);
static int io_rereceive(struct mesh_priv *priv, struct net_device *dev,
			void *data, u32 len, u32 *out, u32 outlen);

/* DAT_00102cf0, 16 entries of 0x18 bytes (cmd/minlen/outlen/flags/fn). */
static const struct mesh_cmd mesh_cmds[] = {
	{ MESH_CMD_SEND,          6,    0, 0x7, io_send },
	{ MESH_CMD_FLOOD,         6,    0, 0x6, io_flood },
	{ MESH_CMD_REXMIT,        4,    0, 0x4, io_rexmit },
	{ MESH_CMD_RERECEIVE,     4,    0, 0x7, io_rereceive },
	{ MESH_CMD_FDB_ADD,       0x14, 0, 0x2, io_fdb_add },
	{ MESH_CMD_FDB_DEL,       6,    0, 0x0, io_fdb_del },
	{ MESH_CMD_FDB_SETCFG,    0x10, 0, 0x2, io_fdb_setcfg },
	{ MESH_CMD_FDB_GETCFG,    0x10, 4, 0x0, io_fdb_getcfg },
	{ MESH_CMD_PORT_ADD,      4,    0, 0x1, io_port_add },
	{ MESH_CMD_PORT_DEL,      0,    0, 0x3, io_port_del },
	{ MESH_CMD_PORT_SETCFG,   4,    0, 0x3, io_port_setcfg },
	{ MESH_CMD_SETCFG,        4,    0, 0x0, io_setcfg },
	{ MESH_CMD_FLOOD_REQUEST, 4,    0, 0x4, io_flood_request },
	{ MESH_CMD_RECEIVE_LOCAL, 4,    0, 0x4, io_receive_local },
	{ MESH_CMD_FORWARD_LOCAL, 4,    0, 0x6, io_forward_local },
	{ MESH_CMD_TX_SLAVE,      4,    0, 0x7, io_tx_slave },
};

/* ------------------------------------------------------- 0x89f5 / 0x89f6 */

int mesh_dummy_ioctl(struct net_device *dev, struct ifreq *ifr,
		     void __user *data, int cmd)
{
	struct mesh_iface_arg arg;
	int ret;

	(void)dev;
	(void)ifr;
	if ((u32)(cmd - MESH_IOCTL_IFACE_ADD) >= 2)
		return -EINVAL;
	if (copy_from_user(&arg, data, sizeof(arg)))
		return -EFAULT;

	if (cmd == MESH_IOCTL_IFACE_ADD) {
		struct mesh_priv *priv;

		ret = -EINVAL;
		priv = m_iface_add(arg.name);
		if (priv) {
			ret = 0;
			list_add(&priv->iface_list, &mesh_ifaces);
			arg.value = priv->dev->ifindex;
		}
	} else {
		struct mesh_priv *priv;

		ret = -ESRCH;
		list_for_each_entry(priv, &mesh_ifaces, iface_list) {
			if (strcmp(priv->dev->name, arg.name) == 0) {
				if (netif_running(priv->dev)) {
					ret = -EBUSY;
				} else {
					list_del(&priv->iface_list);
					m_iface_del(priv);
					ret = 0;
				}
				goto out;
			}
		}
	}
out:
	if (copy_to_user(data, &arg, sizeof(arg)))
		return -EFAULT;
	return ret;
}

/* ------------------------------------------------------------- 0x89f7 */

int mesh_ioctl(struct net_device *dev, struct ifreq *ifr,
	       void __user *data, int cmd)
{
	struct mesh_ioc ioc;
	struct mesh_priv *priv = netdev_priv(dev);
	struct net_device *odev = NULL;
	const struct mesh_cmd *c = NULL;
	u32 flags;
	unsigned int i;
	int ret;

	(void)ifr;
	if (cmd != MESH_IOCTL_INSTANCE)
		return -EOPNOTSUPP;
	if (copy_from_user(&ioc, data, sizeof(ioc)))
		return -EFAULT;

	if (ioc.ifindex > 0) {
		odev = dev_get_by_index(&init_net, ioc.ifindex);
		if (!odev)
			return -ESRCH;
	}
	for (i = 0; i < ARRAY_SIZE(mesh_cmds); i++) {
		if (mesh_cmds[i].cmd == ioc.cmd) {
			c = &mesh_cmds[i];
			break;
		}
	}
	if (!c) {
		ret = -EOPNOTSUPP;
		goto out;
	}
	flags = c->flags;
	if ((flags & MESH_CMD_F_DEV_REQUIRED) && !odev) {
		ret = -ESRCH;
		goto out;
	}
	if (odev) {
		struct mesh_port *port = odev->rx_handler_data;

		if ((port && port->mesh != priv) ||
		    ((flags & MESH_CMD_F_PORT_REQUIRED) && !port)) {
			ret = -EINVAL;
			goto out;
		}
	}
	if (ioc.len < c->minlen ||
	    (!(flags & MESH_CMD_F_VAR_LEN) && ioc.len != c->minlen)) {
		printk("mesh: cmd %u bad len %u (len %u, flags %u)\n",
		       ioc.cmd, c->minlen, ioc.len, flags);
		ret = -EINVAL;
		goto out;
	}
	if (ioc.outlen < c->outlen ||
	    (!(flags & MESH_CMD_F_VAR_OUTLEN) && ioc.outlen != c->outlen)) {
		printk("mesh: cmd %u bad outlen %u (%u)\n",
		       ioc.cmd, c->outlen, ioc.outlen);
		ret = -EINVAL;
		goto out;
	}
	/*
	 * Safety deviation (integration wave; REA evidence dossier 5.1/5.3 and
	 * userspace wrapper 0x155cc): the vendor copies only 0x214 bytes and its
	 * userspace wrapper only 0x200 payload bytes, but the len field is
	 * unclamped; io_send/io_flood then read len bytes from the on-stack
	 * 512-byte data[] array.  On 6.18 that crosses the kernel-stack top and
	 * Oopses (observed: len 0x606).  Clamp to the representable payload so
	 * the first 512 bytes are delivered instead of a fatal OOB read.
	 */
	if (ioc.len > MESH_IOC_DATA_LEN) {
		pr_warn_ratelimited("mesh: cmd %u len %u exceeds UAPI data (%u), clamped\n",
				    ioc.cmd, ioc.len, MESH_IOC_DATA_LEN);
		ioc.len = MESH_IOC_DATA_LEN;
	}
	printk("mesh: MIO cmd %d\n", ioc.cmd);
	ret = c->fn(priv, odev, ioc.data, ioc.len, &ioc.out, ioc.outlen);
out:
	if (odev)
		dev_put(odev);
	return ret;
}

/* --------------------------------------------------------- io helpers */

/*
 * Vendor FUN_00100cb4 + the two header-reset helpers: linear skb with
 * 16 bytes of headroom holding a verbatim copy of the command payload.
 */
static struct sk_buff *mesh_skb_from_data(const void *data, u32 len)
{
	struct sk_buff *skb;

	skb = __alloc_skb(len + 0x10, GFP_ATOMIC, 0, NUMA_NO_NODE);
	if (!skb)
		return NULL;
	skb_reserve(skb, 0x10);
	memcpy(skb_put(skb, len), data, len);
	skb_reset_mac_header(skb);
	skb_set_network_header(skb, ETH_HLEN);
	return skb;
}

/* Locally generated control frame: 14-byte header + payload, 16 headroom. */
static struct sk_buff *mesh_skb_ctrl(struct mesh_priv *priv, const void *data,
				     u32 len)
{
	struct sk_buff *skb;
	u8 *h;
	u16 etype = MESH_ETH_P_CTRL;

	skb = __alloc_skb(len + 0x1e, GFP_ATOMIC, 0, NUMA_NO_NODE);
	if (!skb)
		return NULL;
	skb_reserve(skb, 0x10);
	h = skb_put(skb, ETH_HLEN);
	memset(h, 0xff, 6);
	memcpy(h + 6, priv->dev->dev_addr, 6);
	memcpy(h + 12, &etype, sizeof(etype));
	memcpy(skb_put(skb, len), data, len);
	skb_reset_mac_header(skb);
	skb_set_network_header(skb, ETH_HLEN);
	skb->protocol = (__force __be16)MESH_ETH_P_CTRL;
	return skb;
}

static u16 mesh_skb_ethertype(struct sk_buff *skb)
{
	u16 proto;

	memcpy(&proto, skb->data + 12, sizeof(proto));
	return proto;
}

/* --------------------------------------------------------- port ioctls */

static int io_port_setcfg(struct mesh_priv *priv, struct net_device *dev,
			  void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_port *port = dev->rx_handler_data;

	(void)len; (void)out; (void)outlen;
	port->cfg = *(u32 *)data;
	mesh_update_port_flags(priv);
	return 0;
}

static int io_setcfg(struct mesh_priv *priv, struct net_device *dev,
		     void *data, u32 len, u32 *out, u32 outlen)
{
	(void)dev; (void)len; (void)out; (void)outlen;
	priv->cfg = *(u32 *)data;
	return 0;
}

/* Vendor 0x101009fc. */
void mesh_update_port_flags(struct mesh_priv *priv)
{
	struct mesh_port *port;
	u32 flags = priv->port_flags & ~3u;

	list_for_each_entry(port, &priv->ports, node) {
		if (port->cfg & MESH_PCFG_ROUTE_A)
			flags |= 1;
		if (port->cfg & MESH_PCFG_ENCAP)
			flags |= 2;
	}
	priv->port_flags = flags;
}

/*
 * Vendor 0x100b68.  The port object is stored in dev->rx_handler_data, the
 * device is enslaved with netdev_master_upper_dev_link() and made
 * promiscuous; no per-port rx_handler is registered (packet_hook's global
 * raw handler finds ports through rx_handler_data).
 */
static int io_port_add(struct mesh_priv *priv, struct net_device *dev,
		       void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_port *port;
	int err;

	(void)len; (void)out; (void)outlen;
	if (dev->rx_handler_data)
		return -EBUSY;			/* vendor 0xfffffff0 */
	port = kmalloc(sizeof(*port), GFP_ATOMIC);
	if (!port)
		return -ENOMEM;
	memset(port, 0, sizeof(*port));
	dev_hold(dev);
	port->dev = dev;
	port->mesh = priv;
	port->cfg = *(u32 *)data;
	INIT_LIST_HEAD(&port->node);

	err = netdev_master_upper_dev_link(dev, priv->dev, NULL, NULL, NULL);
	if (err)
		goto err_put;
	err = dev_set_promiscuity(dev, 1);
	if (err < 0) {
		netdev_upper_dev_unlink(dev, priv->dev);
		goto err_put;
	}
	list_add_tail(&port->node, &priv->ports);
	rcu_assign_pointer(dev->rx_handler_data, port);
	if (port->cfg & MESH_PCFG_ROUTE_A)
		priv->port_flags |= 1;
	if (port->cfg & MESH_PCFG_ENCAP)
		priv->port_flags |= 2;
	return 0;
err_put:
	dev_put(dev);
	kfree(port);
	return err;
}

/* Vendor 0x100d1c.  The vendor dispatch table (DAT_00102cf0) calls every
 * handler with the same six arguments; io_port_del ignores the last four
 * (REA 0x101770 indirect call, 0x1019b0 direct call passes zeros). */
int io_port_del(struct mesh_priv *priv, struct net_device *dev,
		void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_port *port = dev->rx_handler_data;

	(void)data; (void)len; (void)out; (void)outlen;

	dev_set_promiscuity(dev, -1);
	rcu_assign_pointer(dev->rx_handler_data, NULL);
	netdev_upper_dev_unlink(dev, priv->dev);
	list_del(&port->node);
	spin_lock_bh(&priv->lock);
	m_fdb_delete_byport(&priv->fdb, port);
	spin_unlock_bh(&priv->lock);
	synchronize_net();
	dev_put(port->dev);
	kfree(port);
	return 0;
}

/* ---------------------------------------------------------- FDB ioctls */

/* Vendor 0x100db8.  The 4-byte output is written to the kernel stack copy
 * only; the vendor ioctl never copies the 0x214-byte structure back. */
static int io_fdb_getcfg(struct mesh_priv *priv, struct net_device *dev,
			 void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_fdb_entry *e;
	int ret;

	(void)dev; (void)len; (void)outlen;
	spin_lock_bh(&priv->lock);
	e = m_fdb_lookup(&priv->fdb, data);
	if (!e) {
		ret = -ENOENT;			/* vendor 0xfffffffe */
	} else {
		*out = jiffies_to_clock_t((e->last_used - jiffies) + e->age);
		ret = 0;
	}
	spin_unlock_bh(&priv->lock);
	return ret;
}

/* Vendor 0x100e30. */
static int io_fdb_setcfg(struct mesh_priv *priv, struct net_device *dev,
			 void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_port *port = dev ? dev->rx_handler_data : NULL;
	struct mesh_fdb_entry *e;
	u32 *p = data;
	int ret;

	(void)len; (void)out; (void)outlen;
	spin_lock_bh(&priv->lock);
	e = m_fdb_lookup(&priv->fdb, data);
	ret = -ENOENT;
	if (e) {
		e->flags = p[2];
		e->age = clock_t_to_jiffies(p[3]);
		e->port = port;
		if (!(e->flags & MESH_FDB_ROOT)) {
			if (priv->fdb.root == e)
				priv->fdb.root = NULL;
		} else {
			priv->fdb.root = e;
		}
		e->last_used = jiffies;
		ret = 0;
	}
	spin_unlock_bh(&priv->lock);
	return ret;
}

/* Vendor 0x100ee8. */
static int io_fdb_del(struct mesh_priv *priv, struct net_device *dev,
		      void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_fdb_entry *e;
	u8 *mac = data;
	int ret;

	(void)dev; (void)len; (void)out; (void)outlen;
	spin_lock_bh(&priv->lock);
	e = m_fdb_lookup(&priv->fdb, mac);
	if (!e) {
		ret = -ENOENT;
		printk("io_fdb_del: delete %x:%x:%x:%x:%x:%x - not present\n",
		       mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
	} else {
		printk("io_fdb_del: delete %x:%x:%x:%x:%x:%x\n",
		       mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
		m_fdb_delete(&priv->fdb, e);
		ret = 0;
	}
	spin_unlock_bh(&priv->lock);
	return ret;
}

/* Vendor 0x100f88.  data = mac[6], flags u32, age u32, override u32. */
static int io_fdb_add(struct mesh_priv *priv, struct net_device *dev,
		      void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_port *port = dev ? dev->rx_handler_data : NULL;
	struct mesh_fdb_entry *e;
	u8 *mac = data;
	u32 *p = data;
	int ret;

	(void)len; (void)out; (void)outlen;
	spin_lock_bh(&priv->lock);
	e = m_fdb_lookup(&priv->fdb, mac);
	if (!e) {
		printk("io_fdb_add: add %x:%x:%x:%x:%x:%x flags 0x%x\n",
		       mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], p[2]);
		e = m_fdb_add(&priv->fdb, mac, &p[2], port);
		ret = e ? 0 : -ENOMEM;		/* vendor 0xfffffff4 */
	} else {
		ret = -EEXIST;			/* vendor 0xffffffef */
		if (p[4] != 0) {
			ret = 0;
			printk("io_fdb_add: add-override %x:%x:%x:%x:%x:%x flags 0x%x\n",
			       mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
			       p[2]);
			e->flags = p[2];
			e->age = clock_t_to_jiffies(p[3]);
			e->port = port;
			e->last_used = jiffies;
		}
	}
	spin_unlock_bh(&priv->lock);
	return ret;
}

/* -------------------------------------------------------- datapath ioctls */

/* Vendor 0x1010bc.  data = u32 frame_len + frame bytes. */
static int io_rexmit(struct mesh_priv *priv, struct net_device *dev,
		     void *data, u32 len, u32 *out, u32 outlen)
{
	struct sk_buff *skb;
	u32 flen = *(u32 *)data;

	(void)dev; (void)out; (void)outlen;
	/* Inner length must stay inside the 512-byte UAPI data array. */
	if (flen > len - 4)
		flen = len - 4;
	skb = mesh_skb_from_data(data + 4, flen);
	if (!skb)
		return -ENOMEM;
	skb->protocol = (__force __be16)mesh_skb_ethertype(skb);
	skb->dev = priv->dev;
	local_bh_disable();
	m_xmit(priv, skb, 1);
	local_bh_enable();
	return 0;
}

/* Vendor 0x10115c.  The frame is transmitted verbatim through ->dev. */
static int io_forward_local(struct mesh_priv *priv, struct net_device *dev,
			    void *data, u32 len, u32 *out, u32 outlen)
{
	struct sk_buff *skb;

	(void)priv; (void)out; (void)outlen;
	skb = mesh_skb_from_data(data, len);
	if (!skb)
		return -ENOMEM;
	skb->protocol = (__force __be16)mesh_skb_ethertype(skb);
	skb->dev = dev;
	dev_queue_xmit(skb);
	return 0;
}

/* Vendor 0x1011e8. */
static int io_tx_slave(struct mesh_priv *priv, struct net_device *dev,
		       void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_fdb_entry *e;
	struct mesh_port *port;
	struct sk_buff *skb, *tx_skb;
	bool drop = false;

	(void)out; (void)outlen;
	skb = mesh_skb_from_data(data, len);
	if (!skb)
		return -ENOMEM;
	skb->protocol = (__force __be16)mesh_skb_ethertype(skb);
	skb->dev = dev;

	spin_lock_bh(&priv->lock);
	e = m_fdb_lookup(&priv->fdb, skb->data + 6);
	tx_skb = skb;
	if (!e || !(e->flags & MESH_FDB_FORWARD)) {
		drop = true;
	} else {
		e->last_used = jiffies;
		port = dev->rx_handler_data;
		if (port && (port->cfg & MESH_PCFG_ENCAP)) {
			tx_skb = m_encap_same(e, skb);
			skb = NULL;	/* ownership moved/freed */
			drop = (tx_skb == NULL);
		}
	}
	spin_unlock_bh(&priv->lock);
	if (drop)
		kfree_skb(skb);
	else
		dev_queue_xmit(tx_skb);
	return 0;
}

/* Vendor 0x101300. */
static int io_receive_local(struct mesh_priv *priv, struct net_device *dev,
			    void *data, u32 len, u32 *out, u32 outlen)
{
	struct sk_buff *skb;

	(void)dev; (void)out; (void)outlen;
	skb = mesh_skb_from_data(data, len);
	if (!skb)
		return -ENOMEM;
	m_local(priv, skb);
	return 0;
}

/* Vendor 0x101380: flood to ports with config bit 10 (0x400). */
static int io_flood_request(struct mesh_priv *priv, struct net_device *dev,
			    void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_port *port, *last = NULL;
	struct sk_buff *skb;

	(void)dev; (void)out; (void)outlen;
	skb = mesh_skb_from_data(data, len);
	if (!skb)
		return -ENOMEM;
	skb->protocol = (__force __be16)mesh_skb_ethertype(skb);
	list_for_each_entry(port, &priv->ports, node) {
		struct sk_buff *clone;

		if (!(port->cfg & MESH_PCFG_FLOOD_REQ))
			continue;
		if (last && (clone = skb_clone(skb, GFP_ATOMIC)) != NULL) {
			clone->dev = last->dev;
			dev_queue_xmit(clone);
		}
		last = port;
	}
	if (!last)
		kfree_skb(skb);
	else {
		skb->dev = last->dev;
		dev_queue_xmit(skb);
	}
	return 0;
}

/* Vendor 0x10147c. */
static int io_send(struct mesh_priv *priv, struct net_device *dev,
		   void *data, u32 len, u32 *out, u32 outlen)
{
	struct sk_buff *skb;

	(void)out; (void)outlen;
	skb = mesh_skb_ctrl(priv, data, len);
	if (!skb)
		return -ENOMEM;
	skb->dev = dev;
	dev_queue_xmit(skb);
	return 0;
}

/*
 * Vendor 0x101550: flood the control frame to ports with config bit 9
 * (0x200), skipping the port the ioctl named.  Every TX passes through
 * mesh_preq_fix() (vendor FUN_00100aa8) which trims the MTU field of HWMP
 * PREQ frames.
 */
static int io_flood(struct mesh_priv *priv, struct net_device *dev,
		    void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_port *skip = dev ? dev->rx_handler_data : NULL;
	struct mesh_port *port, *last = NULL;
	struct sk_buff *skb;

	(void)out; (void)outlen;
	skb = mesh_skb_ctrl(priv, data, len);
	if (!skb)
		return -ENOMEM;
	list_for_each_entry(port, &priv->ports, node) {
		struct sk_buff *clone;

		if (port == skip || !(port->cfg & MESH_PCFG_ENCAP))
			continue;
		if (last && (clone = skb_clone(skb, GFP_ATOMIC)) != NULL) {
			clone->dev = last->dev;
			if (mesh_preq_fix(clone))
				dev_queue_xmit(clone);
		}
		last = port;
	}
	if (!last) {
		kfree_skb(skb);
	} else {
		skb->dev = last->dev;
		if (mesh_preq_fix(skb))
			dev_queue_xmit(skb);
	}
	return 0;
}

/* Vendor 0x1016c4. */
static int io_rereceive(struct mesh_priv *priv, struct net_device *dev,
			void *data, u32 len, u32 *out, u32 outlen)
{
	struct mesh_port *port = dev->rx_handler_data;
	struct sk_buff *skb;

	(void)priv; (void)out; (void)outlen;
	skb = mesh_skb_from_data(data, len);
	if (!skb)
		return -ENOMEM;
	skb->protocol = (__force __be16)mesh_skb_ethertype(skb);
	skb->dev = dev;
	local_bh_disable();
	m_receive(port, skb, 1);
	local_bh_enable();
	return 0;
}
