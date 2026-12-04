// SPDX-License-Identifier: GPL-2.0
/*
 * switch_port.c - port/master net_device operations, ethtool family, ioctls
 * and the recovered fast-path transmit/receive helpers.
 *
 * Every function below is reconstructed from the RouterOS 7.26beta7 arm64
 * switch.ko (Linux 5.6.3).  The comment on each function names the vendor
 * address in the REA/Ghidra address space (ELF address + 0x1006a0).  Where
 * the 6.18 kernel interface has no vendor equivalent, the change is marked
 * ADAPTED:.
 *
 * The 124 statistics names are emitted in the vendor's exact order; they
 * come from the vendor .rodata string table at Ghidra 0x10abb8 and are
 * shared by the master (switch_get_strings) and port (port_get_strings)
 * string builders.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/rtnetlink.h>
#include <linux/smp.h>
#include <linux/if_ether.h>
#include <linux/io.h>
#include <linux/slab.h>
#include <linux/of.h>
#include <linux/ethtool.h>
#include <linux/bitmap.h>
#include <linux/percpu.h>
#include <linux/string.h>
#include <linux/err.h>
#include <linux/log2.h>
#include "switch.h"
#include "fwdfast.h"

/* ------------------------------------------------------------------ names */

static const char * const switch_stat_names[] = {
	"rx broadcast",
	"rx pause",
	"rx multicast",
	"rx fcs err",
	"rx align err",
	"rx too short",
	"rx fragment",
	"rx 64",
	"rx 65-127",
	"rx 128-255",
	"rx 256-511",
	"rx 512-1023",
	"rx 1024-1518",
	"rx 1519-max",
	"rx too long",
	"rx overrun",
	"rx byte",
	"tx broadcast",
	"tx pause",
	"tx multicast",
	"tx underrun",
	"tx 64",
	"tx 65-127",
	"tx 128-255",
	"tx 256-511",
	"tx 512-1023",
	"tx 1024-1518",
	"tx 1519-max",
	"tx too long",
	"tx byte",
	"tx collison",
	"tx excessive col",
	"tx multi col",
	"tx single col",
	"tx excessive deferred",
	"tx deferred",
	"tx late col",
	"tx/rx 64",
	"tx/rx 65-127",
	"tx/rx 128-255",
	"tx/rx 256-511",
	"tx/rx 512-1023",
	"tx/rx 1024-1518",
	"tx/rx 1519-max",
	"rx packet",
	"rx control",
	"rx unknown op",
	"rx length err",
	"rx code err",
	"rx carrier err",
	"rx jabber",
	"rx drop",
	"tx packet",
	"tx total col",
	"tx pause honored",
	"tx drop",
	"tx jabber",
	"tx fcs err",
	"tx control",
	"tx too short",
	"tx fragment",
	"driver rx packet",
	"driver rx byte",
	"driver tx packet",
	"driver tx byte",
	"tx carrier sense err",
	"rx ip hdr csum err",
	"rx tcp csum err",
	"rx udp csum err",
	"tx queue0 packet",
	"tx queue0 byte",
	"tx queue1 packet",
	"tx queue1 byte",
	"tx queue2 packet",
	"tx queue2 byte",
	"tx queue3 packet",
	"tx queue3 byte",
	"tx queue4 packet",
	"tx queue4 byte",
	"tx queue5 packet",
	"tx queue5 byte",
	"tx queue6 packet",
	"tx queue6 byte",
	"tx queue7 packet",
	"tx queue7 byte",
	"tx queue all drop packet",
	"tx queue all drop byte",
	"tx queue custom0 drop packet",
	"tx queue custom0 drop byte",
	"tx queue custom1 drop packet",
	"tx queue custom1 drop byte",
	"policy drop packet",
	"custom drop packet",
	"current learned count",
	"learn failed count",
	"rx unicast",
	"tx unicast",
	"rx error events",
	"tx/rx 1024-max",
	"rx 1024-max",
	"tx 1024-max",
	"rs-fec corrected codeword",
	"rs-fec uncorrected codeword",
	"rs-fec sym err",
	"fc-fec rx block",
	"fc-fec rx block corrected",
	"fc-fec rx block uncorrected",
	"rs-fec correct codeword",
	"tx drop queue0 packet",
	"tx drop queue0 byte",
	"tx drop queue1 packet",
	"tx drop queue1 byte",
	"tx drop queue2 packet",
	"tx drop queue2 byte",
	"tx drop queue3 packet",
	"tx drop queue3 byte",
	"tx drop queue4 packet",
	"tx drop queue4 byte",
	"tx drop queue5 packet",
	"tx drop queue5 byte",
	"tx drop queue6 packet",
	"tx drop queue6 byte",
	"tx drop queue7 packet",
	"tx drop queue7 byte",
};

static_assert(ARRAY_SIZE(switch_stat_names) == 124,
	      "vendor statistics table must stay at 124 entries");

/* Fill one 32-byte ethtool string slot, zero padded like vendor strncpy. */
static void switch_stat_name(u8 *dest, const char *name)
{
	memset(dest, 0, ETH_GSTRING_LEN);
	strscpy((char *)dest, name, ETH_GSTRING_LEN);
}

/* Fill a whole 0xfc0-byte stat block (flags_0, flags_1, 124 names). */
static void switch_stat_block_names(u8 *dest, const unsigned long *valid)
{
	unsigned int i;

	snprintf(dest, ETH_GSTRING_LEN, "flags_%u", 0);
	snprintf(dest + ETH_GSTRING_LEN, ETH_GSTRING_LEN, "flags_%u", 1);
	dest += 2 * ETH_GSTRING_LEN;

	for (i = 0; i < ARRAY_SIZE(switch_stat_names); i++) {
		if (test_bit(i, valid))
			switch_stat_name(dest, switch_stat_names[i]);
		else
			memset(dest, 0, ETH_GSTRING_LEN);
		dest += ETH_GSTRING_LEN;
	}
}

/* ------------------------------------------------------------ rx / tx core */

/*
 * switch_tx - vendor 0x101da8 (exported).
 *
 * Reap @count completed tx buffers for @queue.  The mac tx ring stores the
 * transmitting port id in each byte; every reaped buffer decrements that
 * port's in_transmit counter and wakes the queue once it falls back to the
 * mac-wide per-port budget.
 */
void switch_tx(struct switch_mac *mac, u32 queue, int count)
{
	struct switch_tx_queue *tq;
	u32 mask, consumer;
	int i;

	if (!mac || queue >= 128 || count <= 0)
		return;

	tq = &mac->tx_queues[queue];
	mask = mac->tx_buffer_count - 1;
	consumer = tq->consumer;

	for (i = 0; i < count; i++) {
		u8 id = ((u8 *)tq->ring)[consumer & mask];
		struct switch_port *port = mac->ports_by_id[id];
		int inflight;

		if (!port)	/* ADAPTED: vendor dereferences unguarded */
			break;

		inflight = --port->tx_queues[queue].in_transmit;
		if (inflight <= (int)mac->max_tx_buffers_per_port &&
		    port->dev)
			netif_tx_wake_queue(netdev_get_tx_queue(port->dev,
							       queue));
		consumer++;
	}
	tq->consumer = consumer;
}
EXPORT_SYMBOL(switch_tx);

/*
 * switch_rx - vendor 0x103900 (exported).
 *
 * Hand an skb to the chip rx hook, which returns the ingress port number.
 * 0xffffffff means drop; an unknown/absent port drops with the vendor's
 * rate-limited diagnostic.  An up port gets the frame accounted, bound to
 * the port net_device and delivered to the stack.
 */
void switch_rx(struct switch_mac *mac, struct sk_buff *skb)
{
	struct switch_type *type;
	struct switch_port *port;
	u32 num;

	if (!mac || !skb)
		return;

	type = mac->type;
	if (!type || !type->rx)
		goto drop;

	num = type->rx(mac, skb);
	if (num == 0xffffffff)
		goto drop;

	port = mac->ports_by_id[num & 0x7f];
	if (!port) {
		if (net_ratelimit())
			printk("%s: invalid switch port num %u\n",
			       mac->dev ? mac->dev->name : "switch", num);
		goto drop;
	}
	if (!port->dev || !(port->dev->flags & IFF_UP))
		goto drop;

	dev_sw_netstats_rx_add(port->dev, skb->len);
	skb->dev = port->dev;
	skb->protocol = eth_type_trans(skb, port->dev);
	netif_receive_skb(skb);
	return;

drop:
	consume_skb(skb);
}
EXPORT_SYMBOL(switch_rx);

/*
 * switch_rx_fast - vendor 0x1039c0 (exported).
 *
 * Fast-path receive: the chip backend has already built an fp_buf.  If the
 * port exists and is up, account one tx packet/byte (the vendor counts the
 * CPU-delivered frame in the port's tx counters) and hand it to packet_hook
 * without statistics or cache invalidation.  Otherwise recycle the buffer.
 */
void switch_rx_fast(struct switch_mac *mac, struct fp_buf *fpb)
{
	struct switch_type *type;
	struct switch_port *port;
	u32 num, len;

	if (!mac || !fpb)
		return;

	type = mac->type;
	if (type && type->rx_fast) {
		num = type->rx_fast(mac, fpb);
		if (num != 0xffffffff) {
			port = mac->ports_by_id[num & 0x7f];
			if (!port) {
				if (net_ratelimit())
					printk("%s: invalid switch port num %u\n",
					       mac->dev ? mac->dev->name : "switch",
					       num);
			} else if (port->dev &&
				   (port->dev->flags & IFF_UP)) {
				len = fp_buf_len(fpb);
				dev_sw_netstats_tx_add(port->dev, 1, len);
				fast_path_rx_noinvalidate_nostats(port->dev,
								  fpb);
				return;
			}
		}
	}
	skb_bin_free_buffer(fp_buf_addr(fpb));
}
EXPORT_SYMBOL(switch_rx_fast);

/* -------------------------------------------------------- master ndo ops */

/*
 * switch_change_mtu - vendor 0x100ba0 (exported).
 *
 * The vendor caps a master MTU at the patched net_device l2mtu field and
 * enforces the 68-byte Ethernet minimum.
 */
int switch_change_mtu(struct net_device *dev, int new_mtu)
{
	if (new_mtu < 68 || dev->l2mtu < new_mtu)
		return -EINVAL;

	dev->mtu = new_mtu;
	return 0;
}
EXPORT_SYMBOL(switch_change_mtu);

/*
 * switch_change_l2mtu - vendor 0x104b40 (exported).
 *
 * Growing l2mtu while the master is up needs every port closed first.
 * switch_close_all_ports() both closes the ports and returns the bitmap of
 * ports it actually closed; the master (or every previously open port) is
 * then reopened.  Shrinking, or a down master, is a plain field update.
 */
int switch_change_l2mtu(struct net_device *dev, int new_l2mtu)
{
	struct switch_mac *mac = netdev_priv(dev);
	unsigned long closed[2] = { 0, 0 };
	u32 old;
	u32 i;

	if (new_l2mtu < 68 || mac->l2mtu_limit < (u32)new_l2mtu)
		return -EINVAL;

	old = dev->l2mtu;
	if ((u32)new_l2mtu == old)
		return 0;

	if ((u32)new_l2mtu < old || !(dev->flags & IFF_UP)) {
		dev->l2mtu = new_l2mtu;
		return 0;
	}

	printk("%s: update l2mtu %d -> %d\n", dev->name, old, new_l2mtu);
	switch_close_all_ports(mac, closed);
	dev->l2mtu = new_l2mtu;

	if (!mac->port_count) {
		dev_open(mac->dev, NULL);
		return 0;
	}

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		struct net_device *pdev;
		u16 id;

		if (!port)
			continue;
		pdev = port->dev;
		id = port->id;
		if (pdev && (closed[id >> 6] & BIT(id & 63)))
			dev_open(pdev, NULL);
	}
	return 0;
}
EXPORT_SYMBOL(switch_change_l2mtu);

