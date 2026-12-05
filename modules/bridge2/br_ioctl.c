// SPDX-License-Identifier: GPL-2.0-or-later
/*
 *	Ioctl handler
 *	Linux ethernet bridge
 *
 *	Authors:
 *	Lennert Buytenhek		<buytenh@gnu.org>
 */

#include <linux/capability.h>
#include <linux/compat.h>
#include <linux/kernel.h>
#include <linux/if_bridge.h>
#include <linux/netdevice.h>
#include <linux/slab.h>
#include <linux/times.h>
#include <net/net_namespace.h>
#include <linux/uaccess.h>
#include "br_private.h"

static int get_bridge_ifindices(struct net *net, int *indices, int num)
{
	struct net_device *dev;
	int i = 0;

	rcu_read_lock();
	for_each_netdev_rcu(net, dev) {
		if (i >= num)
			break;
		if (netif_is_bridge_master(dev))
			indices[i++] = dev->ifindex;
	}
	rcu_read_unlock();

	return i;
}

/* called with RTNL */
static void get_port_ifindices(struct net_bridge *br, int *ifindices, int num)
{
	struct net_bridge_port *p;

	list_for_each_entry(p, &br->port_list, list) {
		if (p->port_no < num)
			ifindices[p->port_no] = p->dev->ifindex;
	}
}

/*
 * Format up to a page worth of forwarding table entries
 * userbuf -- where to copy result
 * maxnum  -- maximum number of entries desired
 *            (limited to a page for sanity)
 * offset  -- number of records to skip
 */
static int get_fdb_entries(struct net_bridge *br, void __user *userbuf,
			   unsigned long maxnum, unsigned long offset)
{
	int num;
	void *buf;
	size_t size;

	/* Clamp size to PAGE_SIZE, test maxnum to avoid overflow */
	if (maxnum > PAGE_SIZE/sizeof(struct __fdb_entry))
		maxnum = PAGE_SIZE/sizeof(struct __fdb_entry);

	size = maxnum * sizeof(struct __fdb_entry);

	buf = kmalloc(size, GFP_USER);
	if (!buf)
		return -ENOMEM;

	num = br_fdb_fillbuf(br, buf, maxnum, offset);
	if (num > 0) {
		if (copy_to_user(userbuf, buf,
				 array_size(num, sizeof(struct __fdb_entry))))
			num = -EFAULT;
	}
	kfree(buf);

	return num;
}

/* called with RTNL */
static int add_del_if(struct net_bridge *br, int ifindex, int isadd)
{
	struct net *net = dev_net(br->dev);
	struct net_device *dev;
	int ret;

	if (!ns_capable(net->user_ns, CAP_NET_ADMIN))
		return -EPERM;

	dev = __dev_get_by_index(net, ifindex);
	if (dev == NULL)
		return -EINVAL;

	if (isadd)
		ret = br_add_if(br, dev, NULL);
	else
		ret = br_del_if(br, dev);

	return ret;
}

static struct net_bridge_port *find_port(struct net_bridge *br, int ifindex)
{
	struct net_bridge_port *p;

	list_for_each_entry(p, &br->port_list, list) {
		if (p->dev->ifindex == ifindex)
			return p;
	}
	return NULL;
}

#define BR_UARGS_MAX 4
static int br_dev_read_uargs(unsigned long *args, size_t nr_args,
			     void __user **argp, void __user *data)
{
	int ret;

	if (nr_args < 2 || nr_args > BR_UARGS_MAX)
		return -EINVAL;

	if (in_compat_syscall()) {
		unsigned int cargs[BR_UARGS_MAX];
		int i;

		ret = copy_from_user(cargs, data, nr_args * sizeof(*cargs));
		if (ret)
			goto fault;

		for (i = 0; i < nr_args; ++i)
			args[i] = cargs[i];

		*argp = compat_ptr(args[1]);
	} else {
		ret = copy_from_user(args, data, nr_args * sizeof(*args));
		if (ret)
			goto fault;
		*argp = (void __user *)args[1];
	}

	return 0;
fault:
	return -EFAULT;
}

