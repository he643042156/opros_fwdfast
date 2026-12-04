// SPDX-License-Identifier: GPL-2.0
/*
 * switch_dev.c - switchdev objects, bonding and multicast flooding.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 switch.ko (5.6.3 base):
 *
 *	switch_switchdev_event		0x104290
 *	switch_switchdev_blk_event	0x101150
 *	switch_switchdev_attr_set	0x100ab0 (core 0x1009c0)
 *	switch_port_obj_add		0x1027a0
 *	switch_port_obj_del		0x102748
 *	MDB object translator		0x102480
 *	switch_fdb_event_work		0x1043e8 (enqueue 0x10414c)
 *	switch_bond_add			0x104128
 *	switch_bond_del			0x104130
 *	switch_bond_set_state		0x104140
 *	switch_bond_event_work		0x105b28 (active 0x105948)
 *	switch_sched_mc_flood_update	0x1053ac
 *	switch_update_mc_flooding	0x104c48 (delayed work)
 *
 * The vendor keeps its MDB in a private hash container hanging off
 * mac->mdb: a 256-bucket chained hash of {vid, MAC} keys, each key carrying
 * a 128-bit member-port bitmap, plus the IPv4/IPv6 querier values used by
 * the multicast-flooding delayed work.  The chip backend receives pointers
 * to those private entries through type->mdb_set(), exactly as the vendor
 * passed them.
 *
 * The vendor's switchdev object/attribute layouts predate the 6.18 API
 * (the vendor object starts with orig_dev at +0, id at +8, and its MDB
 * payload has addr at +0x20/vid at +0x26).  This port uses the 6.18
 * structures and switchdev_handle_* helpers; the vendor's semantic checks
 * (object id, orig_dev bridge test, added_by_user gate, mrouter-only
 * attributes) are preserved.  Every place where the kernel API forced a
 * shape change is marked ADAPTED.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/notifier.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/random.h>
#include <linux/rtnetlink.h>
#include <linux/workqueue.h>
#include <linux/if_ether.h>
#include <net/netlink.h>
#include <net/switchdev.h>
#include "switch.h"

/* Vendor switch-port marker: the port constructor sets priv_flags
 * 0x80080000; bit 31 is the vendor's netif_is_switch_port() bit.
 */
#define SWITCH_IFF_PORT		0x80000000U

/* ------------------------------------------------------------- MDB store */

#define SWITCH_MDB_BUCKETS	256

/*
 * One MDB key entry.  The layout is the vendor's (0x102480):
 *	+0x00 next, +0x08 pprev, +0x10/0x18 key, +0x20 vid/type,
 *	+0x28 128-bit member-port bitmap.
 * The key is {u8 addr[6]; u16 vid} in the standard (bridge MDB) case; the
 * vendor's extended IP keys at obj+0x28/+0x38 have no upstream switchdev
 * equivalent and are not produced here.
 */
struct switch_mdb_entry {
	struct switch_mdb_entry	*next;
	struct switch_mdb_entry	**pprev;
	u64			key_lo;
	u64			key_hi;
	u32			vid_type;
	u32			pad_24;
	unsigned long		ports[2];
};

/*
 * MDB container.  Offsets must match the vendor ABI: switch_cleanup()
 * cancels the delayed work at mac->mdb + 8, and the chip backend may read
 * the bitmap/querier fields through mac->mdb.
 */
struct switch_mdb {
	struct switch_mac	*mac;		/* +0x000 */
	struct delayed_work	work;		/* +0x008 */
	u32			pending_ipv4;	/* +0x060 */
	u32			pending_ipv6;	/* +0x064 */
	u32			active_ipv4;	/* +0x068 */
	u32			active_ipv6;	/* +0x06c */
	u32			mc_disabled;	/* +0x070 */
	u32			pad_74;
	unsigned long		port_bitmap[2];	/* +0x078 (128 bits) */
	u32			random;		/* +0x088 */
	u32			pad_8c;
	struct switch_mdb_entry	*hash[SWITCH_MDB_BUCKETS]; /* +0x090 */
};

static_assert(offsetof(struct switch_mdb, work) == 0x008);
static_assert(offsetof(struct switch_mdb, pending_ipv4) == 0x060);
static_assert(offsetof(struct switch_mdb, active_ipv4) == 0x068);
static_assert(offsetof(struct switch_mdb, port_bitmap) == 0x078);
static_assert(offsetof(struct switch_mdb, random) == 0x088);
static_assert(offsetof(struct switch_mdb, hash) == 0x090);

/*
 * switch_mdb_bit - vendor bit update in a 128-bit map indexed by a signed
 * port index.  The vendor special-cases a negative index by adding 0x3f
 * before shifting right; -1 therefore addresses bit 63 of word 0.  That
 * path is used for the mac-wide MDB object (port == NULL), which is keyed
 * by mac->reserved_c0 (-1).
 */
static void switch_mdb_bit(unsigned long *bitmap, int idx, bool set)
{
	int word = idx;

	if (idx < 0)
		word += 0x3f;
	word >>= 6;

	if (set)
		bitmap[word] |= 1UL << (idx & 0x3f);
	else
		bitmap[word] &= ~(1UL << (idx & 0x3f));
}

