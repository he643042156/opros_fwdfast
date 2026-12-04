// SPDX-License-Identifier: GPL-2.0
/*
 * vrrp.c - VRRP virtual MAC interception (fast-path priority 11) and the
 *          /dev/vrrp control device.
 *
 * Reconstructed from packet_hook.ko (RouterOS 7.26beta7 arm64, Linux 5.6.3):
 *
 *   Userspace creates a virtual Ethernet device through /dev/vrrp.  The
 *   device owns the MAC 00:00:5e:00:<proto>:<vrid> and is attached to a
 *   "slave" device (the real port that carries the VRRP traffic).  While the
 *   virtual device is up, an rx_handler is installed on the slave, a
 *   priority-11 fast-path handler is registered on the slave, and the slave's
 *   unicast filter list gets the virtual MAC (except on device-tree
 *   platforms, where the switch is expected to deliver the group address).
 *
 *   Receive path:
 *     - frames arriving with PACKET_HOST/LOOPBACK are left alone;
 *     - broadcast/multicast frames are cloned and a copy is delivered to
 *       every virtual router attached to the slave;
 *     - other frames are compared against each virtual router's MAC and, on
 *       a match, delivered to the virtual device (original skb, RX consumed).
 *   The fast-path handler performs the same MAC match on raw fp_buf frames so
 *   that buffers that never became skbs are also delivered to the virtual
 *   router through the slow-path reinjection chain.
 *
 * Control ABI (unlocked_ioctl):
 *   0x40187801 add     struct vrrp_req
 *   0x40187802 remove  struct vrrp_req
 *   struct vrrp_req { char name[16]; u8 proto; u8 vrid; u16 pad; u32 ifindex; }
 *   (0x18 bytes; short/faulting copies are zero-filled and rejected with
 *    -EINVAL, matching the vendor's __arch_copy_from_user loop)
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/notifier.h>
#include <linux/rtnetlink.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if.h>
#include <linux/of.h>
#include <linux/jiffies.h>
#include <linux/rcupdate.h>
#include <linux/rculist.h>
#include <net/net_namespace.h>
#include <net/addrconf.h>
#include "packet_hook.h"

#define VRRP_IOCTL_ADD		0x40187801
#define VRRP_IOCTL_REMOVE	0x40187802

struct vrrp_req {
	char name[IFNAMSIZ];
	u8 proto;
	u8 vrid;
	u16 pad;
	u32 ifindex;
};

/*
 * Per-slave receive context (vendor: kmem_cache object, rcu_head +0x00,
 * vrrps list +0x10).  It is shared by every virtual router whose slave is
 * the same net_device and owns the slave's rx_handler registration.
 */
struct vrrp_ctx {
	struct rcu_head rcu;
	struct list_head vrrps;
};

/*
 * Per virtual device private area (netdev_priv; vendor +0x880..+0x8af):
 *	+0x00	global list node
 *	+0x10	slave ctx list node
 *	+0x20	net_device back pointer
 *	+0x28	slave net_device (reference held)
 */
struct vrrp_priv {
	struct list_head list;
	struct list_head slave_node;
	struct net_device *dev;
	struct net_device *slave;
};

static LIST_HEAD(vrrp_dev_list);
static struct notifier_block vrrp_notifier;

static rx_handler_result_t vrrp_rx(struct sk_buff **pskb);
static long fp_vrrp_handler(struct net_device *dev, struct fp_buf *fpb);
static int vrrp_open(struct net_device *dev);
static int vrrp_stop(struct net_device *dev);
static netdev_tx_t vrrp_hard_start_xmit(struct sk_buff *skb,
					struct net_device *dev);
static int vrrp_fast_path_xmit(struct net_device *dev, struct fp_buf *fpb);
static void vrrp_free(struct net_device *dev);

static const struct net_device_ops vrrp_netdev_ops = {
	.ndo_open		= vrrp_open,
	.ndo_stop		= vrrp_stop,
	.ndo_start_xmit		= vrrp_hard_start_xmit,
	.ndo_fast_path_xmit	= vrrp_fast_path_xmit,
};

static struct fp_handler fp_vrrp_handler_obj = {
	.handler = fp_vrrp_handler,
	.prio = FP_PRIO_VRRP,
};

