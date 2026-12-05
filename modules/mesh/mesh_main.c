// SPDX-License-Identifier: GPL-2.0
/*
 * mesh_main.c - mesh interface / port lifecycle and module init.
 *
 * Recovered from RouterOS 7.26beta7 mesh.ko (sha256 5dea8195...).
 * REA addresses:
 *   mesh_dummy_open     0x100768
 *   mesh_device_event   0x100770
 *   mesh_dummy_setup    0x1007a0
 *   io_port_add         0x100b68   (mesh_ioctl.c)
 *   io_port_del         0x100d1c   (mesh_ioctl.c)
 *   mesh_set_mac_address 0x101a04
 *   mesh_xmit           0x101a20
 *   mesh_fdbage         0x101ab8   (mesh_fdb.c)
 *   mesh_setup          0x101af0
 *   mesh_close          0x101b38
 *   mesh_open           0x101b98
 *   m_iface_add         0x101c08
 *   m_iface_del         0x101cf8
 *   m_iface_devunreg    0x101d48
 *   init_module         0x1035c8
 *   cleanup_module      0x103688
 */
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/rtnetlink.h>
#include <linux/if_ether.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "mesh.h"

/* Global list of mesh instances (vendor DAT_00103308, list_add at head). */
LIST_HEAD(mesh_ifaces);
static struct net_device *mesh_dummy_dev;
static unsigned int mesh_open_count;	/* vendor DAT_00103320 */
static struct notifier_block mesh_notifier;

/*
 * Raw packet_hook RX handler (vendor node at .data 0x1032e8:
 * priority 0x4b0, callback mesh_receive).  packet_hook keeps the raw
 * handler list separate from the fast-path handler table; this priority
 * only orders raw handlers, and the dispatcher stops at the first one
 * returning 1.
 */
static struct fp_rx_handler mesh_rx_handler = {
	.prio = 0x4b0,
	.handler = mesh_receive,
};

static const struct net_device_ops mesh_netdev_ops;
static const struct net_device_ops mesh_dummy_ops;

/* ------------------------------------------------------------ lifecycle */

/*
 * Vendor 0x101b98: first open registers the global raw RX handler, then
 * every open starts TX queue 0 (netdev_queue+0x90 bit 0, i.e. the vendor
 * netif_tx_start_queue; the inlined helper at 0x1019f0 is a build stub).
 */
int mesh_open(struct net_device *dev)
{
	if (mesh_open_count == 0)
		register_rx_handler(&mesh_rx_handler);
	mesh_open_count++;
	netif_tx_start_queue(netdev_get_tx_queue(dev, 0));
	return 0;
}

/* Vendor 0x101b38: stop TX queue 0; last close unregisters the handler. */
int mesh_close(struct net_device *dev)
{
	netif_tx_stop_queue(netdev_get_tx_queue(dev, 0));
	mesh_open_count--;
	if (mesh_open_count == 0)
		unregister_rx_handler(&mesh_rx_handler);
	return 0;
}

/* Vendor 0x101a04: only the six address bytes are copied. */
int mesh_set_mac_address(struct net_device *dev, void *addr)
{
	struct sockaddr *sa = addr;

	eth_hw_addr_set(dev, sa->sa_data);
	return 0;
}

/* ndo_start_xmit wrapper for the vendor mesh_xmit 0x101a20. */
static netdev_tx_t mesh_xmit(struct sk_buff *skb, struct net_device *dev)
{
	DEV_STATS_INC(dev, tx_packets);
	DEV_STATS_ADD(dev, tx_bytes, skb->len);
	m_xmit(netdev_priv(dev), skb, 1);
	return NETDEV_TX_OK;
}

/*
 * Vendor 0x101af0: zero dev_addr, ether_setup(), tx_queue_len = 0,
 * priv_flags |= IFF_NO_QUEUE (0x80000), netdev_ops, needs_free_netdev = 1.
 */
void mesh_setup(struct net_device *dev)
{
	eth_zero_addr(dev->dev_addr);
	ether_setup(dev);
	dev->tx_queue_len = 0;
	dev->priv_flags |= IFF_NO_QUEUE;
	dev->netdev_ops = &mesh_netdev_ops;
	dev->needs_free_netdev = true;
}

/* Vendor 0x1007a0: no private data, dummy ioctl owner, ndo_open = -EIO. */
static void mesh_dummy_setup(struct net_device *dev)
{
	eth_zero_addr(dev->dev_addr);
	ether_setup(dev);
	dev->netdev_ops = &mesh_dummy_ops;
}

static int mesh_dummy_open(struct net_device *dev)
{
	return -EIO;
}

/*
 * Vendor 0x101c08: allocate the instance netdev and its 0x870-byte private
 * area, initialise the two lists and the FDB, register, then arm the FDB
 * aging timer at 100 jiffies.
 */
struct mesh_priv *m_iface_add(const char *name)
{
	struct net_device *dev;
	struct mesh_priv *priv;
	int err;