/*
 * switch_set_mac_address - vendor 0x100dc0 (exported).
 *
 * Master ndo_set_mac_address: reject multicast and the all-zero address
 * with -EADDRNOTAVAIL, then replace dev_addr.  The sockaddr layout is the
 * vendor one (sa_family then the six address bytes).
 */
int switch_set_mac_address(struct net_device *dev, void *addr)
{
	struct sockaddr *sa = addr;
	const u8 *a = (const u8 *)sa->sa_data;

	if (is_multicast_ether_addr(a) || is_zero_ether_addr(a))
		return -EADDRNOTAVAIL;

	eth_hw_addr_set(dev, a);
	return 0;
}
EXPORT_SYMBOL(switch_set_mac_address);

/*
 * switch_select_queue - vendor 0x1038e0 (exported).
 *
 * The vendor resolves the tx queue to the current CPU, matching the
 * per-CPU tx buffering used by switch_tx()/port_xmit().
 */
u16 switch_select_queue(struct net_device *dev, struct sk_buff *skb,
			struct net_device *sb_dev)
{
	(void)dev;
	(void)skb;
	(void)sb_dev;
	return (u16)smp_processor_id();
}
EXPORT_SYMBOL(switch_select_queue);

/* ------------------------------------------------------ master ethtool ops */

/*
 * switch_get_sset_count - vendor 0x100bc8 (exported).
 *
 * String set 0 is the single "flags" pseudo statistic; set 1 is either the
 * backend's group_count * 252 entries or the 126-entry fixed block when no
 * switch type has been bound yet.
 */
int switch_get_sset_count(struct net_device *dev, int sset)
{
	struct switch_mac *mac = netdev_priv(dev);

	if (sset == 0)
		return 1;
	if (sset != 1)
		return -EOPNOTSUPP;

	if (!mac->type)
		return 0x7e;
	return mac->stat_group_count * 0xfc;
}
EXPORT_SYMBOL(switch_get_sset_count);

/*
 * switch_get_ethtool_stats - vendor 0x100e00 (exported).
 *
 * Without a type, copy the single 0x3f0-byte region block.  With a type,
 * run the backend update hook when the mac is linked and the hook exists,
 * then copy all stat_region blocks followed by all stat_values blocks.
 */
void switch_get_ethtool_stats(struct net_device *dev,
			      struct ethtool_stats *stats, u64 *data)
{
	struct switch_mac *mac = netdev_priv(dev);
	size_t n;

	(void)stats;
	if (!data)
		return;

	if (!mac->type) {
		memcpy(data, mac->stat_region, 0x3f0);
		return;
	}

	if (mac->switch_macs.prev && mac->type->update_stats)
		mac->type->update_stats(mac);

	if (!mac->type) {
		memcpy(data, mac->stat_region, 0x3f0);
		return;
	}

	n = (size_t)mac->stat_group_count * 0x3f0;
	memcpy(data, mac->stat_region, n);
	memcpy((u8 *)data + (size_t)mac->stat_group_count * 0x7e * sizeof(u64),
	       mac->stat_values, n);
}
EXPORT_SYMBOL(switch_get_ethtool_stats);

/*
 * switch_get_strings - vendor 0x103e30 (exported).
 *
 * Emit each region block (gated by the region validity bitmap) followed by
 * each values block (gated by the values bitmap).  With no type only the
 * first region block exists.
 */
void switch_get_strings(struct net_device *dev, u32 stringset, u8 *data)
{
	struct switch_mac *mac = netdev_priv(dev);
	u8 *p = data;
	u32 g;

	if (stringset != 1)
		return;

	if (!mac->type) {
		switch_stat_block_names(p, (unsigned long *)mac->stat_region);
		return;
	}
	if (!mac->stat_group_count)
		return;

	for (g = 0; g < mac->stat_group_count; g++) {
		switch_stat_block_names(p,
			(unsigned long *)(mac->stat_region + g * 0x3f0));
		p += 0xfc0;
	}
	for (g = 0; g < mac->stat_group_count; g++) {
		switch_stat_block_names(p,
			(unsigned long *)(mac->stat_values + g * 0x3f0));
		p += 0xfc0;
	}
}
EXPORT_SYMBOL(switch_get_strings);

/* switch_get_eeprom_len - vendor 0x100c00 (exported). */
int switch_get_eeprom_len(struct net_device *dev)
{
	(void)dev;
	return 0x300;
}
EXPORT_SYMBOL(switch_get_eeprom_len);

/*
 * Master eeprom/settings/pauseparam/fecparam helpers, vendor 0x101860,
 * 0x1018a0, 0x101608, 0x101628, 0x101820, 0x101840, 0x1015d0 and 0x1015e8.
 * Every one tail-forwards to the PHY helper module on &mac->master_phy.
 * ADAPTED: the helpers are weak symbols here, so a missing PHY module
 * returns -EOPNOTSUPP instead of branching to address zero.
 */
int switch_set_eeprom(struct net_device *dev, struct ethtool_eeprom *e,
		      u8 *data)
{
	struct switch_mac *mac = netdev_priv(dev);

	if (!phy_write_eeprom_from_ethtool)
		return -EOPNOTSUPP;
	return phy_write_eeprom_from_ethtool(&mac->master_phy, data, e);
}
EXPORT_SYMBOL(switch_set_eeprom);

int switch_get_eeprom(struct net_device *dev, struct ethtool_eeprom *e,
		      u8 *data)
{
	struct switch_mac *mac = netdev_priv(dev);

	if (!phy_read_eeprom_from_ethtool)
		return -EOPNOTSUPP;
	return phy_read_eeprom_from_ethtool(&mac->master_phy, data, e);
}
EXPORT_SYMBOL(switch_get_eeprom);

int switch_set_settings(struct net_device *dev,
			const struct ethtool_link_ksettings *cmd)
{
	struct switch_mac *mac = netdev_priv(dev);

	if (!phy_set_settings)
		return -EOPNOTSUPP;
	return phy_set_settings(&mac->master_phy, cmd);
}
EXPORT_SYMBOL(switch_set_settings);

int switch_get_settings(struct net_device *dev,
			struct ethtool_link_ksettings *cmd)
{
	struct switch_mac *mac = netdev_priv(dev);

	if (!phy_get_settings)
		return -EOPNOTSUPP;
	return phy_get_settings(&mac->master_phy, cmd);
}
EXPORT_SYMBOL(switch_get_settings);

int switch_set_pauseparam(struct net_device *dev,
			  const struct ethtool_pauseparam *p)
{
	struct switch_mac *mac = netdev_priv(dev);

	if (!phy_set_pauseparam)
		return -EOPNOTSUPP;
	return phy_set_pauseparam(&mac->master_phy, p);
}
EXPORT_SYMBOL(switch_set_pauseparam);

int switch_get_pauseparam(struct net_device *dev,
			  struct ethtool_pauseparam *p)
{
	struct switch_mac *mac = netdev_priv(dev);

	if (!phy_get_pauseparam)
		return -EOPNOTSUPP;
	return phy_get_pauseparam(&mac->master_phy, p);
}
EXPORT_SYMBOL(switch_get_pauseparam);

int switch_set_fecparam(struct net_device *dev, struct ethtool_fecparam *f)
{
	struct switch_mac *mac = netdev_priv(dev);

	if (!phy_set_fecparam)
		return -EOPNOTSUPP;
	return phy_set_fecparam(&mac->master_phy, f);
}
EXPORT_SYMBOL(switch_set_fecparam);

int switch_get_fecparam(struct net_device *dev, struct ethtool_fecparam *f)
{
	struct switch_mac *mac = netdev_priv(dev);

	if (!phy_get_fecparam)
		return -EOPNOTSUPP;
	return phy_get_fecparam(&mac->master_phy, f);
}
EXPORT_SYMBOL(switch_get_fecparam);

/*
 * switch_self_test - vendor 0x101220 (exported).
 *
 * The vendor export takes the switch_mac (not the net_device) plus the
 * ethtool_test structure; @data is accepted for the standard callback shape
 * but unused, matching the vendor call convention.  Test flag bit 3 dumps
 * the isolation/bond state before handing flags, the 64-bit time and the
 * low 32 bits of len to the backend self_test hook.
 */
void switch_self_test(struct switch_mac *mac, struct ethtool_test *test,
		      u64 *data)
{
	struct switch_type *type;
	u32 flags;

	(void)data;
	if (!mac || !test)
		return;

	type = mac->type;
	if (!type || !type->self_test)
		return;

	flags = test->flags;
	if (flags & BIT(3)) {
		u32 i, g;

		for (i = 0; i < mac->port_count; i++) {
			struct switch_port *port = mac->ports[i];

			if (!port || !port->iso_prev)
				continue;
			printk("switch: port %u isolation:", port->id);
			printk(" %016lx", *(unsigned long *)port->iso_bitmap);
			printk(" %016lx", *(unsigned long *)(port->iso_bitmap + 8));
			printk("\n");
		}
		for (g = 0; g < 32; g++) {
			unsigned long *bm =
				(unsigned long *)(mac->iso_bitmap + g * 16);

			if (!bm[0] && !bm[1])
				continue;
			printk("switch: iso group %d:", g);
			printk(" %016lx", bm[0]);
			printk(" %016lx", bm[1]);
			printk("\n");
		}
		if (type->bond_count) {
			for (g = 0; g < type->bond_count; g++) {
				unsigned long *bm =
					(unsigned long *)((u8 *)mac->bonds +
							  g * 0x28 + 0x18);
				u32 b;

				if (!bm[0] && !bm[1])
					continue;
				printk("switch: bond %u ports:", g);
				for (b = 0; b < 128; b++) {
					if (test_bit(b, bm) &&
					    mac->ports_by_id[b] && mac->ports_by_id[b]->dev)
						printk(" %s",
						       mac->ports_by_id[b]->dev->name);
				}
				printk("\n");
			}
		}
	}

	/*
	 * ADAPTED: the vendor reads three words at test+0x8/+0xc/+0x10.
	 * 6.18 provides reserved at +0x8 and len at +0xc; the third word
	 * would be the first flexible data-array element, which the ethtool
	 * core does not copy into struct ethtool_test, so report 0.
	 */
	type->self_test(mac, flags, test->reserved, test->len, 0);
}
EXPORT_SYMBOL(switch_self_test);

/* ------------------------------------------------------------- register io */

/*
 * ioremap_reg - vendor 0x101d00 (exported).
 *
 * Read-modify-write one 32-bit register: new = (old & ~mask) | value.
 * ADAPTED: vendor calls __ioremap() with its page attribute flags; 6.18
 * uses ioremap(), and a failed mapping returns 0 instead of faulting.
 */
u32 ioremap_reg(unsigned long phys, u32 mask, u32 val)
{
	void __iomem *p = ioremap(phys, 4);
	u32 old, new;

	if (!p)
		return 0;

	old = readl(p);
	printk("%08x = %08x\n", (u32)phys, old);
	new = (old & ~mask) | val;
	if (new != old) {
		writel(new, p);
		printk("%08x = %08x\n", (u32)phys, new);
	}
	iounmap(p);
	return new;
}
EXPORT_SYMBOL(ioremap_reg);

/* -------------------------------------------------------- per-CPU latch */

/*
 * per_cpu_xmit_switched - vendor .data..percpu (exported per-CPU).
 *
 * Set by a packet_hook handler when the next transmit must also propagate
 * the switched-port isolation bitmap; consumed by port_xmit()/xmit_fast().
 * ADAPTED: defined and exported by the patched vmlinux instead of here, so
 * that the built-in bridge2 and switch.ko share one per-CPU variable.
 * switch.ko references it through <linux/ros_fastpath.h>/fwdfast.h.
 */

/* ---------------------------------------------------- port netdev helpers */

/*
 * switch_port_iso_ctx - consume the per-CPU "switched" latch.
 *
 * The packet_hook fast path sets per_cpu_xmit_switched when the frame being
 * transmitted must also carry the isolation bitmap of the port it entered
 * on.  Vendor switch_port_xmit 0x104460 and switch_port_xmit_fast 0x104740
 * both read, clear and translate it to mac->iso_bitmap + iso_prev * 16.
 */
