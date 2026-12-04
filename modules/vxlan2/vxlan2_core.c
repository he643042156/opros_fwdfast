// SPDX-License-Identifier: GPL-2.0
/*
 * vxlan2_core.c - RouterOS 7.26beta7 vxlan2.ko: device, socket and
 * netlink core, reconstructed from the decompiled vendor module.
 *
 * The vendor module is a RouterOS fork of the Linux VXLAN driver
 * (5.14-era core with nexthop FDB support) with the RouterOS
 * packet_hook fast path added.  Behaviour follows the vendor module
 * while compiling against the public <net/vxlan.h> structures of the
 * patched Linux 6.18.60 kernel.  Each function carries the vendor
 * address it was recovered from in a comment.
 */
#include <linux/module.h>
#include <linux/errno.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/if_ether.h>
#include <linux/ethtool.h>
#include <linux/rtnetlink.h>
#include <net/arp.h>
#include <net/ip.h>
#include <net/addrconf.h>
#include <net/ndisc.h>
#include <net/dst_metadata.h>
#include <net/udp_tunnel.h>
#include <net/inet_ecn.h>
#include <net/l3mdev.h>
#include <linux/igmp.h>

#include "vxlan2.h"

unsigned int vxlan_net_id;

const u8 all_zeros_mac[ETH_ALEN + 2] = { 0 };

static int vxlan2_init(struct net_device *dev);
static void vxlan2_uninit(struct net_device *dev);
static int vxlan2_open(struct net_device *dev);
static int vxlan2_stop(struct net_device *dev);
netdev_tx_t vxlan2_xmit(struct sk_buff *skb, struct net_device *dev);
static int vxlan2_change_mtu(struct net_device *dev, int new_mtu);
static void vxlan2_set_multicast_list(struct net_device *dev);

/* ------------------------------------------------------------------ */
/* UDP socket management					      */
/* vendor 0x100f58 vxlan_socket_create, 0x1015d8 __vxlan_sock_add,    */
/* 0x1024d0 vxlan_sock_release, 0x101a44 sock release prep,	      */
/* 0x100594 vxlan_vs_find_vni, 0x100838/0x1007f0 find sock by port.  */
/* ------------------------------------------------------------------ */

/* vendor 0x100594: look up the vxlan device registered for @vni on
 * socket @vs.  Flow-based sockets (COLLECT_METADATA) map all packets
 * to VNI 0, link-local devices require an exact ifindex match. */
struct vxlan_dev *vxlan2_vs_find_vni(struct vxlan_sock *vs, int ifindex,
				     __be32 vni)
{
	struct vxlan_dev_node *node;

	/* For flow based devices, map all packets to VNI 0 */
	if (vs->flags & VXLAN_F_COLLECT_METADATA)
		vni = 0;

	hlist_for_each_entry_rcu(node, vni_head(vs, vni), hlist) {
		if (!node->vxlan)
			continue;
		if (node->vxlan->cfg.vni != vni)
			continue;
		if (node->vxlan->cfg.flags & VXLAN_F_IPV6_LINKLOCAL &&
		    node->vxlan->cfg.remote_ifindex != ifindex)
			continue;
		return node->vxlan;
	}
	return NULL;
}

/* vendor 0x1004e0/0x1007f0/0x100838: sock hash lookup by port. */
struct vxlan_sock *vxlan2_find_sock(struct net *net, sa_family_t family,
				    __be16 port, u32 flags, int ifindex)
{
	struct vxlan_sock *vs;

	flags &= VXLAN_F_RCV_FLAGS;

	hlist_for_each_entry_rcu(vs, vs2_head(net, port), hlist) {
		if (inet_sk(vs->sock->sk)->inet_sport == port &&
		    vxlan_get_sk_family(vs) == family &&
		    vs->flags == flags &&
		    vs->sock->sk->sk_bound_dev_if == ifindex)
			return vs;
	}
	return NULL;
}

/* 6.18 upstream shape; the vendor inlined the same in 0x100f58. */
static struct socket *vxlan2_create_sock(struct net *net, bool ipv6,
					  __be16 port, u32 flags, int ifindex)
{
	struct socket *sock;
	struct udp_port_cfg udp_conf;
	int err;

	memset(&udp_conf, 0, sizeof(udp_conf));

	if (ipv6) {
		udp_conf.family = AF_INET6;
		udp_conf.use_udp6_rx_checksums =
			!(flags & VXLAN_F_UDP_ZERO_CSUM6_RX);
		udp_conf.ipv6_v6only = 1;
	} else {
		udp_conf.family = AF_INET;
	}

	udp_conf.local_udp_port = port;
	udp_conf.bind_ifindex = ifindex;

	err = udp_sock_create(net, &udp_conf, &sock);
	if (err < 0)
		return ERR_PTR(err);

	udp_allow_gso(sock->sk);
	return sock;
}

/* vendor 0x100f58: create the UDP tunnel socket and its sharing state. */
static struct vxlan_sock *vxlan2_socket_create(struct net *net, bool ipv6,
					       __be16 port, u32 flags,
					       int ifindex)
{
	struct vxlan_sock *vs;
	struct socket *sock;
	struct udp_tunnel_sock_cfg tunnel_cfg;
	unsigned int h;

	ASSERT_RTNL();

	vs = kzalloc(sizeof(*vs), GFP_KERNEL);
	if (!vs)
		return ERR_PTR(-ENOMEM);

	for (h = 0; h < VNI_HASH_SIZE; ++h)
		INIT_HLIST_HEAD(&vs->vni_list[h]);

	sock = vxlan2_create_sock(net, ipv6, port, flags, ifindex);
	if (IS_ERR(sock)) {
		kfree(vs);
		return ERR_CAST(sock);
	}

	vs->sock = sock;
	refcount_set(&vs->refcnt, 1);
	vs->flags = flags & VXLAN_F_RCV_FLAGS;

	hlist_add_head_rcu(&vs->hlist, vs2_head(net, port));
	udp_tunnel_notify_add_rx_port(sock,
				      (vs->flags & VXLAN_F_GPE) ?
				      UDP_TUNNEL_TYPE_VXLAN_GPE :
				      UDP_TUNNEL_TYPE_VXLAN);

	/* Mark socket as an encapsulation socket. */
	memset(&tunnel_cfg, 0, sizeof(tunnel_cfg));
	tunnel_cfg.sk_user_data = vs;
	tunnel_cfg.encap_type = 1;	/* UDP_ENCAP_VXLAN */
	tunnel_cfg.encap_rcv = vxlan2_rcv;
	tunnel_cfg.encap_err_lookup = vxlan2_err_lookup;
	tunnel_cfg.gro_receive = vxlan2_gro_receive;
	tunnel_cfg.gro_complete = vxlan2_gro_complete;
	setup_udp_tunnel_sock(net, sock, &tunnel_cfg);

	return vs;
}

/* vendor 0x1015d8 tail (FUN_001003a8 call): register the device node
 * in the socket's VNI hash. */
static void vxlan2_vs_add_dev(struct vxlan_sock *vs, struct vxlan_dev *vxlan,
			      struct vxlan_dev_node *node)
{
	hlist_add_head_rcu(&node->hlist, vni_head(vs, vxlan->cfg.vni));
	node->vxlan = vxlan;
}

/* vendor 0x1024d0 helper: drop device from vni hash. */
static void vxlan2_vs_del_dev(struct vxlan_dev *vxlan)
{
	ASSERT_RTNL();

	hlist_del_init_rcu(&vxlan->hlist4.hlist);
#if IS_ENABLED(CONFIG_IPV6)
	hlist_del_init_rcu(&vxlan->hlist6.hlist);
#endif
}

/* vendor 0x101a44: last-reference socket teardown. */
static bool vxlan2_sock_release_prep(struct vxlan_sock *vs)
{
	ASSERT_RTNL();

	if (!vs)
		return false;
	if (!refcount_dec_and_test(&vs->refcnt))
		return false;

	hlist_del_rcu(&vs->hlist);
	/* poison like the vendor (0xdead000000000122) */
	vs->hlist.pprev = (struct hlist_node **)0xdead000000000122UL;
	udp_tunnel_notify_del_rx_port(vs->sock,
				      (vs->flags & VXLAN_F_GPE) ?
				      UDP_TUNNEL_TYPE_VXLAN_GPE :
				      UDP_TUNNEL_TYPE_VXLAN);
	return true;
}

/* vendor 0x1024d0: vxlan_sock_release. */
void vxlan2_sock_release(struct vxlan_dev *vxlan)
{
	struct vxlan_sock *sock4 = rtnl_dereference(vxlan->vn4_sock);
#if IS_ENABLED(CONFIG_IPV6)
	struct vxlan_sock *sock6 = rtnl_dereference(vxlan->vn6_sock);

	RCU_INIT_POINTER(vxlan->vn6_sock, NULL);
#endif

	ASSERT_RTNL();
	RCU_INIT_POINTER(vxlan->vn4_sock, NULL);
	synchronize_net();

	vxlan2_vs_del_dev(vxlan);

	if (vxlan2_sock_release_prep(sock4)) {
		udp_tunnel_sock_release(sock4->sock);
		kfree(sock4);
	}
#if IS_ENABLED(CONFIG_IPV6)
	if (vxlan2_sock_release_prep(sock6)) {
		udp_tunnel_sock_release(sock6->sock);
		kfree(sock6);
	}
#endif
}