static u32 switch_mdb_ror(u32 v, unsigned int n)
{
	return (v >> n) | (v << (32 - n));
}

/* Vendor 0x102480 hash mixing, seeded by mdb->random. */
static u32 switch_mdb_hash(u32 seed, u32 vid, u32 key)
{
	u32 a = seed + 0xdeadbef7U;
	u32 b = vid + a;
	u32 c = (a ^ b) - switch_mdb_ror(b, 0x12);
	u32 d = ((a + key) ^ c) - switch_mdb_ror(c, 0x15);
	u32 e = (b ^ d) - switch_mdb_ror(d, 7);
	u32 f = (c ^ e) - switch_mdb_ror(e, 0x10);
	u32 g = (d ^ f) - switch_mdb_ror(f, 0x1c);
	u32 h = (e ^ g) - switch_mdb_ror(g, 0x12);
	u32 i = (f ^ h) - switch_mdb_ror(h, 8);

	return i & 0xff;
}

static void switch_mdb_unlink(struct switch_mdb *mdb,
			      struct switch_mdb_entry *entry)
{
	*entry->pprev = entry->next;
	if (entry->next)
		entry->next->pprev = entry->pprev;
	kfree(entry);
}

int switch_mdb_create(struct switch_mac *mac)
{
	struct switch_mdb *mdb;

	if (!mac)
		return -EINVAL;
	if (mac->mdb)
		return 0;

	mdb = kzalloc(sizeof(*mdb), GFP_KERNEL);
	if (!mdb)
		return -ENOMEM;

	mdb->mac = mac;
	INIT_DELAYED_WORK(&mdb->work, switch_update_mc_flooding);
	get_random_bytes(&mdb->random, sizeof(mdb->random));
	mac->mdb = mdb;
	return 0;
}

void switch_mdb_destroy(struct switch_mac *mac)
{
	struct switch_mdb *mdb;
	u32 b;

	if (!mac || !mac->mdb)
		return;

	mdb = mac->mdb;
	cancel_delayed_work_sync(&mdb->work);
	for (b = 0; b < SWITCH_MDB_BUCKETS; b++) {
		struct switch_mdb_entry *e = mdb->hash[b];

		while (e) {
			struct switch_mdb_entry *next = e->next;

			kfree(e);
			e = next;
		}
	}
	kfree(mdb);
	mac->mdb = NULL;
}

/*
 * switch_port_mdb_update - vendor 0x102480.
 *
 * Adds or deletes one (VLAN, address) key in the mac-wide MDB hash, updates
 * the key's member-port bitmap and hands the entry to type->mdb_set().  The
 * vendor derives the backend port index from orig_dev: a bridge-originated
 * object uses mac->reserved_c0 and passes port == NULL, a port-originated
 * object uses port->id.  is_new tells the backend the key was just created;
 * on delete, is_new is true when the last member port went away (the entry
 * is freed right after the callback).
 *
 * ADAPTED: the vendor object layout stores addr at +0x20/vid at +0x26 and
 * additionally supports IPv4 (obj+0x38 == 8) and IPv6 (0xdd86) keys built
 * from obj+0x28.  The 6.18 switchdev_obj_port_mdb only carries addr/vid, so
 * only the standard MAC key is generated.  A NULL mac->mdb is treated as a
 * no-op instead of the vendor's unguarded dereference.
 */
void switch_port_mdb_update(struct switch_port *port,
			    const struct switchdev_obj *obj, int add)
{
	const struct switchdev_obj_port_mdb *mdb_obj;
	struct switch_mac *mac;
	struct switch_type *type;
	struct switch_mdb *mdb;
	struct switch_mdb_entry *entry, **link;
	u64 key_lo = 0, key_hi = 0;
	u32 vid, vid_type, key_word, bucket;
	int idx, is_new = 0, free_entry = 0;
	bool bridge;
	u32 tmp;

	if (!port || !obj)
		return;
	mac = port->mac;
	if (!mac || !(type = mac->type) || !type->mdb_set)
		return;
	mdb = mac->mdb;
	if (!mdb)		/* ADAPTED: vendor dereferences unguarded */
		return;

	if (obj->id != SWITCHDEV_OBJ_ID_PORT_MDB &&
	    obj->id != SWITCHDEV_OBJ_ID_HOST_MDB)
		return;

	mdb_obj = (const struct switchdev_obj_port_mdb *)obj;
	bridge = obj->orig_dev && netif_is_bridge_master(obj->orig_dev);

	memcpy(&key_lo, mdb_obj->addr, ETH_ALEN);
	memcpy(&tmp, mdb_obj->addr + 2, sizeof(tmp));
	key_word = swab32(tmp);
	vid = mdb_obj->vid;
	vid_type = (u32)vid << 16;	/* low 16 bits: vendor key type 0 */

	bucket = switch_mdb_hash(mdb->random, vid, key_word);
	idx = bridge ? mac->reserved_c0 : port->id;

	link = &mdb->hash[bucket];
	entry = *link;
	while (entry) {
		if (entry->key_lo == key_lo && entry->key_hi == key_hi &&
		    entry->vid_type == vid_type)
			break;
		entry = entry->next;
	}

	if (!entry) {
		if (!add)
			return;	/* deleting an unknown key is a no-op */

		entry = kzalloc(sizeof(*entry), GFP_KERNEL);
		if (!entry)
			return;
		entry->key_lo = key_lo;
		entry->key_hi = key_hi;
		entry->vid_type = vid_type;
		entry->next = *link;
		if (entry->next)
			entry->next->pprev = &entry->next;
		entry->pprev = link;
		*link = entry;
		is_new = 1;
	}

	if (add) {
		switch_mdb_bit(entry->ports, idx, true);
	} else {
		switch_mdb_bit(entry->ports, idx, false);
		free_entry = find_next_bit(entry->ports, 128, 0) == 128;
		is_new = free_entry;
	}

	type->mdb_set(mac, bridge ? NULL : port, entry, add, is_new);

	if (free_entry)
		switch_mdb_unlink(mdb, entry);
}

