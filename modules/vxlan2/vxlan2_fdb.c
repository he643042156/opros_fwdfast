// SPDX-License-Identifier: GPL-2.0
/*
 * vxlan2_fdb.c - RouterOS 7.26beta7 vxlan2.ko forwarding database,
 * reconstructed from the decompiled vendor module.
 *
 * The vendor FDB is a 256-bucket per-device hash keyed by MAC with
 * per-bucket locks (vendor vxlan_setup initialized fdb_head[256] at
 * vxlan+0x568 and fdb_hash_locks[256] at vxlan+0xe8).  On 6.18 the
 * public struct vxlan_dev provides an rhashtable (fdb_hash_tbl) and a
 * single hash_lock, which carry the same semantics.
 */
#include <linux/kernel.h>
#include <linux/jiffies.h>
#include <linux/list.h>
#include <linux/netdevice.h>
#include <linux/rtnetlink.h>
#include <net/switchdev.h>
#include <net/netlink.h>
#include <net/nexthop.h>

#include "vxlan2.h"

const struct rhashtable_params vxlan2_fdb_rht_params = {
	.head_offset = offsetof(struct vxlan2_fdb, rhnode),
	.key_offset = offsetof(struct vxlan2_fdb, key),
	.key_len = sizeof(struct vxlan2_fdb_key),
	.automatic_shrinking = true,
};

static struct vxlan2_fdb *vxlan2_fdb_alloc(struct vxlan_dev *vxlan,
					    const u8 *mac, __u16 state,
					    __be32 src_vni, __u16 ndm_flags)
{
	struct vxlan2_fdb *f;

	f = kmalloc(sizeof(*f), GFP_ATOMIC);
	if (!f)
		return NULL;
	memset(&f->key, 0, sizeof(f->key));
	f->state = state;
	f->flags = ndm_flags;
	f->updated = f->used = jiffies;
	f->key.vni = src_vni;
	f->nh = NULL;
	RCU_INIT_POINTER(f->vdev, vxlan);
	INIT_LIST_HEAD(&f->nh_list);
	INIT_LIST_HEAD(&f->remotes);
	memcpy(f->key.eth_addr, mac, ETH_ALEN);

	return f;
}

/* vendor 0x1019b0 + 0x101a14 (vxlan_fdb_free): free a forwarding entry
 * after an RCU grace period, dropping its nexthop reference (vendor
 * carried its own nexthop_put copy, FUN_00101978). */
static void vxlan2_fdb_free_rcu(struct rcu_head *head)
{
	struct vxlan2_fdb *f = container_of(head, struct vxlan2_fdb, rcu);
	struct vxlan_rdst *rd, *nd;
	struct nexthop *nh;

	nh = rcu_dereference_raw(f->nh);
	if (nh) {
		rcu_assign_pointer(f->nh, NULL);
		rcu_assign_pointer(f->vdev, NULL);
		nexthop_put(nh);
	}

	list_for_each_entry_safe(rd, nd, &f->remotes, list) {
		dst_cache_destroy(&rd->dst_cache);
		kfree(rd);
	}
	kfree(f);
}

/* vendor 0x100c3c: vxlan_dst_free. */
void vxlan2_dst_free(struct rcu_head *head)
{
	struct vxlan_rdst *rd = container_of(head, struct vxlan_rdst, rcu);

	dst_cache_destroy(&rd->dst_cache);
	kfree(rd);
}

/* vendor 0x103c60: vxlan_fdb_destroy. */
void vxlan2_fdb_destroy(struct vxlan_dev *vxlan, struct vxlan2_fdb *f,
			bool do_notify, bool swdev_notify)
{
	struct vxlan_rdst *rd;

	netdev_dbg(vxlan->dev, "delete %pM\n", f->key.eth_addr);

	--vxlan->addrcnt;
	if (do_notify) {
		if (rcu_access_pointer(f->nh))
			vxlan2_fdb_notify(vxlan, f, NULL, RTM_DELNEIGH,
					  swdev_notify, NULL);
		else
			list_for_each_entry(rd, &f->remotes, list)
				vxlan2_fdb_notify(vxlan, f, rd, RTM_DELNEIGH,
						  swdev_notify, NULL);
	}

	hlist_del_init_rcu(&f->fdb_node);
	rhashtable_remove_fast(&vxlan->fdb_hash_tbl, &f->rhnode,
			       vxlan2_fdb_rht_params);
	list_del_rcu(&f->nh_list);
	call_rcu(&f->rcu, vxlan2_fdb_free_rcu);
}

/* vendor 0x100594-era lookup helpers: find by MAC (+VNI). */
struct vxlan2_fdb *vxlan2_find_mac_rcu(struct vxlan_dev *vxlan, const u8 *mac,
					__be32 vni)
{
	struct vxlan2_fdb_key key;

	memset(&key, 0, sizeof(key));
	memcpy(key.eth_addr, mac, sizeof(key.eth_addr));
	if (!(vxlan->cfg.flags & VXLAN_F_COLLECT_METADATA))
		key.vni = vxlan->default_dst.remote_vni;
	else
		key.vni = vni;

	return rhashtable_lookup(&vxlan->fdb_hash_tbl, &key,
				 vxlan2_fdb_rht_params);
}

struct vxlan2_fdb *vxlan2_find_mac_tx(struct vxlan_dev *vxlan, const u8 *mac,
				      __be32 vni)
{
	struct vxlan2_fdb *f;

	f = vxlan2_find_mac_rcu(vxlan, mac, vni);
	if (f) {
		unsigned long now = jiffies;

		if (READ_ONCE(f->used) != now)
			WRITE_ONCE(f->used, now);
	}

	return f;
}

struct vxlan2_fdb *vxlan2_find_mac(struct vxlan_dev *vxlan, const u8 *mac,
				   __be32 vni)
{
	struct vxlan2_fdb *f;

	lockdep_assert_held_once(&vxlan->hash_lock);

	rcu_read_lock();
	f = vxlan2_find_mac_rcu(vxlan, mac, vni);
	rcu_read_unlock();

	return f;
}

/* vendor 0x1005f4: find an exact remote in an fdb entry. */
struct vxlan_rdst *vxlan2_fdb_find_rdst(struct vxlan2_fdb *f,
					 const union vxlan_addr *ip,
					 __be16 port, __be32 vni,
					 u32 ifindex)
{
	struct vxlan_rdst *rd;

	list_for_each_entry(rd, &f->remotes, list) {
		if (vxlan2_addr_equal(&rd->remote_ip, ip) &&
		    rd->remote_port == port &&
		    rd->remote_vni == vni &&
		    rd->remote_ifindex == ifindex)
			return rd;
	}

	return NULL;
}