/* vendor 0x1015d8: __vxlan_sock_add. */
static int vxlan2__sock_add(struct vxlan_dev *vxlan, bool ipv6)
{
	struct vxlan_dev_node *node;
	struct vxlan_sock *vs = NULL;
	int l3mdev_index = 0;

	ASSERT_RTNL();

	if (vxlan->cfg.remote_ifindex)
		l3mdev_index = l3mdev_master_upper_ifindex_by_index(
			vxlan->net, vxlan->cfg.remote_ifindex);

	if (!vxlan->cfg.no_share) {
		rcu_read_lock();
		vs = vxlan2_find_sock(vxlan->net, ipv6 ? AF_INET6 : AF_INET,
				      vxlan->cfg.dst_port, vxlan->cfg.flags,
				      l3mdev_index);
		if (vs && !refcount_inc_not_zero(&vs->refcnt)) {
			rcu_read_unlock();
			return -EBUSY;
		}
		rcu_read_unlock();
	}
	if (!vs)
		vs = vxlan2_socket_create(vxlan->net, ipv6,
					  vxlan->cfg.dst_port,
					  vxlan->cfg.flags, l3mdev_index);
	if (IS_ERR(vs))
		return PTR_ERR(vs);
#if IS_ENABLED(CONFIG_IPV6)
	if (ipv6) {
		rcu_assign_pointer(vxlan->vn6_sock, vs);
		node = &vxlan->hlist6;
	} else
#endif
	{
		rcu_assign_pointer(vxlan->vn4_sock, vs);
		node = &vxlan->hlist4;
	}
	vxlan2_vs_add_dev(vs, vxlan, node);
	return 0;
}

/* vendor 0x102b18 (vxlan_open) socket part: vxlan_sock_add. */
static int vxlan2_sock_add(struct vxlan_dev *vxlan)
{
	bool metadata = vxlan->cfg.flags & VXLAN_F_COLLECT_METADATA;
	bool ipv6 = vxlan->cfg.flags & VXLAN_F_IPV6 || metadata;
	bool ipv4 = !ipv6 || metadata;
	int ret = 0;

	RCU_INIT_POINTER(vxlan->vn4_sock, NULL);
#if IS_ENABLED(CONFIG_IPV6)
	RCU_INIT_POINTER(vxlan->vn6_sock, NULL);
	if (ipv6) {
		ret = vxlan2__sock_add(vxlan, true);
		if (ret < 0 && ret != -EAFNOSUPPORT)
			ipv4 = false;
	}
#endif
	if (ipv4)
		ret = vxlan2__sock_add(vxlan, false);
	if (ret < 0)
		vxlan2_sock_release(vxlan);
	return ret;
}

/* vendor 0x101878: notify NIC drivers about our UDP ports
 * (NETDEV_UDP_TUNNEL_PUSH_INFO / DROP_INFO events). */
static void vxlan2_offload_rx_ports(struct net_device *dev, bool push)
{
	struct vxlan_net *vn = vxlan2_net(dev_net(dev));
	unsigned int i;

	ASSERT_RTNL();

	for (i = 0; i < PORT_HASH_SIZE; ++i) {
		struct vxlan_sock *vs;

		hlist_for_each_entry_rcu(vs, &vn->sock_list[i], hlist) {
			unsigned short type;

			if (vs->flags & VXLAN_F_GPE)
				type = UDP_TUNNEL_TYPE_VXLAN_GPE;
			else
				type = UDP_TUNNEL_TYPE_VXLAN;

			if (push)
				udp_tunnel_push_rx_port(dev, vs->sock, type);
			else
				udp_tunnel_drop_rx_port(dev, vs->sock, type);
		}
	}
}

/* ------------------------------------------------------------------ */
/* IGMP join/leave for multicast groups.				      */
/* vendor 0x102b18/0x103dac (vxlan_open / vxlan_stop).		      */
/* ------------------------------------------------------------------ */

/* vendor 0x102b18 middle part: vxlan_igmp_join */
static int vxlan2_igmp_join(struct vxlan_dev *vxlan, union vxlan_addr *rip,
			    int rifindex)
{
	union vxlan_addr *ip = rip;
	int ifindex = rifindex;
	struct sock *sk;
	int ret = -EINVAL;

	if (!ip)
		ip = &vxlan->cfg.remote_ip;
	if (ifindex == 0)
		ifindex = vxlan->cfg.remote_ifindex;

	if (ip->sa.sa_family == AF_INET) {
		struct vxlan_sock *sock4 = rtnl_dereference(vxlan->vn4_sock);

		if (!sock4)
			return -ENOENT;
		struct ip_mreqn mreq = {
			.imr_multiaddr.s_addr = ip->sin.sin_addr.s_addr,
			.imr_ifindex = ifindex,
		};

		sk = sock4->sock->sk;
		lock_sock(sk);
		/* COMPAT: 6.18 takes a struct ip_mreqn, not (addr, ifindex) */
		ret = ip_mc_join_group(sk, &mreq);
		release_sock(sk);
	}
#if IS_ENABLED(CONFIG_IPV6)
	else {
		struct vxlan_sock *sock6 = rtnl_dereference(vxlan->vn6_sock);

		if (!sock6)
			return -ENOENT;
		sk = sock6->sock->sk;
		lock_sock(sk);
		ret = ipv6_stub->ipv6_sock_mc_join(sk, ifindex,
						  &ip->sin6.sin6_addr);
		release_sock(sk);
	}
#endif
	return ret;
}

/* vendor 0x103dac middle part: vxlan_igmp_leave */
static int vxlan2_igmp_leave(struct vxlan_dev *vxlan, union vxlan_addr *rip,
			     int rifindex)
{
	union vxlan_addr *ip = rip;
	int ifindex = rifindex;
	struct sock *sk;
	int ret = -EINVAL;

	if (!ip)
		ip = &vxlan->cfg.remote_ip;
	if (ifindex == 0)
		ifindex = vxlan->cfg.remote_ifindex;

	if (ip->sa.sa_family == AF_INET) {
		struct vxlan_sock *sock4 = rtnl_dereference(vxlan->vn4_sock);

		if (!sock4)
			return -ENOENT;
		struct ip_mreqn mreq = {
			.imr_multiaddr.s_addr = ip->sin.sin_addr.s_addr,
			.imr_ifindex = ifindex,
		};

		sk = sock4->sock->sk;
		lock_sock(sk);
		/* COMPAT: 6.18 takes a struct ip_mreqn, not (addr, ifindex) */
		ret = ip_mc_leave_group(sk, &mreq);
		release_sock(sk);
	}
#if IS_ENABLED(CONFIG_IPV6)
	else {
		struct vxlan_sock *sock6 = rtnl_dereference(vxlan->vn6_sock);

		if (!sock6)
			return -ENOENT;
		sk = sock6->sock->sk;
		lock_sock(sk);
		ret = ipv6_stub->ipv6_sock_mc_drop(sk, ifindex,
						   &ip->sin6.sin6_addr);
		release_sock(sk);
	}
#endif
	return ret;
}

/* vendor 0x103dac head: vxlan_group_used - check whether another
 * device is still joined to the same group. */
static bool vxlan2_group_used(struct vxlan_net *vn, struct vxlan_dev *dev,
			      __be32 vni, union vxlan_addr *rip,
			      int rifindex)
{
	struct vxlan_dev *vxlan;

	list_for_each_entry(vxlan, &vn->vxlan_list, next) {
		if (vxlan == dev)
			continue;

		if (!netif_running(vxlan->dev))
			continue;

		if (vxlan->cfg.vni != vni)
			continue;

		if (rifindex && vxlan->cfg.remote_ifindex != rifindex)
			continue;

		if (rip && !vxlan2_addr_equal(&vxlan->cfg.remote_ip, rip))
			continue;

		return true;
	}
	return false;
}

/* vendor 0x103dac tail: vxlan_multicast_leave */
static int vxlan2_multicast_leave(struct vxlan_dev *vxlan)
{
	struct vxlan_net *vn = vxlan2_net(vxlan->net);
	int ret = 0;

	if (!vxlan_addr_multicast(&vxlan->cfg.remote_ip))
		goto out;

	/* See if this group is still in use by other devices */
	if (vxlan2_group_used(vn, vxlan, vxlan->cfg.vni,
			      &vxlan->cfg.remote_ip,
			      vxlan->cfg.remote_ifindex))
		goto out;

	ret = vxlan2_igmp_leave(vxlan, &vxlan->cfg.remote_ip,
				vxlan->cfg.remote_ifindex);
	if (ret == -EADDRNOTAVAIL)
		ret = 0;
out:
	return ret;
}