/* ------------------------------------------------------- MDB attributes */

/*
 * switch_mdb_attr_update - vendor 0x1009c0.
 *
 * PORT_MROUTER handling.  Tracks the router port in mdb->port_bitmap and
 * relays the value to type->mdb_update(); a mac-wide update (port == NULL)
 * additionally records the bridge-wide MC-disabled state and refreshes the
 * multicast flooding configuration.
 *
 * ADAPTED: the vendor prepares nothing during the switchdev_trans
 * prepare phase (it returns early); 6.18 has no transactions, so this
 * function is only ever called for the commit step.
 */
static int switch_mdb_attr_update(struct switch_mac *mac,
				  struct switch_port *port, u8 value)
{
	struct switch_type *type;
	struct switch_mdb *mdb;
	int idx;

	if (!mac || !(type = mac->type) || !type->mdb_update)
		return 0;
	mdb = mac->mdb;
	if (!mdb)		/* ADAPTED: vendor dereferences unguarded */
		return 0;

	idx = port ? port->id : mac->reserved_c0;
	switch_mdb_bit(mdb->port_bitmap, idx, value & 1);
	type->mdb_update(mac, port, value);

	if (!port && type->update_mc_flooding) {
		mdb->mc_disabled = value & 0xff;
		type->update_mc_flooding(mac);
	}
	return 0;
}

/*
 * switch_switchdev_attr_set - vendor 0x100ab0.
 *
 * The vendor accepts only SWITCHDEV_ATTR_ID_PORT_MROUTER.  A bridge master
 * event updates every registered switch mac (port == NULL); a switch port
 * event updates that port only.  The 6.18 helper calls this callback only
 * for devices accepted by switch_netdevice_dev_check().
 */
static int switch_switchdev_attr_set(struct net_device *dev, const void *ctx,
				     const struct switchdev_attr *attr,
				     struct netlink_ext_ack *extack)
{
	struct switch_mac *mac;
	struct switch_port *port;
	struct list_head *p;

	(void)ctx;
	(void)extack;

	if (!attr || attr->id != SWITCHDEV_ATTR_ID_PORT_MROUTER)
		return -EOPNOTSUPP;	/* vendor 0xffffffa1 */

	if (netif_is_bridge_master(dev)) {
		list_for_each(p, &switch_macs) {
			mac = list_entry(p, struct switch_mac, switch_macs);
			switch_mdb_attr_update(mac, NULL, attr->u.mrouter);
		}
		return 0;
	}

	if (!(dev->priv_flags & SWITCH_IFF_PORT))
		return 0;

	port = netdev_priv(dev);
	if (port && port->mac)
		switch_mdb_attr_update(port->mac, port, attr->u.mrouter);
	return 0;
}

/* ------------------------------------------------------ port object path */

/*
 * switch_port_obj_add - vendor 0x1027a0.
 *
 * Only PORT_MDB/HOST_MDB objects are accepted; everything else yields
 * -EOPNOTSUPP.  A backend without mdb_set() silently succeeds, as in the
 * vendor.  The 5.6 transaction prepare phase is gone in 6.18, so the
 * vendor's "skip if prepare" test collapses to always running the commit.
 */
int switch_port_obj_add(struct net_device *dev, const void *ctx,
			const struct switchdev_obj *obj,
			struct netlink_ext_ack *extack)
{
	struct switch_port *port;

	(void)ctx;
	(void)extack;

	if (!obj || (obj->id != SWITCHDEV_OBJ_ID_PORT_MDB &&
		     obj->id != SWITCHDEV_OBJ_ID_HOST_MDB))
		return -EOPNOTSUPP;

	port = netdev_priv(dev);
	switch_port_mdb_update(port, obj, 1);
	return 0;
}

/*
 * switch_port_obj_del - vendor 0x102748.
 *
 * No prepare-phase test exists in the vendor delete path: the object is
 * removed immediately.
 */
int switch_port_obj_del(struct net_device *dev, const void *ctx,
			const struct switchdev_obj *obj)
{
	struct switch_port *port;

	(void)ctx;

	if (!obj || (obj->id != SWITCHDEV_OBJ_ID_PORT_MDB &&
		     obj->id != SWITCHDEV_OBJ_ID_HOST_MDB))
		return -EOPNOTSUPP;

	port = netdev_priv(dev);
	switch_port_mdb_update(port, obj, 0);
	return 0;
}

