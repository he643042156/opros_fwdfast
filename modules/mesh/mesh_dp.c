// SPDX-License-Identifier: GPL-2.0
/*
 * mesh_dp.c - mesh data plane: encapsulation, forwarding, local delivery.
 *
 * Recovered from RouterOS 7.26beta7 mesh.ko (sha256 5dea8195...).
 * REA addresses:
 *   FUN_00100aa8  PREQ MTU fix ("BUG: cannot fix MTU, ...")
 *   FUN_00102050  l2mtu check + dev_queue_xmit
 *   FUN_00102080  fanout to two port classes
 *   m_encap_copy  0x10223c
 *   m_encap_same  0x1022f8
 *   m_local       0x1023c0
 *   m_xmit        0x102460
 *   m_receive     0x1026a8
 *   mesh_receive  0x101a60   (packet_hook raw rx handler, prio 0x4b0)
 *
 * Wire format produced by m_encap_same()/m_encap_copy() and consumed by
 * m_receive()/m_decap():
 *
 *   +0x00 dst MAC (copy of the inner destination)
 *   +0x06 src MAC (inner source)
 *   +0x0c u16 0xAA9A in CPU order (wire bytes 9a aa)
 *   +0x0e u32 per-FDB-entry sequence (entry->seq_tx, host order)
 *   +0x12 inner EtherType and payload
 *
 * m_decap() pulls six bytes and copies the first twelve bytes down, which
 * restores the original Ethernet frame; the 0xAA9A+seq overlay disappears
 * together with the shim.
 */
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/skbuff.h>
#include <linux/if_packet.h>
#include <linux/if_ether.h>
#include <linux/jiffies.h>
#include <linux/string.h>
#include <linux/rcupdate.h>

#include "mesh.h"

/* Vendor FUN_00102050: drop when the encapsulation exceeds dev->l2mtu. */
static void mesh_xmit_checked(struct sk_buff *skb)
{
	struct net_device *dev = skb->dev;

	if (dev->l2mtu && (u64)dev->l2mtu + ETH_HLEN < (u64)skb->len) {
		kfree_skb(skb);
		return;
	}
	dev_queue_xmit(skb);
}

/*
 * Vendor FUN_00102080: send skb_a to ports with config bit 8 (0x100) and
 * skb_b to ports with config bit 9 (0x200), skipping @exclude.  The first
 * matching port receives the original skb, later ones get clones.  skb_b
 * goes through the l2mtu check (it is normally the encapsulated copy),
 * skb_a through dev_queue_xmit() directly.
 */
static void mesh_fanout(struct mesh_priv *priv, struct sk_buff *skb_a,
			struct sk_buff *skb_b, struct mesh_port *exclude)
{
	struct mesh_port *pa = NULL, *pb = NULL, *port;

	list_for_each_entry(port, &priv->ports, node) {
		struct sk_buff *clone;

		if (port == exclude)
			continue;
		if ((port->cfg & MESH_PCFG_ENCAP) && skb_b) {
			if (pa && (clone = skb_clone(skb_b, GFP_ATOMIC))) {
				clone->dev = pa->dev;
				mesh_xmit_checked(clone);
			}
			pa = port;
		}
		if ((port->cfg & MESH_PCFG_ROUTE_A) && skb_a) {
			if (pb && (clone = skb_clone(skb_a, GFP_ATOMIC))) {
				clone->dev = pb->dev;
				dev_queue_xmit(clone);
			}
			pb = port;
		}
	}
	if (skb_b) {
		if (!pa) {
			kfree_skb(skb_b);
		} else {
			skb_b->dev = pa->dev;
			mesh_xmit_checked(skb_b);
		}
	}
	if (!skb_a)
		return;
	if (!pb) {
		kfree_skb(skb_a);
		return;
	}
	skb_a->dev = pb->dev;
	dev_queue_xmit(skb_a);
}

/*
 * Vendor FUN_00100aa8: when a 0xab9a control frame is longer than the
 * outgoing mtu, trim the MTU field of a HWMP PREQ.  Frame layout relative
 * to skb->data: 14-byte header, payload[2] & 0xf == 3 marks PREQ,
 * payload[0x18] holds the element count used to size the MTU field.
 */