static void *switch_port_iso_ctx(struct switch_port *port)
{
	struct switch_mac *mac = port->mac;

	if (!this_cpu_read(per_cpu_xmit_switched))
		return NULL;
	this_cpu_write(per_cpu_xmit_switched, 0);
	return mac->iso_bitmap + (u32)port->iso_prev * 16;
}

/*
 * switch_port_xmit_prepare - headroom adjustment shared by the vendor's
 * slow (0x104460) and legacy fast (0x103b48) port transmit paths.
 *
 * A cloned/shared skb is always made private (pskb_expand_head with a zero
 * delta when there is already enough headroom); a private skb is expanded
 * only when fewer than type->overhead bytes are available.  Frames shorter
 * than ETH_ZLEN are zero padded.  Returns 0 to continue, 1 when the skb was
 * consumed (the caller must not touch it).
 */
static int switch_port_xmit_prepare(struct sk_buff *skb,
				    const struct switch_type *type)
{
	u32 overhead = type ? (u32)type->overhead : 0;
	u32 headroom = skb_headroom(skb);
	u32 delta;

	if (skb_cloned(skb)) {
		delta = overhead > headroom ? ALIGN(overhead - headroom, 64) : 0;
		if (pskb_expand_head(skb, delta, 0, GFP_ATOMIC))
			goto drop;
	} else if (headroom < overhead) {
		delta = ALIGN(overhead - headroom, 64);
		if (pskb_expand_head(skb, delta, 0, GFP_ATOMIC))
			goto drop;
	}

	if (skb->len < ETH_ZLEN) {
		unsigned int pad = ETH_ZLEN - skb->len;

		/*
		 * ADAPTED: 6.18 __skb_pad(free_on_error=true) frees the skb on
		 * failure, so the error path must not consume it again.
		 */
		if (__skb_pad(skb, pad, true))
			return 1;
		WARN_ON_ONCE(skb->data_len);
		skb_put(skb, pad);
	}
	return 0;

drop:
	consume_skb(skb);
	return 1;
}

/*
 * switch_port_tx_stats - update the per-CPU fast-path counters.
 *
 * Vendor 0x104460 increments sp_tx_packet/sp_tx_byte (slow path) and both
 * 0x103b48 and 0x104740 increment fp_tx_packet/fp_tx_byte (fast path) in
 * dev->fp.stats.  The patched kernel embeds struct fp_dev in net_device.
 */
static void switch_port_tx_stats(struct net_device *dev, bool fast, u32 len)
{
	struct fp_dev_pcpu_stats *st;

	if (!dev->fp.stats)
		return;
	st = this_cpu_ptr(dev->fp.stats);
	if (fast) {
		st->fp_tx_packet++;
		st->fp_tx_byte += len;
	} else {
		st->sp_tx_packet++;
		st->sp_tx_byte += len;
	}
}

/*
 * switch_port_ring_push - append "count" completed transmit slots.
 *
 * Vendor 0x104460: write the port id into mac->tx_queues[cpu].ring for
 * each buffer the backend accepted, advance the producer, and add the
 * count to the port's in_transmit accounting.
 */
static void switch_port_ring_push(struct switch_port *port, u32 cpu, int count)
{
	struct switch_mac *mac = port->mac;
	struct switch_tx_queue *tq = &mac->tx_queues[cpu];
	u32 mask = mac->tx_buffer_count - 1;
	u32 producer = tq->producer;
	int i;

	if (!tq->ring)
		return;
	for (i = 0; i < count; i++) {
		((u8 *)tq->ring)[producer & mask] = (u8)port->id;
		producer++;
	}
	tq->producer = producer;
	port->tx_queues[cpu].in_transmit += count;
}

/*
 * switch_port_check_queue - trans_start refresh / queue stop at budget.
 *
 * A port is allowed mac->max_tx_buffers_per_port in-flight buffers per tx
 * queue.  Below the budget the vendor refreshes trans_start; at or above
 * the budget it stops the queue.  The vendor BUGs when the queue was
 * already stopped; ADAPTED to a rate-limited diagnostic so a recoverable
 * accounting race does not panic the kernel.
 */
static void switch_port_check_queue(struct switch_port *port,
				    struct net_device *dev, u32 cpu,
				    int in_transmit)
{
	struct switch_mac *mac = port->mac;
	struct netdev_queue *txq = netdev_get_tx_queue(dev, cpu);

	if (in_transmit < (int)mac->max_tx_buffers_per_port) {
		WRITE_ONCE(txq->trans_start, jiffies);
		return;
	}
	if (!netif_xmit_stopped(txq)) {
		netif_tx_stop_queue(txq);
	} else if (net_ratelimit()) {
		netdev_warn(dev, "xmit with stopped queue %d\n", in_transmit);
	}
}

/* -------------------------------------------------------- port ndo: xmit */

/*
 * switch_port_xmit - vendor 0x104460 (port ndo_start_xmit).
 *
 * Slow transmit path: make room for the switch tag, pad short frames,
 * account the frame in the slow per-CPU counters, hand the skb to the
 * backend, then record one ring slot per accepted buffer and stop the
 * queue when the per-port in-flight budget is reached.
 */
netdev_tx_t switch_port_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	struct switch_type *type;
	void *iso_ctx;
	u32 cpu, len;
	int ret;

	if (unlikely(!mac || !mac->type || !skb))
		goto drop;
	type = mac->type;
	cpu = smp_processor_id();
	iso_ctx = switch_port_iso_ctx(port);

	if (switch_port_xmit_prepare(skb, type))
		return NETDEV_TX_OK;

	len = skb->len;
	switch_port_tx_stats(dev, false, len);

	if (!type->port_xmit)
		goto drop;
	ret = type->port_xmit(port, skb, cpu, iso_ctx);
	if (ret > 0)
		switch_port_ring_push(port, cpu, ret);

	/* Vendor continues to the queue check even when ret is zero. */
	switch_port_check_queue(port, dev, cpu,
				(int)port->tx_queues[cpu].in_transmit);
	return NETDEV_TX_OK;

drop:
	consume_skb(skb);
	return NETDEV_TX_OK;
}

/*
 * switch_port_xmit_fast - vendor 0x104740 (port ndo_fast_path_xmit).
 *
 * Fast transmit path.  When the backend needs tag headroom, move the frame
 * into an skb_bin buffer at +0x40 and recycle the original buffer.  The
 * backend then encodes the port tag and the master fast path is invoked to
 * complete the transmit.  A positive master return means one buffer was
 * queued, which is reflected in the port/mac ring accounting.
 */
int switch_port_xmit_fast(struct net_device *dev, struct fp_buf *fpb)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	struct switch_type *type;
	void *iso_ctx;
	u32 cpu, len;
	int ret;

	if (unlikely(!mac || !mac->type || !fpb))
		return -EINVAL;
	type = mac->type;
	cpu = smp_processor_id();
	iso_ctx = switch_port_iso_ctx(port);

	if (type->overhead != 0) {
		void *old = fp_buf_addr(fpb);
		u16 plen = fp_buf_len(fpb);
		void *buf = skb_bin_alloc_buffer(GFP_ATOMIC);

		if (!buf) {
			skb_bin_free_buffer(old);
			return 0;
		}
		memcpy(buf + 0x40, old, plen);
		skb_bin_free_buffer(old);
		fp_buf_set(fpb, buf + 0x40, plen);
	}

	len = fp_buf_len(fpb);
	switch_port_tx_stats(dev, true, len);

	if (!type->port_xmit_fast) {
		skb_bin_free_buffer(fp_buf_addr(fpb));
		return 0;
	}
	type->port_xmit_fast(port, fpb, iso_ctx);

	ret = 0;
	if (mac->dev) {
		int (*xmit)(struct net_device *, struct fp_buf *);

		/* vendor 0x104740 calls dev->fp.xmit(mac->dev, fpb) */
		xmit = READ_ONCE(mac->dev->fp.xmit);
		if (!xmit && mac->dev->netdev_ops)
			xmit = mac->dev->netdev_ops->ndo_fast_path_xmit;
		if (xmit)
			ret = xmit(mac->dev, fpb);
	}
	if (ret > 0) {
		switch_port_ring_push(port, cpu, 1);
		if ((int)port->tx_queues[cpu].in_transmit >=
		    (int)mac->max_tx_buffers_per_port)
			switch_port_check_queue(port, dev, cpu,
						(int)port->tx_queues[cpu].in_transmit);
	}
	return ret;
}

/*
 * switch_port_fast_path_start_xmit - vendor 0x103b48.
 *
 * Legacy skb entry into the fast transmit path.  It performs the same
 * headroom/padding work, converts the skb to an fp_buf, lets the backend
 * prepend the tag (the skb data and length are moved to the adjusted
 * fp_buf), then hands the skb to the master ndo_start_xmit.
 *
 * ADAPTED: the vendor unconditionally calls the master start_xmit and does
 * not show its second argument in the decompiler output.  The 6.18 call
 * passes the master device explicitly, as required by ndo_start_xmit, and
 * falls back to freeing the skb when the chip backend has not installed a
 * master start_xmit yet.
 */
netdev_tx_t switch_port_fast_path_start_xmit(struct sk_buff *skb,
					     struct net_device *dev)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	struct switch_type *type;
	struct fp_buf fpb;
	void *iso_ctx;

	if (unlikely(!skb))
		return NETDEV_TX_OK;
	if (unlikely(!mac || !mac->type))
		goto drop;
	type = mac->type;
	iso_ctx = switch_port_iso_ctx(port);

	if (switch_port_xmit_prepare(skb, type))
		return NETDEV_TX_OK;

	switch_port_tx_stats(dev, true, skb->len);

	fp_buf_set(&fpb, skb->data, skb->len);
	if (type->port_xmit_fast) {
		type->port_xmit_fast(port, &fpb, iso_ctx);
		skb->data = fp_buf_addr(&fpb);
		skb->len = fp_buf_len(&fpb);
	}

	if (mac->dev && mac->dev->netdev_ops &&
	    mac->dev->netdev_ops->ndo_start_xmit)
		return mac->dev->netdev_ops->ndo_start_xmit(skb, mac->dev);

drop:
	consume_skb(skb);
	return NETDEV_TX_OK;
}

/*
 * switch_port_features_check - vendor 0x100b80.
 *
 * The port has no feature restrictions of its own; the master's
 * ndo_features_check is authoritative.
 */
netdev_features_t switch_port_features_check(struct sk_buff *skb,
					     struct net_device *dev,
					     netdev_features_t features)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	struct net_device *mdev;

	if (!mac || !(mdev = mac->dev))
		return features;
	if (mdev->netdev_ops && mdev->netdev_ops->ndo_features_check)
		return mdev->netdev_ops->ndo_features_check(skb, mdev,
							    features);
	return features;
}

/* switch_port_select_queue - vendor 0x1038c4.  The tx queue is the CPU. */
u16 switch_port_select_queue(struct net_device *dev, struct sk_buff *skb,
			     struct net_device *sb_dev)
{
	(void)dev;
	(void)skb;
	(void)sb_dev;
	return (u16)smp_processor_id();
}

/* ------------------------------------------------- port ndo: open / stop */

/*
 * switch_port_open - vendor 0x1032e8.
 *
 * Open the master on the first port, clear the per-queue in-flight counts,
 * enable the port in the backend, enable its PHY, apply the configured
 * bandwidth and restart queue 0.  trans_start is pushed 1000 jiffies into
 * the future so the watchdog does not fire while the link settles.
 */