/* --------------------------------------------------------- FDB events */

/*
 * Work item layout is the vendor's (0x10414c): work_struct at +0, the
 * {vid, addr} key at +0x20, mac at +0x30, originating dev at +0x38,
 * backend port argument at +0x40 and the "direct port" flag at +0x44.
 *
 * The vendor fdb_set() key is nine bytes, not eight.  The enqueue
 * (0x3b58-0x3b5c: cmp x24,#3 / cset / strb [x2,#40]) copies
 * (event == SWITCHDEV_FDB_ADD_TO_DEVICE) into key byte 8, and every vendor
 * backend reads that byte to pick add vs. delete:
 *   ath8327_fdb_set 0x4d8c  ldrb w3,[x3,#8]; cbz -> 0x4dc0 delete helper,
 *                           else OR 0x1e0000 and ath8327_add_arl;
 *   mv88e6xxx_fdb_op 0x131c ldrb w7,[x3,#8]; selects the 7/14 ATU op.
 * The second key byte (vendor +0x29, event flags bit 1) is not part of the
 * fdb_set contract and is not reproduced here.
 */
struct switch_fdb_key {
	u16	vid;
	u8	addr[ETH_ALEN];
	u8	is_add;		/* vendor +0x28: event == ADD_TO_DEVICE */
} __packed;

struct switch_fdb_event {
	struct work_struct	work;		/* +0x00 */
	struct switch_fdb_key	key;		/* +0x20 (9 bytes, vendor layout) */
	u8			pad_29[7];	/* +0x29 */
	struct switch_mac	*mac;		/* +0x30 */
	struct net_device	*dev;		/* +0x38 */
	u32			port;		/* +0x40 */
	u8			flags;		/* +0x44 */
};

static_assert(offsetof(struct switch_fdb_event, key) == 0x20);
static_assert(offsetof(struct switch_fdb_key, is_add) == 8);
static_assert(sizeof(struct switch_fdb_key) == 9);
static_assert(offsetof(struct switch_fdb_event, mac) == 0x30);
static_assert(offsetof(struct switch_fdb_event, port) == 0x40);

/*
 * switch_fdb_event_work - vendor 0x1043e8.
 *
 * Runs type->fdb_set() under mac->fdb_mutex with the queued key and drops
 * the temporary dev reference taken at enqueue time.
 */
static void switch_fdb_event_work(struct work_struct *work)
{
	struct switch_fdb_event *ev =
		container_of(work, struct switch_fdb_event, work);
	struct switch_mac *mac = ev->mac;
	struct switch_type *type = mac ? mac->type : NULL;

	if (type && type->fdb_set) {
		mutex_lock(&mac->fdb_mutex);
		type->fdb_set(mac, ev->port, ev->flags, &ev->key);
		mutex_unlock(&mac->fdb_mutex);
	}
	dev_put(ev->dev);
	kfree(ev);
}

/*
 * switch_fdb_enqueue - vendor 0x10414c.
 *
 * Builds and queues one FDB work item.  Returns 0 only when allocation
 * fails; a mac that is not accepting FDB work (no ordered wq or no
 * type->fdb_set) is a success no-op, matching the vendor's "nothing to do"
 * return of 1.
 */
static int switch_fdb_enqueue(struct net_device *dev, struct switch_mac *mac,
			      const struct switchdev_notifier_fdb_info *fdb_info,
			      u32 port, u8 flags, bool is_add)
{
	struct switch_fdb_event *ev;

	if (!mac)
		return 1;
	if (!mac->wq || !mac->type || !mac->type->fdb_set)
		return 1;

	ev = kzalloc(sizeof(*ev), GFP_KERNEL);
	if (!ev)
		return 0;

	INIT_WORK(&ev->work, switch_fdb_event_work);
	ev->key.vid = fdb_info->vid ? fdb_info->vid : 1;
	memcpy(ev->key.addr, fdb_info->addr, ETH_ALEN);
	ev->key.is_add = is_add;
	ev->mac = mac;
	ev->dev = dev;
	ev->port = port;
	ev->flags = flags;
	dev_hold(dev);
	queue_work_on(WORK_CPU_UNBOUND, mac->wq, &ev->work);
	return 1;
}

/*
 * switch_switchdev_event - vendor 0x104290.
 *
 * Handles FDB add/delete-to-device notifications.  Additions are ignored
 * unless the entry was added by the user or already offloaded (vendor flag
 * mask 3).  A bridge-master event is replicated to every registered mac
 * with the vendor's reserved FDB port; an event on one of our own ports
 * targets that port and sets the vendor's direct-port flag.
 *
 * ADAPTED: the vendor's third path resolves stacked devices (a netdev whose
 * master upper is a switchdev) through a private global list and private
 * net_device offsets; 6.18 has no equivalent and this port answers
 * NOTIFY_DONE for such events.
 */
