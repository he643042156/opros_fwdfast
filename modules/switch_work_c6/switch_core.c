// SPDX-License-Identifier: GPL-2.0
/*
 * switch_core.c - device/mac lifecycle and queue helpers for the RouterOS
 * switch framework.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 switch.ko (vendor kernel
 * 5.6.3).  Vendor addresses (switch.ko .text, section-relative):
 *
 *	switch_port_sync_stp		0x000c	(stp vid/value update)
 *	switch_port_link_changed	0x010c
 *	switch_port_bond_start		0x0268
 *	switch_setup_dev		0x04c0
 *	switch_pre_start		0x08e8
 *	alloc_switchdev			0x0e40
 *	switch_hang_check		0x1bd0	(inside switch_hang_work)
 *	switch_tx_timeout		0x1d80
 *	switch_free_ports		0x27c0
 *	switch_wake_all_port_queue	0x28e0
 *	switch_get_mac			0x2980
 *	switch_stop_all_port_queues	0x2b00
 *	switch_stop_all_port_queue	0x2bc8
 *	switch_hang_work		0x2da0
 *	switch_wake_all_port_queues	0x3168
 *	switch_close_all_ports		0x43d0
 *	switch_stop_all_ports		0x4a20	(no vendor symbol)
 *	switch_stop			0x4be0
 *	switch_port_set_isolation	0x5060
 *	switch_restart_task		0x4f10
 *	switch_post_start		0x5ae0
 *	switch_start			0x5ce8
 *	switch_cleanup			0x69c0
 *
 * Behavioral notes that are not obvious from the API:
 *  - All "port_count"/"num_tx_queues" loops are bounded by the vendor array
 *    sizes (ports[128], tx_queues[128]).  The vendor never bounds-checks; the
 *    BUILD_BUG_ONs in switch_abi_check.c keep the arrays at the vendor sizes.
 *  - The vendor frequently passes a struct net_device * where a C string is
 *    expected (printk %s) because its net_device begins with name[].  All
 *    such sites here use dev->name explicitly; output is identical except
 *    that a NULL dev prints "(null)" either way.
 *  - Calls through type->... are made exactly as the vendor makes them: some
 *    are NULL-checked and some are not.  Each unguarded call is marked so a
 *    later sweep does not "fix" it into a behavioral difference.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if.h>
#include <linux/if_arp.h>
#include <linux/of.h>
#include <linux/of_net.h>
#include <linux/random.h>
#include <linux/rtnetlink.h>
#include <linux/delay.h>
#include <linux/workqueue.h>
#include <linux/atomic.h>
#include <linux/bitmap.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <net/switchdev.h>
#include "switch.h"

/* Hang polling interval, in jiffies: vendor 0x2da0 passes 100 directly. */
#define SWITCH_HANG_JIFFIES	100

LIST_HEAD(switch_macs);
EXPORT_SYMBOL(switch_macs);

static struct delayed_work switch_hang_dw;

static void switch_hang_work(struct work_struct *work);
void switch_free_ports(struct switch_mac *mac);
static void switch_stop_all_ports(struct switch_mac *mac);

/* ------------------------------------------------------- weak phy helpers */

/*
 * ADAPTED: the vendor calls phy_enable/phy_disable/phy_cleanup/
 * phy_group_free/sfp_free_gpios through unconditional external relocations
 * from its phy/sfp companion modules.  This build declares them weak so
 * switch.ko can load and run without the PHY helper; every call site checks
 * the pointer first.  Behavior with the helpers present is unchanged.
 */
void switch_phy_enable(struct switch_phy *phy)
{
	if (phy_enable)
		phy_enable(phy);
}

void switch_phy_disable(struct switch_phy *phy)
{
	if (phy_disable)
		phy_disable(phy);
}

static void switch_phy_cleanup(struct switch_phy *phy)
{
	if (phy_cleanup)
		phy_cleanup(phy);
}

static void switch_phy_group_free(struct switch_phy_group *group)
{
	if (phy_group_free)
		phy_group_free(group);
}

static void switch_sfp_free_gpios(void *sfp)
{
	if (sfp_free_gpios)
		sfp_free_gpios(sfp);
}

/* --------------------------------------------------------- registration */

/*
 * switch_setup_dev - vendor 0x04c0.
 *
 * The switch master device presents the vendor's custom ARPHRD type, starts
 * at MTU 1500 and has ARP off.  The assignment (not OR) is deliberate.
 */
static void switch_setup_dev(struct net_device *dev)
{
	dev->type = ARPHRD_VOID;
	dev->mtu = 1500;
	dev->flags = IFF_NOARP;
}

/*
 * alloc_switchdev - vendor 0x0e40 (EXPORT_SYMBOL_GPL).
 *
 * index >= 0 allocates a switch%d netdev via alloc_netdev_mqs(); index < 0
 * allocates an ethernet-style netdev (used for the "ether" personality).
 * The vendor leaves mac->dev NULL here; the chip backend fills it in during
 * its init.
 *
 * The return value is the struct net_device * from alloc_netdev_mqs() /
 * alloc_etherdev_mqs(), exactly as in the vendor: callers pass it to
 * register_netdevice() and reach the switch_mac through netdev_priv().
 *
 * ADAPTED: vendor calls sprintf(name, "switch%d", index) into a 16-byte
 * stack buffer.  snprintf() is used for the same string with guaranteed
 * termination.
 */