int switch_port_open(struct net_device *dev)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	struct netdev_queue *txq;
	int err, i;

	if (unlikely(!mac || !mac->dev))
		return -ENODEV;

	if (mac->open_count == 0) {
		err = dev_open(mac->dev, NULL);
		if (err)
			return err;
	}
	mac->open_count++;

	for (i = 0; i < 128; i++)
		port->tx_queues[i].in_transmit = 0;

	if (mac->type && mac->type->set_enabled)
		mac->type->set_enabled(mac, port, 1);
	switch_phy_enable(&port->phy);
	if (mac->type && mac->type->set_bandwidth)
		mac->type->set_bandwidth(port, port->tx_bandwidth,
					 port->rx_bandwidth);

	if (dev->num_tx_queues) {
		txq = netdev_get_tx_queue(dev, 0);
		WRITE_ONCE(txq->trans_start, jiffies);
		for (i = 0; i < dev->num_tx_queues; i++) {
			txq = netdev_get_tx_queue(dev, i);
			WRITE_ONCE(txq->trans_start, jiffies + 1000);
		}
		netif_tx_start_queue(netdev_get_tx_queue(dev, 0));
	}
	return 0;
}

/*
 * switch_port_stop - vendor 0x1052e0.
 *
 * Stop all queues, disable the backend port, clear STP/VLAN state, power
 * the PHY down when it was up, and close the master with the last port.
 * ADAPTED: the vendor BUGs if the master is on the unregister list and
 * decrements open_count without a floor; this version warns and floors at
 * zero so an unbalanced notifier cannot underflow the open count.
 */
int switch_port_stop(struct net_device *dev)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;

	netif_tx_stop_all_queues(dev);
	if (!mac)
		return 0;

	if (mac->type && mac->type->set_enabled)
		mac->type->set_enabled(mac, port, 0);

	port->stp_state = 0;
	port->flags2 &= ~1u;
	if (mac->type && mac->type->vlan_bitmap_size && port->vlan_bitmap)
		memset(port->vlan_bitmap, 0, mac->type->vlan_bitmap_size);

	if (port->phy.state & 4)
		switch_phy_disable(&port->phy);

	if (mac->open_count && --mac->open_count == 0 && mac->dev) {
		WARN_ON_ONCE(!list_empty(&mac->dev->unreg_list));
		dev_close(mac->dev);
	}
	return 0;
}

/* --------------------------------------------------- port ndo: mtu / mac */

/* switch_port_change_mtu - vendor 0x103240. */
int switch_port_change_mtu(struct net_device *dev, int new_mtu)
{
	if (new_mtu < 68 || dev->l2mtu < (u32)new_mtu)
		return -EINVAL;
	dev->mtu = new_mtu;
	return 0;
}

/*
 * switch_port_change_l2mtu - vendor 0x1007d0.
 *
 * A port L2MTU may not exceed the switch-wide l2mtu_limit minus the tag
 * overhead, nor type->max_l2mtu.  The master's L2MTU is then raised to the
 * largest port L2MTU plus the tag overhead, and the backend is told the new
 * value when the master is up.
 */
int switch_port_change_l2mtu(struct net_device *dev, int new_l2mtu)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	struct switch_type *type;
	struct net_device *mdev;
	unsigned long master_flags;
	u32 max_l2mtu = 0, i;
	int master_mtu;

	if (new_l2mtu < 68)
		return -EINVAL;
	if (unlikely(!mac || !(mdev = mac->dev) || !(type = mac->type)))
		return -EINVAL;
	if (!mdev->netdev_ops || !mdev->netdev_ops->ndo_change_l2mtu)
		return -EINVAL;
	if ((u32)((s32)mac->l2mtu_limit - type->overhead) < (u32)new_l2mtu)
		return -EINVAL;
	if (type->max_l2mtu < (u32)new_l2mtu)
		return -EINVAL;

	master_flags = mdev->flags;
	if ((u32)new_l2mtu < dev->l2mtu)
		dev->l2mtu = new_l2mtu;

	for (i = 0; i < mac->port_count && i < 128; i++) {
		struct switch_port *p = mac->ports[i];
		u32 v;

		if (!p || !p->dev)
			continue;
		v = p->dev == dev ? (u32)new_l2mtu : p->dev->l2mtu;
		if (max_l2mtu < v)
			max_l2mtu = v;
	}
	master_mtu = (int)max_l2mtu + type->overhead;
	if ((int)mdev->l2mtu != master_mtu) {
		mdev->netdev_ops->ndo_change_l2mtu(mdev, master_mtu);
		if ((master_flags & IFF_UP) && type->set_l2mtu)
			type->set_l2mtu(mac, master_mtu);
	}
	dev->l2mtu = new_l2mtu;
	return 0;
}

/* switch_port_set_mac_address - vendor 0x100d50. */
int switch_port_set_mac_address(struct net_device *dev, void *addr)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac;
	const u8 *sa;

	if (!addr)
		return -EINVAL;
	sa = ((const struct sockaddr *)addr)->sa_data;
	if (is_multicast_ether_addr(sa) || is_zero_ether_addr(sa))
		return -EADDRNOTAVAIL;

	mac = port->mac;
	if (mac && mac->type && mac->type->set_mac_address)
		mac->type->set_mac_address(port, sa);
	eth_hw_addr_set(dev, sa);
	return 0;
}

/* ------------------------------------------------ port ndo: stats/timeout */

/*
 * switch_port_get_stats64 - vendor 0x1018c0.
 *
 * When the mac owns more than one port the vendor folds the chip's
 * per-port counters into rtnl_link_stats64, but only when the relevant
 * validity bits in the 128-bit stat header say the counters are usable.
 * fast_path_get_stats64() is always called last (it adds the software
 * fast-path counters to whatever the hardware supplied).
 */
void switch_port_get_stats64(struct net_device *dev,
			     struct rtnl_link_stats64 *stats)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	u64 *st = (u64 *)port->queue_bitmap;
	u64 f0;
	bool have_rx = false, have_rx_bytes = false;

	if (!stats)
		return;
	memset(stats, 0, 4 * sizeof(u64));
	if (!mac) {
		fast_path_get_stats64(dev, stats);
		return;
	}

	if (mac->port_count != 1) {
		if (mac->switch_macs.prev && mac->type &&
		    mac->type->update_stats)
			mac->type->update_stats(mac);

		f0 = st[0];
		if (!(f0 & BIT_ULL(44))) {
			if ((~f0 & 0x7fa0ULL) == 0) {
				stats->rx_packets = st[7] + st[9] + st[10] +
					st[11] + st[12] + st[13] + st[14] +
					st[15] + st[16];
				have_rx = true;
			} else if ((s32)(u32)st[1] < 0 && (f0 & 5) == 5) {
				stats->rx_packets = st[97] + st[4] + st[2];
				have_rx = true;
			}
			f0 = st[0];
		} else {
			stats->rx_packets = st[46];
			have_rx = true;
			f0 = st[0];
		}

		have_rx_bytes = !!(f0 & BIT_ULL(16));
		if (have_rx_bytes) {
			stats->rx_bytes = st[18];
			f0 = st[0];
		}

		if (!(f0 & BIT_ULL(52))) {
			if ((f0 & 0x1fe00000ULL) == 0x1fe00000ULL) {
				stats->tx_packets = st[23] + st[24] + st[25] +
					st[26] + st[27] + st[28] + st[29] +
					st[30];
			} else if (!((st[1] >> 32) & 1) ||
				   (f0 & 0xa0000ULL) != 0xa0000ULL) {
				if (f0 & BIT_ULL(29)) {
					stats->tx_dropped = st[31];
					if (have_rx && have_rx_bytes)
						return;
				}
				goto fp_stats;
			} else {
				stats->tx_packets = st[98] + st[21] + st[19];
			}
		} else {
			stats->tx_packets = st[54];
		}

		f0 = st[0];
		if (f0 & BIT_ULL(29)) {
			stats->tx_dropped = st[31];
			if (have_rx && have_rx_bytes)
				return;
		}
	}

fp_stats:
	fast_path_get_stats64(dev, stats);
}

/*
 * switch_port_tx_timeout - vendor 0x101748.
 *
 * Dump the queue state for the hung port and defer to the master's timeout
 * handler, which owns the hardware reset.
 */
void switch_port_tx_timeout(struct net_device *dev, unsigned int txqueue)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	unsigned long trans_start = dev_trans_start(dev);
	u32 i;

	netdev_warn(dev, "tx timeout dev->trans_start=%lu jiffies=%lu\n",
		    trans_start, jiffies);

	for (i = 0; i < dev->num_tx_queues; i++) {
		struct netdev_queue *txq = netdev_get_tx_queue(dev, i);

		netdev_warn(dev,
			    "queue%u->trans_start=%lu stopped:%u in_transmit:%d\n",
			    i, READ_ONCE(txq->trans_start),
			    netif_xmit_stopped(txq),
			    port->tx_queues[i].in_transmit);
	}

	if (mac && mac->dev && mac->dev->netdev_ops &&
	    mac->dev->netdev_ops->ndo_tx_timeout)
		mac->dev->netdev_ops->ndo_tx_timeout(mac->dev, txqueue);
}

/* ------------------------------------------------------- port ethtool ops */

/*
 * switch_port_mdio_read - vendor 0x100ee0.
 *
 * Port mii_if_info read callback.  It forwards to the master mac MDIO bus
 * and logs a stuck 0xffff read while the port is administratively up.
 */
int switch_port_mdio_read(struct net_device *dev, int phy_id, int loc)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	int val;

	/* ADAPTED: the vendor executes BUG() when the chip backend has not
	 * installed the MDIO callback; return the MDIO idle value instead.
	 */
	if (!mac || !mac->mii.mdio_read)
		return 0xffff;

	val = mac->mii.mdio_read(mac->mii.dev, phy_id, loc);
	if (val == 0xffff && (dev->flags & IFF_UP) && net_ratelimit())
		printk("%s: mdio read %02d:%02d = 0xffff\n",
		       dev->name, phy_id, loc);
	return val;
}

/* switch_port_mdio_write - vendor 0x100d30.  mii_if_info write callback. */
void switch_port_mdio_write(struct net_device *dev, int phy_id, int loc,
			    int val)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;

	/* ADAPTED: vendor BUG()s on a missing callback. */
	if (!mac || !mac->mii.mdio_write)
		return;

	mac->mii.mdio_write(mac->mii.dev, phy_id, loc, val);
}

/*
 * switch_port_link_changed - vendor 0x1007ac.
 *
 * switch_phy link change callback: recover the port from the mii device and
 * hand the event to the chip backend.
 */
void switch_port_link_changed(struct switch_phy *phy)
{
	struct net_device *dev;
	struct switch_port *port;
	struct switch_mac *mac;

	if (!phy || !phy->mii.dev)
		return;

	dev = phy->mii.dev;
	port = netdev_priv(dev);
	mac = port->mac;
	if (!mac || !mac->type || !mac->type->link_changed)
		return;

	mac->type->link_changed(port);
}

/*
 * The PHY wrappers below (vendor 0x1015c8..0x1018a0) all pass &port->phy to
 * the shared PHY helper module.  The helpers are weak here so the switch
 * framework still loads without that module; each call is guarded.
 */
int switch_port_get_fecparam(struct net_device *dev,
			     struct ethtool_fecparam *f)
{
	struct switch_port *port = netdev_priv(dev);

	if (!phy_get_fecparam)
		return -EOPNOTSUPP;
	return phy_get_fecparam(&port->phy, f);
}

int switch_port_set_fecparam(struct net_device *dev,
			     struct ethtool_fecparam *f)
{
	struct switch_port *port = netdev_priv(dev);

	if (!phy_set_fecparam)
		return -EOPNOTSUPP;
	return phy_set_fecparam(&port->phy, f);
}

int switch_port_get_settings(struct net_device *dev,
			     struct ethtool_link_ksettings *cmd)
{
	struct switch_port *port = netdev_priv(dev);

	if (!phy_get_settings)
		return -EOPNOTSUPP;
	return phy_get_settings(&port->phy, cmd);
}

int switch_port_set_settings(struct net_device *dev,
			     const struct ethtool_link_ksettings *cmd)
{
	struct switch_port *port = netdev_priv(dev);

	if (!phy_set_settings)
		return -EOPNOTSUPP;
	return phy_set_settings(&port->phy, cmd);
}