int switch_switchdev_event(struct notifier_block *nb, unsigned long event,
			   void *ptr)
{
	const struct switchdev_notifier_fdb_info *fdb_info = ptr;
	struct switchdev_notifier_info *info;
	struct net_device *dev;
	struct switch_mac *mac;
	struct switch_port *port;
	struct list_head *p;
	u32 port_id;

	(void)nb;

	if (event != SWITCHDEV_FDB_ADD_TO_DEVICE &&
	    event != SWITCHDEV_FDB_DEL_TO_DEVICE)
		return NOTIFY_DONE;

	info = &((struct switchdev_notifier_fdb_info *)ptr)->info;
	dev = info->dev;
	if (!dev || !fdb_info->addr)
		return NOTIFY_DONE;

	if (event == SWITCHDEV_FDB_ADD_TO_DEVICE &&
	    !fdb_info->added_by_user && !fdb_info->offloaded)
		return NOTIFY_DONE;

	if (netif_is_bridge_master(dev)) {
		list_for_each(p, &switch_macs) {
			mac = list_entry(p, struct switch_mac, switch_macs);
			port_id = (u32)mac->reserved_c0;
			if (!switch_fdb_enqueue(dev, mac, fdb_info, port_id, 0,
						event == SWITCHDEV_FDB_ADD_TO_DEVICE))
				return NOTIFY_BAD;
		}
		return NOTIFY_DONE;
	}

	if (dev->priv_flags & SWITCH_IFF_PORT) {
		port = netdev_priv(dev);
		if (!port || !port->mac)
			return NOTIFY_DONE;
		if (!switch_fdb_enqueue(dev, port->mac, fdb_info, port->id, 1,
					event == SWITCHDEV_FDB_ADD_TO_DEVICE))
			return NOTIFY_BAD;
		return NOTIFY_DONE;
	}

	return NOTIFY_DONE;
}

/*
 * switch_netdevice_dev_check - vendor 0x100b40, 6.18 form.
 *
 * The vendor tests a private feature mask; the reconstructed equivalent
 * accepts our port marker and the bridge master, which reproduces the two
 * branches of switch_switchdev_attr_set().  Accepting the bridge first also
 * stops switchdev_handle_port_attr_set() from recursing into the bridge's
 * lower ports for a bridge-wide mrouter update.
 */
static bool switch_netdevice_dev_check(const struct net_device *dev)
{
	return !!(dev->priv_flags & SWITCH_IFF_PORT) ||
	       netif_is_bridge_master(dev);
}

/* The vendor uses netif_is_switch_port() as the object-path check. */
static bool switch_netdevice_is_port(const struct net_device *dev)
{
	return !!(dev->priv_flags & SWITCH_IFF_PORT);
}

/*
 * switch_switchdev_blk_event - vendor 0x101150.
 *
 * 6.18 event numbers differ from the vendor's 5.6 numbering; the named
 * constants map the vendor's PORT_OBJ_ADD/PORT_OBJ_DEL/PORT_ATTR_SET
 * dispatch.  Success returns NOTIFY_OK; a handler error is encoded with
 * notifier_from_errno(), which is exactly the vendor's
 * (1 - err) | NOTIFY_STOP_MASK expression.
 */
int switch_switchdev_blk_event(struct notifier_block *nb, unsigned long event,
			       void *ptr)
{
	int err;

	(void)nb;

	switch (event) {
	case SWITCHDEV_PORT_OBJ_ADD: {
		struct switchdev_notifier_port_obj_info *info = ptr;

		err = switchdev_handle_port_obj_add(info->info.dev, info,
						    switch_netdevice_is_port,
						    switch_port_obj_add);
		break;
	}
	case SWITCHDEV_PORT_OBJ_DEL: {
		struct switchdev_notifier_port_obj_info *info = ptr;

		err = switchdev_handle_port_obj_del(info->info.dev, info,
						    switch_netdevice_is_port,
						    switch_port_obj_del);
		break;
	}
	case SWITCHDEV_PORT_ATTR_SET: {
		struct switchdev_notifier_port_attr_info *info = ptr;

		err = switchdev_handle_port_attr_set(info->info.dev, info,
						     switch_netdevice_dev_check,
						     switch_switchdev_attr_set);
		break;
	}
	default:
		return NOTIFY_DONE;
	}

	if (err)
		return notifier_from_errno(err);
	return NOTIFY_OK;
}

/* ------------------------------------------------------------- bonding */

#define SWITCH_MAX_BOND_MEMBERS	8

/*
 * Bond slot, stride 0x28, exactly the vendor's mac->bonds layout:
 * +0x00 bonded net_device, +0x08 member-port bitmap, +0x18 active bitmap.
 */
struct switch_bond_slot {
	struct net_device	*dev;
	unsigned long		members[2];
	unsigned long		active[2];
};

static_assert(sizeof(struct switch_bond_slot) == 0x28);

/*
 * Bond work item, vendor 0x104048 layout: work +0, mac +0x20, port_dev
 * +0x28, bond_dev +0x30, action +0x38 (0 add, 1 delete, 2 activate,
 * 3 deactivate; switch_bond_set_state() passes 3 - state).
 */
struct switch_bond_event {
	struct work_struct	work;
	struct switch_mac	*mac;
	struct net_device	*port_dev;
	struct net_device	*bond_dev;
	u32			action;
};