	dev = alloc_netdev_mqs(sizeof(*priv), name, NET_NAME_UNKNOWN,
			       mesh_setup, 1, 1);
	if (!dev)
		return NULL;
	priv = netdev_priv(dev);
	memset(priv, 0, sizeof(*priv));
	priv->dev = dev;
	INIT_LIST_HEAD(&priv->iface_list);
	INIT_LIST_HEAD(&priv->ports);
	err = m_fdb_init(&priv->fdb);
	if (err) {
		printk("m_iface_add: failed to init fdb\n");
		free_netdev(dev);
		return NULL;
	}
	err = register_netdevice(dev);
	if (err) {
		free_netdev(dev);
		return NULL;
	}
	timer_setup(&priv->fdbage_timer, mesh_fdbage, 0);
	mod_timer(&priv->fdbage_timer, jiffies + 100);
	return priv;
}

/* Vendor 0x101cf8.  Caller holds RTNL and has removed the list node. */
void m_iface_del(struct mesh_priv *priv)
{
	timer_delete_sync(&priv->fdbage_timer);
	while (!list_empty(&priv->ports)) {
		struct mesh_port *port;

		port = list_first_entry(&priv->ports, struct mesh_port, node);
		mesh_delport(port);
	}
	m_fdb_cleanup(&priv->fdb);
	unregister_netdevice_queue(priv->dev, NULL);
}

void mesh_delport(struct mesh_port *port)
{
	io_port_del(port->mesh, port->dev, NULL, 0, NULL, 0);
}

/* Vendor 0x101d48: a port device is unregistering. */
void m_iface_devunreg(struct mesh_port *port)
{
	printk("m_iface_devunreg: %s\n", port->dev->name);
	mesh_delport(port);
}

/*
 * Vendor 0x100770: NETDEV_UNREGISTER notifier.  The vendor tests
 * dev->rx_handler_data only; we additionally require the back-pointer to
 * match so a foreign user of rx_handler_data cannot be mistaken for a mesh
 * port (safety guard, recorded as a deviation in the dossier).
 */
static int mesh_device_event(struct notifier_block *nb, unsigned long event,
			     void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);
	struct mesh_port *port;

	if (event != NETDEV_UNREGISTER)
		return NOTIFY_DONE;
	port = dev->rx_handler_data;
	if (port && port->dev == dev)
		m_iface_devunreg(port);
	return NOTIFY_DONE;
}

/* --------------------------------------------------------- init / exit */

static int __init mesh_init(void)
{
	struct net_device *dummy;
	int err;

	INIT_LIST_HEAD(&mesh_ifaces);
	err = m_notify_init();
	if (err) {
		printk("mesh: failed to init notify\n");
		return err;
	}
	mesh_notifier.notifier_call = mesh_device_event;
	err = register_netdevice_notifier(&mesh_notifier);
	if (!err) {
		dummy = alloc_netdev_mqs(0, "mesh", NET_NAME_UNKNOWN,
					 mesh_dummy_setup, 1, 1);
		if (dummy) {
			err = register_netdev(dummy);
			if (!err) {
				mesh_dummy_dev = dummy;
				return 0;
			}
			free_netdev(dummy);
		} else {
			/*
			 * Vendor 0x1035c8 keeps uVar3 = the notifier
			 * registration result (0) when alloc_netdev_mqs
			 * fails, i.e. it reports success without the dummy
			 * device.  Reproduced as-is (see dossier O-5).
			 */
			err = 0;
		}
		unregister_netdevice_notifier(&mesh_notifier);
	}
	m_notify_cleanup();
	return err;
}

static void __exit mesh_exit(void)
{
	unregister_netdevice_notifier(&mesh_notifier);
	rtnl_lock();
	while (!list_empty(&mesh_ifaces)) {
		struct mesh_priv *priv;

		priv = list_first_entry(&mesh_ifaces, struct mesh_priv,
					iface_list);
		list_del(&priv->iface_list);
		dev_close(priv->dev);
		m_iface_del(priv);
	}
	if (mesh_dummy_dev)
		unregister_netdevice_queue(mesh_dummy_dev, NULL);
	rtnl_unlock();
	m_notify_cleanup();
}

/* ------------------------------------------------------------- op tables */

static const struct net_device_ops mesh_netdev_ops = {
	.ndo_open		= mesh_open,
	.ndo_stop		= mesh_close,
	.ndo_start_xmit		= mesh_xmit,
	.ndo_set_mac_address	= mesh_set_mac_address,
	.ndo_siocdevprivate	= mesh_ioctl,
};

static const struct net_device_ops mesh_dummy_ops = {
	.ndo_open		= mesh_dummy_open,
	.ndo_siocdevprivate	= mesh_dummy_ioctl,
};

module_init(mesh_init);
module_exit(mesh_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS mesh (recovered from 7.26beta7 mesh.ko)");