struct net_device *alloc_switchdev(int index, int priv_size, int queues)
{
	struct net_device *dev;
	struct switch_mac *mac;

	if (index >= 0) {
		char name[IFNAMSIZ];

		snprintf(name, sizeof(name), "switch%d", index);
		dev = alloc_netdev_mqs(priv_size, name, NET_NAME_UNKNOWN,
				       switch_setup_dev, queues, queues);
	} else {
		dev = alloc_etherdev_mqs(priv_size, queues, queues);
	}
	if (!dev)
		return NULL;

	dev->priv_flags |= IFF_NO_QUEUE;
	mac = netdev_priv(dev);
	INIT_WORK(&mac->restart_work, switch_restart_task);
	dev->tx_queue_len = 0;
	mac->switch_index = index;
	mutex_init(&mac->fdb_mutex);

	return dev;
}
EXPORT_SYMBOL(alloc_switchdev);

/* ------------------------------------------------------------ MAC lookup */

/*
 * switch_mac_add_offset - vendor 0x2980 offset arithmetic.
 *
 * The vendor treats the last three MAC bytes as a big-endian 24-bit counter,
 * adds "mac-offset", and writes the low 24 bits back.  The first three bytes
 * are never touched.
 */
static void switch_mac_add_offset(u8 addr[ETH_ALEN], u32 offset)
{
	u32 v = ((u32)addr[3] << 16) | ((u32)addr[4] << 8) | (u32)addr[5];

	v = (v + offset) & 0xffffff;
	addr[3] = v >> 16;
	addr[4] = v >> 8;
	addr[5] = v;
}

/*
 * switch_get_mac - vendor 0x2980, EXPORT_SYMBOL_GPL.
 *
 * If the port node has "mac-offset", the base address is read from the root
 * node so all ports share the board MAC; otherwise the node's own address is
 * used.  When that fails and the source was the root node, RouterOS's
 * bootloader MAC (copy_rb_mac_address, optional module symbol) is tried,
 * then a random locally-administered address.
 *
 * ADAPTED: vendor 5.6 of_get_mac_address() returns a pointer into the
 * property and the caller copies six bytes out of it.  The 6.18 tree's
 * of_get_mac_address() fills a caller buffer and returns an int, so the
 * call and byte handling are adapted; the offset math is identical.  The
 * vendor's success path does not validate the property MAC; the 6.18 helper
 * rejects invalid addresses and falls through to the bootloader/random path.
 */
bool switch_get_mac(struct device_node *node, u8 addr[ETH_ALEN])
{
	struct device_node *src;
	void (*copy_rb_mac)(u8 *addr, u32 arg);
	u8 tmp[ETH_ALEN] = { 0 };
	u32 offset = 0;
	int ret;

	ret = of_property_read_variable_u32_array(node, "mac-offset", &offset,
						  1, 0);
	src = (ret >= 0) ? of_root : node;

	if (!of_get_mac_address(src, addr)) {
		switch_mac_add_offset(addr, offset);
		return true;
	}

	if (src != of_root)
		goto random;

	copy_rb_mac = (void *)__symbol_get("copy_rb_mac_address");
	if (!copy_rb_mac)
		goto random;
	copy_rb_mac(tmp, 0);
	__symbol_put("copy_rb_mac_address");

	if ((tmp[0] & 1) || is_zero_ether_addr(tmp))
		goto random;

	memcpy(addr, tmp, ETH_ALEN);
	switch_mac_add_offset(addr, offset);
	return true;

random:
	get_random_bytes(addr + 1, ETH_ALEN - 1);
	return false;
}
EXPORT_SYMBOL(switch_get_mac);

/* ---------------------------------------------------- STP / bond / isolate */

/*
 * switch_port_sync_stp - vendor 0x000c.
 *
 * Translates (vid, value) into a chip STP state, honoring bond and
 * isolation state.  With vid 0 the value is the port STP state and is
 * stored first (when @store bit 0 is set); updates are skipped entirely
 * when port->flags2 bit 0 is clear.  With a non-zero vid the value is the
 * per-VLAN state stored in port->vlan_bitmap[vid]; the flags2 gate does not
 * apply to this path.
 */
void switch_port_sync_stp(struct switch_port *port, u16 vid, u16 value,
			  u8 store)
{
	struct switch_type *type = port->mac->type;
	u32 state;

	vid &= 0xffff;
	value &= 0xffff;
	store &= 0xff;

	if (!type->set_stp)
		return;

	if (!vid) {
		if (store & 1)
			port->stp_state = value & 0xff;
		if (!(port->flags2 & 1))
			return;
		state = port->stp_state ? port->stp_state : 3;
		if (port->bond && !port->bond_active)
			state = port->iso_prev ? 1 : state;
		type->set_stp(port, 0, state);
		return;
	}

	if (!port->vlan_bitmap) {
		/* ADAPTED: vendor executes brk #0x800 here. */
		WARN(1, "%s: sync_stp without vlan bitmap\n",
		     port->dev ? port->dev->name : "(null)");
		return;
	}

	if (store & 1)
		port->vlan_bitmap[vid] = value & 0xff;
	state = value;
	if (port->bond && !port->bond_active)
		state = port->iso_prev ? 1 : state;
	type->set_stp(port, vid, state);
}