/* vendor 0x1034a8: vxlan_fdb_info - fill a neighbour netlink message. */
static int vxlan2_fdb_info(struct sk_buff *skb, struct vxlan_dev *vxlan,
			   const struct vxlan2_fdb *fdb, u32 portid, u32 seq,
			   int type, unsigned int flags,
			   const struct vxlan_rdst *rdst)
{
	unsigned long now = jiffies;
	const struct nexthop *nh;
	struct nda_cacheinfo ci;
	bool send_ip, send_eth;
	struct nlmsghdr *nlh;
	struct ndmsg *ndm;
	u32 nh_id = 0;

	nlh = nlmsg_put(skb, portid, seq, type, sizeof(*ndm), flags);
	if (!nlh)
		return -EMSGSIZE;
	ndm = nlmsg_data(nlh);
	memset(ndm, 0, sizeof(*ndm));

	ndm->ndm_family		= AF_BRIDGE;
	ndm->ndm_state		= fdb->state;
	ndm->ndm_ifindex	= vxlan->dev->ifindex;
	ndm->ndm_flags		= fdb->flags & ~NTF_VXLAN_ADDED_BY_USER;
	if (rdst && rdst->offloaded)
		ndm->ndm_flags |= NTF_OFFLOADED;
	ndm->ndm_type		= RTN_UNICAST;

	if (!net_eq(dev_net(vxlan->dev), vxlan->net) &&
	    nla_put_s32(skb, NDA_LINK_NETNSID,
			peernet2id(dev_net(vxlan->dev), vxlan->net)))
		goto nla_put_failure;

	rcu_read_lock();
	nh = rcu_dereference(fdb->nh);
	if (nh)
		nh_id = nh->id;
	rcu_read_unlock();

	send_eth = send_ip = true;
	if (type == RTM_DELNEIGH) {
		send_ip = !!rdst;
		send_eth = !is_zero_ether_addr(fdb->key.eth_addr);
	}

	if (send_eth && nla_put(skb, NDA_LLADDR, ETH_ALEN,
				&fdb->key.eth_addr))
		goto nla_put_failure;
	if (nh) {
		if (nla_put_u32(skb, NDA_NH_ID, nh_id))
			goto nla_put_failure;
	} else if (rdst) {
		if (send_ip && vxlan2_nla_put_addr(skb, NDA_DST,
						  &rdst->remote_ip))
			goto nla_put_failure;

		if (rdst->remote_port &&
		    rdst->remote_port != vxlan->cfg.dst_port &&
		    nla_put_be16(skb, NDA_PORT, rdst->remote_port))
			goto nla_put_failure;
		if (rdst->remote_vni != vxlan->default_dst.remote_vni &&
		    nla_put_u32(skb, NDA_VNI,
				be32_to_cpu(rdst->remote_vni)))
			goto nla_put_failure;
		if (rdst->remote_ifindex &&
		    nla_put_u32(skb, NDA_IFINDEX, rdst->remote_ifindex))
			goto nla_put_failure;
	}

	if ((vxlan->cfg.flags & VXLAN_F_COLLECT_METADATA) && fdb->key.vni &&
	    nla_put_u32(skb, NDA_SRC_VNI, be32_to_cpu(fdb->key.vni)))
		goto nla_put_failure;

	ci.ndm_used	 = jiffies_to_clock_t(now - READ_ONCE(fdb->used));
	ci.ndm_confirmed = 0;
	ci.ndm_updated	 = jiffies_to_clock_t(now - READ_ONCE(fdb->updated));
	ci.ndm_refcnt	 = 0;

	if (nla_put(skb, NDA_CACHEINFO, sizeof(ci), &ci))
		goto nla_put_failure;

	nlmsg_end(skb, nlh);
	return 0;

nla_put_failure:
	nlmsg_cancel(skb, nlh);
	return -EMSGSIZE;
}

static inline size_t vxlan2_nlmsg_size(void)
{
	return NLMSG_ALIGN(sizeof(struct ndmsg))
		+ nla_total_size(ETH_ALEN) /* NDA_LLADDR */
		+ nla_total_size(sizeof(struct in6_addr)) /* NDA_DST */
		+ nla_total_size(sizeof(__be16)) /* NDA_PORT */
		+ nla_total_size(sizeof(__be32)) /* NDA_VNI */
		+ nla_total_size(sizeof(__u32)) /* NDA_IFINDEX */
		+ nla_total_size(sizeof(__s32)) /* NDA_LINK_NETNSID */
		+ nla_total_size(sizeof(struct nda_cacheinfo));
}

/* vendor 0x1037b8: __vxlan_fdb_notify - send the rtnetlink message. */
static void vxlan2_fdb_notify_rtnl(struct vxlan_dev *vxlan,
				   struct vxlan2_fdb *fdb,
				   struct vxlan_rdst *rd, int type)
{
	struct net *net = dev_net(vxlan->dev);
	struct sk_buff *skb;
	int err = -ENOBUFS;

	skb = nlmsg_new(vxlan2_nlmsg_size(), GFP_ATOMIC);
	if (!skb)
		goto errout;

	err = vxlan2_fdb_info(skb, vxlan, fdb, 0, 0, type, 0, rd);
	if (err < 0) {
		/* -EMSGSIZE implies BUG in vxlan2_nlmsg_size() */
		WARN_ON(err == -EMSGSIZE);
		kfree_skb(skb);
		goto errout;
	}

	rtnl_notify(skb, net, 0, RTNLGRP_NEIGH, NULL, GFP_ATOMIC);
	return;
errout:
	rtnl_set_sk_err(net, RTNLGRP_NEIGH, err);
}

static void vxlan2_fdb_switchdev_notifier_info(
			const struct vxlan_dev *vxlan,
			const struct vxlan2_fdb *fdb,
			const struct vxlan_rdst *rd,
			struct netlink_ext_ack *extack,
			struct switchdev_notifier_vxlan_fdb_info *fdb_info)
{
	fdb_info->info.dev = vxlan->dev;
	fdb_info->info.extack = extack;
	fdb_info->remote_ip = rd->remote_ip;
	fdb_info->remote_port = rd->remote_port;
	fdb_info->remote_vni = rd->remote_vni;
	fdb_info->remote_ifindex = rd->remote_ifindex;
	memcpy(fdb_info->eth_addr, fdb->key.eth_addr, ETH_ALEN);
	fdb_info->vni = fdb->key.vni;
	fdb_info->offloaded = rd->offloaded;
	fdb_info->added_by_user = !!(fdb->flags & NTF_VXLAN_ADDED_BY_USER);
}