/* vendor 0x102b18 tail: vxlan_multicast_join */
static int vxlan2_multicast_join(struct vxlan_dev *vxlan)
{
	int ret = 0;

	if (vxlan_addr_multicast(&vxlan->cfg.remote_ip))
		ret = vxlan2_igmp_join(vxlan, &vxlan->cfg.remote_ip,
				       vxlan->cfg.remote_ifindex);
	return ret;
}

/* ------------------------------------------------------------------ */
/* Device lifecycle						      */
/* ------------------------------------------------------------------ */

/* vendor 0x100ff8: vxlan_init */
static int vxlan2_init(struct net_device *dev)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	int err;

	err = rhashtable_init(&vxlan->fdb_hash_tbl, &vxlan2_fdb_rht_params);
	if (err)
		return err;

	err = gro_cells_init(&vxlan->gro_cells, dev);
	if (err)
		goto err_rhashtable_destroy;

	/* The vendor allocated dev->pcpu_stats (0x20 bytes per cpu) here;
	 * on 6.18 the core allocates them from dev->pcpu_stat_type. */
	return 0;

err_rhashtable_destroy:
	rhashtable_destroy(&vxlan->fdb_hash_tbl);
	return err;
}

/* vendor 0x1040c0: vxlan_uninit - remove the all-zeros default entry
 * (vendor looked it up at hash of all-zeros-mac + vni) and free the
 * per-cpu statistics. */
static void vxlan2_uninit(struct net_device *dev)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct vxlan2_fdb *f;

	gro_cells_destroy(&vxlan->gro_cells);

	spin_lock_bh(&vxlan->hash_lock);
	f = vxlan2_find_mac(vxlan, all_zeros_mac, vxlan->cfg.vni);
	if (f)
		vxlan2_fdb_destroy(vxlan, f, true, false);
	spin_unlock_bh(&vxlan->hash_lock);

	rhashtable_destroy(&vxlan->fdb_hash_tbl);
}

/* vendor 0x104148: vxlan_cleanup - FDB ageing timer. */
static void vxlan2_cleanup(struct timer_list *t)
{
	struct vxlan_dev *vxlan = container_of(t, struct vxlan_dev, age_timer);
	unsigned long next_timer = jiffies + FDB_AGE_INTERVAL;
	struct vxlan2_fdb *f;

	if (!netif_running(vxlan->dev))
		return;

	/*
	 * ADAPTED: 6.18 has no rhashtable_for_each_entry_rcu().  Upstream
	 * vxlan walks the per-device fdb_list hlist under RCU, which is what
	 * the vendor pseudocode did through the hash table; this module keeps
	 * the same fdb_node list, so that walk is used here.
	 */
	rcu_read_lock();
	hlist_for_each_entry_rcu(f, &vxlan->fdb_list, fdb_node) {
		unsigned long timeout;

		if (f->state & (NUD_PERMANENT | NUD_NOARP))
			continue;
		if (f->flags & NTF_EXT_LEARNED)
			continue;

		timeout = READ_ONCE(f->updated) + vxlan->cfg.age_interval * HZ;
		if (time_before_eq(timeout, jiffies)) {
			/* VNI 0 is the default destination; drop it only
			 * when the device is being deleted (vxlan2_uninit). */
			if (is_zero_ether_addr(f->key.eth_addr) &&
			    f->key.vni == vxlan->cfg.vni)
				continue;

			spin_lock(&vxlan->hash_lock);
			if (!hlist_unhashed(&f->fdb_node)) {
				f->state = NUD_STALE;
				vxlan2_fdb_destroy(vxlan, f, true, true);
			}
			spin_unlock(&vxlan->hash_lock);
		} else if (time_before(timeout, next_timer)) {
			next_timer = timeout;
		}
	}
	rcu_read_unlock();

	mod_timer(&vxlan->age_timer, next_timer);
}

/* vendor 0x102b18: vxlan_open. */
static int vxlan2_open(struct net_device *dev)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	int ret;

	ret = vxlan2_sock_add(vxlan);
	if (ret < 0)
		return ret;

	ret = vxlan2_multicast_join(vxlan);
	if (ret) {
		vxlan2_sock_release(vxlan);
		return ret;
	}

	if (vxlan->cfg.age_interval)
		mod_timer(&vxlan->age_timer, jiffies + FDB_AGE_INTERVAL);

	return ret;
}

/* vendor 0x103dac: vxlan_stop. */
static int vxlan2_stop(struct net_device *dev)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	int ret;

	ret = vxlan2_multicast_leave(vxlan);

	timer_delete_sync(&vxlan->age_timer);

	vxlan2_fdb_flush(vxlan, false);
	vxlan2_sock_release(vxlan);

	return ret;
}

/* vendor 0x103f68: vxlan_dellink. */
static void vxlan2_dellink(struct net_device *dev, struct list_head *head)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);

	vxlan2_fdb_flush(vxlan, true);

	/* COMPAT: the vendor poisoned the raw list pointers of its 5.6
	 * list node.  6.18 stores a plain struct list_head here, so
	 * list_del() (which already poisons for DEBUG_LIST) is used. */
	list_del(&vxlan->next);

	unregister_netdevice_queue(dev, head);

	if (vxlan->default_dst.remote_dev)
		netdev_upper_dev_unlink(vxlan->default_dst.remote_dev, dev);
}

/* vendor 0x100bd8: vxlan_change_mtu. */
static int vxlan2_change_mtu(struct net_device *dev, int new_mtu)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct net_device *lowerdev;
	int max_mtu = ETH_MAX_MTU;

	lowerdev = __dev_get_by_index(vxlan->net, vxlan->cfg.remote_ifindex);
	if (lowerdev)
		max_mtu = lowerdev->mtu - vxlan_headroom(vxlan->cfg.flags);

	if (new_mtu < ETH_MIN_MTU)
		return -EINVAL;
	if (new_mtu > max_mtu)
		return -EINVAL;

	dev->mtu = new_mtu;
	return 0;
}

/* vendor 0x100678: vxlan_set_multicast_list (no-op). */
static void vxlan2_set_multicast_list(struct net_device *dev)
{
}

/* vendor 0x106ee0: vxlan_fill_metadata_dst. */
static int vxlan2_fill_metadata_dst(struct net_device *dev, struct sk_buff *skb)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct ip_tunnel_info *info = skb_tunnel_info(skb);
	const struct vxlan_config *conf = &vxlan->cfg;
	bool use_cache = ip_tunnel_dst_cache_usable(skb, info);
	struct dst_entry *ndst;
	__be16 src_port;

	if (ip_tunnel_info_af(info) == AF_INET) {
		struct rtable *rt;

		if (!use_cache)
			dst_cache_reset(&info->dst_cache);
		src_port = udp_flow_src_port(dev_net(dev), skb,
					     conf->port_min,
					     conf->port_max, true);
		__be32 saddr = info->key.u.ipv4.src;

		rt = vxlan2_route4(vxlan, info->key.u.ipv4.dst,
				   info->key.tos, 0, skb->mark,
				   vxlan->cfg.saddr.sin.sin_addr.s_addr,
				   src_port, conf->dst_port,
				   use_cache ? &info->dst_cache : NULL,
				   &saddr);
		if (IS_ERR(rt))
			return PTR_ERR(rt);
		/* COMPAT: 6.18 has no rt->rt_src; vxlan2_route4() reports the
		 * selected source address through its fl4 out-parameter. */
		info->key.u.ipv4.src = saddr;
		ndst = &rt->dst;
	} else {
		struct in6_addr saddr6;

		if (!use_cache)
			dst_cache_reset(&info->dst_cache);
		src_port = udp_flow_src_port(dev_net(dev), skb,
					     conf->port_min,
					     conf->port_max, true);
		ndst = vxlan2_route6(vxlan, &info->key.u.ipv6.dst,
				     info->key.tos, 0, skb->mark,
				     info->key.label, &saddr6,
				     src_port, conf->dst_port,
				     use_cache ? &info->dst_cache : NULL);
		if (IS_ERR(ndst))
			return PTR_ERR(ndst);
		info->key.u.ipv6.src = saddr6;
	}

	info->key.tp_src = src_port;
	info->key.tp_dst = conf->dst_port;

	dst_release(ndst);
	return 0;
}

const struct net_device_ops vxlan2_netdev_ops = {
	.ndo_init		= vxlan2_init,
	.ndo_uninit		= vxlan2_uninit,
	.ndo_open		= vxlan2_open,
	.ndo_stop		= vxlan2_stop,
	.ndo_start_xmit		= vxlan2_xmit,
	.ndo_set_rx_mode	= vxlan2_set_multicast_list,
	.ndo_change_mtu		= vxlan2_change_mtu,
	.ndo_fill_metadata_dst	= vxlan2_fill_metadata_dst,
};

/* ------------------------------------------------------------------ */
/* ethtool ops (vendor 0x1011cc get_drvinfo, 0x101190
 * get_link_ksettings).						      */
/* ------------------------------------------------------------------ */