int switch_port_get_pauseparam(struct net_device *dev,
			       struct ethtool_pauseparam *p)
{
	struct switch_port *port = netdev_priv(dev);

	if (!phy_get_pauseparam)
		return -EOPNOTSUPP;
	return phy_get_pauseparam(&port->phy, p);
}

int switch_port_set_pauseparam(struct net_device *dev,
			       struct ethtool_pauseparam *p)
{
	struct switch_port *port = netdev_priv(dev);

	if (!phy_set_pauseparam)
		return -EOPNOTSUPP;
	return phy_set_pauseparam(&port->phy, p);
}

int switch_port_get_eeprom(struct net_device *dev, struct ethtool_eeprom *ee,
			   u8 *data)
{
	struct switch_port *port = netdev_priv(dev);

	if (!phy_read_eeprom_from_ethtool)
		return -EOPNOTSUPP;
	return phy_read_eeprom_from_ethtool(&port->phy, data, ee);
}

int switch_port_set_eeprom(struct net_device *dev, struct ethtool_eeprom *ee,
			   u8 *data)
{
	struct switch_port *port = netdev_priv(dev);

	if (!phy_write_eeprom_from_ethtool)
		return -EOPNOTSUPP;
	return phy_write_eeprom_from_ethtool(&port->phy, data, ee);
}

/* switch_port_get_eeprom_len - vendor 0x102470. */
int switch_port_get_eeprom_len(struct net_device *dev)
{
	(void)dev;
	return 0x300;
}

/*
 * switch_port_get_drvinfo - vendor 0x101420.
 *
 * The vendor abuses ethtool_drvinfo.reserved2 as a private descriptor:
 * u64 magic 0xafaf4554, u32 backend flags, u32 effective l2mtu.  The chip
 * info hook (type->info) fills the flags word and cfg bit 3 adds 0x200.
 */
void switch_port_get_drvinfo(struct net_device *dev,
			     struct ethtool_drvinfo *info)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	struct switch_type *type;
	u64 magic = 0xafaf4554ULL;
	u32 l2mtu, flags;

	if (!mac || !mac->type)
		return;
	type = mac->type;

	strscpy(info->driver, "switch", sizeof(info->driver));
	strscpy(info->version, "1.0", sizeof(info->version));
	/* ADAPTED: vendor sprintf()s into bus_info without a bound; values
	 * are two small integers, use scnprintf() instead.
	 */
	scnprintf(info->bus_info, sizeof(info->bus_info), "%d %d",
		  mac->switch_index, port->id);

	l2mtu = mac->l2mtu_limit - (u32)type->overhead;
	if (type->max_l2mtu < l2mtu)
		l2mtu = type->max_l2mtu;

	memcpy(info->reserved2, &magic, sizeof(magic));
	memcpy(info->reserved2 + 8, &l2mtu, sizeof(l2mtu));
	if (type->info)
		type->info(port, info->reserved2);
	if (port->cfg & BIT(3)) {
		memcpy(&flags, info->reserved2 + 4, sizeof(flags));
		flags |= 0x200;
		memcpy(info->reserved2 + 4, &flags, sizeof(flags));
	}
}

/* switch_port_get_sset_count - vendor 0x1009b0. */
int switch_port_get_sset_count(struct net_device *dev, int sset)
{
	(void)dev;
	return sset == 0 ? 1 : 0x7e;
}

/* switch_port_get_strings - vendor 0x1016a0. */
void switch_port_get_strings(struct net_device *dev, u32 stringset, u8 *data)
{
	struct switch_port *port = netdev_priv(dev);

	if (stringset != 1)
		return;

	switch_stat_block_names(data, port->queue_bitmap);
}

/*
 * switch_port_get_ethtool_stats - vendor 0x101640.
 *
 * Refresh the per-port fast-path counters into the port's 0x3f0-byte stat
 * block, let the backend update the hardware counters, then copy the block
 * out.  fast_path_get_eth_stats() writes its four counters at block+0x1f8,
 * matching the vendor helper, so the raw block address is passed.
 */
void switch_port_get_ethtool_stats(struct net_device *dev,
				   struct ethtool_stats *stats, u64 *data)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;

	(void)stats;
	if (!data)
		return;

	fast_path_get_eth_stats(dev, (void *)port->queue_bitmap);

	if (mac && mac->switch_macs.prev && mac->type &&
	    mac->type->update_stats)
		mac->type->update_stats(mac);

	memcpy(data, port->queue_bitmap, 0x3f0);
}

/* ------------------------------------------------------- port self test */

/*
 * switch_port_self_test - vendor 0x1063c0.
 *
 * RouterOS debug entry point.  It always dumps port/queue state, then uses
 * the test flags as a command selector for register/MMD read-modify-write.
 * The vendor takes a fourth word from byte 0x10 of struct ethtool_test; in
 * the 6.18 UAPI that byte range is the flexible data array, so no usable
 * mask is available.  Mask 0 keeps every register command read-only.
 */
void switch_port_self_test(struct net_device *dev, struct ethtool_test *test,
			   u64 *data)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	struct mii_if_info *mii = &port->phy.mii;
	struct net_device *pdev = port->dev ? port->dev : dev;
	u32 flags, arg, value, mask;
	u32 n, i;

	(void)data;
	if (!dev || !test)
		return;

	flags = test->flags;
	arg = test->reserved;
	value = test->len;
	/* ADAPTED: 5.6 read the mask from test+0x10; 6.18 test.data[] is not
	 * copied into the kernel's ethtool_test, so use a read-only mask.
	 */
	mask = 0;

	printk("port self test %s %u\n", dev->name, flags);
	printk("present: %d\n", netif_device_present(dev));
	printk("running: %d\n", netif_running(dev));
	printk("carrier: %d\n", netif_carrier_ok(dev));
	if (dev->num_tx_queues)
		printk("queue_stopped: %d\n",
		       netif_xmit_stopped(netdev_get_tx_queue(dev, 0)));
	printk("tx_queues: %d\n", dev->num_tx_queues);

	n = dev->num_tx_queues;
	if (n > ARRAY_SIZE(port->tx_queues))
		n = ARRAY_SIZE(port->tx_queues);
	for (i = 0; i < n; i++) {
		struct netdev_queue *txq = netdev_get_tx_queue(dev, i);

		printk("q#%u in_transmit: %d\n", port->tx_queues[i].index,
		       port->tx_queues[i].in_transmit);
		printk("q#%u stopped: %d\n", port->tx_queues[i].index,
		       netif_xmit_stopped(txq));
	}

	if (!(flags & BIT(7))) {
		if (!(flags & BIT(13))) {
			if (!(flags & BIT(14))) {
				if (!(flags & BIT(12))) {
					if (flags & BIT(6)) {
						unsigned long ts =
							dev_trans_start(dev);

						printk("%s: tx timeout dev->trans_start=%lu jiffies=%lu\n",
						       dev->name, ts, jiffies);
						for (i = 0; i < n; i++) {
							struct netdev_queue *txq =
								netdev_get_tx_queue(dev, i);

							printk("%s: queue%u->trans_start=%lu stopped:%u in_transmit:%d\n",
							       dev->name, i,
							       READ_ONCE(txq->trans_start),
							       netif_xmit_stopped(txq),
							       port->tx_queues[i].in_transmit);
						}
						if (mac && mac->dev &&
						    mac->dev->netdev_ops &&
						    mac->dev->netdev_ops->ndo_tx_timeout)
							mac->dev->netdev_ops->ndo_tx_timeout(mac->dev, 0);
						return;
					}
					if ((port->phy.state & BIT(2)) &&
					    phy_dump) {
						phy_dump(&port->phy);
						return;
					}
				} else {
					port->phy.state =
						(port->phy.state & 0xfff0) |
						(port->phy.state & 7) |
						(u16)((((port->phy.status >> 35) & 1) ^ 1) << 3);
				}
			} else {
				if (mii->mdio_read && phy_mmd_rd &&
				    phy_mmd_wr) {
					u32 devad = arg >> 16;
					u32 reg = arg & 0xffff;
					u32 old = phy_mmd_rd(&port->phy,
							     (u16)devad,
							     (u16)reg);
					u32 new;

					if (!mask) {
						printk("%s: rd mmd %d.%08x: %08x\n",
						       pdev->name, devad, reg,
						       old);
						return;
					}
					new = value | (old & ~mask);
					phy_mmd_wr(&port->phy, (u16)devad,
						   (u16)reg, new);
					printk("%s: wr mmd %d.%08x: %08x -> %08x\n",
					       pdev->name, devad, reg, old,
					       new);
					return;
				}
			}
		} else {
			if (mii->mdio_read && mii->mdio_write) {
				u32 sel = arg >> 8;
				u32 reg = arg & 0x1f;
				u32 old, new;

				mii->mdio_write(pdev, mii->phy_id, 0x16, sel);
				old = mii->mdio_read(pdev, mii->phy_id, reg);
				if (!mask) {
					printk("rd reg %d.%08x: %08x\n",
					       sel, reg, old);
				} else {
					new = value | (old & ~mask);
					mii->mdio_write(pdev, mii->phy_id,
							reg, new);
					printk("wr reg %d.%08x: %08x -> %08x\n",
					       sel, reg, old, new);
				}
				mii->mdio_write(pdev, mii->phy_id, 0x16, 0);
				return;
			}
		}
	} else {
		if (mii->mdio_read && mii->mdio_write) {
			u32 old = mii->mdio_read(pdev, mii->phy_id, arg);
			u32 new;

			if (!mask) {
				printk("rd reg %08x: %08x\n", arg, old);
				return;
			}
			new = value | (old & ~mask);
			mii->mdio_write(pdev, mii->phy_id, arg, new);
			printk("wr reg %08x: %08x -> %08x\n", arg, old, new);
			return;
		}
	}
}

/* ---------------------------------------------------------- port ioctls */

/*
 * switch_port_ioctl_private - vendor private commands 0x89f0..0x89fe.
 *
 * The 8-byte argument at ifr->ifr_data is {u32 sub, u32 arg}; most commands
 * write the result back into its first word.  Command 0x89fe is the
 * RouterOS sub-command multiplexer, 0x89f0..0x89fd are direct accessors.
 */