static int vxlan2_fdb_switchdev_call_notifiers(struct vxlan_dev *vxlan,
					       struct vxlan2_fdb *fdb,
					       struct vxlan_rdst *rd,
					       bool adding,
					       struct netlink_ext_ack *extack)
{
	struct switchdev_notifier_vxlan_fdb_info info;
	enum switchdev_notifier_type notifier_type;
	int ret;

	if (WARN_ON(!rd))
		return 0;

	notifier_type = adding ? SWITCHDEV_VXLAN_FDB_ADD_TO_DEVICE
			       : SWITCHDEV_VXLAN_FDB_DEL_TO_DEVICE;
	vxlan2_fdb_switchdev_notifier_info(vxlan, fdb, rd, NULL, &info);
	ret = call_switchdev_notifiers(notifier_type, vxlan->dev,
				       &info.info, extack);
	return notifier_to_errno(ret);
}

/* vendor 0x103874: vxlan_fdb_notify - switchdev offload notification
 * followed by the rtnetlink notification. */
int vxlan2_fdb_notify(struct vxlan_dev *vxlan, struct vxlan2_fdb *fdb,
		      struct vxlan_rdst *rd, int type, bool swdev_notify,
		      struct netlink_ext_ack *extack)
{
	int err;

	if (swdev_notify && rd) {
		switch (type) {
		case RTM_NEWNEIGH:
			err = vxlan2_fdb_switchdev_call_notifiers(vxlan, fdb,
								  rd, true,
								  extack);
			if (err)
				return err;
			break;
		case RTM_DELNEIGH:
			vxlan2_fdb_switchdev_call_notifiers(vxlan, fdb, rd,
							    false, extack);
			break;
		}
	}

	vxlan2_fdb_notify_rtnl(vxlan, fdb, rd, type);
	return 0;
}

/* vendor 0x105398: vxlan_ip_miss - L3MISS notification. */
static void vxlan2_ip_miss(struct net_device *dev, union vxlan_addr *ipa)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct vxlan2_fdb f = {
		.state = NUD_STALE,
	};
	struct vxlan_rdst remote = {
		.remote_ip = *ipa, /* goes to NDA_DST */
		.remote_vni = cpu_to_be32(VXLAN_N_VID),
	};

	vxlan2_fdb_notify(vxlan, &f, &remote, RTM_GETNEIGH, true, NULL);
}

/* vendor 0x105320: vxlan_fdb_miss - L2MISS notification. */
static void vxlan2_fdb_miss(struct vxlan_dev *vxlan,
			    const u8 eth_addr[ETH_ALEN])
{
	struct vxlan2_fdb f = {
		.state = NUD_STALE,
	};
	struct vxlan_rdst remote = { };

	memcpy(f.key.eth_addr, eth_addr, ETH_ALEN);

	vxlan2_fdb_notify(vxlan, &f, &remote, RTM_GETNEIGH, true, NULL);
}

/* vendor 0x101ee0: vxlan_fdb_replay. */
int vxlan2_fdb_replay(const struct net_device *dev, __be32 vni,
		      struct notifier_block *nb,
		      struct netlink_ext_ack *extack)
{
	struct vxlan_dev *vxlan;
	struct vxlan_rdst *rdst;
	struct vxlan2_fdb *f;
	int rc = 0;

	if (!netif_is_vxlan(dev))
		return -EINVAL;
	vxlan = netdev_priv(dev);

	spin_lock_bh(&vxlan->hash_lock);
	hlist_for_each_entry(f, &vxlan->fdb_list, fdb_node) {
		if (f->key.vni == vni) {
			list_for_each_entry(rdst, &f->remotes, list) {
				struct switchdev_notifier_vxlan_fdb_info info;

				vxlan2_fdb_switchdev_notifier_info(vxlan, f,
					rdst, extack, &info);
				rc = nb->notifier_call(
					nb, SWITCHDEV_VXLAN_FDB_ADD_TO_DEVICE,
					&info);
				rc = notifier_to_errno(rc);
				if (rc)
					goto unlock;
			}
		}
	}
	spin_unlock_bh(&vxlan->hash_lock);
	return 0;

unlock:
	spin_unlock_bh(&vxlan->hash_lock);
	return rc;
}
EXPORT_SYMBOL_GPL(vxlan2_fdb_replay);

/* vendor 0x101e40: vxlan_fdb_clear_offload. */
void vxlan2_fdb_clear_offload(const struct net_device *dev, __be32 vni)
{
	struct vxlan_dev *vxlan;
	struct vxlan_rdst *rdst;
	struct vxlan2_fdb *f;

	if (!netif_is_vxlan(dev))
		return;
	vxlan = netdev_priv(dev);

	spin_lock_bh(&vxlan->hash_lock);
	hlist_for_each_entry(f, &vxlan->fdb_list, fdb_node) {
		if (f->key.vni == vni) {
			list_for_each_entry(rdst, &f->remotes, list)
				rdst->offloaded = false;
		}
	}
	spin_unlock_bh(&vxlan->hash_lock);
}
EXPORT_SYMBOL_GPL(vxlan2_fdb_clear_offload);

/* vendor 0x1025a0: vxlan_fdb_find_uc. */
int vxlan2_fdb_find_uc(struct net_device *dev, const u8 *mac, __be32 vni,
		       struct switchdev_notifier_vxlan_fdb_info *fdb_info)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	u8 eth_addr[ETH_ALEN + 2] = { 0 };
	struct vxlan_rdst *rdst = NULL;
	struct vxlan2_fdb *f;
	int rc = 0;

	if (is_multicast_ether_addr(mac) ||
	    is_zero_ether_addr(mac))
		return -EINVAL;

	ether_addr_copy(eth_addr, mac);

	rcu_read_lock();

	f = vxlan2_find_mac_rcu(vxlan, eth_addr, vni);
	if (f)
		rdst = first_remote_rcu(f);
	if (!rdst) {
		rc = -ENOENT;
		goto out;
	}

	vxlan2_fdb_switchdev_notifier_info(vxlan, f, rdst, NULL, fdb_info);