static void vxlan2_get_drvinfo(struct net_device *dev,
			       struct ethtool_drvinfo *drvinfo)
{
	strscpy(drvinfo->version, VXLAN2_VERSION, sizeof(drvinfo->version));
	strscpy(drvinfo->driver, "vxlan", sizeof(drvinfo->driver));
}

static int vxlan2_get_link_ksettings(struct net_device *dev,
				     struct ethtool_link_ksettings *cmd)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct net_device *lowerdev;

	lowerdev = __dev_get_by_index(vxlan->net, vxlan->cfg.remote_ifindex);
	if (!lowerdev) {
		cmd->base.speed		= SPEED_UNKNOWN;
		cmd->base.duplex	= DUPLEX_UNKNOWN;
		return 0;
	}

	return __ethtool_get_link_ksettings(lowerdev, cmd);
}

static const struct ethtool_ops vxlan2_ethtool_ops = {
	.get_drvinfo		= vxlan2_get_drvinfo,
	.get_link_ksettings	= vxlan2_get_link_ksettings,
};

static const struct ethtool_ops vxlan2_gpe_ethtool_ops = {
	.get_drvinfo		= vxlan2_get_drvinfo,
};

static struct device_type vxlan2_type = {
	.name = "vxlan",
};

/* vendor 0x101088: vxlan_setup. */
static void vxlan2_setup(struct net_device *dev)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);

	eth_hw_addr_random(dev);
	ether_setup(dev);

	dev->needs_free_netdev = true;
	SET_NETDEV_DEVTYPE(dev, &vxlan2_type);

	dev->features	|= NETIF_F_SG | NETIF_F_HW_CSUM | NETIF_F_FRAGLIST;
	dev->features	|= NETIF_F_RXCSUM;
	dev->features	|= NETIF_F_GSO_SOFTWARE;

	dev->vlan_features = dev->features;
	dev->hw_features |= NETIF_F_SG | NETIF_F_HW_CSUM | NETIF_F_FRAGLIST;
	dev->hw_features |= NETIF_F_RXCSUM;
	dev->hw_features |= NETIF_F_GSO_SOFTWARE;
	netif_keep_dst(dev);
	dev->priv_flags |= IFF_NO_QUEUE;
	dev->change_proto_down = true;
	dev->lltx = true;

	/* MTU range: 68 - 65535 */
	dev->min_mtu = ETH_MIN_MTU;
	dev->max_mtu = ETH_MAX_MTU;

	/* Vendor selected between the two ethtool ops tables in
	 * vxlan_configure (0x10068c): GPE devices have no link settings. */
	dev->ethtool_ops = &vxlan2_ethtool_ops;

	dev->netdev_ops = &vxlan2_netdev_ops;

	dev->pcpu_stat_type = NETDEV_PCPU_STAT_DSTATS;
	INIT_LIST_HEAD(&vxlan->next);
	spin_lock_init(&vxlan->hash_lock);

	timer_setup(&vxlan->age_timer, vxlan2_cleanup, TIMER_DEFERRABLE);

	vxlan->dev = dev;
}

/* ------------------------------------------------------------------ */
/* rtnetlink link configuration					      */
/* vendor 0x100a08 validate, 0x102e40 nl2conf, 0x1008ec nl2flag,     */
/* 0x1027f0 config_validate, 0x10068c configure, 0x1055c8 fill_info. */
/* ------------------------------------------------------------------ */

static const struct nla_policy vxlan2_policy[IFLA_VXLAN_MAX + 1] = {
	[IFLA_VXLAN_ID]		= { .type = NLA_U32 },
	[IFLA_VXLAN_GROUP]	= { .type = NLA_BINARY,
				    .len = sizeof_field(struct in_addr, s_addr) },
	[IFLA_VXLAN_GROUP6]	= { .type = NLA_BINARY,
				    .len = sizeof(struct in6_addr) },
	[IFLA_VXLAN_LINK]	= { .type = NLA_U32 },
	[IFLA_VXLAN_LOCAL]	= { .type = NLA_BINARY,
				    .len = sizeof_field(struct in_addr, s_addr) },
	[IFLA_VXLAN_LOCAL6]	= { .type = NLA_BINARY,
				    .len = sizeof(struct in6_addr) },
	[IFLA_VXLAN_TOS]	= { .type = NLA_U8 },
	[IFLA_VXLAN_TTL]	= { .type = NLA_U8 },
	[IFLA_VXLAN_LABEL]	= { .type = NLA_U32 },
	[IFLA_VXLAN_LEARNING]	= { .type = NLA_U8 },
	[IFLA_VXLAN_AGEING]	= { .type = NLA_U32 },
	[IFLA_VXLAN_LIMIT]	= { .type = NLA_U32 },
	[IFLA_VXLAN_PORT_RANGE] = { .type = NLA_BINARY,
				    .len = sizeof(struct ifla_vxlan_port_range) },
	[IFLA_VXLAN_PROXY]	= { .type = NLA_U8 },
	[IFLA_VXLAN_RSC]	= { .type = NLA_U8 },
	[IFLA_VXLAN_L2MISS]	= { .type = NLA_U8 },
	[IFLA_VXLAN_L3MISS]	= { .type = NLA_U8 },
	[IFLA_VXLAN_COLLECT_METADATA] = { .type = NLA_U8 },
	[IFLA_VXLAN_PORT]	= { .type = NLA_U16 },
	[IFLA_VXLAN_UDP_CSUM]	= { .type = NLA_U8 },
	[IFLA_VXLAN_UDP_ZERO_CSUM6_TX]	= { .type = NLA_U8 },
	[IFLA_VXLAN_UDP_ZERO_CSUM6_RX]	= { .type = NLA_U8 },
	[IFLA_VXLAN_REMCSUM_TX]	= { .type = NLA_U8 },
	[IFLA_VXLAN_REMCSUM_RX]	= { .type = NLA_U8 },
	[IFLA_VXLAN_GBP]	= { .type = NLA_FLAG, },
	[IFLA_VXLAN_GPE]	= { .type = NLA_FLAG, },
	[IFLA_VXLAN_REMCSUM_NOPARTIAL]	= { .type = NLA_FLAG },
	[IFLA_VXLAN_DF]		= { .type = NLA_U8 },
	[IFLA_VXLAN_TTL_INHERIT]	= { .type = NLA_FLAG },
	[IFLA_VXLAN_LOCALBYPASS]	= { .type = NLA_U8 },
};

/* vendor 0x100a08: vxlan_validate. */
static int vxlan2_validate(struct nlattr *tb[], struct nlattr *data[],
			   struct netlink_ext_ack *extack)
{
	if (tb[IFLA_ADDRESS]) {
		if (nla_len(tb[IFLA_ADDRESS]) != ETH_ALEN) {
			NL_SET_ERR_MSG_ATTR(extack, tb[IFLA_ADDRESS],
					    "Provided link layer address is not Ethernet");
			return -EINVAL;
		}

		if (!is_valid_ether_addr(nla_data(tb[IFLA_ADDRESS]))) {
			NL_SET_ERR_MSG_ATTR(extack, tb[IFLA_ADDRESS],
					    "Provided Ethernet address is not unicast");
			return -EADDRNOTAVAIL;
		}
	}

	if (data[IFLA_VXLAN_ID]) {
		__u32 vni = nla_get_u32(data[IFLA_VXLAN_ID]);

		if (vni >= VXLAN_N_VID) {
			NL_SET_ERR_MSG_ATTR(extack, data[IFLA_VXLAN_ID],
					    "VXLAN ID must be lower than 16777216");
			return -ERANGE;
		}
	}

	if (data[IFLA_MTU]) {
		u32 mtu = nla_get_u32(data[IFLA_MTU]);

		if (mtu < ETH_MIN_MTU || mtu > ETH_MAX_MTU) {
			NL_SET_ERR_MSG_ATTR(extack, data[IFLA_MTU],
					    "MTU must be between 68 and 65535");
			return -EINVAL;
		}
	}

	if (data[IFLA_VXLAN_PORT_RANGE]) {
		const struct ifla_vxlan_port_range *p
			= nla_data(data[IFLA_VXLAN_PORT_RANGE]);

		if (ntohs(p->low) > ntohs(p->high)) {
			NL_SET_ERR_MSG_ATTR(extack,
					    data[IFLA_VXLAN_PORT_RANGE],
					    "Invalid source port range");
			return -EINVAL;
		}
	}

	if (data[IFLA_VXLAN_DF]) {
		enum ifla_vxlan_df df = nla_get_u8(data[IFLA_VXLAN_DF]);

		if (df < 0 || df > VXLAN_DF_MAX) {
			NL_SET_ERR_MSG_ATTR(extack, data[IFLA_VXLAN_DF],
					    "Invalid DF attribute");
			return -EINVAL;
		}
	}

	return 0;
}

/* vendor 0x1008ec: vxlan_nl2flag.  The vendor rejects any flag change
 * on changelink when the flag is not already set; the vendor error
 * strings are prefixed "vxlan2: " by vxlan_flag_attr_error(). */