int mesh_preq_fix(struct sk_buff *skb)
{
	struct net_device *dev = skb->dev;
	u32 mtu = dev->l2mtu ? dev->l2mtu : dev->mtu;

	if ((u64)mtu + ETH_HLEN < (u64)skb->len) {
		u8 *data = skb->data;

		if ((data[0x10] & 0xf) == 3) {
			u32 avail = skb->len - ETH_HLEN;
			u32 val = (u32)data[0x26] * 0xb + 0x19;

			if (val < (avail & 0xffff)) {
				u16 tmp = (u16)((val >> 8) |
						((val & 0xff) << 8));

				memcpy(data + 0x0e, &tmp, sizeof(tmp));
				skb->len -= (avail & 0xffff) - val;
				return 1;
			}
			printk("BUG: cannot fix MTU, invalid PREQ packet\n");
		} else {
			printk("BUG: cannot fix MTU, not a PREQ packet\n");
		}
		kfree_skb(skb);
		return 0;
	}
	return 1;
}

/* Inverse of the encapsulator (vendor FUN_001021ac). */
struct sk_buff *m_decap(struct sk_buff *skb)
{
	u8 hdr[12];

	memcpy(hdr, skb->data, sizeof(hdr));
	skb_pull(skb, 6);
	memcpy(skb->data, hdr, sizeof(hdr));
	return skb;
}

/*
 * Vendor 0x1022f8.  Requires FDB flag 17 ("we encap for him").  The vendor
 * pushes six bytes and copies twelve bytes from the inner header, then
 * writes the 0xAA9A EtherType at +0xc and the entry sequence at +0xe.
 */
struct sk_buff *m_encap_same(struct mesh_fdb_entry *e, struct sk_buff *skb)
{
	u8 hdr[12];
	u8 *p;
	u16 etype = MESH_ETH_P_SHIM;
	u32 seq;

	if (!(e->flags & MESH_FDB_ENCAP_US)) {
		printk("m_encap_copy: BUG - WE DO NOT encap for him\n");
		kfree_skb(skb);
		return NULL;
	}
	if (skb_headroom(skb) < 6) {
		struct sk_buff *n = skb_realloc_headroom(skb, 6);

		kfree_skb(skb);
		skb = n;
		if (!skb)
			return NULL;
	}
	memcpy(hdr, skb->data, sizeof(hdr));
	p = skb_push(skb, 6);
	memcpy(p, hdr, sizeof(hdr));
	memcpy(p + 0x0c, &etype, sizeof(etype));
	skb->protocol = (__force __be16)MESH_ETH_P_SHIM;
	e->seq_tx++;
	seq = (u32)e->seq_tx;
	memcpy(p + 0x0e, &seq, sizeof(seq));
	return skb;
}

/* Vendor 0x10223c - same transformation on a private copy. */
struct sk_buff *m_encap_copy(struct mesh_fdb_entry *e, struct sk_buff *skb)
{
	struct sk_buff *n;
	u8 hdr[12];
	u8 *p;
	u16 etype = MESH_ETH_P_SHIM;
	u32 seq;
	int tailroom = 0;

	if (!(e->flags & MESH_FDB_ENCAP_US)) {
		printk("m_encap_copy: BUG - WE DO NOT encap for him\n");
		return NULL;
	}
	if (!skb->data_len)
		tailroom = skb_tailroom(skb);
	n = skb_copy_expand(skb, skb_headroom(skb) + 6, tailroom,
			    GFP_ATOMIC);
	if (!n)
		return NULL;
	memcpy(hdr, n->data, sizeof(hdr));
	p = skb_push(n, 6);
	memcpy(p, hdr, sizeof(hdr));
	memcpy(p + 0x0c, &etype, sizeof(etype));
	n->protocol = (__force __be16)MESH_ETH_P_SHIM;
	e->seq_tx++;
	seq = (u32)e->seq_tx;
	memcpy(p + 0x0e, &seq, sizeof(seq));
	return n;
}

/*
 * Vendor 0x1023c0: hand the frame to the mesh interface's local stack.
 * Counters go to dev->stats.rx_packets/rx_bytes (vendor offsets +0x108 and
 * +0x118, confirmed by the recovered dev_get_stats at vmlinux 0x6037a0).
 * The entering port is parked in the exported per_cpu_port while
 * netif_receive_skb() runs, so packet taps can report it.
 */
void m_local(struct mesh_priv *priv, struct sk_buff *skb)
{
	struct net_device *dev = priv->dev;
	struct net_device *saved = skb->dev;

	DEV_STATS_INC(dev, rx_packets);
	DEV_STATS_ADD(dev, rx_bytes, skb->len);
	skb->dev = dev;
	skb->protocol = eth_type_trans(skb, dev);
	/* Vendor clears the 3 pkt_type bits when they held OTHERHOST. */
	if (skb->pkt_type == PACKET_OTHERHOST)
		skb->pkt_type = PACKET_HOST;
	if (!this_cpu_read(per_cpu_port))
		this_cpu_write(per_cpu_port, saved);
	netif_receive_skb(skb);
	this_cpu_write(per_cpu_port, NULL);
}