out:
	rcu_read_unlock();
	return rc;
}
EXPORT_SYMBOL_GPL(vxlan2_fdb_find_uc);

/* vendor 0x101cb0-era: replace destination of unicast mac. */
static int vxlan2_fdb_replace(struct vxlan2_fdb *f, const union vxlan_addr *ip,
			      __be16 port, __be32 vni, __u32 ifindex,
			      struct vxlan_rdst *oldrd)
{
	struct vxlan_rdst *rd;

	rd = vxlan2_fdb_find_rdst(f, ip, port, vni, ifindex);
	if (rd)
		return 0;

	rd = list_first_entry_or_null(&f->remotes, struct vxlan_rdst, list);
	if (!rd)
		return 0;

	*oldrd = *rd;
	dst_cache_reset(&rd->dst_cache);
	rd->remote_ip = *ip;
	rd->remote_port = port;
	rd->remote_vni = vni;
	rd->remote_ifindex = ifindex;
	rd->offloaded = false;
	return 1;
}

/* vendor 0x100c58: vxlan_fdb_append - add/update destinations for
 * multicast and multiple remotes. */
static int vxlan2_fdb_append(struct vxlan2_fdb *f, const union vxlan_addr *ip,
			     __be16 port, __be32 vni, __u32 ifindex,
			     struct vxlan_rdst **rdp)
{
	struct vxlan_rdst *rd;

	rd = vxlan2_fdb_find_rdst(f, ip, port, vni, ifindex);
	if (rd)
		return 0;

	rd = kmalloc(sizeof(*rd), GFP_ATOMIC);
	if (!rd)
		return -ENOMEM;

	/* The driver can work correctly without a dst cache, so do not
	 * treat dst cache initialization errors as fatal. */
	dst_cache_init(&rd->dst_cache, GFP_ATOMIC | __GFP_NOWARN);

	rd->remote_ip = *ip;
	rd->remote_port = port;
	rd->offloaded = false;
	rd->remote_vni = vni;
	rd->remote_ifindex = ifindex;

	list_add_tail_rcu(&rd->list, &f->remotes);

	*rdp = rd;
	return 1;
}

/* vendor 0x1021f8: vxlan_fdb_nh_update - attach a multipath nexthop
 * group as the destination of an fdb entry. */
static int vxlan2_fdb_nh_update(struct vxlan_dev *vxlan, struct vxlan2_fdb *fdb,
				u32 nhid, struct netlink_ext_ack *extack)
{
	struct nexthop *old_nh = rtnl_dereference(fdb->nh);
	struct nexthop *nh;
	int err = -EINVAL;

	if (old_nh && old_nh->id == nhid)
		return 0;

	nh = nexthop_find_by_id(vxlan->net, nhid);
	if (!nh) {
		NL_SET_ERR_MSG(extack, "Nexthop id does not exist");
		goto err_inval;
	}

	if (!nexthop_get(nh)) {
		NL_SET_ERR_MSG(extack, "Nexthop has been deleted");
		nh = NULL;
		goto err_inval;
	}
	if (!nexthop_is_fdb(nh)) {
		NL_SET_ERR_MSG(extack, "Nexthop is not a fdb nexthop");
		goto err_inval;
	}

	if (!nexthop_is_multipath(nh)) {
		NL_SET_ERR_MSG(extack, "Nexthop is not a multipath group");
		goto err_inval;
	}

	/* check nexthop group family */
	switch (vxlan->default_dst.remote_ip.sa.sa_family) {
	case AF_INET:
		if (!nexthop_has_v4(nh)) {
			err = -EAFNOSUPPORT;
			NL_SET_ERR_MSG(extack, "Nexthop group family not supported");
			goto err_inval;
		}
		break;
	case AF_INET6:
		if (nexthop_has_v4(nh)) {
			err = -EAFNOSUPPORT;
			NL_SET_ERR_MSG(extack, "Nexthop group family not supported");
			goto err_inval;
		}
		break;
	}

	if (old_nh) {
		list_del_rcu(&fdb->nh_list);
		nexthop_put(old_nh);
	}
	rcu_assign_pointer(fdb->nh, nh);
	list_add_tail_rcu(&fdb->nh_list, &nh->fdb_list);
	return 1;

err_inval:
	if (nh)
		nexthop_put(nh);
	return err;
}

/* vendor 0x102398: vxlan_fdb_create. */
static int vxlan2_fdb_create(struct vxlan_dev *vxlan, const u8 *mac,
			     const union vxlan_addr *ip, __u16 state, __be16 port,
			     __be32 src_vni, __be32 vni, __u32 ifindex,
			     __u16 ndm_flags, u32 nhid,
			     struct vxlan2_fdb **fdb,
			     struct netlink_ext_ack *extack)
{
	struct vxlan_rdst *rd = NULL;
	struct vxlan2_fdb *f;
	int rc;

	if (vxlan->cfg.addrmax &&
	    vxlan->addrcnt >= vxlan->cfg.addrmax)
		return -ENOSPC;

	netdev_dbg(vxlan->dev, "add %pM -> %pIS\n", mac, ip);
	f = vxlan2_fdb_alloc(vxlan, mac, state, src_vni, ndm_flags);
	if (!f)
		return -ENOMEM;

	if (nhid)
		rc = vxlan2_fdb_nh_update(vxlan, f, nhid, extack);
	else
		rc = vxlan2_fdb_append(f, ip, port, vni, ifindex, &rd);
	if (rc < 0)
		goto errout;

	rc = rhashtable_lookup_insert_fast(&vxlan->fdb_hash_tbl, &f->rhnode,
					   vxlan2_fdb_rht_params);
	if (rc)
		goto destroy_remote;

	++vxlan->addrcnt;
	hlist_add_head_rcu(&f->fdb_node, &vxlan->fdb_list);

	*fdb = f;

	return 0;

destroy_remote:
	if (rcu_access_pointer(f->nh)) {
		list_del_rcu(&f->nh_list);
		nexthop_put(rtnl_dereference(f->nh));
	} else {
		list_del(&rd->list);
		dst_cache_destroy(&rd->dst_cache);
		kfree(rd);
	}
errout:
	kfree(f);
	return rc;
}