static int vxlan2_nl2flag(struct vxlan_config *conf, struct nlattr *data[],
			  __u32 attr, u32 flag, bool changelink,
			  struct netlink_ext_ack *extack)
{
	if (!data[attr])
		return 0;

	if (changelink && !(conf->flags & flag)) {
		vxlan_flag_attr_error(attr, extack);
		return -EOPNOTSUPP;
	}

	if (vxlan2_policy[attr].type == NLA_FLAG ||
	    nla_get_u8(data[attr]))
		conf->flags |= flag;
	else
		conf->flags &= ~flag;

	return 0;
}

/* vendor 0x102e40: vxlan_nl2conf - translate IFLA_VXLAN_* attributes
 * into struct vxlan_config. */
static int vxlan2_nl2conf(struct nlattr *tb[], struct nlattr *data[],
			  struct vxlan_config *conf,
			  const struct vxlan_config *old_conf,
			  int changelink,
			  struct netlink_ext_ack *extack)
{
	int err;

	memset(conf, 0, sizeof(*conf));
	if (changelink)
		memcpy(conf, old_conf, sizeof(*conf));

	if (data[IFLA_VXLAN_ID]) {
		__u32 vni = nla_get_u32(data[IFLA_VXLAN_ID]);

		if (changelink && vni != conf->vni) {
			NL_SET_ERR_MSG_ATTR(extack, data[IFLA_VXLAN_ID],
					    "Cannot change VNI");
			return -EOPNOTSUPP;
		}
		conf->vni = vni;
	}

	if (data[IFLA_VXLAN_GROUP]) {
		if (changelink &&
		    conf->remote_ip.sa.sa_family != AF_INET) {
			NL_SET_ERR_MSG_ATTR(extack, data[IFLA_VXLAN_GROUP],
					    "New group address family does not match old group");
			return -EOPNOTSUPP;
		}
		conf->remote_ip.sin.sin_addr.s_addr =
			nla_get_in_addr(data[IFLA_VXLAN_GROUP]);
		conf->remote_ip.sa.sa_family = AF_INET;
	} else if (data[IFLA_VXLAN_GROUP6]) {
		if (changelink &&
		    conf->remote_ip.sa.sa_family != AF_INET6) {
			NL_SET_ERR_MSG_ATTR(extack, data[IFLA_VXLAN_GROUP6],
					    "New group address family does not match old group");
			return -EOPNOTSUPP;
		}
		conf->remote_ip.sin6.sin6_addr =
			nla_get_in6_addr(data[IFLA_VXLAN_GROUP6]);
		conf->remote_ip.sa.sa_family = AF_INET6;
	}

	if (data[IFLA_VXLAN_LOCAL]) {
		if (changelink && conf->saddr.sa.sa_family != AF_INET) {
			NL_SET_ERR_MSG_ATTR(extack, data[IFLA_VXLAN_LOCAL],
					    "New local address family does not match old");
			return -EOPNOTSUPP;
		}
		conf->saddr.sin.sin_addr.s_addr =
			nla_get_in_addr(data[IFLA_VXLAN_LOCAL]);
		conf->saddr.sa.sa_family = AF_INET;
	} else if (data[IFLA_VXLAN_LOCAL6]) {
		if (changelink && conf->saddr.sa.sa_family != AF_INET6) {
			NL_SET_ERR_MSG_ATTR(extack, data[IFLA_VXLAN_LOCAL6],
					    "New local address family does not match old");
			return -EOPNOTSUPP;
		}
		conf->saddr.sin6.sin6_addr =
			nla_get_in6_addr(data[IFLA_VXLAN_LOCAL6]);
		conf->saddr.sa.sa_family = AF_INET6;
	}

	if (data[IFLA_VXLAN_LINK])
		conf->remote_ifindex = nla_get_u32(data[IFLA_VXLAN_LINK]);

	if (data[IFLA_VXLAN_LEARNING]) {
		err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_LEARNING,
				     VXLAN_F_LEARN, changelink, extack);
		if (err)
			return err;
	} else if (!changelink) {
		/* default to learn on a new device */
		conf->flags |= VXLAN_F_LEARN;
	}

	if (data[IFLA_VXLAN_AGEING])
		conf->age_interval = nla_get_u32(data[IFLA_VXLAN_AGEING]);

	if (data[IFLA_VXLAN_LIMIT])
		conf->addrmax = nla_get_u32(data[IFLA_VXLAN_LIMIT]);

	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_PROXY, VXLAN_F_PROXY,
			     changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_RSC, VXLAN_F_RSC,
			     changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_L2MISS, VXLAN_F_L2MISS,
			     changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_L3MISS, VXLAN_F_L3MISS,
			     changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_COLLECT_METADATA,
			     VXLAN_F_COLLECT_METADATA, changelink, extack);
	if (err)
		return err;

	if (data[IFLA_VXLAN_PORT_RANGE]) {
		const struct ifla_vxlan_port_range *p
			= nla_data(data[IFLA_VXLAN_PORT_RANGE]);

		if (changelink) {
			NL_SET_ERR_MSG(extack, "Cannot change port range");
			return -EOPNOTSUPP;
		}
		conf->port_min = ntohs(p->low);
		conf->port_max = ntohs(p->high);
	}

	if (data[IFLA_VXLAN_PORT]) {
		if (changelink) {
			NL_SET_ERR_MSG(extack, "Cannot change port");
			return -EOPNOTSUPP;
		}
		conf->dst_port = nla_get_u16(data[IFLA_VXLAN_PORT]);
	}

	if (data[IFLA_VXLAN_UDP_CSUM]) {
		if (changelink) {
			NL_SET_ERR_MSG(extack, "Cannot change UDP_CSUM flag");
			return -EOPNOTSUPP;
		}
		if (!nla_get_u8(data[IFLA_VXLAN_UDP_CSUM]))
			conf->flags |= VXLAN_F_UDP_ZERO_CSUM_TX;
	}

	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_UDP_ZERO_CSUM6_TX,
			     VXLAN_F_UDP_ZERO_CSUM6_TX, changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_UDP_ZERO_CSUM6_RX,
			     VXLAN_F_UDP_ZERO_CSUM6_RX, changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_REMCSUM_TX,
			     VXLAN_F_REMCSUM_TX, changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_REMCSUM_RX,
			     VXLAN_F_REMCSUM_RX, changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_GBP, VXLAN_F_GBP,
			     changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_REMCSUM_NOPARTIAL,
			     VXLAN_F_REMCSUM_NOPARTIAL, changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_GPE, VXLAN_F_GPE,
			     changelink, extack);
	if (err)
		return err;
	err = vxlan2_nl2flag(conf, data, IFLA_VXLAN_TTL_INHERIT,
			     VXLAN_F_TTL_INHERIT, changelink, extack);
	if (err)
		return err;

	if (data[IFLA_VXLAN_DF]) {
		if (changelink) {
			NL_SET_ERR_MSG(extack, "Cannot change DF flag");
			return -EOPNOTSUPP;
		}
		conf->df = nla_get_u8(data[IFLA_VXLAN_DF]);
	}

	/* vendor: IFLA_VXLAN_LOCALBYPASS maps to a bool in the vendor's
	 * struct vxlan_config (cfg+0x6c); here it is the VXLAN_F_LOCALBYPASS
	 * flag.  Default off - the vendor requires it for the fast path. */
	if (data[IFLA_VXLAN_LOCALBYPASS]) {
		if (nla_get_u8(data[IFLA_VXLAN_LOCALBYPASS]))
			conf->flags |= VXLAN_F_LOCALBYPASS;
		else
			conf->flags &= ~VXLAN_F_LOCALBYPASS;
	}

	if (data[IFLA_VXLAN_TTL])
		conf->ttl = nla_get_u8(data[IFLA_VXLAN_TTL]);

	if (data[IFLA_VXLAN_TOS])
		conf->tos = nla_get_u8(data[IFLA_VXLAN_TOS]);

	if (data[IFLA_VXLAN_LABEL])
		conf->label = nla_get_u32(data[IFLA_VXLAN_LABEL]) &
			      IPV6_FLOWLABEL_MASK;

	if (tb[IFLA_MTU]) {
		if (changelink) {
			NL_SET_ERR_MSG(extack, "Cannot change mtu");
			return -EOPNOTSUPP;
		}
		conf->mtu = nla_get_u32(tb[IFLA_MTU]);
	}

	return 0;
}

/* ------------------------------------------------------------------ */
/* Configuration validation and device configuration		      */
/* vendor 0x1027f0 config_validate, 0x10068c configure.		      */
/* ------------------------------------------------------------------ */

/* vendor 0x1027f0: vxlan_config_validate. */
static int vxlan2_config_validate(struct net *src_net, struct vxlan_config *conf,
				  struct net_device **lower,
				  struct vxlan_dev *old,
				  struct netlink_ext_ack *extack)
{
	struct vxlan_net *vn = vxlan2_net(src_net);
	bool use_ipv6 = false;