/*
 * switch_port_bond_start - vendor 0x0268.
 *
 * Notifies the chip of a newly active bond member, collects every active
 * member of the same bond and hands the group to bond_set_state() with the
 * "bond up" state 0.
 *
 * ADAPTED: vendor allocates a 64-byte (8 pointer) stack array, zeroes only
 * that much, then writes one entry per matching port with no bound.  A
 * switch with more than eight active bond members smashes its stack.  The
 * array here holds the maximum 128 ports plus a zero sentinel, and the
 * collection is bounded by port_count.
 */
void switch_port_bond_start(struct switch_port *port)
{
	struct switch_mac *mac = port->mac;
	struct switch_type *type = mac->type;
	struct switch_port *active[128 + 1] = { };
	u32 n = 0;
	u32 i;

	if (type->bond_add)
		type->bond_add(port, port->bond, 1);

	for (i = 0; i < mac->port_count && n < 128; i++) {
		struct switch_port *p = mac->ports[i];

		if (!p)		/* ADAPTED: vendor dereferences unguarded */
			continue;
		if (p->bond == port->bond && p->bond_active)
			active[n++] = p;
	}

	/* ADAPTED: vendor calls through bond_set_state without a NULL check;
	 * keep the vendor behavior but avoid a NULL call for chip drivers
	 * that do not implement bonds.
	 */
	if (type->bond_set_state)
		type->bond_set_state(port, port->bond, 0, active);
}

/*
 * switch_port_set_isolation - vendor 0x5060.
 *
 * Moves a port between isolation groups 0..32.  The mac keeps one 128-bit
 * port bitmap per group starting at mac->iso_bitmap; bit port->id is
 * cleared in the old group and set in the new one.  The chip is then told
 * about the change either through set_switched() (bitmap form) or
 * set_isolation() (old/new form).
 *
 * The vendor reads a fixed 16-byte bitmap window at mac->iso_bitmap+0x10
 * as the starting point for the set_switched() arguments.  Its meaning was
 * not recovered (the vendor has no symbol or comment for it); the exact
 * vendor dataflow is preserved: clr = window with this port's bit toggled,
 * set = window | clr.
 */
int switch_port_set_isolation(struct switch_port *port, u32 iso)
{
	struct switch_mac *mac = port->mac;
	struct switch_type *type = mac->type;
	u32 old = port->iso_prev;
	unsigned long snap[2], set[2], clr[2];
	u32 i;

	memcpy(snap, mac->iso_bitmap + 0x10, sizeof(snap));

	if (iso > 32)
		return -EINVAL;

	if (old != iso)
		printk("%s: set isolation from %d to %d\n",
		       port->dev ? port->dev->name : "(null)",
		       (int)old, (int)iso);

	if (old)
		clear_bit(port->id,
			  (unsigned long *)(mac->iso_bitmap + old * 16));
	port->iso_prev = iso;
	if (iso)
		set_bit(port->id,
			(unsigned long *)(mac->iso_bitmap + iso * 16));

	if (type->bond_set_state) {
		switch_port_sync_stp(port, 0, 0, 0);
		for (i = 1; i < type->vlan_bitmap_size; i++) {
			/* ADAPTED: vendor reads vlan_bitmap[i] unguarded and
			 * lets the size come straight from the chip type.  The
			 * vid passed to sync_stp is a u16, so values beyond
			 * 65535 repeat; bound the loop there to avoid an
			 * unbounded out-of-range read on a corrupt type, and
			 * feed 0 when the bitmap is absent (sync_stp warns).
			 */
			if (i >= 0x10000)
				break;
			switch_port_sync_stp(port, i,
					     port->vlan_bitmap ?
					     port->vlan_bitmap[i] : 0, 1);
		}
	}

	if (type->set_switched) {
		memcpy(clr, snap, sizeof(clr));
		if (iso)
			set_bit(port->id, clr);
		else
			clear_bit(port->id, clr);
		bitmap_or(set, snap, clr, 128);
		type->set_switched(port, set, clr);
		port->isolation = iso;
		return 0;
	}

	if (type->set_isolation)
		type->set_isolation(port, old, iso);
	port->isolation = iso;
	return 0;
}

/* ------------------------------------------------------- queue stop/wake */

/*
 * switch_stop_all_port_queues - vendor 0x2b00, EXPORT_SYMBOL_GPL.
 * Stops every tx queue of every running port device and stamps
 * trans_start = jiffies (vendor stores the jiffies value directly).
 */
void switch_stop_all_port_queues(struct switch_mac *mac)
{
	u32 i, q;

	if (!mac->port_count)
		return;

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		struct net_device *dev;

		if (!port)	/* ADAPTED: vendor dereferences unguarded */
			continue;
		dev = port->dev;
		if (!dev || !netif_running(dev))
			continue;
		for (q = 0; q < dev->num_tx_queues; q++) {
			struct netdev_queue *txq = netdev_get_tx_queue(dev, q);

			txq->trans_start = jiffies;
			set_bit(__QUEUE_STATE_DRV_XOFF, &txq->state);
		}
	}
}
EXPORT_SYMBOL(switch_stop_all_port_queues);