static int switch_port_ioctl_private(struct net_device *dev,
				     struct ifreq *ifr, int cmd)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	struct switch_type *type;
	u64 desc, payload;
	u32 sub, arg;

	if (!mac || !mac->type)
		return -1;
	type = mac->type;

	if (!ifr->ifr_data)
		return -EINVAL;
	if (copy_from_user(&desc, ifr->ifr_data, sizeof(desc)))
		return -EINVAL;
	sub = (u32)desc;
	arg = (u32)(desc >> 32);

	switch (cmd) {
	case 0x89fe:
		switch (sub) {
		case 0:
			if (!type->ioctl)
				return -EINVAL;
			if (copy_from_user(&payload,
					   (u8 __user *)ifr->ifr_data + 8,
					   sizeof(payload)))
				return -EINVAL;
			return type->ioctl(port, arg >> 24, arg & 0xffff,
					   (u32)payload, (u32)(payload >> 32));
		case 1:
			if (arg & BIT(7))
				port->flags2 |= 1;
			switch_port_sync_stp(port, (arg >> 2) & 0x1f,
					     arg & 3, !((arg >> 7) & 1));
			break;
		case 3:
			switch_port_flush(port, arg);
			break;
		case 4:
		case 5: {
			u32 start = arg & 0xfff;
			u32 end = (arg >> 12) & 0xfff;
			u32 vid;

			if (start > end)
				break;
			if (sub == 4) {
				if (!type->port_add_vlan)
					break;
				for (vid = start; vid <= end; vid++) {
					type->port_add_vlan(mac, port, vid,
							    arg >> 24);
					type = mac->type;
					if (!type)
						break;
				}
			} else {
				if (!type->port_del_vlan)
					break;
				for (vid = start; vid <= end; vid++) {
					type->port_del_vlan(mac, port, vid);
					type = mac->type;
					if (!type)
						break;
				}
			}
			break;
		}
		case 6:
			if (!type->port_set_vlan_opts)
				break;
			port->opts = (port->opts & 0xfe00) |
				     (port->opts & 0x1f) |
				     (u16)((arg & 3) << 5) |
				     (u16)(((arg >> 2) & 1) << 7) |
				     (u16)(((arg >> 3) & 1) << 8);
			type->port_set_vlan_opts(port, arg & 3);
			break;
		case 8:
			if (!type->set_opts)
				break;
			port->opts = (port->opts & 0xffe0) |
				     (u16)(arg & 1) |
				     (u16)(((arg >> 5) & 1) << 1) |
				     (u16)(((arg >> 1) & 1) << 2) |
				     (u16)(((arg >> 2) & 1) << 3) |
				     (u16)(((arg >> 3) & 1) << 4);
			type->set_opts(port);
			break;
		case 10: {
			u8 bitmap[16];

			if (copy_from_user(bitmap,
					   (void __user *)(unsigned long)arg,
					   sizeof(bitmap)))
				return -EINVAL;
			memcpy(port->iso_bitmap, bitmap, sizeof(bitmap));
			switch_port_set_isolation(port, port->iso_prev);
			break;
		}
		default:
			return -EINVAL;
		}
		break;
	case 0x89fa:
		sub = port->id;
		break;
	case 0x89f5:
		if (type->set_mirror_port)
			type->set_mirror_port(port, sub & 1, (sub >> 1) & 1,
					      arg);
		break;
	case 0x89f4:
		return switch_port_set_isolation(port, sub);
	case 0x89f3:
		if (type->set_bandwidth)
			type->set_bandwidth(port, port->tx_bandwidth, sub);
		port->rx_bandwidth = sub;
		break;
	case 0x89f2:
		if (type->set_bandwidth)
			type->set_bandwidth(port, sub, port->rx_bandwidth);
		port->tx_bandwidth = sub;
		break;
	case 0x89f0:
		sub = mac->variant;
		if (arg && mac->dev &&
		    copy_to_user((void __user *)(unsigned long)arg,
				 mac->dev, 16))
			return -EINVAL;
		break;
	case 0x89f1:
		sub = mac->switch_index;
		break;
	default:
		/* 0x89f6..0x89f9 and 0x89fb..0x89fd echo the descriptor. */
		break;
	}

	desc = sub;
	if (copy_to_user(ifr->ifr_data, &desc, sizeof(desc)))
		return -EINVAL;
	return 0;
}

/*
 * switch_port_mii_ioctl - MII command core for the vendor 0x106800 fallback.
 *
 * ADAPTED: the vendor ends switch_port_ioctl() with
 * generic_mii_ioctl(mii, mii_data, cmd, NULL).  The 6.18.60 kernel used for
 * this port is built without drivers/net/mii.o, so generic_mii_ioctl() is
 * not exported to modules.  Reproduce just the three MII commands the kernel
 * routes through ndo_eth_ioctl, keeping generic_mii_ioctl()'s phy_id/reg_num
 * masking.  Missing MDIO callbacks return -EOPNOTSUPP instead of
 * dereferencing NULL.
 */
static int switch_port_mii_ioctl(struct mii_if_info *mii,
				 struct mii_ioctl_data *mii_data, int cmd)
{
	mii_data->phy_id &= mii->phy_id_mask;
	mii_data->reg_num &= mii->reg_num_mask;

	switch (cmd) {
	case SIOCGMIIPHY:
		mii_data->phy_id = mii->phy_id;
		fallthrough;
	case SIOCGMIIREG:
		if (!mii->mdio_read)
			return -EOPNOTSUPP;
		mii_data->val_out = mii->mdio_read(mii->dev, mii_data->phy_id,
						   mii_data->reg_num);
		return 0;
	case SIOCSMIIREG:
		if (!mii->mdio_write)
			return -EOPNOTSUPP;
		mii->mdio_write(mii->dev, mii_data->phy_id,
				mii_data->reg_num, mii_data->val_in);
		return 0;
	default:
		return -EOPNOTSUPP;
	}
}

/*
 * switch_port_ioctl - vendor 0x106800 (internal; vendor does not export it).
 *
 * The vendor's 5.6 ndo_do_ioctl handler.  6.18 still has that slot, so it is
 * installed there directly; the function is also reached through
 * switch_port_siocdevprivate() for 0x89f0..0x89fe and through
 * switch_port_eth_ioctl() for SIOCGMIIPHY/SIOCGMIIREG/SIOCSMIIREG.
 */
int switch_port_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd)
{
	struct switch_port *port = netdev_priv(dev);
	struct mii_if_info *mii = &port->phy.mii;
	struct mii_ioctl_data *mii_data = if_mii(ifr);
	struct net_device *pdev = port->dev ? port->dev : dev;
	u16 phy;
	u32 reg;

	if ((u32)(cmd - 0x89f0) <= 0xe)
		return switch_port_ioctl_private(dev, ifr, cmd);

	if (cmd == 0x8948 || cmd == 0x8949) {
		if (mii->phy_id == -1)
			return -EINVAL;

		phy = mii_data->phy_id;
		reg = mii_data->reg_num;
		if (phy > 0xff) {
			reg |= (u32)(phy & 0xff00) << 8;
			phy &= 0xff;
		}

		if (cmd == 0x8948) {
			if (!mii->mdio_read)
				return 0;
			mii_data->val_out = mii->mdio_read(pdev, phy, reg);
			return 0;
		}
		if (!mii->mdio_write)
			return 0;
		mii->mdio_write(pdev, phy, reg, mii_data->val_in);
		return 0;
	}

	if (cmd == 0x89b0) {
		void *misc = port->phy.misc_ops;

		if (misc) {
			int (*fn)(struct switch_phy *) =
				*(int (**)(struct switch_phy *))misc;

			if (fn)
				return fn(&port->phy);
		}
	}

	if (mii->phy_id == -1)
		return -EINVAL;
	return switch_port_mii_ioctl(mii, mii_data, cmd);
}

/* 6.18 ndo_siocdevprivate wrapper for the SIOCDEVPRIVATE 0x89f0 range. */
int switch_port_siocdevprivate(struct net_device *dev, struct ifreq *ifr,
			       void __user *data, int cmd)
{
	(void)data;	/* identical to ifr->ifr_data */
	return switch_port_ioctl(dev, ifr, cmd);
}

/* 6.18 ndo_eth_ioctl wrapper for the legacy MII commands. */
int switch_port_eth_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd)
{
	return switch_port_ioctl(dev, ifr, cmd);
}

/* ------------------------------------------------------- master ioctl core */

/*
 * switch_ioctl - vendor 0x107240 (exported).
 *
 * Master-netdev counterpart of switch_port_ioctl().  The private descriptor
 * is a {u32 cmd, u32 arg} pair at ifr->ifr_data.  When cmd is 0x89fe the
 * first word selects one of the switch-wide subcommands (FDB lookup, aging,
 * VLAN add/del/flush, bridge id, chip ioctl); otherwise cmd itself selects a
 * direct accessor (register batch read/write, dump, mirror, variant/index).
 * The descriptor is copied back to userspace on the normal paths.
 *
 * ADAPTED: 6.18 routes these commands through ndo_siocdevprivate with the
 * same ifr->ifr_data user pointer.  The vendor's generic_mii_ioctl() call is
 * replaced with switch_port_mii_ioctl() because the 6.18.60 build used here
 * does not export generic_mii_ioctl().  Vendor brk #0x800 on oversized
 * register batches becomes -EINVAL.
 */
int switch_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd)
{
	struct switch_mac *mac = netdev_priv(dev);
	struct switch_type *type = mac->type;
	struct mii_ioctl_data *mii_data = if_mii(ifr);
	void __user *udata = (void __user *)ifr->ifr_data;
	u32 desc[2];
	u32 phy, reg;
	int ret = 0;

	if ((u32)(cmd - 0x8948) <= 1) {
		if (mac->mii.phy_id == -1)
			return -EINVAL;

		phy = mii_data->phy_id;
		reg = mii_data->reg_num;
		if (phy > 0xff) {
			reg |= (phy & 0xff00) << 8;
			phy &= 0xff;
		}

		if (cmd == 0x8948) {
			if (mac->mii.mdio_read)
				mii_data->val_out =
					mac->mii.mdio_read(mac->dev, phy, reg);
			return 0;
		}
		if (mac->mii.mdio_write)
			mac->mii.mdio_write(mac->dev, phy, reg,
					    mii_data->val_in);
		return 0;
	}

	if ((u32)(cmd - 0x89f0) > 0xe)
		return switch_port_mii_ioctl(&mac->mii, mii_data, cmd);

	if (!type)
		return -1;	/* vendor returns 0xffffffff */

	if (copy_from_user(desc, udata, sizeof(desc)))
		return -EINVAL;

	if (cmd == 0x89fe) {
		u32 arg = desc[1];

		switch (desc[0]) {
		case 0: {	/* per-port chip ioctl */
			struct switch_port *port =
				mac->ports_by_id[(arg >> 16) & 0xff];
			u32 payload[2];

			if (!port || !type->ioctl)
				return -EINVAL;
			if (copy_from_user(payload, udata + 8,
					   sizeof(payload)))
				return -EINVAL;
			return type->ioctl(port, arg >> 24, arg & 0xffff,
					   payload[0], payload[1]);
		}
		case 2: {	/* bridge id */
			u32 bridge;

			if (copy_from_user(&bridge,
					   (void __user *)(unsigned long)arg,
					   sizeof(bridge)))
				return -EINVAL;
			mac->bridge_id = bridge;
			if (type->set_bridge)
				type->set_bridge(mac, &mac->bridge_id);
			break;
		}
		case 4:		/* VLAN add range */
		case 5: {	/* VLAN del range */
			u32 start = arg & 0xfff;
			u32 end = (arg >> 12) & 0xfff;
			u32 vid;

			if (!type->port_add_vlan)
				break;
			if (start > end)
				break;
			for (vid = start; vid <= end; vid++) {
				if (desc[0] == 4)
					type->port_add_vlan(mac, NULL,
							    (u16)vid,
							    arg >> 24);
				else if (type->port_del_vlan)
					type->port_del_vlan(mac, NULL,
							    (u16)vid);
			}
			break;
		}
		case 7: {	/* bond VLAN flush range */
			u32 start = arg & 0xfff;
			u32 end = (arg >> 12) & 0xfff;
			u32 bond = arg >> 24;
			u32 vid;

			if (!type->flush_vlan || start > end)
				break;
			for (vid = start; vid <= end; vid++)
				type->flush_vlan(mac, bond, (u16)vid);
			break;
		}
		case 9:		/* aging time */
			if (type->set_aging)
				type->set_aging(mac, arg);
			break;
		case 10:
			return -EINVAL;
		case 11: {	/* FDB lookup */
			u8 key[9];
			u32 out[6];

			if (!type->fdb_get)
				break;
			if (copy_from_user(key, udata + 8, sizeof(key)))
				return -EINVAL;
			mutex_lock(&mac->fdb_mutex);
			ret = type->fdb_get(mac, key, out);
			mutex_unlock(&mac->fdb_mutex);
			if (ret)
				break;
			if (copy_to_user(udata + 0x20, out, sizeof(out)))
				return -EINVAL;
			break;
		}
		default:
			break;
		}
	} else {
		switch (cmd) {
		case 0x89fb:	/* chip state dump */
			if (!type->dump)
				return -EOPNOTSUPP;
			return type->dump(mac, udata);
		case 0x89fc:
			if (!type->dump2)
				return -EOPNOTSUPP;
			return type->dump2(mac, udata);
		case 0x89fd:
			break;
		case 0x89fa:
			desc[0] = mac->stat_group_count;
			desc[1] = mac->reserved_c0 |
				  (mac->unknown_c4 << 16);
			break;
		case 0x89f9: {	/* register write batch */
			u32 pairs[24][2];
			u32 count = desc[0];
			u32 i;

			if (!type->write || !count)
				break;
			if (count > 24) {
				printk("switch: no more than 24 reg writes in one batch\n");
				return -EINVAL;
			}
			if (copy_from_user(pairs, udata + 8,
					   count * sizeof(pairs[0])))
				return -EINVAL;
			for (i = 0; i < count; i++)
				type->write(mac, pairs[i][0], pairs[i][1]);
			break;
		}
		case 0x89f8: {	/* register read batch */
			u32 vals[24];
			u32 start = desc[0];
			u32 count = desc[1];
			u32 addr[2];
			u32 i;

			if (!type->read)
				break;
			if (!count) {
				desc[0] = type->read(mac, start);
				break;
			}
			if (count > 24) {
				printk("switch: no more than 10 reg read in one batch\n");
				return -EINVAL;
			}
			if (copy_from_user(addr, udata + 8, sizeof(addr)))
				return -EINVAL;
			for (i = 0; i < count; i++) {
				u32 idx = addr[0] ? count - 1 - i : i;

				vals[idx] = type->read(mac, start + i * 4);
			}
			if (copy_to_user((void __user *)(unsigned long)addr[1],
					 vals, count * sizeof(vals[0])))
				return -EINVAL;
			break;
		}
		case 0x89f5: {	/* mirror configuration */
			u32 args[2];

			if (!type->set_mirror)
				break;
			if (copy_from_user(args, udata + 8, sizeof(args)))
				return -EINVAL;
			type->set_mirror(mac, args[0], args[1]);
			break;
		}
		case 0x89f0:
			desc[0] = mac->variant;
			break;
		case 0x89f1:
			desc[0] = mac->switch_index;
			break;
		default:
			break;
		}
	}

	if (copy_to_user(udata, desc, sizeof(desc)))
		return -EINVAL;
	return 0;
}
EXPORT_SYMBOL(switch_ioctl);