/*
 * Legacy ioctl's through SIOCDEVPRIVATE
 * This interface is deprecated because it was too difficult
 * to do the translation for 32/64bit ioctl compatibility.
 */
int br_dev_siocdevprivate(struct net_device *dev, struct ifreq *rq,
			  void __user *data, int cmd)
{
	struct net_bridge *br = netdev_priv(dev);
	struct net_bridge_port *p = NULL;
	unsigned long args[4];
	void __user *argp;
	int ret;

	ret = br_dev_read_uargs(args, ARRAY_SIZE(args), &argp, data);
	if (ret)
		return ret;

	switch (args[0]) {
	case BRCTL_ADD_IF:
	case BRCTL_DEL_IF:
		return add_del_if(br, args[1], args[0] == BRCTL_ADD_IF);

	case BRCTL_GET_BRIDGE_INFO:
	{
		struct __bridge_info b;

		memset(&b, 0, sizeof(struct __bridge_info));
		rcu_read_lock();
		memcpy(&b.designated_root, &br->designated_root, 8);
		memcpy(&b.bridge_id, &br->bridge_id, 8);
		b.root_path_cost = br->root_path_cost;
		b.max_age = jiffies_to_clock_t(br->max_age);
		b.hello_time = jiffies_to_clock_t(br->hello_time);
		b.forward_delay = br->forward_delay;
		b.bridge_max_age = br->bridge_max_age;
		b.bridge_hello_time = br->bridge_hello_time;
		b.bridge_forward_delay = jiffies_to_clock_t(br->bridge_forward_delay);
		b.topology_change = br->topology_change;
		b.topology_change_detected = br->topology_change_detected;
		b.root_port = br->root_port;

		b.stp_enabled = (br->stp_enabled != BR_NO_STP);
		b.ageing_time = jiffies_to_clock_t(br->ageing_time);
		b.hello_timer_value = br_timer_value(&br->hello_timer);
		b.tcn_timer_value = br_timer_value(&br->tcn_timer);
		b.topology_change_timer_value = br_timer_value(&br->topology_change_timer);
		b.gc_timer_value = br_timer_value(&br->gc_work.timer);
		rcu_read_unlock();

		if (copy_to_user((void __user *)args[1], &b, sizeof(b)))
			return -EFAULT;

		return 0;
	}

	case BRCTL_GET_PORT_LIST:
	{
		int num, *indices;

		num = args[2];
		if (num < 0)
			return -EINVAL;
		if (num == 0)
			num = 256;
		if (num > BR_MAX_PORTS)
			num = BR_MAX_PORTS;

		indices = kcalloc(num, sizeof(int), GFP_KERNEL);
		if (indices == NULL)
			return -ENOMEM;

		get_port_ifindices(br, indices, num);
		if (copy_to_user(argp, indices, array_size(num, sizeof(int))))
			num =  -EFAULT;
		kfree(indices);
		return num;
	}

	case BRCTL_SET_BRIDGE_FORWARD_DELAY:
		if (!ns_capable(dev_net(dev)->user_ns, CAP_NET_ADMIN))
			return -EPERM;

		ret = br_set_forward_delay(br, args[1]);
		break;

	case BRCTL_SET_BRIDGE_HELLO_TIME:
		if (!ns_capable(dev_net(dev)->user_ns, CAP_NET_ADMIN))
			return -EPERM;

		ret = br_set_hello_time(br, args[1]);
		break;

	case BRCTL_SET_BRIDGE_MAX_AGE:
		if (!ns_capable(dev_net(dev)->user_ns, CAP_NET_ADMIN))
			return -EPERM;

		ret = br_set_max_age(br, args[1]);
		break;

	case BRCTL_SET_AGEING_TIME:
		if (!ns_capable(dev_net(dev)->user_ns, CAP_NET_ADMIN))
			return -EPERM;

		ret = br_set_ageing_time(br, args[1]);
		break;

	case BRCTL_GET_PORT_INFO:
	{
		struct __port_info p;
		struct net_bridge_port *pt;

		rcu_read_lock();
		if ((pt = br_get_port(br, args[2])) == NULL) {
			rcu_read_unlock();
			return -EINVAL;
		}

		memset(&p, 0, sizeof(struct __port_info));
		memcpy(&p.designated_root, &pt->designated_root, 8);
		memcpy(&p.designated_bridge, &pt->designated_bridge, 8);
		p.port_id = pt->port_id;
		p.designated_port = pt->designated_port;
		p.path_cost = pt->path_cost;
		p.designated_cost = pt->designated_cost;
		p.state = pt->state;
		p.top_change_ack = pt->topology_change_ack;
		p.config_pending = pt->config_pending;
		p.message_age_timer_value = br_timer_value(&pt->message_age_timer);
		p.forward_delay_timer_value = br_timer_value(&pt->forward_delay_timer);
		p.hold_timer_value = br_timer_value(&pt->hold_timer);

		rcu_read_unlock();

		if (copy_to_user(argp, &p, sizeof(p)))
			return -EFAULT;

		return 0;
	}

	case BRCTL_SET_BRIDGE_STP_STATE:
		if (!ns_capable(dev_net(dev)->user_ns, CAP_NET_ADMIN))
			return -EPERM;

		/* RouterOS bridge2: the legacy ioctl overloads this command.
		 * bits 1:0 are the STP mode, bit 2 allows the two-port
		 * fast-forward shortcut, bit 3 IGMP snooping, bit 4 VLAN
		 * filtering (args[2] is then the VLAN protocol), bit 5 DHCP
		 * snooping and bit 6 option-82 insertion.
		 */
		if (args[1] & ~0x7fUL)
			return -EINVAL;

		ret = br_stp_set_enabled(br, args[1] & 3, NULL);
		if (ret)
			break;
		if (br->stp_enabled == BR_NO_STP) {
			br->group_fwd_mask = 0xffff;
			br_recalculate_fwd_mask(br);
		}

		br->allow_fast_forward = !!(args[1] & 4);
		ret = br_multicast_toggle(br, !!(args[1] & 8), NULL);
		if (ret)
			break;
		ret = br_vlan_filter_toggle(br, !!(args[1] & 0x10), NULL);
		if (ret)
			break;
		if (args[1] & 0x10)
			br_vlan_set_proto(br, args[2], NULL);
		br->dhcp_snooping = !!(args[1] & 0x20);
		br->add_info_option = !!(args[1] & 0x40);
		br_update_fast_forward(br);
		break;

	case BRCTL_SET_BRIDGE_PRIORITY:
		if (!ns_capable(dev_net(dev)->user_ns, CAP_NET_ADMIN))
			return -EPERM;

		br_stp_set_bridge_priority(br, args[1]);
		ret = 0;
		break;

	case BRCTL_SET_PORT_PRIORITY:
	{
		if (!ns_capable(dev_net(dev)->user_ns, CAP_NET_ADMIN))
			return -EPERM;

		spin_lock_bh(&br->lock);
		if ((p = br_get_port(br, args[1])) == NULL)
			ret = -EINVAL;
		else
			ret = br_stp_set_port_priority(p, args[2]);
		spin_unlock_bh(&br->lock);
		break;
	}

	case BRCTL_SET_PATH_COST:
	{
		if (!ns_capable(dev_net(dev)->user_ns, CAP_NET_ADMIN))
			return -EPERM;

		spin_lock_bh(&br->lock);
		if ((p = br_get_port(br, args[1])) == NULL)
			ret = -EINVAL;
		else
			ret = br_stp_set_path_cost(p, args[2]);
		spin_unlock_bh(&br->lock);
		break;
	}

	case BRCTL_GET_FDB_ENTRIES:
		return get_fdb_entries(br, argp, args[2], args[3]);

/* ------------------------------------------------------------------ */
/* RouterOS bridge2 private controls (vendor ctl.h / br_ioctl.c).      */
/*                                                                    */
/* ADAPTED: the vendor read a raw 4x32-bit array through              */
/* copy_from_user(); 6.18's br_dev_read_uargs() already did that, and */
/* compat_ptr() was applied to argp for 32-bit callers, so the user   */
/* pointers below come from argp instead of args[1]/args[2].          */
/* ------------------------------------------------------------------ */
	case ABRCTL_GET_MC_ROUTER: {
		struct net_bridge_mcast_port *pmctx;
		int is_router = 0;

		spin_lock_bh(&br->multicast_lock);
		if (args[1] == 0) {
			is_router = br_multicast_is_router(&br->multicast_ctx,
							   NULL);
		} else {
			hlist_for_each_entry(pmctx,
					     &br->multicast_ctx.ip4_mc_router_list,
					     ip4_rlist) {
				if (pmctx->port->dev->ifindex == args[1]) {
					is_router = 1;
					break;
				}
			}
		}
		spin_unlock_bh(&br->multicast_lock);

		return is_router;
	}

	case ABRCTL_FDB_FLUSH: {
		unsigned portidx = args[1];
		unsigned vid = args[2];

		spin_lock_bh(&br->lock);
		if (portidx) {
			p = find_port(br, portidx);
			if (!p) {
				spin_unlock_bh(&br->lock);
				return -ENODEV;
			}
		}
		br_fdb_delete_by_port(br, p, vid, 0);
		spin_unlock_bh(&br->lock);
		return 0;
	}

	case ABRCTL_SET_PORTHORIZON:
		ret = -ENODEV;
		spin_lock_bh(&br->lock);
		list_for_each_entry(p, &br->port_list, list) {
			if (p->dev->ifindex == args[1]) {
				br_debug(br, "update %s horizon from 0x%x to 0x%x\n",
					 p->dev->name, p->horizon,
					 (unsigned)args[2]);
				p->horizon = args[2];
				ret = 0;
				break;
			}
		}
		spin_unlock_bh(&br->lock);
		br_update_fast_forward(br);
		return ret;

	case ABRCTL_SET_SWITCH_GROUP: {
		unsigned old = BR_NOSWITCH;

		ret = -ENODEV;
		spin_lock_bh(&br->lock);
		list_for_each_entry(p, &br->port_list, list) {
			if (p->dev->ifindex == args[1]) {
				old = p->switch_group;
				p->switch_group = args[2];
				ret = 0;
				br_debug(p->br, "set group %s %u\n",
					 p->dev->name, p->switch_group);
				break;
			}
		}
		spin_unlock_bh(&br->lock);

		if (ret)
			return ret;

		if (old != p->switch_group) {
			struct net_bridge_fdb_entry *f;
			int type;

			if (p->switch_group == BR_NOSWITCH) {
				br_multicast_offload(p, false);
				type = RTM_DELNEIGH;
			} else {
				br_multicast_offload(p, true);
				type = RTM_NEWNEIGH;
			}

			/* Port left/entered hardware: add or remove all
			 * user-installed entries from the offload.
			 */
			rcu_read_lock();
			hlist_for_each_entry_rcu(f, &br->fdb_list, fdb_node) {
				if (test_bit(BR_FDB_ADDED_BY_USER, &f->flags) &&
				    f->dst == p)
					br_switchdev_fdb_notify(br, f, type);
			}
			rcu_read_unlock();
		}
		br_update_fast_forward(br);
		return 0;
	}

	case ABRCTL_ADD_VLAN: {
		unsigned portidx = args[1];
		unsigned vid = args[2];
		unsigned flags = args[3];
		bool changed;
		int err = -ENODEV;

		if (vid >= VLAN_N_VID)
			return -EINVAL;
		if (!br_opt_get(br, BROPT_VLAN_ENABLED))
			return -EFAULT;

		br_debug(br, "add vlan %d on %d flags %08x\n",
			 vid, portidx, flags);

		if (portidx) {
			list_for_each_entry(p, &br->port_list, list) {
				if (p->dev->ifindex == portidx) {
					err = nbp_vlan_add(p, vid, flags,
							   &changed, NULL);
					break;
				}
			}
		} else {
			flags |= BRIDGE_VLAN_INFO_BRENTRY;
			err = br_vlan_add(br, vid, flags, &changed, NULL);
		}
		return err;
	}

	case ABRCTL_DEL_VLAN: {
		unsigned portidx = args[1];
		unsigned vid = args[2];
		int err = -ENODEV;

		if (vid >= VLAN_N_VID)
			return -EINVAL;
		if (!br_opt_get(br, BROPT_VLAN_ENABLED))
			return -EFAULT;

		br_debug(br, "del vlan %d on %d\n", vid, portidx);

		if (portidx) {
			list_for_each_entry(p, &br->port_list, list) {
				if (p->dev->ifindex == portidx) {
					err = nbp_vlan_delete(p, vid);
					break;
				}
			}
		} else {
			err = br_vlan_delete(br, vid);
		}
		return err;
	}

	case ABRCTL_SET_VLAN_OPTS: {
		unsigned portidx = args[1];
		unsigned vlan_ingress = args[2];

		if (!br_opt_get(br, BROPT_VLAN_ENABLED))
			return -EFAULT;

		spin_lock_bh(&br->lock);
		br_debug(br, "set vlan opts on %u opts %u %lu %lu\n",
			 portidx, vlan_ingress & BR_IN_FRAME_TYPES,
			 (unsigned long)(vlan_ingress & BR_IN_FILTERING),
			 (unsigned long)(vlan_ingress & BR_IN_TAG_STACKING));

		if (!portidx) {
			br->vlan_ingress = vlan_ingress;
			ret = 0;
		} else {
			ret = -ENODEV;
			list_for_each_entry(p, &br->port_list, list) {
				if (p->dev->ifindex == portidx) {
					p->vlan_ingress = vlan_ingress;
					ret = 0;
					break;
				}
			}
		}
		spin_unlock_bh(&br->lock);
		return ret;
	}

	case ABRCTL_SET_PORT_OPTS:
		ret = -ENODEV;
		spin_lock_bh(&br->lock);
		list_for_each_entry(p, &br->port_list, list) {
			if (p->dev->ifindex == args[1]) {
				br_debug(br, "set port %s flag %08x\n",
					 p->dev->name, (unsigned)args[2]);
				p->flags = args[2];
				ret = 0;
				break;
			}
		}
		spin_unlock_bh(&br->lock);
		br_update_fast_forward(br);
		return ret;

	case ABRCTL_SET_INFO_OPT: {
		struct bridge_info_opt req;
		struct net_dhcp_info_opt *old_info, *new_info;

		if (copy_from_user(&req, argp, sizeof(req)))
			return -EFAULT;

		ret = 0;
		spin_lock_bh(&br->lock);

		p = find_port(br, args[1]);
		if (!p) {
			ret = -ENODEV;
			goto out_info_opt1;
		}

		new_info = kzalloc(sizeof(*new_info), GFP_KERNEL);
		if (!new_info) {
			ret = -ENOMEM;
			goto out_info_opt1;
		}

		/* ADAPTED: the vendor used compat_ptr() unconditionally; the
		 * id sizes come from userspace, so bound them to one page and
		 * keep a byte for the NUL terminator the strings need.
		 */
		if (!req.circuit_id_size || req.circuit_id_size > PAGE_SIZE ||
		    !req.remote_id_size || req.remote_id_size > PAGE_SIZE) {
			ret = -EINVAL;
			goto out_info_opt2;
		}

		new_info->circuit_id = kzalloc(req.circuit_id_size, GFP_KERNEL);
		if (!new_info->circuit_id) {
			ret = -ENOMEM;
			goto out_info_opt2;
		}

		new_info->remote_id = kzalloc(req.remote_id_size, GFP_KERNEL);
		if (!new_info->remote_id) {
			ret = -ENOMEM;
			goto out_info_opt3;
		}

		if (copy_from_user(new_info->circuit_id,
				   (void __user *)(unsigned long)req.circuit_id,
				   req.circuit_id_size)) {
			ret = -EFAULT;
			goto out_info_opt4;
		}
		if (copy_from_user(new_info->remote_id,
				   (void __user *)(unsigned long)req.remote_id,
				   req.remote_id_size)) {
			ret = -EFAULT;
			goto out_info_opt4;
		}

		/* Ids are used as C strings (strlen in br_add_info_opt). */
		new_info->circuit_id[req.circuit_id_size - 1] = 0;
		new_info->remote_id[req.remote_id_size - 1] = 0;

		old_info = rcu_dereference_protected(p->info_option,
						     lockdep_is_held(&br->lock));
		rcu_assign_pointer(p->info_option, new_info);
		spin_unlock_bh(&br->lock);

		if (old_info)
			call_rcu(&old_info->rcu, destroy_info_opt);

		return 0;

out_info_opt4:
		kfree(new_info->remote_id);
out_info_opt3:
		kfree(new_info->circuit_id);
out_info_opt2:
		kfree(new_info);
out_info_opt1:
		spin_unlock_bh(&br->lock);
		return ret;
	}

	case ABRCTL_SET_MC_ROUTER:
		ret = -ENODEV;
		if (args[1] == 0) {
			ret = br_multicast_set_router(&br->multicast_ctx,
						      args[2]);
		} else {
			list_for_each_entry(p, &br->port_list, list) {
				if (p->dev->ifindex == args[1]) {
					ret = br_multicast_set_port_router(
						&p->multicast_ctx, args[2]);
					break;
				}
			}
		}
		return ret;

	case ABRCTL_SET_MC_OPTS: {
		struct abrctl_mc_opts x;
		struct net_bridge_mcast *brmctx = &br->multicast_ctx;

		if (copy_from_user(&x, argp, sizeof(x)))
			return -EFAULT;

		spin_lock_bh(&br->multicast_lock);
		brmctx->multicast_last_member_count = x.last_member_count;
		brmctx->multicast_startup_query_count = x.startup_query_count;
		brmctx->multicast_last_member_interval = x.last_member_interval;
		brmctx->multicast_membership_interval = x.membership_interval;
		brmctx->multicast_querier_interval = x.querier_interval;
		brmctx->multicast_query_interval = x.query_interval;
		brmctx->multicast_query_response_interval =
			x.query_response_interval;
		brmctx->multicast_startup_query_interval =
			x.startup_query_interval;
		brmctx->multicast_igmp_version = x.igmp_version;
#if IS_ENABLED(CONFIG_IPV6)
		brmctx->multicast_mld_version = x.mld_version;
#endif
		spin_unlock_bh(&br->multicast_lock);

		return br_multicast_set_querier(brmctx, x.querier);
	}

	case ABRCTL_GET_FAST_FORWARD:
		return br->fast_forward;

	case ABRCTL_GET_MC_QUERIER: {
		struct abrctl_mc_querier queriers[2] = { };

		/* ADAPTED: 6.18 keeps the querier port as an ifindex
		 * (port_ifidx) rather than a net_bridge_port pointer, and the
		 * querier address lives in br_ip.dst.
		 */
		spin_lock_bh(&br->multicast_lock);

		queriers[0].portidx = br->multicast_ctx.ip4_querier.port_ifidx;
		queriers[0].addr.u.ip4 =
			br->multicast_ctx.ip4_querier.addr.dst.ip4;
#if IS_ENABLED(CONFIG_IPV6)
		queriers[1].portidx = br->multicast_ctx.ip6_querier.port_ifidx;
		queriers[1].addr.u.ip6 =
			br->multicast_ctx.ip6_querier.addr.dst.ip6;
#endif
		spin_unlock_bh(&br->multicast_lock);

		if (copy_to_user(argp, &queriers, sizeof(queriers)))
			return -EFAULT;

		return 0;
	}

	default:
		ret = -EOPNOTSUPP;
	}

	if (!ret) {
		if (p)
			br_ifinfo_notify(RTM_NEWLINK, NULL, p);
		else
			netdev_state_change(br->dev);
	}

	return ret;
}