/*
 * vrrp_deliver - hand one complete Ethernet frame to a virtual router.
 *
 * Vendor 0x108ca0: skb->dev = vrrp, skb_push(ETH_HLEN), clear the pkt_type
 * bits (PACKET_HOST), eth_type_trans(), drop dst, bump the slow-path rx
 * counters, netif_receive_skb().  The vendor open-codes the dst release; the
 * 6.18 equivalent is skb_dst_drop().
 */
static void vrrp_deliver(struct net_device *vrrp_dev, struct sk_buff *skb)
{
	struct fp_dev *fpd = &vrrp_dev->fp;

	skb->dev = vrrp_dev;
	skb_push(skb, ETH_HLEN);
	skb->pkt_type = PACKET_HOST;
	skb->protocol = eth_type_trans(skb, vrrp_dev);
	skb_dst_drop(skb);
	if (fpd->stats) {
		struct fp_dev_pcpu_stats *st = this_cpu_ptr(fpd->stats);

		st->sp_rx_packet++;
		st->sp_rx_byte += skb->len;
	}
	netif_receive_skb(skb);
}

/*
 * vrrp_rx - slave rx_handler (vendor 0x108d2c).
 *
 * The vendor receives the skb pointer by address (struct sk_buff **); 6.18
 * kept that rx_handler calling convention, so *pskb is the live skb.
 */
static rx_handler_result_t vrrp_rx(struct sk_buff **pskb)
{
	struct sk_buff *skb = *pskb;
	struct net_device *slave = skb->dev;
	struct vrrp_ctx *ctx;
	struct vrrp_priv *priv;

	/* Vendor bitmap 0x21: PACKET_HOST and PACKET_LOOPBACK pass. */
	if (skb->pkt_type == PACKET_HOST ||
	    skb->pkt_type == PACKET_LOOPBACK)
		return RX_HANDLER_PASS;

	ctx = rcu_dereference(slave->rx_handler_data);
	if (!ctx || list_empty(&ctx->vrrps))
		return RX_HANDLER_PASS;

	list_for_each_entry_rcu(priv, &ctx->vrrps, slave_node) {
		if (skb->pkt_type == PACKET_BROADCAST ||
		    skb->pkt_type == PACKET_MULTICAST) {
			struct sk_buff *clone = skb_clone(skb, GFP_ATOMIC);

			if (clone)
				vrrp_deliver(priv->dev, clone);
		} else if (skb_mac_header_was_set(skb) &&
			   ether_addr_equal(skb_mac_header(skb),
					    priv->dev->dev_addr)) {
			vrrp_deliver(priv->dev, skb);
			return RX_HANDLER_CONSUMED;
		}
	}
	return RX_HANDLER_PASS;
}

/*
 * fp_vrrp_handler - fast-path priority 11 handler (vendor 0x108f40).
 *
 * The vendor registered this handler on the slave and looked up the rx
 * context unconditionally in dev->rx_handler_data.  This reconstruction
 * registers fast-path handlers in one namespace-wide array rather than a
 * separate per-device table, so the handler also runs for devices that have
 * no VRRP rx context; the vendor would dereference a NULL rx_handler_data on
 * such a device (including the virtual vrrp device itself when the buffer is
 * reinjected).  ADAPTED: gate on dev->rx_handler == vrrp_rx first, which is
 * exactly the condition under which the vendor's lookup was valid.
 */
static long fp_vrrp_handler(struct net_device *dev, struct fp_buf *fpb)
{
	struct vrrp_ctx *ctx;
	struct vrrp_priv *priv;
	struct fp_dev *fpd;
	unsigned int len;

	if (rcu_dereference(dev->rx_handler) != vrrp_rx)
		return 0;
	ctx = rcu_dereference(dev->rx_handler_data);
	if (!ctx)
		return 0;

	len = fp_buf_len(fpb);
	list_for_each_entry_rcu(priv, &ctx->vrrps, slave_node) {
		if (!ether_addr_equal(fp_buf_addr(fpb), priv->dev->dev_addr))
			continue;

		fpd = &priv->dev->fp;
		if (fpd->stats) {
			struct fp_dev_pcpu_stats *st = this_cpu_ptr(fpd->stats);

			st->fp_rx_packet++;
			st->fp_rx_byte += len;
		}
		/*
		 * Re-enter the handler chain on the virtual device: priority 11
		 * is skipped there by the gate above and the slow-path handler
		 * (priority 23) converts the buffer back into an skb and calls
		 * netif_receive_skb() on it, which is the vendor's delivery
		 * path for fast-path VRRP traffic.
		 */
		fast_path_rx_noinvalidate_nostats(priv->dev, fpb);
		return -1;
	}
	return 0;
}