/* -------------------------------------------------------------- port flush */

/*
 * switch_port_flush - vendor 0x107c50.
 *
 * Flush an inclusive VLAN range encoded as bits 0..11 (first) and 12..23
 * (last) of @vid_range.  Bonds use the backend bond flush, plain ports the
 * port flush.  The vendor reschedules every ten VLANs because a range can
 * cover all 4096 VIDs.
 */
void switch_port_flush(struct switch_port *port, unsigned long vid_range)
{
	u32 start = vid_range & 0xfff;
	u32 end = (vid_range >> 12) & 0xfff;
	struct switch_mac *mac;
	struct switch_type *type;
	u32 count = 0;

	if (!port)
		return;
	if (start > end)
		return;
	mac = port->mac;
	if (!mac || !mac->type)
		return;
	type = mac->type;

	do {
		if (!port->bond) {
			if (type->port_flush)
				type->port_flush(port, start + count);
		} else {
			if (type->bond_flush)
				type->bond_flush(mac, port->bond,
						 start + count);
		}
		count++;
		if (!(count % 10))
			schedule();
	} while (count <= end - start);
}

/* ---------------------------------------------------- port construction */

/*
 * switch_port_get_pauseparam_void - ethtool_ops adapter for the pause
 * parameters callback.
 *
 * ADAPTED: the vendor callback returns int (the PHY helper's status), but
 * the 6.18 ethtool_ops.get_pauseparam slot is void.  The value was purely
 * diagnostic, so it is dropped here.
 */
static void switch_port_get_pauseparam_void(struct net_device *dev,
					    struct ethtool_pauseparam *p)
{
	switch_port_get_pauseparam(dev, p);
}

/*
 * Port ethtool_ops - vendor table at .data+0x20 (Ghidra 0x108d30).
 *
 * The vendor's .rela.data lists exactly these fifteen callbacks; the
 * remaining 5.6 slots are NULL.  get_link is the exported
 * ethtool_op_get_link helper, as in the vendor table.
 */
static const struct ethtool_ops switch_port_ethtool_ops = {
	.get_drvinfo		= switch_port_get_drvinfo,
	.get_link		= ethtool_op_get_link,
	.get_eeprom_len		= switch_port_get_eeprom_len,
	.get_eeprom		= switch_port_get_eeprom,
	.set_eeprom		= switch_port_set_eeprom,
	.get_pauseparam		= switch_port_get_pauseparam_void,
	.set_pauseparam		= switch_port_set_pauseparam,
	.self_test		= switch_port_self_test,
	.get_strings		= switch_port_get_strings,
	.get_ethtool_stats	= switch_port_get_ethtool_stats,
	.get_sset_count		= switch_port_get_sset_count,
	.get_link_ksettings	= switch_port_get_settings,
	.set_link_ksettings	= switch_port_set_settings,
	.get_fecparam		= switch_port_get_fecparam,
	.set_fecparam		= switch_port_set_fecparam,
};

/*
 * Port net_device_ops variants - vendor template at .rodata+0x3f8
 * (Ghidra 0x10afb0) plus the three patches the constructor applies.
 *
 * The vendor keeps one mutable, lazily built copy per
 * (queues > 1, fastpath, features_check) combination.  Static const tables
 * give the same eight combinations without a shared cache.
 *
 * ADAPTED: the vendor's 5.6 table has one ndo_do_ioctl slot; 6.18 splits
 * the ioctl entry points into ndo_do_ioctl, ndo_eth_ioctl and
 * ndo_siocdevprivate, so all three wrappers are installed.  The vendor's
 * optional ndo_xmit_commit slot stays NULL, as its template had it.
 */
#define SWITCH_PORT_NDO_COMMON						\
	.ndo_open		= switch_port_open,			\
	.ndo_stop		= switch_port_stop,			\
	.ndo_set_mac_address	= switch_port_set_mac_address,		\
	.ndo_do_ioctl		= switch_port_ioctl,			\
	.ndo_eth_ioctl		= switch_port_eth_ioctl,		\
	.ndo_siocdevprivate	= switch_port_siocdevprivate,		\
	.ndo_change_mtu		= switch_port_change_mtu,		\
	.ndo_change_l2mtu	= switch_port_change_l2mtu,		\
	.ndo_tx_timeout		= switch_port_tx_timeout,		\
	.ndo_get_stats64	= switch_port_get_stats64

#define SWITCH_PORT_NDO(name, xmit, fast, select, feat)			\
	static const struct net_device_ops name = {			\
		SWITCH_PORT_NDO_COMMON,					\
		.ndo_start_xmit		= xmit,				\
		.ndo_fast_path_xmit	= fast,				\
		.ndo_select_queue	= select,			\
		.ndo_features_check	= feat,				\
	}

/* Indexed by ((queues > 1) * 2 + fastpath) * 2 + features_check. */
SWITCH_PORT_NDO(switch_port_ndo_plain,
		switch_port_xmit, NULL, NULL, NULL);
SWITCH_PORT_NDO(switch_port_ndo_fc,
		switch_port_xmit, NULL, NULL, switch_port_features_check);
SWITCH_PORT_NDO(switch_port_ndo_fast,
		switch_port_fast_path_start_xmit, switch_port_xmit_fast,
		NULL, NULL);
SWITCH_PORT_NDO(switch_port_ndo_fast_fc,
		switch_port_fast_path_start_xmit, switch_port_xmit_fast,
		NULL, switch_port_features_check);
SWITCH_PORT_NDO(switch_port_ndo_mq,
		switch_port_xmit, NULL, switch_port_select_queue, NULL);
SWITCH_PORT_NDO(switch_port_ndo_mq_fc,
		switch_port_xmit, NULL, switch_port_select_queue,
		switch_port_features_check);
SWITCH_PORT_NDO(switch_port_ndo_mq_fast,
		switch_port_fast_path_start_xmit, switch_port_xmit_fast,
		switch_port_select_queue, NULL);
SWITCH_PORT_NDO(switch_port_ndo_mq_fast_fc,
		switch_port_fast_path_start_xmit, switch_port_xmit_fast,
		switch_port_select_queue, switch_port_features_check);

static const struct net_device_ops * const switch_port_ndo_table[8] = {
	[0] = &switch_port_ndo_plain,
	[1] = &switch_port_ndo_fc,
	[2] = &switch_port_ndo_fast,
	[3] = &switch_port_ndo_fast_fc,
	[4] = &switch_port_ndo_mq,
	[5] = &switch_port_ndo_mq_fc,
	[6] = &switch_port_ndo_mq_fast,
	[7] = &switch_port_ndo_mq_fast_fc,
};

/*
 * switch_port_create - vendor FUN_00102800 (0x102800).
 *
 * cfg bit 8 creates a hidden CPU port: only the switch_port itself is
 * allocated, and it is registered in ports_by_id/ports/cpu_ids.  Every
 * other port gets an Ethernet net_device whose private area is the
 * switch_port, with the full ops/ethtool/feature/queue setup.
 *
 * The vendor advances @mac_addr in place after programming a front-panel
 * port, so consecutive ports get consecutive addresses; the same behavior
 * is kept here (the caller owns the mutable buffer).
 *
 * ADAPTED:
 *  - mac, mac->type, mac->dev and mac_addr are checked instead of
 *    dereferenced unconditionally.
 *  - port id/count and CPU-slot bounds are enforced before array writes.
 *  - the vendor's "unknown switch family" path and every net_device failure
 *    path use free_netdev() (plus the VLAN bitmap) rather than kfree(), and
 *    a failed VLAN bitmap allocation no longer leaks the net_device.
 *  - the vendor's macsec_empty_ops store is omitted because the 6.18.60
 *    build has CONFIG_MACSEC unset.
 *  - BIT_ULL(58) is the vendor's literal feature bit.  5.6 left bit 58
 *    unused; 6.18 defines it as NETIF_F_HW_MACSEC, which is inert without
 *    CONFIG_MACSEC and is kept because the vendor sets it on every port.
 */