/* Vendor 0x10c484: warn only once when rtnl is stuck for 1000 ms. */
static bool switch_rtnl_warned;

/*
 * switch_rtnl_lock_wait - vendor rtnl_trylock/msleep(1) wait loop.
 *
 * ADAPTED: the vendor executes brk #0x800 after printing the 1-second
 * warning; this port prints the warning once and keeps waiting.  A stop in
 * progress aborts the wait so teardown can drain the workqueue.
 */
static int switch_rtnl_lock_wait(struct switch_mac *mac)
{
	unsigned int tries = 0;

	while (!rtnl_trylock()) {
		if (mac->stopping)
			return -ENODEV;
		if (++tries == 1000 && !switch_rtnl_warned) {
			switch_rtnl_warned = true;
			pr_warn("switch_rtnl_lock is waiting longer than 1s\n");
		}
		msleep(1);
	}
	return 0;
}

struct switch_bond_nl {
	u32	idx;
	u32	ifindex;
	u32	added;
};

/*
 * Vendor bond notifications use nlmsg type (4 << 8) | 1, three payload
 * words {switch_index, port_id, 0} and the attributes {slot, ifindex,
 * added}; group 4 is the broadcast group.
 */
static int switch_bond_nl_builder(struct sk_buff *skb, struct nlmsghdr *nlh,
				  void *data)
{
	struct switch_bond_nl *n = data;
	int ret;

	(void)nlh;
	ret = nla_put_u32(skb, 1, n->idx);
	if (ret)
		return ret;
	ret = nla_put_u32(skb, 2, n->ifindex);
	if (ret)
		return ret;
	return nla_put_u32(skb, 3, n->added);
}

static void switch_bond_notify(struct switch_mac *mac, struct switch_port *port,
			       u32 idx, u32 ifindex, u32 added)
{
	struct switch_bond_nl data = {
		.idx = idx,
		.ifindex = ifindex,
		.added = added,
	};

	/* The vendor only sends when its netlink socket exists; the helper
	 * returns -ENODEV otherwise and the error is deliberately ignored.
	 */
	switch_netlink_multicast_ex(4, 1, 0, 0, mac->switch_index, port->id, 0,
				    switch_bond_nl_builder, &data);
}

/*
 * switch_bond_set_active - vendor 0x105948.
 *
 * Marks or unmarks one member as active, rebuilds the bond's active-port
 * vector and hands it to type->bond_set_state().  The port's isolation is
 * reapplied afterwards, as the vendor does through 0x105700.
 */
static void switch_bond_set_active(struct net_device *bond_dev,
				   struct switch_port *port, u32 active)
{
	struct switch_mac *mac = port->mac;
	struct switch_type *type;
	struct switch_bond_slot *slots;
	struct switch_port *vector[128] = { };
	u32 count, idx, i, n = 0;

	if (!mac || !(type = mac->type))
		return;
	count = type->bond_count;
	if (count <= 1 || !mac->bonds)
		return;
	slots = mac->bonds;

	for (idx = 1; idx < count; idx++)
		if (slots[idx].dev == bond_dev)
			break;
	if (idx >= count)
		return;

	pr_info("%s: bond active %d\n",
		port->dev ? port->dev->name : "(null)", active);

	if (switch_rtnl_lock_wait(mac))
		return;

	port->bond_active = (port->bond_active & 0xfe) | (active & 1);
	switch_mdb_bit(slots[idx].active, port->id, active & 1);

	for (i = 0; i < mac->port_count && n < ARRAY_SIZE(vector); i++) {
		struct switch_port *p = mac->ports[i];

		if (p && p->bond == idx && (p->bond_active & 1))
			vector[n++] = p;
	}

	if (type->bond_set_state)
		type->bond_set_state(port, idx, active & 0xff, vector);

	switch_port_set_isolation(port, port->iso_prev);
	rtnl_unlock();
}

/* Find an existing slot for @bond_dev, or claim the first empty slot. */
static int switch_bond_slot_get(struct switch_mac *mac,
				struct net_device *bond_dev)
{
	struct switch_type *type = mac->type;
	struct switch_bond_slot *slots;
	u32 count, idx;

	if (!type)
		return 0;
	count = type->bond_count;
	if (count <= 1 || !mac->bonds)
		return 0;
	slots = mac->bonds;

	for (idx = 1; idx < count; idx++)
		if (slots[idx].dev == bond_dev)
			return idx;

	for (idx = 1; idx < count; idx++) {
		if (!slots[idx].dev) {
			dev_hold(bond_dev);
			slots[idx].dev = bond_dev;
			return idx;
		}
	}
	return 0;
}