/*
 * switch_stop_all_port_queue - vendor 0x2bc8, EXPORT_SYMBOL_GPL.
 *
 * Stops one queue index on every running port device.  The vendor does not
 * mask or range-check @queue; it computes queue*sizeof(netdev_queue)
 * directly.  Callers must pass a queue index that is valid for all ports.
 */
void switch_stop_all_port_queue(struct switch_mac *mac, u32 queue)
{
	u32 i;

	if (!mac->port_count)
		return;

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		struct net_device *dev;
		struct netdev_queue *txq;

		if (!port)	/* ADAPTED: vendor dereferences unguarded */
			continue;
		dev = port->dev;
		if (!dev || !netif_running(dev))
			continue;
		txq = netdev_get_tx_queue(dev, queue);
		txq->trans_start = jiffies;
		set_bit(__QUEUE_STATE_DRV_XOFF, &txq->state);
	}
}
EXPORT_SYMBOL(switch_stop_all_port_queue);

/*
 * switch_wake_all_port_queue - vendor 0x28e0, EXPORT_SYMBOL_GPL.
 *
 * Wakes one queue on every running port, starting at a rotating port index
 * taken from mac->wake_cursor (an atomic fetch_add of 1), wrapping once
 * through all ports.  The queue index is masked to 16 bits.
 *
 * ADAPTED: the vendor increments the cursor, then divides by port_count and
 * walks ports[] with no zero check, which is a divide-by-zero and NULL
 * dereference when no ports are registered.  This returns after the atomic
 * increment instead.  NULL port entries are skipped (vendor dereferences).
 */
void switch_wake_all_port_queue(struct switch_mac *mac, u32 queue)
{
	u32 start = (u32)atomic_inc_return((atomic_t *)&mac->wake_cursor);
	u32 i, q;

	if (!mac->port_count)
		return;

	start %= mac->port_count;
	q = queue & 0xffff;
	i = start;
	do {
		struct switch_port *port = mac->ports[i];
		struct net_device *dev = port ? port->dev : NULL;

		if (dev && netif_running(dev))
			netif_tx_wake_queue(netdev_get_tx_queue(dev, q));
		if (++i == mac->port_count)
			i = 0;
	} while (i != start);
}
EXPORT_SYMBOL(switch_wake_all_port_queue);

/*
 * switch_wake_all_port_queues - vendor 0x3168, EXPORT_SYMBOL_GPL.
 * Same rotating traversal, waking every queue of each running port.
 * ADAPTED: same port_count/port NULL guards as above.
 */
void switch_wake_all_port_queues(struct switch_mac *mac)
{
	u32 start = (u32)atomic_inc_return((atomic_t *)&mac->wake_cursor);
	u32 i;

	if (!mac->port_count)
		return;

	start %= mac->port_count;
	i = start;
	do {
		struct switch_port *port = mac->ports[i];
		struct net_device *dev = port ? port->dev : NULL;

		if (dev && netif_running(dev)) {
			u32 q;

			for (q = 0; q < dev->num_tx_queues; q++)
				netif_tx_wake_queue(netdev_get_tx_queue(dev, q));
		}
		if (++i == mac->port_count)
			i = 0;
	} while (i != start);
}
EXPORT_SYMBOL(switch_wake_all_port_queues);

/* ------------------------------------------------------ port destruction */

/*
 * switch_free_ports - vendor 0x27c0.
 *
 * Frees SFP GPIOs, unregisters and frees each port device, its VLAN bitmap
 * and the PHY group the port leads.  Ports with dev == NULL are skipped
 * entirely (vendor control flow: the vendor jumps straight to the next port
 * before touching sfp, vlan_bitmap or phy.group).
 *
 * This is also the failure unwinder for switch_init_add_overhead().
 *
 * ADAPTED: vendor divides port->id by port->lanes without checking for
 * zero.  ARM64 udiv-by-zero yields 0, making the test "id % 0 == 0" behave
 * as "id == 0"; that behavior is written explicitly.  NULL port entries and
 * a NULL group->ports array are skipped instead of dereferenced.
 */
void switch_free_ports(struct switch_mac *mac)
{
	struct switch_type *type = mac->type;
	u32 i;

	if (!mac->port_count)
		return;

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		struct switch_phy_group *group;

		if (!port)	/* ADAPTED */
			continue;

		if (port->dev) {
			bool free_sfp = false;

			if (port->sfp) {
				if (!(port->cfg & 0x1240))
					free_sfp = true;
				else if (port->lanes)
					free_sfp = port->id % port->lanes == 0;
				else
					free_sfp = port->id == 0;
			}
			if (free_sfp)
				switch_sfp_free_gpios(port->sfp);
			unregister_netdevice_queue(port->dev, NULL);
		} else {
			continue;	/* hidden CPU port: vendor skips these */
		}

		if (type->vlan_bitmap_size && port->vlan_bitmap)
			kfree(port->vlan_bitmap);

		group = port->phy.group;
		if (group && group->ports && group->ports[0] == &port->phy) {
			u32 j;

			for (j = 0; j < mac->port_count; j++) {
				struct switch_port *p = mac->ports[j];

				if (p && p->phy.group == group)
					p->phy.group = NULL;
			}
			switch_phy_group_free(group);
		}
	}
}