/* vendor 0x103960: vxlan_fdb_update_existing. */
static int vxlan2_fdb_update_existing(struct vxlan_dev *vxlan,
				      const union vxlan_addr *ip, __u16 state,
				      __u16 flags, __be16 port, __be32 vni,
				      __u32 ifindex, __u16 ndm_flags,
				      struct vxlan2_fdb *f, u32 nhid,
				      bool swdev_notify,
				      struct netlink_ext_ack *extack)
{
	__u16 fdb_flags = (ndm_flags & ~NTF_USE);
	struct vxlan_rdst *rd = NULL;
	struct vxlan_rdst oldrd;
	int notify = 0;
	int rc = 0;
	int err;

	if (nhid && !rcu_access_pointer(f->nh)) {
		NL_SET_ERR_MSG(extack,
			       "Cannot replace an existing non nexthop fdb with a nexthop");
		return -EOPNOTSUPP;
	}

	if (nhid && (flags & NLM_F_APPEND)) {
		NL_SET_ERR_MSG(extack, "Cannot append to a nexthop fdb");
		return -EOPNOTSUPP;
	}

	if (rcu_access_pointer(f->nh) &&
	    !(state & (NUD_PERMANENT | NUD_NOARP))) {
		NL_SET_ERR_MSG(extack, "Cannot make a nexthop fdb dynamic");
		return -EOPNOTSUPP;
	}

	/* Do not allow an externally learned entry to take over an entry
	 * added by the user. */
	if (!(fdb_flags & NTF_EXT_LEARNED) ||
	    !(f->flags & NTF_VXLAN_ADDED_BY_USER)) {
		if (f->state != state) {
			f->state = state;
			notify = 1;
		}
		if (f->flags != fdb_flags) {
			f->flags = fdb_flags;
			notify = 1;
		}
	}

	if (flags & NLM_F_REPLACE) {
		/* Only change unicasts */
		if (!(is_multicast_ether_addr(f->key.eth_addr) ||
		      is_zero_ether_addr(f->key.eth_addr))) {
			if (nhid) {
				rc = vxlan2_fdb_nh_update(vxlan, f, nhid,
							  extack);
				if (rc < 0)
					return rc;
			} else {
				rc = vxlan2_fdb_replace(f, ip, port, vni,
							 ifindex, &oldrd);
			}
			notify |= rc;
		} else {
			NL_SET_ERR_MSG(extack, "Cannot replace non-unicast fdb entries");
			return -EOPNOTSUPP;
		}
	}
	if ((flags & NLM_F_APPEND) &&
	    (is_multicast_ether_addr(f->key.eth_addr) ||
	     is_zero_ether_addr(f->key.eth_addr))) {
		rc = vxlan2_fdb_append(f, ip, port, vni, ifindex, &rd);

		if (rc < 0)
			return rc;
		notify |= rc;
	}

	if (ndm_flags & NTF_USE)
		WRITE_ONCE(f->updated, jiffies);

	if (notify) {
		if (!rd)
			rd = first_remote_rtnl(f);

		WRITE_ONCE(f->updated, jiffies);
		err = vxlan2_fdb_notify(vxlan, f, rd, RTM_NEWNEIGH,
					swdev_notify, extack);
		if (err)
			goto err_notify;
	}

	return 0;

err_notify:
	if (nhid)
		return err;
	if ((flags & NLM_F_REPLACE) && rc)
		*rd = oldrd;
	else if ((flags & NLM_F_APPEND) && rc) {
		list_del_rcu(&rd->list);
		call_rcu(&rd->rcu, vxlan2_dst_free);
	}
	return err;
}

static int vxlan2_fdb_update_create(struct vxlan_dev *vxlan, const u8 *mac,
				    const union vxlan_addr *ip, __u16 state,
				    __u16 flags, __be16 port, __be32 src_vni,
				    __be32 vni, __u32 ifindex, __u16 ndm_flags,
				    u32 nhid, bool swdev_notify,
				    struct netlink_ext_ack *extack)
{
	__u16 fdb_flags = (ndm_flags & ~NTF_USE);
	struct vxlan2_fdb *f;
	int rc;

	/* Disallow replace to add a multicast entry */
	if ((flags & NLM_F_REPLACE) &&
	    (is_multicast_ether_addr(mac) || is_zero_ether_addr(mac)))
		return -EOPNOTSUPP;

	netdev_dbg(vxlan->dev, "add %pM -> %pIS\n", mac, ip);
	rc = vxlan2_fdb_create(vxlan, mac, ip, state, port, src_vni,
			       vni, ifindex, fdb_flags, nhid, &f, extack);
	if (rc < 0)
		return rc;

	rc = vxlan2_fdb_notify(vxlan, f, first_remote_rtnl(f), RTM_NEWNEIGH,
			       swdev_notify, extack);
	if (rc)
		goto err_notify;

	return 0;

err_notify:
	vxlan2_fdb_destroy(vxlan, f, false, false);
	return rc;
}

/* vendor 0x1042fc: vxlan_fdb_update - add new entry to the forwarding
 * table, assumes hash_lock held. */
int vxlan2_fdb_update(struct vxlan_dev *vxlan, const u8 *mac,
		      const union vxlan_addr *ip, __u16 state, __u16 flags,
		      __be16 port, __be32 src_vni, __be32 vni,
		      __u32 ifindex, __u16 ndm_flags, u32 nhid,
		      bool swdev_notify, struct netlink_ext_ack *extack)
{
	struct vxlan2_fdb *f;

	f = vxlan2_find_mac(vxlan, mac, src_vni);
	if (f) {
		if (flags & NLM_F_EXCL) {
			netdev_dbg(vxlan->dev, "lost race to create %pM\n",
				   mac);
			return -EEXIST;
		}

		return vxlan2_fdb_update_existing(vxlan, ip, state, flags,
						  port, vni, ifindex,
						  ndm_flags, f, nhid,
						  swdev_notify, extack);
	} else {
		if (!(flags & NLM_F_CREATE))
			return -ENOENT;

		return vxlan2_fdb_update_create(vxlan, mac, ip, state, flags,
						port, src_vni, vni, ifindex,
						ndm_flags, nhid, swdev_notify,
						extack);
	}
}

/* vendor 0x1045f0: __vxlan_fdb_delete - delete one remote from an
 * entry, destroying the entry when it becomes empty. */