/* Vendor bond_event_work(), action 0. */
static void switch_bond_work_add(struct switch_bond_event *ev)
{
	struct switch_mac *mac = ev->mac;
	struct switch_type *type;
	struct switch_bond_slot *slot;
	struct switch_port *port;
	u32 idx;

	if (!mac || !(type = mac->type))
		return;
	port = netdev_priv(ev->port_dev);

	idx = switch_bond_slot_get(mac, ev->bond_dev);
	if (!idx)
		return;
	slot = &((struct switch_bond_slot *)mac->bonds)[idx];

	/* The vendor caps a bond at eight member ports. */
	if (bitmap_weight(slot->members, 128) >= SWITCH_MAX_BOND_MEMBERS + 1)
		return;

	pr_info("%s: bond add id %d\n",
		port->dev ? port->dev->name : "(null)", idx);

	if (switch_rtnl_lock_wait(mac))
		return;

	port->bond = idx;
	switch_mdb_bit(slot->members, port->id, true);

	/* Vendor 0x100908: tell the chip about the new member and resync the
	 * bond's active-port vector.  switch_port_bond_start() is that
	 * function, reconstructed in switch_core.c.
	 */
	switch_port_bond_start(port);
	switch_bond_notify(mac, port, idx, ev->bond_dev->ifindex, 1);
	rtnl_unlock();
}

/* Vendor bond_event_work(), action 1. */
static void switch_bond_work_del(struct switch_bond_event *ev)
{
	struct switch_mac *mac = ev->mac;
	struct switch_type *type;
	struct switch_bond_slot *slots, *slot;
	struct switch_port *port;
	u32 count, idx, i;

	if (!mac || !(type = mac->type))
		return;
	count = type->bond_count;
	if (count <= 1 || !mac->bonds)
		return;
	slots = mac->bonds;
	port = netdev_priv(ev->port_dev);

	for (idx = 1; idx < count; idx++)
		if (slots[idx].dev == ev->bond_dev)
			break;
	if (idx >= count)
		return;
	slot = &slots[idx];

	pr_info("%s: bond del id %d\n",
		port->dev ? port->dev->name : "(null)", idx);

	if (switch_rtnl_lock_wait(mac))
		return;

	port->bond = 0;
	switch_mdb_bit(slot->members, port->id, false);

	/* Vendor gate: byte mac+0x52ba (bridge_id bit 23) sign. */
	if (!(mac->bridge_id & 0x800000)) {
		if (type->bond_add)
			type->bond_add(port, idx, 0);
		if (type->bond_flush)
			type->bond_flush(mac, idx, 0);
	}
	switch_bond_notify(mac, port, idx, ev->bond_dev->ifindex, 0);
	rtnl_unlock();

	/* Release the slot once no port references it any more. */
	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *p = mac->ports[i];

		if (p && p->bond == idx)
			return;
	}
	slots[idx].dev = NULL;
	dev_put(ev->bond_dev);
}

/*
 * switch_bond_event_work - vendor 0x105b28.
 *
 * Serializes bond membership changes on the mac's ordered workqueue.  The
 * vendor's netlink event is sent from the add/del paths; the set_state path
 * only reprograms the chip.
 */
static void switch_bond_event_work(struct work_struct *work)
{
	struct switch_bond_event *ev =
		container_of(work, struct switch_bond_event, work);
	struct switch_mac *mac = ev->mac;
	struct switch_port *port;

	switch (ev->action) {
	case 0:
		switch_bond_work_add(ev);
		break;
	case 1:
		switch_bond_work_del(ev);
		break;
	case 2:
	case 3:
		if (mac) {
			port = netdev_priv(ev->port_dev);
			if (mac->type && mac->type->bond_set_state)
				switch_bond_set_active(ev->bond_dev, port,
						       ev->action == 2);
		}
		break;
	default:
		break;
	}

	dev_put(ev->port_dev);
	dev_put(ev->bond_dev);
	kfree(ev);
}

/*
 * switch_bond_add - vendor 0x104128.
 *
 * Queue an "add member" request for (bond_dev, port_dev).  Queueing is a
 * no-op unless the port's mac has an ordered workqueue and a backend
 * bond_set_state() callback, exactly as the vendor gates it.
 */
void switch_bond_add(struct net_device *bond_dev, struct net_device *port_dev)
{
	struct switch_bond_event *ev;
	struct switch_mac *mac;
	struct switch_port *port;

	if (!bond_dev || !port_dev)
		return;
	port = netdev_priv(port_dev);
	mac = port->mac;
	if (!mac || !mac->wq || !mac->type || !mac->type->bond_set_state)
		return;

	ev = kzalloc(sizeof(*ev), GFP_KERNEL);
	if (!ev)
		return;
	INIT_WORK(&ev->work, switch_bond_event_work);
	ev->mac = mac;
	ev->port_dev = port_dev;
	ev->bond_dev = bond_dev;
	ev->action = 0;
	dev_hold(port_dev);
	dev_hold(bond_dev);
	queue_work_on(WORK_CPU_UNBOUND, mac->wq, &ev->work);
}
EXPORT_SYMBOL(switch_bond_add);

/* switch_bond_del - vendor 0x104130. */
void switch_bond_del(struct net_device *bond_dev, struct net_device *port_dev)
{
	struct switch_bond_event *ev;
	struct switch_mac *mac;
	struct switch_port *port;

	if (!bond_dev || !port_dev)
		return;
	port = netdev_priv(port_dev);
	mac = port->mac;
	if (!mac || !mac->wq || !mac->type || !mac->type->bond_set_state)
		return;

	ev = kzalloc(sizeof(*ev), GFP_KERNEL);
	if (!ev)
		return;
	INIT_WORK(&ev->work, switch_bond_event_work);
	ev->mac = mac;
	ev->port_dev = port_dev;
	ev->bond_dev = bond_dev;
	ev->action = 1;
	dev_hold(port_dev);
	dev_hold(bond_dev);
	queue_work_on(WORK_CPU_UNBOUND, mac->wq, &ev->work);
}
EXPORT_SYMBOL(switch_bond_del);