/*
 * switch_close_all_ports - vendor 0x43d0.
 *
 * Closes the master device (no ports) or every port device, recording in
 * @bitmap the ids of ports that were IFF_UP so the restart work can reopen
 * exactly those.
 *
 * ADAPTED: vendor executes brk #0x800 if any unreg_list is non-empty; this
 * uses WARN_ON so a registered device in the unregister list is reported
 * without taking the machine down.  NULL ports are skipped.
 *
 * Non-static because switch_port.c's master change_l2mtu path calls it, as
 * the vendor does.
 */
void switch_close_all_ports(struct switch_mac *mac, unsigned long *bitmap)
{
	u32 i;

	if (!mac->port_count) {
		WARN_ON(!list_empty(&mac->dev->unreg_list));
		dev_close(mac->dev);
		return;
	}

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		struct net_device *dev;
		unsigned int up;

		if (!port)	/* ADAPTED */
			continue;
		dev = port->dev;
		if (!dev)
			continue;
		WARN_ON(!list_empty(&dev->unreg_list));
		up = dev->flags & IFF_UP;
		dev_close(dev);
		if (up)
			set_bit(port->id, bitmap);
	}
}

/*
 * switch_stop_all_ports - vendor 0x4a20 (no vendor symbol).
 *
 * For each running port: stop every tx queue (STACK_XOFF, trans_start =
 * jiffies+100), stop the stack queues, disable the port in the chip and
 * clear its STP state plus flags2 bit 0, clear the VLAN bitmap and disable
 * the PHY.  For non-running devices only the trans_start stamping is done.
 * After the first pass, ports with no net_device get phy_disable() when
 * their PHY is enabled.
 *
 * ADAPTED: vendor calls type->set_enabled unconditionally through the ops
 * pointer; kept as-is (chip types that reach here implement it).  A NULL
 * vlan_bitmap is skipped (vendor would fault); a NULL port is skipped.
 */
static void switch_stop_all_ports(struct switch_mac *mac)
{
	struct switch_type *type = mac->type;
	u32 i;

	if (!mac->port_count)
		return;

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		struct net_device *dev;

		if (!port)	/* ADAPTED */
			continue;
		dev = port->dev;
		if (dev && netif_running(dev)) {
			u32 q;

			for (q = 0; q < dev->num_tx_queues; q++) {
				struct netdev_queue *txq =
					netdev_get_tx_queue(dev, q);

				set_bit(__QUEUE_STATE_STACK_XOFF, &txq->state);
				txq->trans_start = jiffies + 100;
			}
			netif_tx_stop_all_queues(dev);
			type->set_enabled(mac, port, 0);
			port->stp_state = 0;
			port->flags2 &= ~1u;
			if (type->vlan_bitmap_size && port->vlan_bitmap)
				memset(port->vlan_bitmap, 0,
				       type->vlan_bitmap_size);
			if (port->phy.state & 4)
				switch_phy_disable(&port->phy);
		}

		if (dev) {
			struct netdev_queue *txq0 = netdev_get_tx_queue(dev, 0);
			u32 q;

			if (txq0->trans_start != jiffies)
				txq0->trans_start = jiffies;
			for (q = 0; q < dev->num_tx_queues; q++)
				netdev_get_tx_queue(dev, q)->trans_start =
					jiffies + 1000;
		}
	}

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];

		if (!port)	/* ADAPTED */
			continue;
		if (!port->dev && (port->phy.state & 4))
			switch_phy_disable(&port->phy);
	}
}

/* ------------------------------------------------------- start sequence */

/*
 * switch_pre_start - vendor 0x08e8, EXPORT_SYMBOL_GPL.
 *
 * Validates FDB allocation, resets/checks the chip, applies l2mtu, clears
 * all per-port queue and isolation state, then creates the ordered
 * workqueue and registers the switchdev notifiers.
 *
 * ADAPTED: vendor brk #0x800 on an fdb/fdb_size mismatch (then returns
 * -EBUSY); this returns -EBUSY after WARN(1).  Allocates the workqueue with
 * alloc_ordered_workqueue() to get the vendor's 0xa0002 flags in 6.18,
 * where __WQ_ORDERED_EXPLICIT no longer exists.  The vendor's unrolled
 * 64-byte zero store over [port+0x784, port+0x2784) is a memset.  Loops are
 * bounded to the 128-entry arrays.
 */