static int old_deviceless(struct net *net, void __user *data)
{
	unsigned long args[3];
	void __user *argp;
	int ret;

	ret = br_dev_read_uargs(args, ARRAY_SIZE(args), &argp, data);
	if (ret)
		return ret;

	switch (args[0]) {
	case BRCTL_GET_VERSION:
		return BRCTL_VERSION;

	case BRCTL_GET_BRIDGES:
	{
		int *indices;
		int ret = 0;

		if (args[2] >= 2048)
			return -ENOMEM;
		indices = kcalloc(args[2], sizeof(int), GFP_KERNEL);
		if (indices == NULL)
			return -ENOMEM;

		args[2] = get_bridge_ifindices(net, indices, args[2]);

		ret = copy_to_user(argp, indices,
				   array_size(args[2], sizeof(int)))
			? -EFAULT : args[2];

		kfree(indices);
		return ret;
	}

	case BRCTL_ADD_BRIDGE:
	case BRCTL_DEL_BRIDGE:
	{
		char buf[IFNAMSIZ];

		if (!ns_capable(net->user_ns, CAP_NET_ADMIN))
			return -EPERM;

		if (copy_from_user(buf, argp, IFNAMSIZ))
			return -EFAULT;

		buf[IFNAMSIZ-1] = 0;

		if (args[0] == BRCTL_ADD_BRIDGE)
			return br_add_bridge(net, buf);

		return br_del_bridge(net, buf);
	}
	}

	return -EOPNOTSUPP;
}