/*
 * vrrp_hard_start_xmit - vendor 0x108fcc.
 *
 * Transmit through the slave, stamping txq->trans_start and the slow-path tx
 * counters on the virtual device first.
 */
static netdev_tx_t vrrp_hard_start_xmit(struct sk_buff *skb,
					struct net_device *dev)
{
	struct vrrp_priv *priv = netdev_priv(dev);
	struct netdev_queue *txq = netdev_get_tx_queue(dev, 0);

	/* ADAPTED: the vendor trusts priv->slave here; a slave that was
	 * released by the notifier would set skb->dev = NULL and crash.
	 */
	if (!priv->slave) {
		dev_kfree_skb(skb);
		return NETDEV_TX_OK;
	}
	skb->dev = priv->slave;
	if (READ_ONCE(txq->trans_start) != jiffies)
		WRITE_ONCE(txq->trans_start, jiffies);
	if (dev->fp.stats) {
		struct fp_dev_pcpu_stats *st = this_cpu_ptr(dev->fp.stats);

		st->sp_tx_packet++;
		st->sp_tx_byte += skb->len;
	}
	dev_queue_xmit(skb);
	return NETDEV_TX_OK;
}

/*
 * vrrp_fast_path_xmit - vendor 0x108f08 (void return in the vendor ABI).
 *
 * The 6.18 ndo_fast_path_xmit wrapper returns int; pass fast_path_tx()'s
 * result through.  ADAPTED: guard the released-slave case.
 */
static int vrrp_fast_path_xmit(struct net_device *dev, struct fp_buf *fpb)
{
	struct vrrp_priv *priv = netdev_priv(dev);

	if (dev->fp.stats) {
		struct fp_dev_pcpu_stats *st = this_cpu_ptr(dev->fp.stats);

		st->fp_tx_packet++;
		st->fp_tx_byte += fp_buf_len(fpb);
	}
	if (!priv->slave)
		return -1;
	return fast_path_tx(priv->slave, fpb);
}

/*
 * vrrp_open - vendor 0x108af0.
 *
 * Attach to the slave's shared rx context (creating and publishing it on the
 * first virtual router), add this virtual router to the context list, add
 * the unicast MAC where the vendor did, start the tx queue and register the
 * priority-11 handler.
 */
static int vrrp_open(struct net_device *dev)
{
	struct vrrp_priv *priv = netdev_priv(dev);
	struct net_device *slave = priv->slave;
	struct vrrp_ctx *ctx;
	bool new_ctx = false;
	int err;

	printk("vrrp: open %s\n", dev->name);
	if (!slave) {
		printk("vrrp: slave lost\n");
		return -ENOENT;
	}

	if (rtnl_dereference(slave->rx_handler) == vrrp_rx) {
		ctx = rtnl_dereference(slave->rx_handler_data);
		if (!ctx)
			return -ENOENT;
	} else {
		ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);
		if (!ctx)
			return -ENOMEM;
		INIT_LIST_HEAD(&ctx->vrrps);
		err = netdev_rx_handler_register(slave, vrrp_rx, ctx);
		if (err) {
			kfree(ctx);
			printk("vrrp: slave %s already has rx handler\n",
			       slave->name);
			return err;
		}
		new_ctx = true;
	}

	list_add_rcu(&priv->slave_node, &ctx->vrrps);

	/* Vendor: dev_uc_add() unless a device tree or Ampere board makes the
	 * switch handle group addressing itself.  ADAPTED: is_ampere_routerboard()
	 * does not exist in 6.18, so only the of_root half of the condition is
	 * reproduced.
	 */
	if (!of_root)
		dev_uc_add(slave, dev->dev_addr);

	netif_tx_start_queue(netdev_get_tx_queue(dev, 0));

	/*
	 * ADAPTED: the vendor calls register_fast_path() on every open; its
	 * register_fast_path de-duplicates identical (handler, prio) records
	 * for the same device.  This reconstruction's register_fast_path()
	 * only rejects a *different* handler at the same priority, so
	 * duplicate records would invoke fp_vrrp_handler twice and hand the
	 * same fp_buf to the slow path twice.  Register once, when the shared
	 * per-slave context is created.
	 */
	if (new_ctx)
		register_fast_path(&fp_vrrp_handler_obj, slave);
	return 0;
}