int switch_pre_start(struct switch_mac *mac)
{
	struct switch_type *type = mac->type;
	struct net_device *dev = mac->dev;
	u32 i;
	int ret;

	mac->stopping = 0;

	if ((type->fdb_size != 0) != (mac->fdb != NULL)) {
		WARN(1, "%s: fdb/fdb_size mismatch\n", dev->name);
		return -EBUSY;
	}

	if (type->reset)
		type->reset(mac);

	if (type->check) {
		ret = type->check(mac);
		if (ret)
			return ret;
	}

	if (type->set_l2mtu)
		type->set_l2mtu(mac, dev->l2mtu);

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];

		if (!port)	/* ADAPTED */
			continue;
		port->iso_prev = 0;
		memset((u8 *)port + 0x784, 0, 0x2000);
	}

	for (i = 0; i < dev->num_tx_queues && i < 128; i++) {
		mac->tx_queues[i].producer = 0;
		mac->tx_queues[i].consumer = 0;
	}

	memset(mac->iso_bitmap, 0, 0x100);

	mac->wq = alloc_ordered_workqueue("%s_ordered", 0, dev->name);
	if (!mac->wq)
		return -ENOMEM;

	mac->switchdev_nb.notifier_call = switch_switchdev_event;
	ret = register_switchdev_notifier(&mac->switchdev_nb);
	if (ret) {
		printk("Failed to register switchdev notifier\n");
		destroy_workqueue(mac->wq);
		return ret;
	}

	mac->blk_nb.notifier_call = switch_switchdev_blk_event;
	ret = register_switchdev_blocking_notifier(&mac->blk_nb);
	if (ret) {
		printk("Failed to register switchdev blk notifier\n");
		unregister_switchdev_notifier(&mac->switchdev_nb);
		destroy_workqueue(mac->wq);
		return ret;
	}

	return 0;
}
EXPORT_SYMBOL(switch_pre_start);

/*
 * switch_post_start - vendor 0x5ae0, EXPORT_SYMBOL_GPL.
 *
 * Applies per-port bandwidth/bond/isolation state, initializes trans_start
 * bookkeeping, and, for ports whose device is IFF_UP, enables them in the
 * chip and PHY and opens their queues.  Finally arms the hang detector.
 *
 * Vendor dev-path order: queue0 trans_start = jiffies when different, then
 * trans_start = jiffies+1000 for every queue; IFF_UP check; set_enabled
 * (unguarded); phy_enable; clear STACK_XOFF on all queues; wake all queues.
 */
void switch_post_start(struct switch_mac *mac)
{
	struct switch_type *type = mac->type;
	u32 i;

	if (!mac->port_count) {
		queue_delayed_work_on(WORK_CPU_UNBOUND, system_wq,
				      &switch_hang_dw, SWITCH_HANG_JIFFIES);
		return;
	}

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		struct net_device *dev;
		u32 q;

		if (!port)	/* ADAPTED: vendor dereferences unguarded */
			continue;

		if (type->set_bandwidth)
			type->set_bandwidth(port, port->tx_bandwidth,
					    port->rx_bandwidth);

		if (!(port->cfg & 0x100)) {
			if (port->bond)
				switch_port_bond_start(port);
			switch_port_set_isolation(port, port->isolation);
		}

		dev = port->dev;
		if (dev) {
			struct netdev_queue *txq0 = netdev_get_tx_queue(dev, 0);

			if (txq0->trans_start != jiffies)
				txq0->trans_start = jiffies;
			for (q = 0; q < dev->num_tx_queues; q++)
				netdev_get_tx_queue(dev, q)->trans_start =
					jiffies + 1000;

			if (dev->flags & IFF_UP) {
				/* vendor calls set_enabled unguarded */
				type->set_enabled(mac, port, 2);
				switch_phy_enable(&port->phy);
				for (q = 0; q < dev->num_tx_queues; q++)
					clear_bit(__QUEUE_STATE_STACK_XOFF,
						  &netdev_get_tx_queue(dev, q)->state);
				for (q = 0; q < dev->num_tx_queues; q++)
					netif_tx_wake_queue(
						netdev_get_tx_queue(dev, q));
			}
		} else {
			switch_phy_enable(&port->phy);
		}
	}

	queue_delayed_work_on(WORK_CPU_UNBOUND, system_wq, &switch_hang_dw,
			      SWITCH_HANG_JIFFIES);
}
EXPORT_SYMBOL(switch_post_start);

/*
 * switch_start - vendor 0x5ce8, EXPORT_SYMBOL_GPL.
 * Vendor calls post_start only when pre_start returned 0.
 */
int switch_start(struct switch_mac *mac)
{
	int ret = switch_pre_start(mac);

	if (!ret)
		switch_post_start(mac);
	return ret;
}
EXPORT_SYMBOL(switch_start);

/*
 * switch_stop - vendor 0x4be0, EXPORT_SYMBOL_GPL.
 *
 * Marks the mac stopping, stops ports, unregisters both switchdev
 * notifiers, destroys the ordered workqueue and calls the chip stop hook.
 * The notifier order (blocking first) and the wq NULL store are the
 * vendor's.
 */
void switch_stop(struct switch_mac *mac)
{
	struct switch_type *type = mac->type;

	mac->stopping = 1;
	switch_stop_all_ports(mac);
	unregister_switchdev_blocking_notifier(&mac->blk_nb);
	unregister_switchdev_notifier(&mac->switchdev_nb);
	destroy_workqueue(mac->wq);
	mac->wq = NULL;
	if (type->stop)
		type->stop(mac);
}
EXPORT_SYMBOL(switch_stop);

/*
 * switch_cleanup - vendor 0x69c0, EXPORT_SYMBOL_GPL.
 *
 * Full teardown after stop: cancel restart and MDB work, drop the registry
 * link, close port devices, clean up PHYs, invoke the chip cleanup hook,
 * free port devices, FDB/bond/MDB memory and tx rings.
 *
 * ADAPTED: vendor dereferences mac->mdb when any mdb callback is present;
 * the delayed work at mdb+8 (the vendor's layout) is cancelled only when
 * mdb is non-NULL.  Loops are bounded to the 128-entry arrays.
 */