/* Vendor 0x101a60: packet_hook raw RX handler; return 1 = consumed. */
int mesh_receive(struct sk_buff *skb)
{
	struct mesh_port *port =
		rcu_dereference(skb->dev->rx_handler_data);

	if (!port)
		return 0;
	if (!netif_running(port->mesh->dev))
		return 0;
	skb_push(skb, ETH_HLEN);
	m_receive(port, skb, 1);
	return 1;
}

/*
 * Vendor 0x102460.  Forwarding decision for a frame handed to the mesh
 * interface (ndo_start_xmit / io_rexmit).  Transcribed from the
 * pseudocode; the goto targets reproduce its branch structure.
 */
void m_xmit(struct mesh_priv *priv, struct sk_buff *skb, int notify)
{
	u8 *data = skb->data;
	struct mesh_fdb_entry *e, *e2, *root;
	u32 f, f2, reason;

	spin_lock_bh(&priv->lock);
	e = m_fdb_lookup(&priv->fdb, data + 6);
	if (!e) {
		reason = 3;
		reason |= 0x80000;
		goto unlock_maybe_notify;
	}
	f = e->flags;
	reason = f & MESH_FDB_FORWARD;
	if (!(f & MESH_FDB_FORWARD)) {
		notify = 0;
		goto unlock_maybe_notify;
	}
	e->last_used = jiffies;
	if (f & MESH_FDB_DROP5) {
		reason = 5;
		reason |= 0x80000;
		goto unlock_maybe_notify;
	}
	if (data[0] & 1) {	/* multicast / broadcast destination */
		u32 pf = priv->port_flags;

		if (pf & 2) {
			struct sk_buff *enc;

			if (!(pf & 1)) {
				enc = m_encap_same(e, skb);
				skb = NULL;
			} else {
				enc = m_encap_copy(e, skb);
			}
			spin_unlock_bh(&priv->lock);
			mesh_fanout(priv, skb, enc, NULL);
			return;
		}
		if (pf & 1) {
			spin_unlock_bh(&priv->lock);
			mesh_fanout(priv, skb, NULL, NULL);
			return;
		}
		notify = 0;
		goto unlock_maybe_notify;
	}
	e2 = m_fdb_lookup(&priv->fdb, data);
	if (e2 && !(e2->flags & MESH_FDB_B24)) {
		f2 = e2->flags;
		e2->last_used = jiffies;
		if (!(f2 & MESH_FDB_ROUTE_B)) {
			reason = f2 & MESH_FDB_ROUTE_A;
			if (f2 & MESH_FDB_ROUTE_A) {
				skb->dev = e2->port->dev;
				if (e2->flags & MESH_FDB_ENCAP)
					skb = m_encap_same(e, skb);
				spin_unlock_bh(&priv->lock);
				if (!skb)
					return;
				mesh_xmit_checked(skb);
				return;
			}
			notify = 0;
		} else {
			reason = 0x80004;
		}
		root = priv->fdb.root;
		if (root)
			goto use_root;
		goto unlock_maybe_notify;
	}
	root = priv->fdb.root;
	if (root) {
use_root:
		skb->dev = root->port->dev;
		skb = m_encap_same(e, skb);
		spin_unlock_bh(&priv->lock);
		mesh_xmit_checked(skb);
		return;
	}
	if (e2)
		e2->last_used = jiffies;
	spin_unlock_bh(&priv->lock);
	{
		struct sk_buff *clone = skb_clone(skb, GFP_ATOMIC);

		mesh_fanout(priv, clone, NULL, NULL);
	}
	reason = e2 ? 0x80004 : 0x80002;
	m_notify_xmit(priv, reason, skb);
	kfree_skb(skb);
	return;

unlock_maybe_notify:
	spin_unlock_bh(&priv->lock);
	if (!notify) {
		kfree_skb(skb);
		return;
	}
	m_notify_xmit(priv, reason, skb);
	kfree_skb(skb);
}

/*
 * Vendor 0x1026a8.  @port is the mesh_port the frame arrived on and
 * @from_mesh is 1 when coming from the packet_hook RX path.  Contains the
 * sliding-window replay check, the FDB lookups, local delivery and the
 * encapsulated forward paths.  Control flow follows the pseudocode labels.
 */