/*
 * vrrp_teardown - vendor 0x108ee8.
 *
 * Remove the unicast MAC, unlink this virtual router from the slave's
 * context, and when the last user leaves, unregister the rx handler and free
 * the context after an RCU grace period.
 */
static void vrrp_teardown(struct net_device *dev)
{
	struct vrrp_priv *priv = netdev_priv(dev);
	struct net_device *slave = priv->slave;
	struct vrrp_ctx *ctx;

	if (!slave)
		return;

	if (!of_root)
		dev_uc_del(slave, dev->dev_addr);

	if (rtnl_dereference(slave->rx_handler) != vrrp_rx)
		return;
	ctx = rtnl_dereference(slave->rx_handler_data);
	if (!ctx)
		return;

	list_del_rcu(&priv->slave_node);
	if (list_empty(&ctx->vrrps)) {
		/*
		 * ADAPTED: the vendor unregisters the fast-path handler on
		 * every stop (safe there because its registration de-duped).
		 * Here the registration belongs to the shared context, so it
		 * is dropped only when the last virtual router leaves; the
		 * vendor's kfree_call_rcu() is mirrored with kfree_rcu().
		 */
		unregister_fast_path(&fp_vrrp_handler_obj, slave);
		netdev_rx_handler_unregister(slave);
		kfree_rcu(ctx, rcu);
	}
}

/*
 * vrrp_stop - vendor 0x108e24 (via the 0x109738 tx-queue helper).
 *
 * The vendor's helper stops txq 0 first and then runs the teardown; the
 * fast-path unregistration is folded into vrrp_teardown() as described
 * above.
 */
static int vrrp_stop(struct net_device *dev)
{
	printk("vrrp: stop %s\n", dev->name);
	vrrp_teardown(dev);
	netif_tx_stop_queue(netdev_get_tx_queue(dev, 0));
	return 0;
}

/* vendor 0x108ae0: priv_destructor only drops the per-device module ref */
static void vrrp_free(struct net_device *dev)
{
	module_put(THIS_MODULE);
}

/*
 * vrrp_device_changed - vendor 0x109040.
 *
 * Events 7 (NETDEV_CHANGEMTU) and 6 (NETDEV_UNREGISTER) are handled; the
 * vendor's private event 0x23 (a RouterOS NETDEV_CHANGEL2MTU extension) has
 * no 6.18 counterpart and is folded into the MTU case.
 */
static int vrrp_device_changed(struct notifier_block *nb, unsigned long event,
			       void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);
	struct vrrp_priv *priv;

	switch (event) {
	case NETDEV_CHANGEMTU:
		/*
		 * ADAPTED: the vendor copies the slave MTU into the virtual
		 * device's mtu/min_mtu/max_mtu, then notifies NETDEV_CHANGEMTU
		 * on it, and separately copies l2mtu when its private event
		 * 0x23 arrives.  6.18 dropped the private event, so both
		 * copies happen here and only NETDEV_CHANGEMTU is emitted.
		 */
		list_for_each_entry(priv, &vrrp_dev_list, list) {
			if (priv->slave != dev)
				continue;
			WRITE_ONCE(priv->dev->mtu, dev->mtu);
			priv->dev->min_mtu = dev->mtu;
			priv->dev->max_mtu = dev->mtu;
			priv->dev->l2mtu = dev->l2mtu;
			call_netdevice_notifiers(NETDEV_CHANGEMTU, priv->dev);
		}
		break;

	case NETDEV_UNREGISTER:
		/*
		 * ADAPTED: the vendor returns after the first matching entry;
		 * several virtual routers may share one slave, so handle all.
		 * The dev_put() on the released slave reference is added here
		 * (and on the exit path) because the vendor leaked it.
		 */
		list_for_each_entry(priv, &vrrp_dev_list, list) {
			if (priv->slave != dev)
				continue;
			printk("vrrp: %s slave %s(%d) unregistering\n",
			       priv->dev->name, dev->name, dev->ifindex);
			if (priv->dev->flags & IFF_UP) {
				printk("vrrp: close %s\n", priv->dev->name);
				dev_close(priv->dev);
			}
			if (!priv->slave)
				continue;
			printk("vrrp: %s release slave %s(%d)\n",
			       priv->dev->name, priv->slave->name,
			       priv->slave->ifindex);
			dev_put(priv->slave);
			priv->slave = NULL;
		}
		break;

	default:
		break;
	}
	return NOTIFY_DONE;
}