int vxlan2_fdb_delete(struct vxlan_dev *vxlan, const unsigned char *addr,
		      union vxlan_addr ip, __be16 port, __be32 src_vni,
		      __be32 vni, u32 ifindex, bool swdev_notify)
{
	struct vxlan2_fdb *f;
	struct vxlan_rdst *rd;

	f = vxlan2_find_mac(vxlan, addr, src_vni);
	if (!f)
		return -ENOENT;

	if (vxlan_addr_any(&ip)) {
		/* The vendor passed a zero address to mean: flush all
		 * remotes of the entry. */
		list_for_each_entry(rd, &f->remotes, list)
			vxlan2_fdb_notify(vxlan, f, rd, RTM_DELNEIGH,
					  swdev_notify, NULL);
		vxlan2_fdb_destroy(vxlan, f, false, swdev_notify);
		goto out;
	}

	rd = vxlan2_fdb_find_rdst(f, &ip, port, vni, ifindex);
	if (!rd)
		return -ENOENT;

	/* remove from the list and destroy entry if it was the last one */
	if (list_is_singular(&f->remotes)) {
		list_del_rcu(&rd->list);
		vxlan2_fdb_notify(vxlan, f, rd, RTM_DELNEIGH, swdev_notify,
				  NULL);
		call_rcu(&rd->rcu, vxlan2_dst_free);
		vxlan2_fdb_destroy(vxlan, f, false, swdev_notify);
	} else {
		list_del_rcu(&rd->list);
		vxlan2_fdb_notify(vxlan, f, rd, RTM_DELNEIGH, swdev_notify,
				  NULL);
		call_rcu(&rd->rcu, vxlan2_dst_free);
	}

out:
	return 0;
}

/* vendor 0x104b4c: vxlan_snoop - learn a source address from received
 * traffic, migrating an existing entry if needed. */
void vxlan2_snoop(struct net_device *dev, const union vxlan_addr *src_ip,
		  const u8 *src_mac, u32 src_ifindex, __be32 vni)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct vxlan2_fdb *f;
	u32 ifindex = 0;

	/* Ignore packets from invalid src-address */
	if (!is_valid_ether_addr(src_mac))
		return;

#if IS_ENABLED(CONFIG_IPV6)
	if (src_ip->sa.sa_family == AF_INET6 &&
	    (ipv6_addr_type(&src_ip->sin6.sin6_addr) & IPV6_ADDR_LINKLOCAL))
		ifindex = src_ifindex;
#endif

	f = vxlan2_find_mac_tx(vxlan, src_mac, vni);
	if (likely(f)) {
		struct vxlan_rdst *rdst = first_remote_rcu(f);
		unsigned long now = jiffies;

		if (READ_ONCE(f->updated) != now)
			WRITE_ONCE(f->updated, now);

		/* Don't override an fdb with nexthop with a learnt entry */
		if (rcu_access_pointer(f->nh))
			return;

		if (likely(vxlan2_addr_equal(&rdst->remote_ip, src_ip) &&
			   rdst->remote_ifindex == ifindex))
			return;

		/* Don't migrate static entries, drop packets */
		if (f->state & (NUD_PERMANENT | NUD_NOARP)) {
			netdev_dbg(dev, "%pM migrated from %pIS to %pIS but static entry\n",
				   src_mac, &rdst->remote_ip.sa, &src_ip->sa);
			return;
		}

		if (net_ratelimit())
			netdev_info(dev,
				    "%pM migrated from %pIS to %pIS\n",
				    src_mac, &rdst->remote_ip.sa, &src_ip->sa);

		rdst->remote_ip = *src_ip;
		rdst->remote_ifindex = ifindex;
		vxlan2_fdb_notify(vxlan, f, rdst, RTM_NEWNEIGH, true, NULL);
	} else {
		/* learned new entry */
		spin_lock_bh(&vxlan->hash_lock);

		/* close off race between vxlan_flush and incoming packets */
		if (netif_running(dev))
			vxlan2_fdb_update(vxlan, src_mac, src_ip,
					 NUD_REACHABLE,
					 NLM_F_EXCL | NLM_F_CREATE,
					 vxlan->cfg.dst_port,
					 vni,
					 vxlan->default_dst.remote_vni,
					 ifindex, NTF_SELF, 0, true, NULL);
		spin_unlock_bh(&vxlan->hash_lock);
	}
}

/* vendor 0x103d10: vxlan_flush - flush the forwarding table.
 * stop() passes skip_static=false (ageing style), dellink passes true
 * so static (PERMANENT|NOARP) entries go as well. */
void vxlan2_fdb_flush(struct vxlan_dev *vxlan, bool skip_static)
{
	struct vxlan2_fdb *f;

	rcu_read_lock();
	hlist_for_each_entry_rcu(f, &vxlan->fdb_list, fdb_node) {
		if (skip_static &&
		    (f->state & (NUD_PERMANENT | NUD_NOARP)))
			continue;
		spin_lock_bh(&vxlan->hash_lock);
		if (!rhashtable_remove_fast(&vxlan->fdb_hash_tbl, &f->rhnode,
					    vxlan2_fdb_rht_params))
			vxlan2_fdb_destroy(vxlan, f, true, false);
		spin_unlock_bh(&vxlan->hash_lock);
	}
	rcu_read_unlock();
}

/* vendor 0x1042fc-era ndo handlers and switchdev glue below. */