void switch_cleanup(struct switch_mac *mac)
{
	struct switch_type *type = mac->type;
	u32 i;

	if (!type)
		return;

	mac->stopping = 1;
	switch_stop_all_ports(mac);
	cancel_work_sync(&mac->restart_work);

	if ((type->mdb_set || type->mdb_update ||
	     type->update_mc_flooding) && mac->mdb)
		cancel_delayed_work((struct delayed_work *)
				    ((u8 *)mac->mdb + 8));

	list_del(&mac->switch_macs);

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		struct net_device *dev;

		if (!port)	/* ADAPTED */
			continue;
		dev = port->dev;
		if (!dev)
			continue;
		WARN_ON(!list_empty(&dev->unreg_list));
		dev_close(dev);
	}

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];

		if (!port)	/* ADAPTED */
			continue;
		switch_phy_cleanup(&port->phy);
	}

	if (type->cleanup)
		type->cleanup(mac);

	switch_free_ports(mac);

	if (type->fdb_size && mac->fdb)
		kfree(mac->fdb);
	if (type->bond_count && mac->bonds)
		kfree(mac->bonds);
	if ((type->mdb_set || type->mdb_update ||
	     type->update_mc_flooding) && mac->mdb)
		kfree(mac->mdb);
	mac->type = NULL;

	for (i = 0; i < mac->dev->num_tx_queues && i < 128; i++) {
		kfree(mac->tx_queues[i].ring);
		mac->tx_queues[i].ring = NULL;
	}
}
EXPORT_SYMBOL(switch_cleanup);

/* --------------------------------------------------------- restart path */

/*
 * switch_restart_task - vendor 0x4f10, EXPORT_SYMBOL_GPL.
 *
 * Invoked by ndo_tx_timeout.  Retries rtnl_trylock every millisecond until
 * acquired (aborts when mac->stopping is seen), then closes all ports and
 * reopens the ones that had been IFF_UP.  The 1000-try warning is printed
 * once per second of spinning.
 */
void switch_restart_task(struct work_struct *work)
{
	struct switch_mac *mac = container_of(work, struct switch_mac,
					      restart_work);
	unsigned long bitmap[2] = { 0 };
	int tries = 0;

	pr_info("%s: restart_task\n", mac->dev->name);

	while (!rtnl_trylock()) {
		if (mac->stopping)
			return;
		if (++tries == 1000) {
			pr_warn_once("switch_rtnl_lock is waiting longer than 1s\n");
			tries = 0;
		}
		msleep(1);
	}

	if (!netif_running(mac->dev)) {
		rtnl_unlock();
		return;
	}

	switch_close_all_ports(mac, bitmap);

	if (!mac->port_count) {
		dev_open(mac->dev, NULL);
	} else {
		u32 i;

		for (i = 0; i < mac->port_count; i++) {
			struct switch_port *port = mac->ports[i];

			if (port && port->dev &&
			    test_bit(port->id, bitmap))
				dev_open(port->dev, NULL);
		}
	}

	rtnl_unlock();
}
EXPORT_SYMBOL(switch_restart_task);

/*
 * switch_tx_timeout - vendor 0x1d80, EXPORT_SYMBOL_GPL.
 *
 * Logs the timeout and queues the restart work.  Vendor passes the
 * net_device pointer as the %s argument (name at offset 0); dev->name is
 * used here.  The txqueue argument is unused by the vendor as well.
 */
void switch_tx_timeout(struct net_device *dev, unsigned int txqueue)
{
	struct switch_mac *mac = netdev_priv(dev);

	printk("%s: tx timeout @%ld\n", dev->name, jiffies);
	queue_work_on(WORK_CPU_UNBOUND, system_wq, &mac->restart_work);
	(void)txqueue;
}
EXPORT_SYMBOL(switch_tx_timeout);

/* --------------------------------------------------------- hang detector */

/*
 * switch_hang_check - vendor 0x1bd0 (inlined into switch_hang_work).
 *
 * Seven-word state machine comparing u32 counter snapshots.  The vendor
 * tracks tx_packets/tx_bytes/rx_packets/rx_bytes deltas and a tx_progress
 * counter; five consecutive stale samples in either direction trigger the
 * corresponding report, and a chip-level hang always initiates a tx
 * timeout.  The branch structure below mirrors the vendor instruction flow
 * exactly, including the path that prints both a tx and an rx hang before
 * the timeout.
 *
 * @st is the group slot; the vendor computes the printed group index as
 * (st - hang_stats) / 7 words.
 */