	if (conf->flags & VXLAN_F_GPE) {
		/* For now, allow GPE only together with COLLECT
		 * METADATA. */
		if ((conf->flags & ~VXLAN_F_ALLOWED_GPE) ||
		    !(conf->flags & VXLAN_F_COLLECT_METADATA)) {
			NL_SET_ERR_MSG(extack,
				       "VXLAN GPE does not support this combination of attributes");
			return -EINVAL;
		}
	}

	if (!conf->remote_ip.sa.sa_family && !conf->saddr.sa.sa_family) {
		/* Unless IPv6 is explicitly requested, assume IPv4 */
		conf->remote_ip.sa.sa_family = AF_INET;
		conf->saddr.sa.sa_family = AF_INET;
	} else if (!conf->remote_ip.sa.sa_family) {
		conf->remote_ip.sa.sa_family = conf->saddr.sa.sa_family;
	} else if (!conf->saddr.sa.sa_family) {
		conf->saddr.sa.sa_family = conf->remote_ip.sa.sa_family;
	}

	if (conf->saddr.sa.sa_family != conf->remote_ip.sa.sa_family) {
		NL_SET_ERR_MSG(extack,
			       "Local and remote address must be from the same family");
		return -EINVAL;
	}

	if (vxlan_addr_multicast(&conf->saddr)) {
		NL_SET_ERR_MSG(extack, "Local address cannot be multicast");
		return -EINVAL;
	}

	if (conf->saddr.sa.sa_family == AF_INET6) {
		if (!IS_ENABLED(CONFIG_IPV6)) {
			NL_SET_ERR_MSG(extack,
				       "IPv6 support not enabled in the kernel");
			return -EPFNOSUPPORT;
		}
		use_ipv6 = true;
	}

	/* vendor 0x1027f0: set VXLAN_F_IPV6 whenever the remote address
	 * family is IPv6. */
	if (use_ipv6 || conf->remote_ip.sa.sa_family == AF_INET6)
		conf->flags |= VXLAN_F_IPV6;

	if (!conf->dst_port) {
		if (conf->flags & VXLAN_F_GPE)
			conf->dst_port = htons(IANA_VXLAN_GPE_UDP_PORT);
		else
			conf->dst_port = htons(IANA_VXLAN_UDP_PORT);
	}

	if (!conf->vni && !use_ipv6 &&
	    !(conf->flags & VXLAN_F_COLLECT_METADATA)) {
		/* Unless IPv6 is explicitly requested, require a VNI. */
		NL_SET_ERR_MSG(extack,
			       "Required attributes not provided to perform the operation");
		return -EINVAL;
	}

	if (conf->remote_ip.sa.sa_family == AF_INET6 &&
	    ipv6_addr_type(&conf->remote_ip.sin6.sin6_addr) &
	    IPV6_ADDR_LINKLOCAL) {
		if (!conf->remote_ifindex) {
			NL_SET_ERR_MSG(extack,
				       "Local interface required for link-local local/remote addresses");
			return -EINVAL;
		}
		conf->flags |= VXLAN_F_IPV6_LINKLOCAL;
	}

	if (conf->label && !use_ipv6) {
		NL_SET_ERR_MSG(extack,
			       "Label attribute only applies to IPv6 VXLAN devices");
		return -EINVAL;
	}

	if (conf->remote_ifindex) {
		struct net_device *lowerdev;

		lowerdev = __dev_get_by_index(src_net, conf->remote_ifindex);
		if (!lowerdev) {
			NL_SET_ERR_MSG(extack,
				       "Invalid local interface, device not found");
			return -ENODEV;
		}
		*lower = lowerdev;
	} else {
		if (!vxlan_addr_any(&conf->remote_ip) &&
		    vxlan_addr_multicast(&conf->remote_ip)) {
			NL_SET_ERR_MSG(extack,
				       "Local interface required for multicast remote destination");
			return -EINVAL;
		}
		*lower = NULL;
	}

	if (!conf->age_interval)
		conf->age_interval = FDB_AGE_DEFAULT;

	/* VNI collision check across the namespace
	 * (vendor: "A VXLAN device with the specified VNI already exists"). */
	if (conf->vni) {
		struct vxlan_dev *tmp;

		list_for_each_entry(tmp, &vn->vxlan_list, next) {
			if (old && tmp == old)
				continue;
			if (tmp->cfg.vni != conf->vni)
				continue;
			if (tmp->cfg.dst_port != conf->dst_port)
				continue;
			if ((tmp->cfg.flags & (VXLAN_F_RCV_FLAGS | VXLAN_F_IPV6)) !=
			    (conf->flags & (VXLAN_F_RCV_FLAGS | VXLAN_F_IPV6)))
				continue;
			if ((conf->flags & VXLAN_F_IPV6_LINKLOCAL) &&
			    tmp->cfg.remote_ifindex != conf->remote_ifindex)
				continue;

			NL_SET_ERR_MSG(extack,
				       "A VXLAN device with the specified VNI already exists");
			return -EEXIST;
		}
	}

	return 0;
}

/* vendor 0x10068c: vxlan_dev_configure. */
/* vendor 0x10068c (vxlan_configure): apply a validated configuration to
 * the device, maintaining default_dst, headroom and MTU like the vendor
 * (vendor copies the lower device's l2mtu/mplsmtu, dev+0x6e8/0x6ec). */
static int vxlan2_configure(struct net *net, struct net_device *dev,
			     struct vxlan_config *conf, bool changelink,
			     struct net_device *old_dev,
			     struct netlink_ext_ack *extack)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct net_device *lowerdev = NULL;
	struct vxlan_rdst *dst = &vxlan->default_dst;
	unsigned short needed_headroom = ETH_HLEN;
	int max_mtu = ETH_MAX_MTU;
	u32 flags = conf->flags;
	int err;

	err = vxlan2_config_validate(net, conf, &lowerdev,
				      changelink ? vxlan : NULL, extack);
	if (err)
		return err;

	if (!changelink) {
		if (flags & VXLAN_F_GPE) {
			/* GPE: plain IP device (vendor 0x10068c GPE
			 * branch: dev type NONE, addr_len 0, plain IP
			 * ethtool ops). */
			dev->type = ARPHRD_NONE;
			dev->hard_header_len = 0;
			dev->addr_len = 0;
			dev->flags &= ~(IFF_BROADCAST | IFF_MULTICAST);
			dev->ethtool_ops = &vxlan2_gpe_ethtool_ops;
		} else {
			dev->ethtool_ops = &vxlan2_ethtool_ops;
		}

		if (conf->mtu)
			dev->mtu = conf->mtu;

		vxlan->net = net;
	}

	dst->remote_vni = conf->vni;
	memcpy(&dst->remote_ip, &conf->remote_ip, sizeof(conf->remote_ip));

	if (lowerdev) {
		dst->remote_ifindex = conf->remote_ifindex;

		needed_headroom = lowerdev->hard_header_len;
		needed_headroom += lowerdev->needed_headroom;
		dev->needed_tailroom = lowerdev->needed_tailroom;

		/* RouterOS: the l3/l2 MTU pair of the lower device is
		 * inherited by the tunnel. */
		dev->l2mtu = lowerdev->l2mtu;
		dev->mplsmtu = lowerdev->mplsmtu;

		max_mtu = lowerdev->mtu - vxlan_headroom(flags);
		if (max_mtu < ETH_MIN_MTU)
			max_mtu = ETH_MIN_MTU;

		if (!changelink && !conf->mtu)
			dev->mtu = max_mtu;
	}

	if (dev->mtu > max_mtu)
		dev->mtu = max_mtu;

	if (flags & VXLAN_F_COLLECT_METADATA)
		flags |= VXLAN_F_IPV6;
	needed_headroom += vxlan_headroom(flags);
	dev->needed_headroom = needed_headroom;

	memcpy(&vxlan->cfg, conf, sizeof(*conf));
	return 0;
}

/* ------------------------------------------------------------------ */
/* rtnl link ops: newlink/changelink/dellink/fill_info		      */
/* vendor 0x1051f0 newlink, 0x104fa0 register, 0x1046c8 changelink,  */
/* 0x1055c8 fill_info, 0x10067c get_size, 0x100684 get_link_net,     */
/* 0x10524c dev_create.					      */
/* ------------------------------------------------------------------ */

/* vendor 0x104fa0: configure + register + upper link + default remote
 * (all-zeros MAC) FDB entry. */
static int vxlan2_dev_register(struct net *net, struct net_device *dev,
			       struct vxlan_config *conf,
			       struct netlink_ext_ack *extack)
{
	struct vxlan_net *vn = vxlan2_net(net);
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct net_device *remote_dev = NULL;
	struct vxlan_rdst *dst;
	int err;

	dst = &vxlan->default_dst;
	err = vxlan2_configure(net, dev, conf, false, NULL, extack);
	if (err)
		return err;

	err = register_netdevice(dev);
	if (err)
		return err;