/*
 * vrrp_file_ioctl - vendor 0x109188.
 *
 * Add: allocate the virtual net_device, attach the slave reference, build
 * the 00:00:5e:00:<proto>:<vrid> address, copy mtu/l2mtu, register, take a
 * module reference and link the device into the global list.
 * Remove: find by name, close if up, release the slave reference, queue the
 * unregister (freed by the following rtnl_unlock()).
 */
static long vrrp_file_ioctl(struct file *file, unsigned int cmd,
			    unsigned long arg)
{
	struct vrrp_req req;

	BUILD_BUG_ON(sizeof(req) != 0x18);
	if (cmd != VRRP_IOCTL_ADD && cmd != VRRP_IOCTL_REMOVE)
		return -ENOTTY;
	if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
		return -EINVAL;
	req.name[IFNAMSIZ - 1] = '\0';

	if (cmd == VRRP_IOCTL_ADD) {
		struct net_device *dev, *slave;
		struct vrrp_priv *priv;
		u8 addr[ETH_ALEN];
		int err;

		printk("vrrp: add %s slave:%d proto:%u vrid:%u\n",
		       req.name, req.ifindex, req.proto, req.vrid);

		dev = alloc_netdev(sizeof(*priv), req.name, NET_NAME_UNKNOWN,
				   ether_setup);
		if (!dev) {
			printk("vrrp: alloc_etherdev failed\n");
			return -ENOMEM;
		}
		priv = netdev_priv(dev);
		priv->dev = dev;

		slave = dev_get_by_index(&init_net, req.ifindex);
		priv->slave = slave;
		if (!slave) {
			printk("vrrp: slave not found\n");
			free_netdev(dev);
			return -EINVAL;
		}

		rtnl_lock();
		if (slave->reg_state != NETREG_REGISTERED) {
			/* ADAPTED: the vendor prints a reg_state name from a
			 * private table; print the numeric state.
			 */
			printk("vrrp: slave %s(%d) not registered %d!\n",
			       slave->name, slave->ifindex, slave->reg_state);
			rtnl_unlock();
			dev_put(slave);
			free_netdev(dev);
			return -EINVAL;
		}

		addr[0] = 0x00;
		addr[1] = 0x00;
		addr[2] = 0x5e;
		addr[3] = 0x00;
		addr[4] = req.proto;
		addr[5] = req.vrid;
		/* ADAPTED: 6.18 dev_addr is const; use eth_hw_addr_set(). */
		eth_hw_addr_set(dev, addr);

		dev->netdev_ops = &vrrp_netdev_ops;
		/* ADAPTED: vendor sets NETIF_F_LLTX in dev->features; the
		 * feature was removed and is now dev->lltx.
		 */
		dev->lltx = true;
		dev->l2mtu = slave->l2mtu;
		dev->mtu = slave->mtu;
		dev->min_mtu = slave->mtu;
		dev->max_mtu = slave->mtu;

		err = register_netdevice(dev);
		if (err) {
			printk("vrrp: register_netdev failed\n");
			rtnl_unlock();
			dev_put(slave);
			free_netdev(dev);
			return err;
		}

		/*
		 * ADAPTED: the vendor sets needs_free_netdev and priv_destructor
		 * before register_netdevice() and takes the module reference
		 * only on success.  In 6.18 register_netdevice() runs
		 * priv_destructor from its error paths, which would module_put()
		 * a reference that was never taken; install the destructor and
		 * take the reference only after the device is registered and
		 * while RTNL still protects the device.
		 */
		dev->needs_free_netdev = true;
		dev->priv_destructor = vrrp_free;
		__module_get(THIS_MODULE);

		printk("vrrp: %s owns %s(%d)\n", dev->name, slave->name,
		       slave->ifindex);

		if (req.proto == 2) {
			struct inet6_dev *idev = __in6_dev_get(dev);

			if (idev) {
				printk("%s: set accept_dad = 0\n", dev->name);
				idev->cnf.accept_dad = 0;
			}
		}

		list_add(&priv->list, &vrrp_dev_list);
		rtnl_unlock();
		return 0;
	}

	/* remove */
	printk("vrrp: remove %s\n", req.name);
	rtnl_lock();
	{
		struct vrrp_priv *priv, *found = NULL;

		list_for_each_entry(priv, &vrrp_dev_list, list) {
			if (!strncmp(priv->dev->name, req.name, IFNAMSIZ)) {
				found = priv;
				break;
			}
		}
		if (!found) {
			rtnl_unlock();
			printk("vrrp: device %s NOT FOUND!\n", req.name);
			return -EINVAL;
		}

		list_del(&found->list);
		if (found->dev->flags & IFF_UP) {
			printk("vrrp: close %s\n", found->dev->name);
			dev_close(found->dev);
		}
		if (found->slave) {
			printk("vrrp: %s release slave %s(%d)\n",
			       found->dev->name, found->slave->name,
			       found->slave->ifindex);
			dev_put(found->slave);
			found->slave = NULL;
		}
		/* Freed by the netdev_run_todo() inside rtnl_unlock(). */
		unregister_netdevice_queue(found->dev, NULL);
	}
	rtnl_unlock();
	return 0;
}