static void switch_hang_check(struct switch_mac *mac, struct switch_hang_stat *st,
			      u32 tx_packets, u32 tx_bytes,
			      u32 rx_packets, u32 rx_bytes)
{
	u32 old_tx_packets = st->last_tx_packets;
	u32 old_tx_bytes = st->last_tx_bytes;
	u32 old_rx_packets = st->last_rx_packets;
	u32 old_rx_bytes = st->last_rx_bytes;
	u32 d_tx, d_rx, progress;
	u32 idx = (u32)(st - &mac->hang_stats[0]);

	st->last_tx_packets = tx_packets;
	st->last_tx_bytes = tx_bytes;
	st->last_rx_packets = rx_packets;
	st->last_rx_bytes = rx_bytes;

	d_tx = tx_bytes - old_tx_bytes;
	d_rx = rx_bytes - old_rx_bytes;

	if (old_tx_packets != tx_packets)
		st->tx_stale++;

	if (old_rx_packets == rx_packets)
		goto rx_same;

	st->rx_stale++;
	if (!d_rx)
		goto rx_delta_zero;

	st->tx_stale = 0;
	if (!d_tx) {
		st->tx_progress = 0;
		if (st->rx_stale > 4)
			goto rx_hang;
		return;
	}
	st->tx_progress = 0;
	st->rx_stale = 0;
	return;

rx_delta_zero:
	if (!d_tx) {
		st->tx_progress = 0;
		if (st->tx_stale > 4)
			goto tx_hang;
		if (st->rx_stale > 4)
			goto rx_hang;
		return;
	}
	st->tx_progress = 0;
	st->rx_stale = 0;
	if (st->tx_stale > 4)
		goto tx_hang;
	return;

rx_same:
	if (d_rx) {
		st->tx_stale = 0;
		if (d_tx) {
			st->tx_progress = 0;
			st->rx_stale = 0;
			return;
		}
		st->tx_progress = 0;
		if (st->rx_stale > 4)
			goto rx_hang;
		return;
	}

	progress = ++st->tx_progress;
	if (d_tx) {
		st->tx_progress = progress;
		st->rx_stale = 0;
		if (progress > 2) {
			st->tx_stale = 0;
			return;
		}
		if (st->tx_stale > 4)
			goto tx_hang;
		return;
	}
	st->tx_progress = progress;
	if (st->tx_stale > 4)
		goto tx_hang;
	if (st->rx_stale > 4)
		goto rx_hang;
	return;

tx_hang:
	printk("%s: mac:%d seems like tx hangup for %us\n",
	       mac->dev->name, (int)idx, st->tx_stale);
	if (st->rx_stale > 4)
		goto rx_hang_print;
	goto clear;

rx_hang:
	printk("%s: mac:%d seems like rx hangup for %us\n",
	       mac->dev->name, (int)idx, st->rx_stale);
	goto clear;

rx_hang_print:
	printk("%s: mac:%d seems like rx hangup for %us\n",
	       mac->dev->name, (int)idx, st->rx_stale);

clear:
	st->tx_stale = 0;
	st->rx_stale = 0;
	printk("%s: mac:%d initiates tx timeout\n", mac->dev->name, (int)idx);
	mac->dev->netdev_ops->ndo_tx_timeout(mac->dev, 0);
}

/*
 * switch_hang_work - vendor 0x2da0 (not exported).
 *
 * Under rtnl, re-arms itself and checks every running mac with hang
 * detection enabled.  Stops re-arming once the registry is empty.
 *
 * ADAPTED: the vendor first refreshes stats through ethtool_ops (+0xb0 in
 * its 5.6 struct, a private stats hook) and samples the chip's per-group
 * hardware counters through the stat_values capability mask 0x20010000,
 * calling the detector once per group (up to four times).  In 6.18 ethtool
 * offset +0xb0 is get_sset_count, so invoking it by offset is wrong, and
 * the hardware group layout lives in the chip backend.  This aggregates
 * through dev_get_stats() and runs the detector on group 0 only.  Counters
 * are truncated to u32 to match the vendor's state machine.
 */
static void switch_hang_work(struct work_struct *work)
{
	struct switch_mac *mac;
	struct rtnl_link_stats64 stats;

	rtnl_lock();

	if (list_empty(&switch_macs)) {
		rtnl_unlock();
		return;
	}

	queue_delayed_work_on(WORK_CPU_UNBOUND, system_wq, &switch_hang_dw,
			      SWITCH_HANG_JIFFIES);

	if (!list_empty(&switch_macs)) {
		list_for_each_entry(mac, &switch_macs, switch_macs) {
			if (!netif_running(mac->dev))
				continue;
			if (mac->flags & 1)
				continue;
			if (!mac->dev->netdev_ops->ndo_get_stats64)
				continue;

			memset(&stats, 0, sizeof(stats));
			dev_get_stats(mac->dev, &stats);

			switch_hang_check(mac, &mac->hang_stats[0],
					  (u32)stats.tx_packets,
					  (u32)stats.tx_bytes,
					  (u32)stats.rx_packets,
					  (u32)stats.rx_bytes);
		}
	}

	rtnl_unlock();
	(void)work;
}

/* ------------------------------------------------------------- lifecycle */

/*
 * switch_core_init/switch_core_exit - vendor init_module/cleanup_module.
 *
 * The vendor module init initializes the hang delayed work and creates the
 * NETLINK 31 socket; module exit cancels the work and releases the socket.
 * The netlink half lives in switch_nl.c, which calls these two around its
 * own setup.
 */
int switch_core_init(void)
{
	INIT_DELAYED_WORK(&switch_hang_dw, switch_hang_work);
	return 0;
}

void switch_core_exit(void)
{
	cancel_delayed_work_sync(&switch_hang_dw);
}