	if (dst->remote_ifindex) {
		remote_dev = __dev_get_by_index(net, dst->remote_ifindex);
		if (!remote_dev) {
			err = -ENODEV;
			goto unregister;
		}

		err = netdev_upper_dev_link(remote_dev, dev, extack);
		if (err)
			goto unregister;

		dst->remote_dev = remote_dev;
	}

	err = rtnl_configure_link(dev, NULL, 0, NULL);
	if (err < 0)
		goto unlink;

	/* create an fdb entry for a valid default destination */
	if (!vxlan_addr_any(&dst->remote_ip)) {
		spin_lock_bh(&vxlan->hash_lock);
		err = vxlan2_fdb_update(vxlan, all_zeros_mac,
				       &dst->remote_ip,
				       NUD_REACHABLE | NUD_PERMANENT,
				       NLM_F_EXCL | NLM_F_CREATE,
				       vxlan->cfg.dst_port,
				       dst->remote_vni,
				       dst->remote_vni,
				       dst->remote_ifindex,
				       NTF_SELF, 0, true, extack);
		spin_unlock_bh(&vxlan->hash_lock);
		if (err)
			goto unlink;
	}

	list_add(&vxlan->next, &vn->vxlan_list);

	return 0;

unlink:
	if (remote_dev)
		netdev_upper_dev_unlink(remote_dev, dev);
unregister:
	unregister_netdevice(dev);
	return err;
}

/* vendor 0x1051f0: vxlan_newlink. */
static int vxlan2_newlink(struct net_device *dev,
			  struct rtnl_newlink_params *params,
			  struct netlink_ext_ack *extack)
{
	struct nlattr **data = params->data;
	struct nlattr **tb = params->tb;
	struct vxlan_config conf;
	int err;

	err = vxlan2_nl2conf(tb, data, &conf, NULL, 0, extack);
	if (err)
		return err;

	return vxlan2_dev_register(params->src_net, dev, &conf, extack);
}

/* vendor 0x1046c8: vxlan_changelink. */
static int vxlan2_changelink(struct net_device *dev, struct nlattr *tb[],
			     struct nlattr *data[],
			     struct netlink_ext_ack *extack)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	bool rem_ip_changed;
	struct net_device *lowerdev;
	struct vxlan_config conf;
	struct vxlan_rdst *dst;
	int err;

	dst = &vxlan->default_dst;
	err = vxlan2_nl2conf(tb, data, &conf, &vxlan->cfg, 1, extack);
	if (err)
		return err;

	err = vxlan2_config_validate(vxlan->net, &conf, &lowerdev,
				      vxlan, extack);
	if (err)
		return err;

	if (dst->remote_dev == lowerdev)
		lowerdev = NULL;

	err = netdev_adjacent_change_prepare(dst->remote_dev, lowerdev, dev,
					     extack);
	if (err)
		return err;

	rem_ip_changed = !vxlan2_addr_equal(&conf.remote_ip, &dst->remote_ip);

	/* handle default dst entry (vendor 0x1046c8 middle part) */
	if (rem_ip_changed) {
		spin_lock_bh(&vxlan->hash_lock);
		if (!vxlan_addr_any(&conf.remote_ip)) {
			err = vxlan2_fdb_update(vxlan, all_zeros_mac,
						 &conf.remote_ip,
						 NUD_REACHABLE | NUD_PERMANENT,
						 NLM_F_APPEND | NLM_F_CREATE,
						 vxlan->cfg.dst_port,
						 conf.vni, conf.vni,
						 conf.remote_ifindex,
						 NTF_SELF, 0, true, extack);
			if (err) {
				spin_unlock_bh(&vxlan->hash_lock);
				netdev_adjacent_change_abort(dst->remote_dev,
							     lowerdev, dev);
				return err;
			}
		}
		if (!vxlan_addr_any(&dst->remote_ip))
			vxlan2_fdb_delete(vxlan, all_zeros_mac, dst->remote_ip,
					  vxlan->cfg.dst_port, dst->remote_vni,
					  dst->remote_vni, dst->remote_ifindex,
					  true);
		spin_unlock_bh(&vxlan->hash_lock);
	}

	if (netif_running(dev) && conf.age_interval != vxlan->cfg.age_interval)
		mod_timer(&vxlan->age_timer, jiffies);

	netdev_adjacent_change_commit(dst->remote_dev, lowerdev, dev);
	if (lowerdev && lowerdev != dst->remote_dev)
		dst->remote_dev = lowerdev;

	err = vxlan2_configure(vxlan->net, dev, &conf, 1, dst->remote_dev,
				extack);

	return err;
}

/* vendor 0x10067c: vxlan_get_size. */
static size_t vxlan2_get_size(const struct net_device *dev)
{
	return nla_total_size(sizeof(__u32)) +	/* IFLA_VXLAN_ID */
		nla_total_size(sizeof(struct in6_addr)) + /* IFLA_VXLAN_GROUP6 */
		nla_total_size(sizeof(__u32)) +	/* IFLA_VXLAN_LINK */
		nla_total_size(sizeof(struct in6_addr)) + /* IFLA_VXLAN_LOCAL6 */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_TTL */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_TOS */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_LEARNING */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_PROXY */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_RSC */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_L2MISS */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_L3MISS */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_COLLECT_METADATA */
		nla_total_size(sizeof(__u32)) +	/* IFLA_VXLAN_AGEING */
		nla_total_size(sizeof(__u32)) +	/* IFLA_VXLAN_LIMIT */
		nla_total_size(sizeof(struct ifla_vxlan_port_range)) +
							/* IFLA_VXLAN_PORT_RANGE */
		nla_total_size(sizeof(__be16)) + /* IFLA_VXLAN_PORT */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_UDP_CSUM */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_UDP_ZERO_CSUM6_TX */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_UDP_ZERO_CSUM6_RX */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_REMCSUM_TX */
		nla_total_size(sizeof(__u8)) +	/* IFLA_VXLAN_REMCSUM_RX */
		0;
}

/* vendor 0x1055c8: vxlan_fill_info. */
static int vxlan2_fill_info(struct sk_buff *skb, const struct net_device *dev)
{
	const struct vxlan_dev *vxlan = netdev_priv(dev);
	const struct vxlan_config *conf = &vxlan->cfg;

	if (nla_put_u32(skb, IFLA_VXLAN_ID, conf->vni))
		goto nla_put_failure;

	if (!vxlan_addr_any(&conf->remote_ip)) {
		if (vxlan2_nla_put_addr(skb, IFLA_VXLAN_GROUP, &conf->remote_ip))
			goto nla_put_failure;
	}

	if (conf->remote_ifindex &&
	    nla_put_u32(skb, IFLA_VXLAN_LINK, conf->remote_ifindex))
		goto nla_put_failure;

	if (!vxlan_addr_any(&conf->saddr) &&
	    vxlan2_nla_put_addr(skb, IFLA_VXLAN_LOCAL, &conf->saddr))
		goto nla_put_failure;

	if (nla_put_u8(skb, IFLA_VXLAN_TTL, conf->ttl) ||
	    nla_put_u8(skb, IFLA_VXLAN_TTL_INHERIT,
		       !!(conf->flags & VXLAN_F_TTL_INHERIT)) ||
	    nla_put_u8(skb, IFLA_VXLAN_TOS, conf->tos) ||
	    nla_put_u8(skb, IFLA_VXLAN_DF, conf->df) ||
	    nla_put_u8(skb, IFLA_VXLAN_LOCALBYPASS,
		       !!(conf->flags & VXLAN_F_LOCALBYPASS)) ||
	    nla_put_u32(skb, IFLA_VXLAN_LABEL, conf->label))
		goto nla_put_failure;

	if (nla_put_u8(skb, IFLA_VXLAN_LEARNING,
		       !!(conf->flags & VXLAN_F_LEARN)) ||
	    nla_put_u8(skb, IFLA_VXLAN_PROXY,
		       !!(conf->flags & VXLAN_F_PROXY)) ||
	    nla_put_u8(skb, IFLA_VXLAN_RSC,
		       !!(conf->flags & VXLAN_F_RSC)) ||
	    nla_put_u8(skb, IFLA_VXLAN_L2MISS,
		       !!(conf->flags & VXLAN_F_L2MISS)) ||
	    nla_put_u8(skb, IFLA_VXLAN_L3MISS,
		       !!(conf->flags & VXLAN_F_L3MISS)) ||
	    nla_put_u8(skb, IFLA_VXLAN_COLLECT_METADATA,
		       !!(conf->flags & VXLAN_F_COLLECT_METADATA)))
		goto nla_put_failure;

	if (nla_put_u32(skb, IFLA_VXLAN_AGEING, conf->age_interval) ||
	    nla_put_u32(skb, IFLA_VXLAN_LIMIT, conf->addrmax) ||
	    nla_put_be16(skb, IFLA_VXLAN_PORT, conf->dst_port))
		goto nla_put_failure;

	if (nla_put_u8(skb, IFLA_VXLAN_UDP_CSUM,
		       !(conf->flags & VXLAN_F_UDP_ZERO_CSUM_TX)))
		goto nla_put_failure;

	if (conf->flags & VXLAN_F_UDP_ZERO_CSUM6_TX &&
	    nla_put_flag(skb, IFLA_VXLAN_UDP_ZERO_CSUM6_TX))
		goto nla_put_failure;
	if (conf->flags & VXLAN_F_UDP_ZERO_CSUM6_RX &&
	    nla_put_flag(skb, IFLA_VXLAN_UDP_ZERO_CSUM6_RX))
		goto nla_put_failure;
	if (conf->flags & VXLAN_F_REMCSUM_TX &&
	    nla_put_flag(skb, IFLA_VXLAN_REMCSUM_TX))
		goto nla_put_failure;
	if (conf->flags & VXLAN_F_REMCSUM_RX &&
	    nla_put_flag(skb, IFLA_VXLAN_REMCSUM_RX))
		goto nla_put_failure;
	if (conf->flags & VXLAN_F_GBP && nla_put_flag(skb, IFLA_VXLAN_GBP))
		goto nla_put_failure;
	if (conf->flags & VXLAN_F_GPE && nla_put_flag(skb, IFLA_VXLAN_GPE))
		goto nla_put_failure;
	if (conf->flags & VXLAN_F_REMCSUM_NOPARTIAL &&
	    nla_put_flag(skb, IFLA_VXLAN_REMCSUM_NOPARTIAL))
		goto nla_put_failure;

	if (conf->port_min &&
	    nla_put(skb, IFLA_VXLAN_PORT_RANGE,
		    sizeof(struct ifla_vxlan_port_range),
		    &(struct ifla_vxlan_port_range) {
			.low = htons(conf->port_min),
			.high = htons(conf->port_max),
		    }))
		goto nla_put_failure;

	return 0;

nla_put_failure:
	return -EMSGSIZE;
}