static const struct file_operations vrrp_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = vrrp_file_ioctl,
	.compat_ioctl = vrrp_file_ioctl,
};

static struct miscdevice vrrp_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "vrrp",
	.fops = &vrrp_fops,
};

/* vendor 0x122f20 */
int vrrp_init(void)
{
	int ret;

	vrrp_notifier.notifier_call = vrrp_device_changed;
	ret = register_netdevice_notifier(&vrrp_notifier);
	if (ret) {
		printk("vrrp: register_netdevice_notifier failed\n");
		return ret;
	}
	ret = misc_register(&vrrp_misc);
	if (ret) {
		printk("vrrp: register_chrdev failed\n");
		unregister_netdevice_notifier(&vrrp_notifier);
		return ret;
	}
	return 0;
}

/*
 * vrrp_exit - vendor 0x1096a0.
 *
 * Unlink and unregister every virtual device first (the unregister runs
 * vrrp_stop(), which tears down the slave rx context), then remove the
 * notifier and the misc device and wait for RCU callbacks.  ADAPTED: the
 * vendor unregister_netdev() leaked the slave reference held since add time;
 * capture and dev_put() it after the device is gone.
 */
void vrrp_exit(void)
{
	struct vrrp_priv *priv;
	struct net_device *dev, *slave;

	while (1) {
		rtnl_lock();
		if (list_empty(&vrrp_dev_list)) {
			rtnl_unlock();
			break;
		}
		priv = list_first_entry(&vrrp_dev_list, struct vrrp_priv,
					list);
		list_del(&priv->list);
		dev = priv->dev;
		slave = priv->slave;
		rtnl_unlock();

		unregister_netdev(dev);
		if (slave)
			dev_put(slave);
	}

	unregister_netdevice_notifier(&vrrp_notifier);
	misc_deregister(&vrrp_misc);
	rcu_barrier();
}

/*
 * Vendor addresses implemented in this file:
 *	vrrp_init		0x122f20
 *	vrrp_exit		0x1096a0
 *	vrrp_open		0x108af0
 *	vrrp_stop		0x108e24
 *	vrrp_rx			0x108d2c
 *	vrrp_deliver		0x108ca0
 *	vrrp_teardown		0x108ee8
 *	vrrp_free		0x108ae0
 *	vrrp_file_ioctl		0x109188
 *	vrrp_device_changed	0x109040
 *	fp_vrrp_handler		0x108f40
 *	vrrp_fast_path_xmit	0x108f08
 *	vrrp_hard_start_xmit	0x108fcc
 *	vrrp_fast_path_register	0x108c58 (framed inside vrrp_open)
 *	tx queue start/stop	0x109720 / 0x109738
 *	netdev_ops object	0x117198
 *	notifier object		0x1173c8
 *	miscdevice/fops		0x1173e0 / 0x117180
 *	fp_handler object	0x117178
 *	global list head	0x117188
 */