void m_receive(struct mesh_port *port, struct sk_buff *skb, int from_mesh)
{
	struct mesh_priv *mesh;
	struct mesh_fdb_entry *e, *e2;
	struct net_device *root_dev;
	u8 *data;
	u32 reason, f2;

	if (skb->protocol == (__force __be16)MESH_ETH_P_CTRL) {
		if (!(port->cfg & MESH_PCFG_CTRL_NOTIFY) || from_mesh == 0)
			goto drop;
		reason = 0x110001;
		goto notify;
	}
	data = skb->data;
	/* 01:80:c2:00:00:0x slow-protocol frames are never forwarded. */
	if (*(u16 *)data == 0x8001 && *(u16 *)(data + 2) == 0xc2 &&
	    (*(u16 *)(data + 4) & 0xf0ff) == 0)
		goto drop;

	if (skb->protocol == (__force __be16)MESH_ETH_P_SHIM) {
		u32 seq;
		u64 diff;
		u32 w, bit;

		if (!(port->cfg & MESH_PCFG_ACCEPT_SHIM))
			goto drop;
		mesh = port->mesh;
		seq = *(u32 *)(data + MESH_SHIM_SEQ_OFF);
		spin_lock_bh(&mesh->lock);
		e = m_fdb_lookup(&mesh->fdb, data + 6);
		if (!e) {
			if (port->cfg & MESH_PCFG_NOSRC_NOTIFY) {
				reason = 6 | 0x120000;
				goto locked_done;
			}
			reason = 0;
			from_mesh = 0;
			goto locked_done;
		}
		/* Sliding-window replay check (entry->seq_last/seq_window). */
		diff = e->seq_last - seq;
		w = (u32)diff;
		if (diff < 0x20) {
			u32 old = e->seq_window;

			bit = 1u << (w & 0x1f);
			e->seq_window = old | bit;
			if (old & bit) {
				reason = 0;
				from_mesh = 0;
				goto locked_done;
			}
		} else {
			if ((s32)w < 1) {
				e->seq_window =
					(e->seq_window << ((-w) & 0x1f)) | 1;
			} else {
				if (diff < 0x200 ||
				    (long)((jiffies - 3000) - e->win_time) < 0) {
					reason = 0;
					from_mesh = 0;
					goto locked_done;
				}
				e->win_time = jiffies;
				e->seq_window = 1;
			}
			e->seq_last = seq;
		}
		w = e->flags;
		reason = w & MESH_FDB_B13;
		if (!(w & MESH_FDB_B13)) {
			if (!(w & MESH_FDB_B14)) {
				reason = 0;
				from_mesh = 0;
				goto locked_done;
			}
			e->last_used = jiffies;
			if (data[0] & 1) {	/* multicast */
				struct sk_buff *orig = skb;
				struct sk_buff *enc = NULL;

				if (!(mesh->port_flags & 2)) {
					skb = m_decap(skb);
					orig = NULL;
				} else {
					struct sk_buff *copy =
						skb_copy(skb, GFP_ATOMIC);

					skb = NULL;
					if (copy)
						skb = m_decap(copy);
				}
				if ((mesh->port_flags & 3) == 0) {
					spin_unlock_bh(&mesh->lock);
					if (orig)
						kfree_skb(orig);
				} else {
					struct sk_buff *clone = NULL;

					spin_unlock_bh(&mesh->lock);
					if (skb)
						clone = skb_clone(skb,
								  GFP_ATOMIC);
					mesh_fanout(mesh, clone, orig, port);
				}
				if (!skb)
					return;
				m_local(mesh, skb);
				return;
			}
			e2 = m_fdb_lookup(&mesh->fdb, data);
			if (!e2) {
				if (!(port->cfg & MESH_PCFG_ALIEN)) {
					from_mesh = 0;
					goto root_check;
				}
				reason = 7 | 0x120000;
				goto root_check;
			}
			e2->last_used = jiffies;
			f2 = e2->flags;
			if (!(f2 & MESH_FDB_B24) || !(mesh->cfg & 1)) {
				if (f2 & MESH_FDB_B15) {
					reason = 9 | 0x120000;
					goto root_check;
				}
				if (f2 & MESH_FDB_B16) {
					if (f2 & MESH_FDB_B18) {
						skb = m_decap(skb);
						spin_unlock_bh(&mesh->lock);
						if (!skb)
							return;
						m_local(mesh, skb);
						return;
					}
					root_dev = e2->port->dev;
					skb->dev = root_dev;
					if (!(e2->flags & MESH_FDB_ENCAP)) {
						skb = m_decap(skb);
					} else if (root_dev == port->dev) {
						from_mesh = 0;
						goto root_check;
					}
					spin_unlock_bh(&mesh->lock);
					if (!skb)
						return;
					dev_queue_xmit(skb);
					return;
				}
			} else if (!mesh->fdb.root) {
				struct sk_buff *clone;

				skb = m_decap(skb);
				spin_unlock_bh(&mesh->lock);
				clone = skb_clone(skb, GFP_ATOMIC);
				mesh_fanout(mesh, clone, NULL, port);
				if (from_mesh == 0)
					goto drop;
				reason = 0x120009;
				goto notify;
			} else {
				printk("m_receive_encap: BUG - two roots!\n");
			}
			from_mesh = 0;
root_check:
			if (mesh->fdb.root) {
				struct net_device *rdev =
					mesh->fdb.root->port->dev;

				skb->dev = rdev;
				if (rdev != port->dev) {
					spin_unlock_bh(&mesh->lock);
					dev_queue_xmit(skb);
					return;
				}
			}
		} else {
			reason = 8 | 0x120000;
		}
locked_done:
		spin_unlock_bh(&mesh->lock);
		if (from_mesh == 0)
			goto drop;
		goto notify;
	}

	/* Plain Ethernet frame arriving on a mesh port. */
	if (!(port->cfg & MESH_PCFG_ACCEPT_PLAIN))
		goto drop;
	mesh = port->mesh;
	spin_lock_bh(&mesh->lock);
	e = m_fdb_lookup(&mesh->fdb, data + 6);
	if (e) {
		u32 f = e->flags;

		reason = f & MESH_FDB_B19;
		if (f & MESH_FDB_B19) {
			reason = 0xc | 0x140000;
			goto plain_locked_done;
		}
		if (!(f & MESH_FDB_B20)) {
			reason = 0;
			from_mesh = 0;
			goto plain_locked_done;
		}
		e->last_used = jiffies;
		if (data[0] & 1) {
			struct sk_buff *enc = NULL;

			if (mesh->port_flags & 2)
				enc = m_encap_copy(e, skb);
			if ((mesh->port_flags & 3) == 0) {
				spin_unlock_bh(&mesh->lock);
				if (enc)
					kfree_skb(enc);
			} else {
				struct sk_buff *clone = NULL;

				spin_unlock_bh(&mesh->lock);
				if (skb)
					clone = skb_clone(skb, GFP_ATOMIC);
				mesh_fanout(mesh, clone, enc, port);
			}
			if (!skb)
				return;
			m_local(mesh, skb);
			return;
		}
		e2 = m_fdb_lookup(&mesh->fdb, data);
		if (!e2) {
			if (!(port->cfg & MESH_PCFG_UNKNOWN_DST0)) {
				from_mesh = 0;
				goto plain_root;
			}
			reason = 0xb | 0x140000;
			goto plain_root;
		}
		e2->last_used = jiffies;
		f2 = e2->flags;
		if (!(f2 & MESH_FDB_B24)) {
			if (f2 & MESH_FDB_B21) {
				reason = 0xd | 0x140000;
				goto plain_root;
			}
			if (f2 & MESH_FDB_B22) {
				if (f2 & MESH_FDB_B18) {
					spin_unlock_bh(&mesh->lock);
					m_local(mesh, skb);
					return;
				}
				skb->dev = e2->port->dev;
				if (!(f2 & MESH_FDB_ENCAP)) {
					if (e2->port->dev == port->dev) {
						from_mesh = 0;
						goto plain_root;
					}
				} else {
					skb = m_encap_same(e, skb);
				}
				spin_unlock_bh(&mesh->lock);
				if (!skb)
					return;
				mesh_xmit_checked(skb);
				return;
			}
			from_mesh = 0;
			goto plain_root;
		}
		if (!mesh->fdb.root) {
			struct sk_buff *clone;

			spin_unlock_bh(&mesh->lock);
			clone = skb_clone(skb, GFP_ATOMIC);
			mesh_fanout(mesh, clone, NULL, port);
			if (from_mesh == 0)
				goto drop;
			reason = 0x14000d;
			goto notify;
		}
plain_root:
		if (mesh->fdb.root) {
			skb->dev = mesh->fdb.root->port->dev;
			skb = m_encap_same(e, skb);
			spin_unlock_bh(&mesh->lock);
			mesh_xmit_checked(skb);
			return;
		}
plain_locked_done:
		spin_unlock_bh(&mesh->lock);
	} else {
		if (!(port->cfg & MESH_PCFG_NOSRC_NOTIFY2)) {
			reason = 0;
			from_mesh = 0;
		} else {
			reason = 10 | 0x140000;
		}
		spin_unlock_bh(&mesh->lock);
	}
	if (from_mesh == 0)
		goto drop;
notify:
	m_notify_receive(port, reason, skb);
drop:
	kfree_skb(skb);
}