/* vendor 0x102c80: vxlan_fdb_parse - parse NDA_* attributes. */
static int vxlan2_fdb_parse(struct nlattr *tb[], struct vxlan_dev *vxlan,
			    union vxlan_addr *ip, __be16 *port,
			    __be32 *src_vni, __be32 *vni, u32 *ifindex,
			    u32 *nhid, struct netlink_ext_ack *extack)
{
	struct net *net = dev_net(vxlan->dev);
	int err;

	if (tb[NDA_NH_ID] &&
	    (tb[NDA_DST] || tb[NDA_VNI] || tb[NDA_IFINDEX] || tb[NDA_PORT])) {
		NL_SET_ERR_MSG(extack, "DST, VNI, ifindex and port are mutually exclusive with NH_ID");
		return -EINVAL;
	}

	if (tb[NDA_DST]) {
		err = vxlan2_nla_get_addr(ip, tb[NDA_DST]);
		if (err) {
			NL_SET_ERR_MSG(extack, "Unsupported address family");
			return err;
		}
	} else {
		union vxlan_addr *remote = &vxlan->default_dst.remote_ip;

		if (remote->sa.sa_family == AF_INET) {
			ip->sin.sin_addr.s_addr = htonl(INADDR_ANY);
			ip->sa.sa_family = AF_INET;
#if IS_ENABLED(CONFIG_IPV6)
		} else {
			ip->sin6.sin6_addr = in6addr_any;
			ip->sa.sa_family = AF_INET6;
#endif
		}
	}

	if (tb[NDA_PORT]) {
		if (nla_len(tb[NDA_PORT]) != sizeof(__be16)) {
			NL_SET_ERR_MSG(extack, "Invalid vxlan port");
			return -EINVAL;
		}
		*port = nla_get_be16(tb[NDA_PORT]);
	} else {
		*port = vxlan->cfg.dst_port;
	}

	if (tb[NDA_VNI]) {
		if (nla_len(tb[NDA_VNI]) != sizeof(u32)) {
			NL_SET_ERR_MSG(extack, "Invalid vni");
			return -EINVAL;
		}
		*vni = cpu_to_be32(nla_get_u32(tb[NDA_VNI]));
	} else {
		*vni = vxlan->default_dst.remote_vni;
	}

	if (tb[NDA_SRC_VNI]) {
		if (nla_len(tb[NDA_SRC_VNI]) != sizeof(u32)) {
			NL_SET_ERR_MSG(extack, "Invalid src vni");
			return -EINVAL;
		}
		*src_vni = cpu_to_be32(nla_get_u32(tb[NDA_SRC_VNI]));
	} else {
		*src_vni = vxlan->default_dst.remote_vni;
	}

	if (tb[NDA_IFINDEX]) {
		struct net_device *tdev;

		if (nla_len(tb[NDA_IFINDEX]) != sizeof(u32)) {
			NL_SET_ERR_MSG(extack, "Invalid ifindex");
			return -EINVAL;
		}
		*ifindex = nla_get_u32(tb[NDA_IFINDEX]);
		tdev = __dev_get_by_index(net, *ifindex);
		if (!tdev) {
			NL_SET_ERR_MSG(extack, "Device not found");
			return -EADDRNOTAVAIL;
		}
	} else {
		*ifindex = 0;
	}

	*nhid = nla_get_u32_default(tb[NDA_NH_ID], 0);

	return 0;
}

/* vendor 0x1044b0: vxlan_fdb_add. */
static int vxlan2_ndo_fdb_add(struct ndmsg *ndm, struct nlattr *tb[],
			      struct net_device *dev,
			      const unsigned char *addr, u16 vid,
			      u16 flags, bool *notified,
			      struct netlink_ext_ack *extack)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	union vxlan_addr ip;
	__be16 port;
	__be32 src_vni, vni;
	u32 ifindex, nhid;
	int err;

	if (!(ndm->ndm_state & (NUD_PERMANENT | NUD_REACHABLE))) {
		pr_info("RTM_NEWNEIGH with invalid state %#x\n",
			ndm->ndm_state);
		return -EINVAL;
	}

	if (!tb || (!tb[NDA_DST] && !tb[NDA_NH_ID]))
		return -EINVAL;

	err = vxlan2_fdb_parse(tb, vxlan, &ip, &port, &src_vni, &vni,
			       &ifindex, &nhid, extack);
	if (err)
		return err;

	if (nhid && !(ndm->ndm_state & (NUD_PERMANENT | NUD_NOARP))) {
		NL_SET_ERR_MSG(extack, "A nexthop fdb cannot be dynamic");
		return -EINVAL;
	}

	if (vxlan->default_dst.remote_ip.sa.sa_family != ip.sa.sa_family)
		return -EAFNOSUPPORT;

	spin_lock_bh(&vxlan->hash_lock);
	err = vxlan2_fdb_update(vxlan, addr, &ip, ndm->ndm_state, flags,
				port, src_vni, vni, ifindex,
				ndm->ndm_flags | NTF_VXLAN_ADDED_BY_USER,
				nhid, true, extack);
	spin_unlock_bh(&vxlan->hash_lock);

	if (!err)
		*notified = true;

	return err;
}

/* vendor 0x1048e8: vxlan_fdb_delete. */
static int vxlan2_ndo_fdb_delete(struct ndmsg *ndm, struct nlattr *tb[],
				 struct net_device *dev,
				 const unsigned char *addr, u16 vid,
				 bool *notified,
				 struct netlink_ext_ack *extack)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	union vxlan_addr ip;
	__be32 src_vni, vni;
	u32 ifindex, nhid;
	__be16 port;
	int err;

	err = vxlan2_fdb_parse(tb, vxlan, &ip, &port, &src_vni, &vni,
			       &ifindex, &nhid, extack);
	if (err)
		return err;

	spin_lock_bh(&vxlan->hash_lock);
	err = vxlan2_fdb_delete(vxlan, addr, ip, port, src_vni, vni, ifindex,
				true);
	spin_unlock_bh(&vxlan->hash_lock);

	if (!err)
		*notified = true;

	return err;
}

/* vendor 0x105400: vxlan_fdb_get. */
static int vxlan2_ndo_fdb_get(struct sk_buff *skb, struct nlattr *tb[],
			      struct net_device *dev,
			      const unsigned char *addr, u16 vid,
			      u32 portid, u32 seq,
			      struct netlink_ext_ack *extack)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct vxlan2_fdb *f;
	__be32 vni;
	int err;

	if (tb[NDA_VNI])
		vni = cpu_to_be32(nla_get_u32(tb[NDA_VNI]));
	else
		vni = vxlan->default_dst.remote_vni;

	rcu_read_lock();

	f = vxlan2_find_mac_rcu(vxlan, addr, vni);
	if (!f) {
		NL_SET_ERR_MSG(extack, "Fdb entry not found");
		err = -ENOENT;
		goto errout;
	}

	err = vxlan2_fdb_info(skb, vxlan, f, portid, seq,
			     RTM_NEWNEIGH, 0, first_remote_rcu(f));
errout:
	rcu_read_unlock();
	return err;
}

/* vendor 0x1054a8: vxlan_fdb_dump. */
static int vxlan2_ndo_fdb_dump(struct sk_buff *skb, struct netlink_callback *cb,
			       struct net_device *dev,
			       struct net_device *filter_dev, int *idx)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct vxlan_rdst *rd;
	struct vxlan2_fdb *f;
	int err = 0;

	if (cb->args[3] < 0) {
		/* the vxlan device was deleted */
		goto out;
	}

	rcu_read_lock();
	hlist_for_each_entry_rcu(f, &vxlan->fdb_list, fdb_node) {
		if (cb->args[3] < 0) {
			rcu_read_unlock();
			goto out;
		}

		list_for_each_entry_rcu(rd, &f->remotes, list) {
			if (*idx < cb->args[3])
				goto skip;

			err = vxlan2_fdb_info(skb, vxlan, f,
					      NETLINK_CB(cb->skb).portid,
					      cb->nlh->nlmsg_seq,
					      RTM_NEWNEIGH, NLM_F_MULTI, rd);
			if (err < 0)
				break;
			(*idx)++;
skip:
			if (++cb->args[3] == 0)
				cb->args[3] = -1;
		}
	}
	rcu_read_unlock();