int switch_port_create(struct switch_mac *mac, int port_num, u32 cfg,
		       u8 *mac_addr, u32 lanes, struct device_node *node)
{
	struct switch_type *type;
	struct net_device *dev;
	struct switch_port *port;
	u16 id;
	u32 i;

	if (!mac || !mac->type || !mac_addr)
		return -EINVAL;
	type = mac->type;
	id = (u16)port_num;

	/* Hidden CPU port: no net_device, no MAC advance, no VLAN bitmap. */
	if (cfg & 0x100) {
		if (id >= ARRAY_SIZE(mac->ports_by_id) ||
		    mac->port_count >= ARRAY_SIZE(mac->ports) ||
		    mac->cpu_port_count >= ARRAY_SIZE(mac->cpu_ids))
			return -EINVAL;

		port = kzalloc(sizeof(*port), GFP_KERNEL);
		if (!port)
			return -ENOMEM;

		port->cfg = (u16)cfg;
		port->id = id;
		port->mac = mac;
		port->of_node = node;
		memset(port->iso_bitmap, 0xff, sizeof(port->iso_bitmap));
		port->phy.mii.phy_id = -1;

		mac->ports_by_id[id] = port;
		mac->ports[mac->port_count] = port;
		__set_bit(id, mac->port_bitmap);

		/* The raw port number is a 32-bit word per CPU slot. */
		mac->cpu_ids[mac->cpu_port_count] = (u32)port_num;
		mac->cpu_index_by_port[id] = mac->cpu_port_count;
		__set_bit(id, mac->cpu_bitmap);
		mac->cpu_port_count++;
		mac->stat_group_count++;
		return 0;
	}

	if (!mac->dev)
		return -EINVAL;

	/*
	 * Families 4..8 and 0x16 reserve id 0 for their own use, so their
	 * front-panel ids are offset by one.
	 */
	if (((u32)type->id >= 4 && (u32)type->id <= 8) ||
	    (u32)type->id == 0x16)
		id++;

	if ((u32)type->id >= 0x34) {
		printk("unknown switch family %d\n", type->id);
		return -EINVAL;
	}
	if (id >= ARRAY_SIZE(mac->ports_by_id) ||
	    mac->port_count >= ARRAY_SIZE(mac->ports))
		return -EINVAL;

	dev = alloc_etherdev_mqs(sizeof(*port), mac->dev->num_tx_queues,
				 mac->dev->num_tx_queues);
	if (!dev)
		return -ENOMEM;
	port = netdev_priv(dev);

	port->cfg = (u16)cfg;
	port->id = id;
	port->mac = mac;

	/* Vendor initialises all 128 queue indices, not just num_tx_queues. */
	for (i = 0; i < ARRAY_SIZE(port->tx_queues); i++)
		port->tx_queues[i].index = i;

	port->of_node = node;
	dev->dev.of_node = node;
	port->dev = dev;

	port->phy.ops = type->phy_ops;
	port->phy.mii.dev = dev;
	port->phy.mii.mdio_read = switch_port_mdio_read;
	port->phy.mii.mdio_write = switch_port_mdio_write;

	/*
	 * en7523 XSGMII PHYs start at address 8; the vendor applies this
	 * only for family 0x0e.
	 */
	if (of_machine_is_compatible("econet,en7523") && type->id == 0xe)
		port_num += 8;
	port->phy.mii.phy_id = port_num;
	port->phy.mii.phy_id_mask = 0x1f;
	port->phy.mii.reg_num_mask = 0x1f;
	port->phy.mii.supports_gmii = type->flags & 1;
	port->phy.link_changed = switch_port_link_changed;

	memset(port->iso_bitmap, 0xff, sizeof(port->iso_bitmap));
	port->stp_state = 0;
	port->flags2 &= ~1u;
	port->lanes = lanes;

	/* Queue bitmap: vendor queue_map entries, then bits 61..64 reserved. */
	port->queue_bitmap[0] = 0;
	port->queue_bitmap[1] = 0;
	if (type->queue_map && type->queue_map[0] != 0xffff) {
		const u16 *qm = type->queue_map;

		for (;;) {
			s16 q = (s16)qm[1];

			/* ADAPTED: vendor only checks q >= 0 */
			if (q >= 0 && q < 128)
				__set_bit(q, port->queue_bitmap);
			if (qm[8] == 0xffff)
				break;
			qm += 8;
		}
	}
	port->queue_bitmap[0] |= 0xe000000000000000ULL;
	port->queue_bitmap[1] |= 1ULL;

	if (type->vlan_bitmap_size) {
		port->vlan_bitmap = kzalloc(type->vlan_bitmap_size,
					    GFP_KERNEL);
		if (!port->vlan_bitmap) {
			free_netdev(dev);
			return -ENOMEM;
		}
	}

	{
		const struct net_device_ops *master_ops = mac->dev->netdev_ops;
		bool mq = mac->dev->num_tx_queues > 1;
		bool fast = type->port_xmit_fast && master_ops &&
			    (master_ops->ndo_fast_path_xmit ||
			     master_ops->ndo_xmit_commit);
		bool fc = master_ops && master_ops->ndo_features_check;

		dev->netdev_ops =
			switch_port_ndo_table[(mq * 2 + fast) * 2 + fc];
	}
	dev->ethtool_ops = &switch_port_ethtool_ops;
	dev->watchdog_timeo = mac->dev->watchdog_timeo;
	dev->needed_headroom =
		(u16)(dev->needed_headroom + type->overhead);

	eth_hw_addr_set(dev, mac_addr);
	{
		/*
		 * Vendor advances the six-byte seed as one big-endian
		 * 48-bit integer, in place.
		 */
		u64 v = 0;

		for (i = 0; i < ETH_ALEN; i++)
			v = (v << 8) | mac_addr[i];
		v++;
		for (i = ETH_ALEN; i > 0; i--) {
			mac_addr[i - 1] = (u8)v;
			v >>= 8;
		}
	}

	{
		u32 mtu = mac->dev->mtu - type->overhead;

		dev->mtu = min(mtu, type->max_l2mtu);
	}

	{
		netdev_features_t mask = 0x18000151013ULL;

		dev->features = mac->dev->features & mask;
		dev->hw_features = mac->dev->hw_features & mask;
		dev->vlan_features = mac->dev->vlan_features & mask;
		dev->features |= BIT_ULL(58);
	}

	dev->needs_free_netdev = 1;
	dev->priv_flags |= IFF_NO_QUEUE | (u32)IFF_TX_SKB_NO_LINEAR;
	dev->tx_queue_len = 0;

	/* ADAPTED: vendor stores &macsec_empty_ops here; MACsec is disabled. */
	netif_carrier_off(dev);

	i = register_netdevice(dev);
	if (i) {
		printk("register port failed\n");
		kfree(port->vlan_bitmap);
		free_netdev(dev);
		return (int)i;
	}

	mac->ports_by_id[id] = port;
	mac->ports[mac->port_count] = port;
	__set_bit(id, mac->port_bitmap);
	mac->port_count++;
	return 0;
}

/*
 * switch_init_of_port - vendor 0x107dd0.
 *
 * Creates the one or more ports described by one switch child node: parses
 * "reg", the optics flags, "lane-count", instantiates every lane, attaches
 * the SFP state to all lanes, then wires the port into a PHY address group
 * from the "phy" phandle (lane index from #phy-cells, PHY address from the
 * phy node's "reg").
 *
 * ADAPTED:
 *  - the vendor's brk #0x800 on a non-power-of-two lane count becomes
 *    -EINVAL; a NULL mac->type / oversized lane index is also rejected.
 *  - a missing sfp_of_get helper (weak symbol here) reports
 *    -EPROBE_DEFER instead of calling a NULL pointer.
 *  - the vendor reads device_node->parent at +0x40; of_get_parent() is used
 *    and its reference is dropped.
 *  - group lane indices are checked against the group size and against the
 *    "port-count" allocation before group->ports[] is written.
 *  - the "%s phy missing phy-id" message handles a hidden port's NULL
 *    net_device.
 */
int switch_init_of_port(struct switch_mac *mac, struct device_node *node,
			const u8 *mac_addr)
{
	struct switch_port *port, *cand;
	struct switch_type *type;
	struct of_phandle_args args;
	struct device_node *parent;
	u8 *mac_buf = (u8 *)mac_addr;	/* vendor advances this buffer */
	u32 base = 0;
	u32 cfg = 0;
	u32 lanes = 1;
	u32 idx, i;
	int ret;

	if (!mac || !mac->type || !node || !mac_addr)
		return -EINVAL;
	type = mac->type;

	if (of_property_read_variable_u32_array(node, "reg", &base, 1, 0) < 0) {
		printk("switch: cannot add port - no port number\n");
		return -EINVAL;
	}

	if (of_find_property(node, "sfp-plus", NULL))
		cfg |= 0x0001;
	if (of_find_property(node, "sfp", NULL))
		cfg |= 0x0002;
	if (of_find_property(node, "combo", NULL))
		cfg |= 0x0004;
	if (of_find_property(node, "plc", NULL))
		cfg |= 0x0008;
	if (of_find_property(node, "rgmii", NULL))
		cfg |= 0x0010;
	if (of_find_property(node, "qsfp-plus", NULL)) {
		cfg |= 0x0040;
		lanes = 4;
	}
	if (of_find_property(node, "sfp28", NULL))
		cfg |= 0x0080;
	if (of_find_property(node, "sfp56", NULL))
		cfg |= 0x0800;
	if (of_find_property(node, "hidden", NULL))
		cfg |= 0x0100;
	if (of_find_property(node, "qsfp28", NULL)) {
		cfg |= 0x0200;
		lanes = 4;
	}
	if (of_find_property(node, "qsfp56", NULL)) {
		cfg |= 0x1000;
		lanes = 4;
	}
	if (of_find_property(node, "dd", NULL)) {
		cfg |= 0x0400;
		lanes <<= 1;
	}
	of_property_read_variable_u32_array(node, "lane-count", &lanes, 1, 0);
	if (!is_power_of_2(lanes)) {
		/* vendor executes brk #0x800 here */
		return -EINVAL;
	}

	for (i = 0; i < lanes; i++) {
		ret = switch_port_create(mac, (int)(base + i), cfg,
					 mac_buf, lanes, node);
		if (ret)
			return ret;
	}

	idx = base;
	if (((u32)type->id >= 4 && (u32)type->id <= 8) ||
	    (u32)type->id == 0x16)
		idx++;
	if (idx >= ARRAY_SIZE(mac->ports_by_id))	/* ADAPTED */
		return -EINVAL;

	port = mac->ports_by_id[idx];
	if (!port) {
		printk("switch: ports_by_num[%u] failed\n", idx);
		return -EINVAL;
	}

	if (cfg & 0x1ac3) {
		void *sfp;
		long err;

		if (!sfp_of_get)	/* ADAPTED: weak helper */
			return -EPROBE_DEFER;
		sfp = sfp_of_get(node);
		if (IS_ERR(sfp)) {
			err = PTR_ERR(sfp);
			printk("switch: cannot add port%u(cfg: 0x%08x) - no sfp signals %ld\n",
			       idx, cfg, err);
			return err == -EPROBE_DEFER ? -EPROBE_DEFER : -EINVAL;
		}
		port->sfp = sfp;
	}

	/* Every lane of a multi-lane port shares the leader's SFP state. */
	for (i = idx + 1; i < idx + lanes; i++) {
		if (i >= ARRAY_SIZE(mac->ports_by_id))	/* ADAPTED */
			break;
		cand = mac->ports_by_id[i];
		if (cand)	/* ADAPTED: vendor assumes a contiguous map */
			cand->sfp = port->sfp;
	}

	if ((port->cfg & 1) || (port->cfg & 0x1ac2) || !port->of_node)
		return 0;

	if (of_parse_phandle_with_args(port->of_node, "phy", "#phy-cells", 0,
				       &args))
		return 0;

	{
		u32 phy_id = 0xffffffff;
		int phy_lane;

		phy_lane = args.args_count == 1 ? (int)args.args[0] : 0;
		if (of_property_read_variable_u32_array(args.np, "reg",
							&phy_id, 1, 0) < 0) {
			printk("%s phy missing phy-id\n",
			       port->dev ? port->dev->name : "(null)");
			of_node_put(args.np);
			return 0;
		}

		/*
		 * ADAPTED: vendor reads args.np->parent directly and does not
		 * release it; of_get_parent() takes a reference.
		 */
		parent = of_get_parent(args.np);
		if (parent) {
			const char *devtype =
				of_get_property(parent, "device_type", NULL);

			if (devtype && !strcmp(devtype, "xsmi")) {
				port->phy.mii.phy_id_mask = 0xffff;
				port->phy.mii.reg_num_mask = 0xffff;
			}
			of_node_put(parent);
		}
		port->phy.mii.phy_id = (int)phy_id + phy_lane;

		/* Join an existing group that refers to the same phy node. */
		for (i = 0; i < mac->port_count; i++) {
			struct switch_phy_group *group;

			cand = mac->ports[i];
			if (!cand || cand == port)
				continue;
			if ((cand->cfg & 1) || (cand->cfg & 0x1ac2))
				continue;
			group = cand->phy.group;
			if (!group || !group->ports ||
			    group->of_node != args.np)
				continue;
			if (phy_lane >= group->lanes) {	/* ADAPTED */
				of_node_put(args.np);
				return -EINVAL;
			}
			port->phy.group = group;
			group->ports[phy_lane] = &port->phy;
			of_node_put(args.np);
			return 0;
		}

		/* Otherwise a "port-count" > 1 allocates a fresh lane group. */
		{
			u32 port_count = 0;

			if (!of_property_read_variable_u32_array(args.np,
								 "port-count",
								 &port_count,
								 1, 0) &&
			    port_count > 1 && phy_group_alloc) {
				struct switch_phy_group *group =
					phy_group_alloc(port_count, args.np);

				if (!IS_ERR(group)) {
					if (phy_lane >= port_count) {
						/* ADAPTED: avoid OOB write */
						if (phy_group_free)
							phy_group_free(group);
						of_node_put(args.np);
						return -EINVAL;
					}
					port->phy.group = group;
					group->ports[phy_lane] = &port->phy;
				}
			}
		}
	}

	of_node_put(args.np);
	return 0;
}