/* switch_bond_set_state - vendor 0x104140 (action = 3 - state). */
void switch_bond_set_state(struct net_device *bond_dev,
			   struct net_device *port_dev, u32 state)
{
	struct switch_bond_event *ev;
	struct switch_mac *mac;
	struct switch_port *port;

	if (!bond_dev || !port_dev)
		return;
	port = netdev_priv(port_dev);
	mac = port->mac;
	if (!mac || !mac->wq || !mac->type || !mac->type->bond_set_state)
		return;

	ev = kzalloc(sizeof(*ev), GFP_KERNEL);
	if (!ev)
		return;
	INIT_WORK(&ev->work, switch_bond_event_work);
	ev->mac = mac;
	ev->port_dev = port_dev;
	ev->bond_dev = bond_dev;
	ev->action = 3 - (state & 0xff);
	dev_hold(port_dev);
	dev_hold(bond_dev);
	queue_work_on(WORK_CPU_UNBOUND, mac->wq, &ev->work);
}
EXPORT_SYMBOL(switch_bond_set_state);

/* --------------------------------------------- multicast flooding work */

/*
 * switch_update_mc_flooding - vendor 0x104c48 (delayed work callback).
 *
 * Copies the pending IPv4/IPv6 querier values to the active pair and asks
 * the chip to rebuild its multicast flooding state.  The vendor takes rtnl
 * with a trylock/msleep loop and aborts if the mac is stopping.
 */
void switch_update_mc_flooding(struct work_struct *work)
{
	struct switch_mdb *mdb =
		container_of(work, struct switch_mdb, work.work);
	struct switch_mac *mac = mdb->mac;
	struct switch_type *type;

	if (!mac)
		return;
	if (switch_rtnl_lock_wait(mac))
		return;

	mdb->active_ipv4 = mdb->pending_ipv4;
	mdb->active_ipv6 = mdb->pending_ipv6;

	pr_info("%s: switch_update_mc_flooding ipm_querier_ipv4 %d ipm_querier_ipv6 %d\n",
		mac->dev ? mac->dev->name : "(null)",
		mdb->active_ipv4, mdb->active_ipv6);

	type = mac->type;
	if (type && type->update_mc_flooding)
		type->update_mc_flooding(mac);
	rtnl_unlock();
}

/*
 * switch_mdb_schedule - update one pending querier value and rearm the
 * delayed work.  The value is compared with the previous pending value;
 * unchanged values do not disturb an armed timer.
 */
static void switch_mdb_schedule(struct switch_mac *mac, u32 is_ipv4,
				u32 value, unsigned long delay)
{
	struct switch_mdb *mdb = mac->mdb;
	struct switch_type *type = mac->type;
	u32 old;

	if (!mdb || !type || !type->update_mc_flooding)
		return;

	if (is_ipv4 & 1) {
		old = mdb->pending_ipv4;
		mdb->pending_ipv4 = value;
	} else {
		old = mdb->pending_ipv6;
		mdb->pending_ipv6 = value;
	}
	if (old == value)
		return;

	pr_info("%s: switch_set_mc_querier ipv4 %d ipv6 %d delay %lu\n",
		mac->dev ? mac->dev->name : "(null)",
		mdb->pending_ipv4, mdb->pending_ipv6, delay);
	queue_delayed_work_on(WORK_CPU_UNBOUND, system_wq, &mdb->work, delay);
}

/*
 * switch_sched_mc_flood_update - vendor 0x1053ac.
 *
 * Called when the bridge's multicast querier state changes.  A bridge
 * master event updates every bridged mac (vendor gate: bridge_id bit 16);
 * a switch port event updates its own mac.
 *
 * ADAPTED: the vendor's second branch resolves a non-port netdev through a
 * private global list and private offsets to find the owning switch port.
 * That hardware-specific path is not reproduced; only bridge masters and
 * our own port netdevs are recognized, and other devices are ignored.
 */
void switch_sched_mc_flood_update(struct net_device *dev, u32 is_ipv4,
				  u32 value, unsigned long delay)
{
	struct switch_mac *mac;
	struct switch_port *port;
	struct list_head *p;

	value &= 0xff;
	if (!dev)
		return;

	if (netif_is_bridge_master(dev)) {
		list_for_each(p, &switch_macs) {
			mac = list_entry(p, struct switch_mac, switch_macs);
			if (mac->mdb && mac->type &&
			    mac->type->update_mc_flooding &&
			    (mac->bridge_id & 0x10000))
				switch_mdb_schedule(mac, is_ipv4, value, delay);
		}
		return;
	}

	if (dev->priv_flags & SWITCH_IFF_PORT) {
		port = netdev_priv(dev);
		if (port && port->mac)
			switch_mdb_schedule(port->mac, is_ipv4, value, delay);
	}
}
EXPORT_SYMBOL(switch_sched_mc_flood_update);