out:
	return err;
}

/* vendor 0x101d58 + 0x1049a8: SWITCHDEV_VXLAN_FDB_OFFLOADED handler. */
static void vxlan2_fdb_offloaded_set(struct net_device *dev,
				     struct switchdev_notifier_vxlan_fdb_info *fdb_info)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct vxlan_rdst *rdst;
	struct vxlan2_fdb *f;

	spin_lock_bh(&vxlan->hash_lock);

	f = vxlan2_find_mac(vxlan, fdb_info->eth_addr, fdb_info->vni);
	if (!f)
		goto out;

	rdst = vxlan2_fdb_find_rdst(f, &fdb_info->remote_ip,
				   fdb_info->remote_port,
				   fdb_info->remote_vni,
				   fdb_info->remote_ifindex);
	if (!rdst)
		goto out;

	rdst->offloaded = fdb_info->offloaded;

out:
	spin_unlock_bh(&vxlan->hash_lock);
}

static int vxlan2_fdb_external_learn_add(struct net_device *dev,
					 struct switchdev_notifier_vxlan_fdb_info *fdb_info)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct netlink_ext_ack *extack;
	int err;

	extack = switchdev_notifier_info_to_extack(&fdb_info->info);

	spin_lock_bh(&vxlan->hash_lock);
	err = vxlan2_fdb_update(vxlan, fdb_info->eth_addr,
				&fdb_info->remote_ip, NUD_REACHABLE,
				NLM_F_CREATE | NLM_F_REPLACE,
				fdb_info->remote_port,
				fdb_info->vni, fdb_info->remote_vni,
				fdb_info->remote_ifindex,
				NTF_USE | NTF_SELF | NTF_EXT_LEARNED,
				0, false, extack);
	spin_unlock_bh(&vxlan->hash_lock);

	return err;
}

static int vxlan2_fdb_external_learn_del(struct net_device *dev,
					 struct switchdev_notifier_vxlan_fdb_info *fdb_info)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct vxlan2_fdb *f;
	int err = 0;

	spin_lock_bh(&vxlan->hash_lock);

	f = vxlan2_find_mac(vxlan, fdb_info->eth_addr, fdb_info->vni);
	if (!f)
		err = -ENOENT;
	else if (f->flags & NTF_EXT_LEARNED)
		err = vxlan2_fdb_delete(vxlan, fdb_info->eth_addr,
					fdb_info->remote_ip,
					fdb_info->remote_port,
					fdb_info->vni,
					fdb_info->remote_vni,
					fdb_info->remote_ifindex, false);

	spin_unlock_bh(&vxlan->hash_lock);

	return err;
}

/* vendor 0x1049a8: vxlan_switchdev_event. */
static int vxlan2_switchdev_event(struct notifier_block *unused,
				  unsigned long event, void *ptr)
{
	struct net_device *dev = switchdev_notifier_info_to_dev(ptr);
	struct switchdev_notifier_vxlan_fdb_info *fdb_info;
	int err = 0;

	switch (event) {
	case SWITCHDEV_VXLAN_FDB_OFFLOADED:
		vxlan2_fdb_offloaded_set(dev, ptr);
		break;
	case SWITCHDEV_VXLAN_FDB_ADD_TO_BRIDGE:
		fdb_info = ptr;
		err = vxlan2_fdb_external_learn_add(dev, fdb_info);
		if (err) {
			err = notifier_from_errno(err);
			break;
		}
		fdb_info->offloaded = true;
		vxlan2_fdb_offloaded_set(dev, fdb_info);
		break;
	case SWITCHDEV_VXLAN_FDB_DEL_TO_BRIDGE:
		fdb_info = ptr;
		err = vxlan2_fdb_external_learn_del(dev, fdb_info);
		if (err) {
			err = notifier_from_errno(err);
			break;
		}
		fdb_info->offloaded = false;
		vxlan2_fdb_offloaded_set(dev, fdb_info);
		break;
	}

	return err;
}

struct notifier_block vxlan2_switchdev_notifier_block __read_mostly = {
	.notifier_call = vxlan2_switchdev_event,
};

/* vendor 0x104258: vxlan_nexthop_event - destroy every fdb that
 * references a deleted nexthop group. */
int vxlan2_nexthop_event(struct notifier_block *nb, unsigned long event,
			 void *ptr)
{
	struct nh_notifier_info *info = ptr;
	struct vxlan_dev *vxlan;
	struct vxlan2_fdb *fdb;
	struct nexthop *nh;

	if (event != NEXTHOP_EVENT_DEL)
		return NOTIFY_DONE;

	/*
	 * ADAPTED: 6.18's nh_notifier_info reports the deleted nexthop by
	 * (net, id) instead of handing over a struct nexthop, so the object
	 * is resolved first like upstream vxlan_nexthop_event() does.
	 */
	nh = nexthop_find_by_id(info->net, info->id);
	if (!nh)
		return NOTIFY_DONE;

	rcu_read_lock();
	list_for_each_entry_rcu(fdb, &nh->fdb_list, nh_list) {
		vxlan = rcu_dereference(fdb->vdev);
		if (!vxlan)
			continue;
		spin_lock_bh(&vxlan->hash_lock);
		if (!hlist_unhashed(&fdb->fdb_node))
			vxlan2_fdb_destroy(vxlan, fdb, false, false);
		spin_unlock_bh(&vxlan->hash_lock);
	}
	rcu_read_unlock();

	return NOTIFY_DONE;
}

/* The ndo handlers are registered from the core file's netdev ops. */
const void *vxlan2_fdb_ndo_ops[] = {
	vxlan2_ndo_fdb_add, vxlan2_ndo_fdb_delete,
	vxlan2_ndo_fdb_get, vxlan2_ndo_fdb_dump,
	vxlan2_ip_miss, vxlan2_fdb_miss,
	NULL,
};