int br_ioctl_stub(struct net *net, unsigned int cmd, void __user *uarg)
{
	int ret = -EOPNOTSUPP;
	struct ifreq ifr;

	if (cmd == SIOCBRADDIF || cmd == SIOCBRDELIF) {
		void __user *data;
		char *colon;

		if (!ns_capable(net->user_ns, CAP_NET_ADMIN))
			return -EPERM;

		if (get_user_ifreq(&ifr, &data, uarg))
			return -EFAULT;

		ifr.ifr_name[IFNAMSIZ - 1] = 0;
		colon = strchr(ifr.ifr_name, ':');
		if (colon)
			*colon = 0;
	}

	rtnl_lock();

	switch (cmd) {
	case SIOCGIFBR:
	case SIOCSIFBR:
		ret = old_deviceless(net, uarg);
		break;
	case SIOCBRADDBR:
	case SIOCBRDELBR:
	{
		char buf[IFNAMSIZ];

		if (!ns_capable(net->user_ns, CAP_NET_ADMIN)) {
			ret = -EPERM;
			break;
		}

		if (copy_from_user(buf, uarg, IFNAMSIZ)) {
			ret = -EFAULT;
			break;
		}

		buf[IFNAMSIZ-1] = 0;
		if (cmd == SIOCBRADDBR)
			ret = br_add_bridge(net, buf);
		else
			ret = br_del_bridge(net, buf);
	}
		break;
	case SIOCBRADDIF:
	case SIOCBRDELIF:
	{
		struct net_device *dev;

		dev = __dev_get_by_name(net, ifr.ifr_name);
		if (!dev || !netif_device_present(dev)) {
			ret = -ENODEV;
			break;
		}
		if (!netif_is_bridge_master(dev)) {
			ret = -EOPNOTSUPP;
			break;
		}

		ret = add_del_if(netdev_priv(dev), ifr.ifr_ifindex, cmd == SIOCBRADDIF);
	}
		break;
	}

	rtnl_unlock();

	return ret;
}