/* vendor 0x100684: vxlan_get_link_net. */
static struct net *vxlan2_get_link_net(const struct net_device *dev)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);

	return vxlan->net;
}

static struct rtnl_link_ops vxlan2_link_ops = {
	.kind		= "vxlan",
	.netns_refund	= true,
	.maxtype	= IFLA_VXLAN_MAX,
	.policy		= vxlan2_policy,
	.priv_size	= sizeof(struct vxlan_dev),
	.setup		= vxlan2_setup,
	.validate	= vxlan2_validate,
	.newlink	= vxlan2_newlink,
	.changelink	= vxlan2_changelink,
	.dellink	= vxlan2_dellink,
	.get_size	= vxlan2_get_size,
	.fill_info	= vxlan2_fill_info,
	.get_link_net	= vxlan2_get_link_net,
	/* COMPAT: 6.18 keeps fill_metadata_dst in net_device_ops,
	 * installed by vxlan2_setup() as ndo_fill_metadata_dst. */
};

/* vendor 0x10524c: vxlan_dev_create - programmatic device creation
 * used by other modules (exported in the vendor image). */
struct net_device *vxlan2_dev_create(struct net *net, const char *name,
				     u8 name_assign_type,
				     struct vxlan_config *conf)
{
	struct net_device *dev;
	int err;

	ASSERT_RTNL();

	dev = alloc_netdev(sizeof(struct vxlan_dev), name, name_assign_type,
			   vxlan2_setup);
	if (!dev)
		return ERR_PTR(-ENOMEM);

	dev_net_set(dev, net);
	err = vxlan2_dev_register(net, dev, conf, NULL);
	if (err < 0) {
		free_netdev(dev);
		return ERR_PTR(err);
	}

	return dev;
}
EXPORT_SYMBOL_GPL(vxlan2_dev_create);

/* ------------------------------------------------------------------ */
/* Network device notifier					      */
/* vendor 0x103fd4 vxlan_netdevice_event.			      */
/* ------------------------------------------------------------------ */

/* vendor: on NETDEV_UNREGISTER of a lower device, delete every vxlan
 * that uses it (0x103fd4 event 6 path). */
static void vxlan2_handle_lowerdev_unregister(struct vxlan_net *vn,
					      struct net_device *dev)
{
	struct vxlan_dev *vxlan, *next;
	LIST_HEAD(list_kill);

	list_for_each_entry_safe(vxlan, next, &vn->vxlan_list, next) {
		struct vxlan_rdst *dst = &vxlan->default_dst;

		if (dst->remote_ifindex == dev->ifindex)
			vxlan2_dellink(vxlan->dev, &list_kill);
	}

	unregister_netdevice_many(&list_kill);
}

static int vxlan2_netdevice_event(struct notifier_block *unused,
				  unsigned long event, void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);
	struct vxlan_net *vn = vxlan2_net(dev_net(dev));

	if (event == NETDEV_UNREGISTER)
		vxlan2_handle_lowerdev_unregister(vn, dev);
	else if (event == NETDEV_UDP_TUNNEL_PUSH_INFO)
		vxlan2_offload_rx_ports(dev, true);
	else if (event == NETDEV_UDP_TUNNEL_DROP_INFO)
		vxlan2_offload_rx_ports(dev, false);

	return NOTIFY_DONE;
}

static struct notifier_block vxlan2_notifier_block __read_mostly = {
	.notifier_call = vxlan2_netdevice_event,
};

/* ------------------------------------------------------------------ */
/* Per-net namespace operations and module init/exit		      */
/* vendor 0x101360 init_net, 0x101208 exit_batch_net, 0x109960	    */
/* init_module, 0x109a08 cleanup_module.			      */
/* ------------------------------------------------------------------ */

static int __net_init vxlan2_init_net(struct net *net)
{
	struct vxlan_net *vn = vxlan2_net(net);
	unsigned int h;

	INIT_LIST_HEAD(&vn->vxlan_list);
	vn->nexthop_notifier_block.notifier_call = vxlan2_nexthop_event;

	for (h = 0; h < PORT_HASH_SIZE; ++h)
		INIT_HLIST_HEAD(&vn->sock_list[h]);

	return register_nexthop_notifier(net, &vn->nexthop_notifier_block,
					 NULL);
}

static void __net_exit vxlan2_destroy_tunnels(struct vxlan_net *vn,
					      struct list_head *dev_to_kill)
{
	struct vxlan_dev *vxlan, *next;

	list_for_each_entry_safe(vxlan, next, &vn->vxlan_list, next)
		vxlan2_dellink(vxlan->dev, dev_to_kill);
}

static void __net_exit vxlan2_exit_rtnl(struct net *net,
					struct list_head *dev_to_kill)
{
	struct vxlan_net *vn = vxlan2_net(net);

	ASSERT_RTNL_NET(net);

	__unregister_nexthop_notifier(net, &vn->nexthop_notifier_block);
	vxlan2_destroy_tunnels(vn, dev_to_kill);
}

static void __net_exit vxlan2_exit_net(struct net *net)
{
	struct vxlan_net *vn = vxlan2_net(net);
	unsigned int h;

	for (h = 0; h < PORT_HASH_SIZE; ++h)
		WARN_ON_ONCE(!hlist_empty(&vn->sock_list[h]));
}

static struct pernet_operations vxlan2_net_ops = {
	.init = vxlan2_init_net,
	.exit_rtnl = vxlan2_exit_rtnl,
	.exit = vxlan2_exit_net,
	.id   = &vxlan_net_id,
	.size = sizeof(struct vxlan_net),
};

static int __init vxlan2_init_module(void)
{
	int rc;

	rc = register_pernet_subsys(&vxlan2_net_ops);
	if (rc)
		goto out1;

	rc = register_netdevice_notifier(&vxlan2_notifier_block);
	if (rc)
		goto out2;

	rc = register_switchdev_notifier(&vxlan2_switchdev_notifier_block);
	if (rc)
		goto out3;

	rc = rtnl_link_register(&vxlan2_link_ops);
	if (rc)
		goto out4;

	/* vendor 0x109960 tail: the fast-path device event notifier is
	 * registered last and its failure is ignored. */
	register_netdevice_notifier(&vxlan2_fp_device_event_block);

	return 0;
out4:
	unregister_switchdev_notifier(&vxlan2_switchdev_notifier_block);
out3:
	unregister_netdevice_notifier(&vxlan2_notifier_block);
out2:
	unregister_pernet_subsys(&vxlan2_net_ops);
out1:
	return rc;
}
late_initcall(vxlan2_init_module);

static void __exit vxlan2_cleanup_module(void)
{
	unregister_netdevice_notifier(&vxlan2_fp_device_event_block);
	rtnl_link_unregister(&vxlan2_link_ops);
	unregister_switchdev_notifier(&vxlan2_switchdev_notifier_block);
	unregister_netdevice_notifier(&vxlan2_notifier_block);
	unregister_pernet_subsys(&vxlan2_net_ops);
	/* rcu_barrier() is called by netns */
}
module_exit(vxlan2_cleanup_module);

MODULE_LICENSE("GPL");
MODULE_VERSION(VXLAN2_VERSION);
MODULE_DESCRIPTION("RouterOS vxlan2: VXLAN encapsulated traffic with fast path");
MODULE_ALIAS_RTNL_LINK("vxlan");

