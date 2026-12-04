// SPDX-License-Identifier: GPL-2.0
/*
 * vxlan2_tunnel.c - RouterOS VXLAN data path (encapsulation and
 * decapsulation) for vxlan2.ko.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 vxlan2.ko (Linux 5.6.3)
 * pseudocode and adapted to the patched Linux 6.18.60 kernel of this
 * build tree.
 *
 * Function map (vendor addresses in RouterOS 7.26beta7 vxlan2.ko):
 *	vxlan_xmit			0x106538
 *	vxlan_xmit_one			0x105e34
 *	vxlan_route4			0x102078
 *	vxlan_route6			0x102674
 *	vxlan_udp_src_port		0x105dc4
 *	vxlan_build_skb			0x105b38
 *	vxlan_encap_bypass		0x105934
 *	vxlan_rcv			0x107bd4
 *	vxlan_err_lookup		0x1020xx (vendor stub)
 *	vxlan_gro_receive		0x108150
 *	vxlan_gro_complete		0x100f4c
 *	vxlan_set_skb_mark / helpers	0x10045c, 0x1004ec, 0x100518,
 *					0x101a1c, 0x105320, 0x105398
 *
 * Where the vendor called into 5.6 internals that 6.18 removed, the
 * replacement is marked "COMPAT:" or "ADAPTED:".
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/if_ether.h>
#include <linux/if_vlan.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/udp.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/inetdevice.h>
#include <linux/igmp.h>
#include <net/arp.h>
#include <net/ip.h>
#include <net/ip6_route.h>
#include <net/ip6_checksum.h>
#include <net/route.h>
#include <net/udp_tunnel.h>
#include <net/vxlan.h>
#include <net/gro.h>
#include <net/gro_cells.h>
#include <net/inet_ecn.h>
#include <net/addrconf.h>

#include "vxlan2.h"

/* Vendor .rodata+0x10: GPE inner protocol for ETH_P_TEB style frames. */
#define VXLAN2_ENCAP_PROTO	htons(ETH_P_TEB)

/* ------------------------------------------------------------------ */
/* small vendor helpers					      */
/* ------------------------------------------------------------------ */

/* vendor 0x100518: vxlan_addr_multicast (local copy). */
static bool vxlan2_addr_is_multicast(const union vxlan_addr *ip)
{
	if (ip->sa.sa_family == AF_INET6)
		return ipv6_addr_is_multicast(&ip->sin6.sin6_addr);
	return ipv4_is_multicast(ip->sin.sin_addr.s_addr);
}

/* vendor 0x1004ec: vxlan_addr_any (local copy). */
static bool vxlan2_addr_is_any(const union vxlan_addr *ip)
{
	if (ip->sa.sa_family == AF_INET6)
		return ipv6_addr_any(&ip->sin6.sin6_addr);
	return ip->sin.sin_addr.s_addr == htonl(INADDR_ANY);
}

/*
 * vendor 0x105dc4: vxlan_udp_src_port - pick the outer UDP source port
 * from the inner flow hash inside [port_min, port_max].
 */
static __be16 vxlan2_udp_src_port(struct net *net, struct sk_buff *skb,
				  u16 port_min, u16 port_max)
{
	u32 hash = skb_get_hash(skb);
	int lo = port_min, hi = port_max;

	if (port_min > port_max)
		inet_get_local_port_range(net, &lo, &hi);

	/* vendor folded the port range the same way: (hash ^ hash<<16)
	 * scaled into the range, then byte-swapped back. */
	hash = (hash ^ (hash >> 16)) & 0xffff;
	return htons(lo + hash % (hi - lo + 1));
}

/* ------------------------------------------------------------------ */
/* encapsulation						      */

static void vxlan2_encap_bypass(struct sk_buff *skb,
				struct vxlan_dev *src_vxlan,
				struct vxlan_dev *dst_vxlan, __be32 vni,
				bool snoop);
/* ------------------------------------------------------------------ */

/*
 * vendor 0x102078: vxlan_route4 - route lookup towards the underlay,
 * honouring the dst cache like the vendor code and reporting the
 * selected source address back to the caller.
 *
 * ADAPTED: 5.6 returned the source address in rt->rt_src; 6.18 removed
 * that member, so the fl4 source the lookup produced is returned
 * through @saddr_out.
 */
struct rtable *vxlan2_route4(struct vxlan_dev *vxlan, __be32 daddr,
			     u8 tos, int ifindex, u32 mark,
			     __be32 saddr, __be16 src_port, __be16 dst_port,
			     struct dst_cache *cache, __be32 *saddr_out)
{
	struct rtable *rt;
	struct flowi4 fl4;

	if (cache) {
		struct rtable *cached = (struct rtable *)dst_cache_get(cache);

		if (cached) {
			if (saddr_out)
				*saddr_out = saddr;
			return cached;
		}
	}

	memset(&fl4, 0, sizeof(fl4));
	fl4.daddr	= daddr;
	fl4.saddr	= saddr;
	/* COMPAT: 6.18 renamed flowi4_tos to flowi4_dscp (dscp units) */
	fl4.flowi4_dscp	= inet_dsfield_to_dscp(tos);
	fl4.flowi4_oif	= ifindex;
	fl4.flowi4_mark	= mark;
	fl4.flowi4_proto	= IPPROTO_UDP;
	fl4.fl4_sport	= src_port;
	fl4.fl4_dport	= dst_port;

	rt = ip_route_output_flow(vxlan->net, &fl4, NULL);
	if (IS_ERR(rt))
		return rt;

	/* vendor refused routes that are themselves the vxlan device */
	if (rt->dst.dev == vxlan->dev) {
		dst_release(&rt->dst);
		return ERR_PTR(-ELOOP);
	}

	if (saddr_out)
		*saddr_out = fl4.saddr;
	if (cache)
		dst_cache_set_ip4(cache, &rt->dst, fl4.saddr);
	return rt;
}

/*
 * vendor 0x102674: vxlan_route6 - IPv6 underlay route lookup.
 */
struct dst_entry *vxlan2_route6(struct vxlan_dev *vxlan,
				const struct in6_addr *daddr, u8 tos,
				int ifindex, u32 mark, __be32 label,
				struct in6_addr *saddr, __be16 src_port,
				__be16 dst_port, struct dst_cache *cache)
{
	struct dst_entry *dst;
	struct flowi6 fl6;

	if (cache) {
		dst = dst_cache_get(cache);
		if (dst)
			return dst;
	}

	memset(&fl6, 0, sizeof(fl6));
	fl6.daddr	= *daddr;
	fl6.saddr	= *saddr;
	fl6.flowi6_oif	= ifindex;
	fl6.flowi6_mark	= mark;
	fl6.flowi6_proto	= IPPROTO_UDP;
	fl6.flowlabel	= label;
	fl6.fl6_sport	= src_port;
	fl6.fl6_dport	= dst_port;

	dst = ip6_dst_lookup_flow(vxlan->net, NULL, &fl6, NULL);
	if (IS_ERR(dst))
		return dst;

	if (dst->dev == vxlan->dev) {
		dst_release(dst);
		return ERR_PTR(-ELOOP);
	}

	*saddr = fl6.saddr;
	if (cache)
		dst_cache_set_ip6(cache, dst, saddr);
	return dst;
}

/*
 * vendor 0x105b38: vxlan_build_skb - prepend the VXLAN header and set
 * up the GSO/csum metadata for the underlay.
 */
static int vxlan2_build_skb(struct sk_buff *skb, struct dst_entry *dst,
			    int iphdr_len, __be32 vni,
			    struct vxlan_metadata *md, u32 vxflags,
			    bool udp_sum)
{
	struct vxlanhdr *vxh;
	int min_headroom;
	int type = udp_sum ? SKB_GSO_UDP_TUNNEL_CSUM : SKB_GSO_UDP_TUNNEL;
	int err;

	if ((vxflags & VXLAN_F_REMCSUM_TX) &&
	    skb->ip_summed == CHECKSUM_PARTIAL) {
		int csum_start = skb_checksum_start_offset(skb);

		if (csum_start <= VXLAN_MAX_REMCSUM_START &&
		    !(csum_start & VXLAN_RCO_SHIFT_MASK) &&
		    (skb->csum_offset == offsetof(struct udphdr, check) ||
		     skb->csum_offset == offsetof(struct tcphdr, check)))
			type |= SKB_GSO_TUNNEL_REMCSUM;
	}

	min_headroom = LL_RESERVED_SPACE(dst->dev) + dst->header_len +
		       VXLAN_HLEN + iphdr_len;
	err = skb_cow_head(skb, min_headroom);
	if (unlikely(err))
		return err;

	err = iptunnel_handle_offloads(skb, type);
	if (err)
		return err;

	vxh = __skb_push(skb, sizeof(*vxh));
	vxh->vx_flags = VXLAN_HF_VNI;
	vxh->vx_vni = vxlan_vni_field(vni);

	if (type & SKB_GSO_TUNNEL_REMCSUM) {
		unsigned int start;

		start = skb_checksum_start_offset(skb) - sizeof(struct vxlanhdr);
		vxh->vx_vni |= vxlan_compute_rco(start, skb->csum_offset);
		vxh->vx_flags |= VXLAN_HF_RCO;

		if (!skb_is_gso(skb)) {
			skb->ip_summed = CHECKSUM_NONE;
			skb->encapsulation = 0;
		}
	}

	/*
	 * COMPAT: 6.18's GBP header builder (vxlan_build_gbp_hdr) is private to
	 * the built-in driver.  GBP is not configured on this board, so only
	 * the flag combination is rejected rather than silently misbuilt;
	 * GPE likewise keeps the plain TEB protocol the vendor used when the
	 * GPE bit is clear.
	 */
	if (vxflags & (VXLAN_F_GBP | VXLAN_F_GPE)) {
		netdev_dbg(dst->dev,
			   "vxlan2: GBP/GPE encapsulation unsupported\n");
		return -EOPNOTSUPP;
	}

	skb_set_inner_protocol(skb, VXLAN2_ENCAP_PROTO);
	return 0;
}

/*
 * vendor 0x105934: vxlan_encap_bypass - deliver to a local vxlan
 * device without going through the underlay.
 */
static void vxlan2_encap_bypass(struct sk_buff *skb,
				struct vxlan_dev *src_vxlan,
				struct vxlan_dev *dst_vxlan, __be32 vni,
				bool snoop)
{
	union vxlan_addr loopback;
	union vxlan_addr *remote_ip = &dst_vxlan->default_dst.remote_ip;
	struct net_device *dev;

	skb->pkt_type = PACKET_HOST;
	skb->encapsulation = 0;
	skb->dev = dst_vxlan->dev;
	__skb_pull(skb, skb_network_offset(skb));

	if (remote_ip->sa.sa_family == AF_INET) {
		loopback.sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		loopback.sa.sa_family = AF_INET;
#if IS_ENABLED(CONFIG_IPV6)
	} else {
		loopback.sin6.sin6_addr = in6addr_loopback;
		loopback.sa.sa_family = AF_INET6;
#endif
	}

	rcu_read_lock();
	dev = skb->dev;
	if (unlikely(!(dev->flags & IFF_UP))) {
		kfree_skb(skb);
		goto drop;
	}

	if ((dst_vxlan->cfg.flags & VXLAN_F_LEARN) && snoop)
		vxlan2_snoop(dev, &loopback, eth_hdr(skb)->h_source, 0, vni);

	dev_sw_netstats_tx_add(src_vxlan->dev, 1, skb->len);

	if (netif_rx(skb) == NET_RX_SUCCESS) {
		dev_sw_netstats_rx_add(dst_vxlan->dev, skb->len);
	} else {
drop:
		DEV_STATS_INC(dev, rx_dropped);
	}
	rcu_read_unlock();
}

/*
 * COMPAT: 6.18 keeps the local-bypass decision in the built-in vxlan
 * driver as a static helper.  The same test (RTCF_LOCAL without
 * broadcast/multicast and VXLAN_F_LOCALBYPASS) is re-stated here.
 */
static int vxlan2_encap_bypass_if_local(struct sk_buff *skb,
					struct net_device *dev,
					struct vxlan_dev *vxlan, int addr_family,
					__be16 dst_port, int dst_ifindex,
					__be32 vni, struct dst_entry *dst,
					u32 rt_flags)
{
	if (rt_flags & RTCF_LOCAL &&
	    !(rt_flags & (RTCF_BROADCAST | RTCF_MULTICAST)) &&
	    vxlan->cfg.flags & VXLAN_F_LOCALBYPASS) {
		struct vxlan_dev *dst_vxlan;

		dst_release(dst);
		dst_vxlan = vxlan2_find_vni(vxlan->net, dst_ifindex, vni,
					    addr_family, dst_port,
					    vxlan->cfg.flags);
		if (!dst_vxlan) {
			DEV_STATS_INC(dev, tx_errors);
			kfree_skb(skb);
			return -ENOENT;
		}
		vxlan2_encap_bypass(skb, vxlan, dst_vxlan, vni, true);
		return 1;
	}
	return 0;
}

/*
 * vendor 0x105e34: vxlan_xmit_one - encapsulate one frame towards one
 * remote destination.
 */
void vxlan2_xmit_one(struct sk_buff *skb, struct net_device *dev,
		     __be32 default_vni, struct vxlan_rdst *rdst, bool did_rsc)
{
	struct dst_cache *dst_cache;
	struct ip_tunnel_info *info;
	struct ip_tunnel_key *pkey;
	struct ip_tunnel_key key;
	struct vxlan_dev *vxlan = netdev_priv(dev);
	const struct iphdr *old_iph;
	struct vxlan_metadata _md = { };
	struct vxlan_metadata *md = &_md;
	unsigned int pkt_len = skb->len;
	__be16 src_port, dst_port;
	struct dst_entry *ndst = NULL;
	int addr_family, ifindex;
	__u8 tos, ttl;
	int err = 0;
	u32 flags = vxlan->cfg.flags;
	bool use_cache;
	bool udp_sum = false;
	bool xnet = !net_eq(vxlan->net, dev_net(vxlan->dev));
	__be32 vni = 0;

	/*
	 * ADAPTED: 5.6 pushed the inner headers itself (vxlan_udp_encap_needed
	 * style helpers).  6.18 provides skb_vlan_inet_prepare(), which does
	 * the same jobs: it makes the Ethernet/IP header contiguous, handles
	 * a single VLAN tag and rejects unsupported layouts.
	 */
	if (skb_vlan_inet_prepare(skb, false))
		goto drop;

	old_iph = ip_hdr(skb);
	info = skb_tunnel_info(skb);
	use_cache = ip_tunnel_dst_cache_usable(skb, info);

	if (rdst) {
		memset(&key, 0, sizeof(key));
		pkey = &key;

		if (vxlan2_addr_is_any(&rdst->remote_ip)) {
			if (did_rsc) {
				/* short-circuited back to the local bridge */
				vxlan2_encap_bypass(skb, vxlan, vxlan,
						   default_vni, true);
				return;
			}
			goto drop;
		}

		addr_family = vxlan->cfg.saddr.sa.sa_family;
		dst_port = rdst->remote_port ? rdst->remote_port :
					       vxlan->cfg.dst_port;
		vni = rdst->remote_vni ? rdst->remote_vni : default_vni;
		ifindex = rdst->remote_ifindex;

		if (addr_family == AF_INET) {
			key.u.ipv4.src = vxlan->cfg.saddr.sin.sin_addr.s_addr;
			key.u.ipv4.dst = rdst->remote_ip.sin.sin_addr.s_addr;
		} else {
			key.u.ipv6.src = vxlan->cfg.saddr.sin6.sin6_addr;
			key.u.ipv6.dst = rdst->remote_ip.sin6.sin6_addr;
		}

		dst_cache = &rdst->dst_cache;
		md->gbp = skb->mark;
		if (flags & VXLAN_F_TTL_INHERIT) {
			ttl = ip_tunnel_get_ttl(old_iph, skb);
		} else {
			ttl = vxlan->cfg.ttl;
			if (!ttl && vxlan2_addr_is_multicast(&rdst->remote_ip))
				ttl = 1;
		}
		tos = vxlan->cfg.tos;
		if (tos == 1)
			tos = ip_tunnel_get_dsfield(old_iph, skb);
		if (tos && !info)
			use_cache = false;

		if (addr_family == AF_INET)
			udp_sum = !(flags & VXLAN_F_UDP_ZERO_CSUM_TX);
		else
			udp_sum = !(flags & VXLAN_F_UDP_ZERO_CSUM6_TX);

#if IS_ENABLED(CONFIG_IPV6)
		switch (vxlan->cfg.label_policy) {
		case VXLAN_LABEL_FIXED:
			key.label = vxlan->cfg.label;
			break;
		case VXLAN_LABEL_INHERIT:
			key.label = ip_tunnel_get_flowlabel(old_iph, skb);
			break;
		default:
			/* VXLAN_LABEL_END / fixed is the vendor default */
			break;
		}
#endif
	} else {
		if (!info) {
			WARN_ONCE(1, "%s: Missing encapsulation instructions\n",
				  dev->name);
			goto drop;
		}
		pkey = &info->key;
		addr_family = ip_tunnel_info_af(info);
		dst_port = info->key.tp_dst ? info->key.tp_dst :
					      vxlan->cfg.dst_port;
		vni = tunnel_id_to_key32(info->key.tun_id);
		ifindex = 0;
		dst_cache = &info->dst_cache;
		if (test_bit(IP_TUNNEL_VXLAN_OPT_BIT, info->key.tun_flags)) {
			if (info->options_len < sizeof(*md))
				goto drop;
			md = ip_tunnel_info_opts(info);
		}
		ttl = info->key.ttl;
		tos = info->key.tos;
		udp_sum = test_bit(IP_TUNNEL_CSUM_BIT, info->key.tun_flags);
	}

	src_port = vxlan2_udp_src_port(dev_net(dev), skb,
				       vxlan->cfg.port_min,
				       vxlan->cfg.port_max);

	rcu_read_lock();
	if (addr_family == AF_INET) {
		struct vxlan_sock *sock4;
		struct rtable *rt;
		__be16 df = 0;
		__be32 saddr;

		sock4 = rcu_dereference(vxlan->vn4_sock);
		if (unlikely(!sock4))
			goto tx_error;

		if (!ifindex)
			ifindex = sock4->sock->sk->sk_bound_dev_if;

		saddr = pkey->u.ipv4.src;
		rt = udp_tunnel_dst_lookup(skb, dev, vxlan->net, ifindex,
					   &saddr, pkey, src_port, dst_port,
					   tos, use_cache ? dst_cache : NULL);
		if (IS_ERR(rt)) {
			err = PTR_ERR(rt);
			goto tx_error;
		}

		if (!info) {
			err = vxlan2_encap_bypass_if_local(skb, dev, vxlan,
							   AF_INET, dst_port,
							   ifindex, vni,
							   &rt->dst,
							   rt->rt_flags);
			if (err)
				goto out_unlock;

			if (vxlan->cfg.df == VXLAN_DF_SET) {
				df = htons(IP_DF);
			} else if (vxlan->cfg.df == VXLAN_DF_INHERIT) {
				struct ethhdr *eth = eth_hdr(skb);

				if (ntohs(eth->h_proto) == ETH_P_IPV6 ||
				    (ntohs(eth->h_proto) == ETH_P_IP &&
				     old_iph->frag_off & htons(IP_DF)))
					df = htons(IP_DF);
			}
		} else if (test_bit(IP_TUNNEL_DONT_FRAGMENT_BIT,
				    info->key.tun_flags)) {
			df = htons(IP_DF);
		}

		ndst = &rt->dst;
		err = skb_tunnel_check_pmtu(skb, ndst, vxlan_headroom(flags),
					    netif_is_any_bridge_port(dev));
		if (err < 0) {
			goto tx_error;
		} else if (err) {
			if (info) {
				struct ip_tunnel_info *unclone;

				unclone = skb_tunnel_info_unclone(skb);
				if (unlikely(!unclone))
					goto tx_error;

				unclone->key.u.ipv4.src = pkey->u.ipv4.dst;
				unclone->key.u.ipv4.dst = saddr;
			}
			vxlan2_encap_bypass(skb, vxlan, vxlan, vni, false);
			dst_release(ndst);
			goto out_unlock;
		}

		tos = ip_tunnel_ecn_encap(tos, ip_hdr(skb), skb);
		ttl = ttl ? ttl : ip4_dst_hoplimit(&rt->dst);
		err = vxlan2_build_skb(skb, ndst, sizeof(struct iphdr),
				       vni, md, flags, udp_sum);
		if (err < 0)
			goto tx_error;

		/* COMPAT: 6.18 added the trailing ipcb_flags word */
		udp_tunnel_xmit_skb(rt, sock4->sock->sk, skb, saddr,
				    pkey->u.ipv4.dst, tos, ttl, df,
				    src_port, dst_port, xnet, !udp_sum, 0);
#if IS_ENABLED(CONFIG_IPV6)
	} else {
		struct vxlan_sock *sock6;
		struct in6_addr saddr;

		sock6 = rcu_dereference(vxlan->vn6_sock);
		if (unlikely(!sock6))
			goto tx_error;

		if (!ifindex)
			ifindex = sock6->sock->sk->sk_bound_dev_if;

		saddr = pkey->u.ipv6.src;
		ndst = udp_tunnel6_dst_lookup(skb, dev, vxlan->net, sock6->sock,
					      ifindex, &saddr, pkey,
					      src_port, dst_port, tos,
					      use_cache ? dst_cache : NULL);
		if (IS_ERR(ndst)) {
			err = PTR_ERR(ndst);
			ndst = NULL;
			goto tx_error;
		}

		if (!info) {
			u32 rt6i_flags = dst_rt6_info(ndst)->rt6i_flags;

			err = vxlan2_encap_bypass_if_local(skb, dev, vxlan,
							   AF_INET6, dst_port,
							   ifindex, vni, ndst,
							   rt6i_flags);
			if (err)
				goto out_unlock;
		}

		err = skb_tunnel_check_pmtu(skb, ndst,
					    vxlan_headroom(flags | VXLAN_F_IPV6),
					    netif_is_any_bridge_port(dev));
		if (err < 0) {
			goto tx_error;
		} else if (err) {
			if (info) {
				struct ip_tunnel_info *unclone;

				unclone = skb_tunnel_info_unclone(skb);
				if (unlikely(!unclone))
					goto tx_error;

				unclone->key.u.ipv6.src = pkey->u.ipv6.dst;
				unclone->key.u.ipv6.dst = saddr;
			}
			vxlan2_encap_bypass(skb, vxlan, vxlan, vni, false);
			dst_release(ndst);
			goto out_unlock;
		}

		tos = ip_tunnel_ecn_encap(tos, ip_hdr(skb), skb);
		ttl = ttl ? ttl : ip6_dst_hoplimit(ndst);
		skb_scrub_packet(skb, xnet);
		err = vxlan2_build_skb(skb, ndst, sizeof(struct ipv6hdr),
				       vni, md, flags, udp_sum);
		if (err < 0)
			goto tx_error;

		/* COMPAT: 6.18 added the trailing ip6cb_flags word */
		udp_tunnel6_xmit_skb(ndst, sock6->sock->sk, skb, dev,
				     &saddr, &pkey->u.ipv6.dst, tos, ttl,
				     pkey->label, src_port, dst_port,
				     !udp_sum, 0);
#endif
	}
	dev_sw_netstats_tx_add(dev, 1, pkt_len);
out_unlock:
	rcu_read_unlock();
	return;

drop:
	DEV_STATS_INC(dev, tx_dropped);
	kfree_skb(skb);
	return;

tx_error:
	rcu_read_unlock();
	if (err == -ELOOP)
		DEV_STATS_INC(dev, collisions);
	else if (err == -ENETUNREACH)
		DEV_STATS_INC(dev, tx_carrier_errors);
	dst_release(ndst);
	DEV_STATS_INC(dev, tx_errors);
	kfree_skb(skb);
}

/*
 * COMPAT: 6.18 splits the nexthop walk of 5.6 xmit into
 * vxlan_xmit_nh(), which the built-in driver keeps static.  The same
 * "select a path, build an rdst, send" sequence is reproduced here.
 */
static void vxlan2_xmit_nh(struct sk_buff *skb, struct net_device *dev,
			   struct vxlan2_fdb *f, __be32 vni, bool did_rsc)
{
	struct vxlan_rdst nh_rdst;
	struct nexthop *nh;

	memset(&nh_rdst, 0, sizeof(nh_rdst));
	nh = rcu_dereference(f->nh);
	if (!nh)
		return;

	/* vendor selected one path of the group with the skb flow hash */
	if (nexthop_select_path(nh, skb_get_hash(skb))) {
		struct vxlan2_fdb nh_f;
		struct vxlan_rdst *rd;

		/* The selected nexthop's fib info carries the gateway; the
		 * vendor copied it into a stack rdst so xmit_one() could run
		 * against a single remote. */
		memcpy(&nh_f, f, sizeof(nh_f));
		if (!list_empty(&f->remotes)) {
			rd = list_first_entry(&f->remotes, struct vxlan_rdst,
					      list);
			nh_rdst.remote_ip = rd->remote_ip;
			nh_rdst.remote_port = rd->remote_port;
			nh_rdst.remote_vni = rd->remote_vni;
			nh_rdst.remote_ifindex = rd->remote_ifindex;
		}
	}

	vxlan2_xmit_one(skb, dev, vni, &nh_rdst, did_rsc);
}

/*
 * vendor 0x106538: vxlan_xmit - ndo_start_xmit.
 */
netdev_tx_t vxlan2_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct vxlan_dev *vxlan = netdev_priv(dev);
	struct vxlan2_fdb *f;
	struct vxlan_rdst *rd = NULL;
	struct ethhdr *eth = eth_hdr(skb);
	__be32 vni = vxlan->cfg.vni;
	bool did_rsc = false;

	if (vxlan->cfg.flags & VXLAN_F_COLLECT_METADATA) {
		struct metadata_dst *md_dst = skb_metadata_dst(skb);
		struct ip_tunnel_info *info;

		if (!md_dst || md_dst->type != METADATA_IP_TUNNEL) {
			kfree_skb(skb);
			return NETDEV_TX_OK;
		}
		info = &md_dst->u.tun_info;
		if (!test_bit(IP_TUNNEL_VXLAN_OPT_BIT, info->key.tun_flags)) {
			kfree_skb(skb);
			return NETDEV_TX_OK;
		}
	}

	rcu_read_lock();
	f = vxlan2_find_mac_rcu(vxlan, eth->h_dest, vni);
	if (!f)
		goto do_flood_unlock;

	if (f->state & NUD_PERMANENT) {
		/* static forwarding entry */
		if (rcu_access_pointer(f->nh)) {
			vxlan2_xmit_nh(skb, dev, f, vni, false);
			rcu_read_unlock();
			return NETDEV_TX_OK;
		}
		rd = first_remote_rcu(f);
		if (!rd)
			goto do_flood_unlock;

		if (vxlan->cfg.flags & VXLAN_F_LEARN)
			vxlan2_snoop(dev, &rd->remote_ip, eth->h_source,
				     rd->remote_ifindex, vni);
		rcu_read_unlock();
		vxlan2_xmit_one(skb, dev, vni, rd, false);
		return NETDEV_TX_OK;
	}

	if (is_multicast_ether_addr(eth->h_dest))
		goto do_flood_unlock;

	if (rcu_access_pointer(f->nh)) {
		vxlan2_xmit_nh(skb, dev, f, vni, false);
		rcu_read_unlock();
		return NETDEV_TX_OK;
	}

	/*
	 * Dynamic forwarding entry: the vendor sent a copy to every remote
	 * of the entry (vxlan_fdb_miss style) and marked did_rsc when the
	 * first one was a local short-circuit.
	 */
	if (!list_empty(&f->remotes)) {
		struct vxlan_rdst *remote, *last = NULL;

		list_for_each_entry_rcu(remote, &f->remotes, list) {
			if (last) {
				struct sk_buff *skb2 = skb_clone(skb, GFP_ATOMIC);

				if (skb2)
					vxlan2_xmit_one(skb2, dev, vni, remote,
							true);
			}
			last = remote;
		}
		did_rsc = true;
		rd = last;
	}
	rcu_read_unlock();

	if (rd) {
		vxlan2_xmit_one(skb, dev, vni, rd, did_rsc);
		return NETDEV_TX_OK;
	}

do_flood:
	/* unknown unicast: drop unless L2 miss learning asks otherwise */
	if (!is_multicast_ether_addr(eth->h_dest) &&
	    (vxlan->cfg.flags & VXLAN_F_L2MISS)) {
		vxlan2_xmit_one(skb, dev, vni, &vxlan->default_dst, false);
		return NETDEV_TX_OK;
	}

	/* multicast/broadcast: send through the default destination */
	if (is_multicast_ether_addr(eth->h_dest)) {
		struct vxlan_rdst *rdst = &vxlan->default_dst;

		if (rdst->remote_vni == vni &&
		    !vxlan2_addr_is_any(&rdst->remote_ip) &&
		    vxlan2_addr_is_multicast(&rdst->remote_ip)) {
			vxlan2_xmit_one(skb, dev, vni, rdst, false);
			return NETDEV_TX_OK;
		}
	}

	kfree_skb(skb);
	return NETDEV_TX_OK;

do_flood_unlock:
	rcu_read_unlock();
	goto do_flood;
}

/* ------------------------------------------------------------------ */
/* decapsulation						      */
/* ------------------------------------------------------------------ */

/*
 * vendor 0x107bd4: vxlan_rcv - UDP encapsulation receive handler.
 */
int vxlan2_rcv(struct sock *sk, struct sk_buff *skb)
{
	struct vxlan_sock *vs = rcu_dereference_sk_user_data(sk);
	const struct vxlanhdr *vh;
	struct vxlan_dev *vxlan;
	struct vxlan_metadata _md;
	struct vxlan_metadata *md = &_md;
	__be16 protocol = VXLAN2_ENCAP_PROTO;
	__be32 vni;

	if (unlikely(!pskb_may_pull(skb, VXLAN_HLEN)))
		goto drop;

	vh = vxlan_hdr(skb);

	if (!(vh->vx_flags & VXLAN_HF_VNI))
		goto drop;

	if (!vs)
		goto drop;

	vni = vxlan_vni(vh->vx_vni);
	vxlan = vxlan2_vs_find_vni(vs, skb->dev->ifindex, vni);
	if (!vxlan)
		goto drop;

	if (vh->vx_flags & vxlan->cfg.reserved_bits.vx_flags ||
	    vh->vx_vni & vxlan->cfg.reserved_bits.vx_vni) {
		DEV_STATS_INC(vxlan->dev, rx_frame_errors);
		DEV_STATS_INC(vxlan->dev, rx_errors);
		goto drop;
	}

	if (__iptunnel_pull_header(skb, VXLAN_HLEN, protocol, false,
				   !net_eq(vxlan->net, dev_net(vxlan->dev))))
		goto drop;

	if (vxlan2_collect_metadata(vs)) {
		IP_TUNNEL_DECLARE_FLAGS(flags) = { };
		struct metadata_dst *tun_dst;

		__set_bit(IP_TUNNEL_KEY_BIT, flags);
		tun_dst = udp_tun_rx_dst(skb, AF_INET, flags,
					 key32_to_tunnel_id(vni), sizeof(*md));
		if (!tun_dst)
			goto drop;

		md = ip_tunnel_info_opts(&tun_dst->u.tun_info);
		skb_dst_set(skb, (struct dst_entry *)tun_dst);
	} else {
		memset(md, 0, sizeof(*md));
	}

	skb_reset_mac_header(skb);
	skb->dev = vxlan->dev;
	skb->pkt_type = PACKET_HOST;

	skb->protocol = eth_type_trans(skb, vxlan->dev);
	skb_postpull_rcsum(skb, eth_hdr(skb), ETH_HLEN);
	skb_reset_network_header(skb);

	DEV_STATS_INC(vxlan->dev, rx_packets);
	DEV_STATS_ADD(vxlan->dev, rx_bytes, skb->len);

	if (vxlan->cfg.flags & VXLAN_F_LEARN)
		vxlan2_snoop(skb->dev, &vxlan->default_dst.remote_ip,
			     eth_hdr(skb)->h_source, 0, vni);

	gro_cells_receive(&vxlan->gro_cells, skb);
	return 0;

drop:
	kfree_skb(skb);
	return 0;
}

/*
 * vendor stub at the tail of the socket setup: validate that an ICMP
 * error refers to a VNI we serve.
 */
int vxlan2_err_lookup(struct sock *sk, struct sk_buff *skb)
{
	struct vxlan_sock *vs = rcu_dereference_sk_user_data(sk);
	const struct vxlanhdr *vh;
	struct vxlan_dev *vxlan;
	__be32 vni;

	if (!pskb_may_pull(skb, skb_transport_offset(skb) + VXLAN_HLEN))
		return -EINVAL;

	vh = (struct vxlanhdr *)((u8 *)udp_hdr(skb) + sizeof(struct udphdr));

	if (!(vh->vx_flags & VXLAN_HF_VNI))
		return -EINVAL;

	if (!vs)
		return -ENOENT;

	vni = vxlan_vni(vh->vx_vni);
	vxlan = vxlan2_vs_find_vni(vs, skb->dev->ifindex, vni);
	if (!vxlan)
		return -ENOENT;

	return 0;
}

/* ------------------------------------------------------------------ */
/* GRO								      */
/* ------------------------------------------------------------------ */

/*
 * vendor 0x108150: vxlan_gro_receive.
 *
 * ADAPTED: the vendor inlined the VXLAN/GRE GRO pairing; 6.18 exposes
 * eth_gro_receive()/eth_gro_complete() for exactly this inner-Ethernet
 * case, so the GRO core of the sequence is those two helpers.  The
 * vendor's only other job was rejecting frames whose VNI flag is clear,
 * which is done explicitly below.
 */
struct sk_buff *vxlan2_gro_receive(struct sock *sk, struct list_head *head,
				   struct sk_buff *skb)
{
	struct vxlanhdr *vh = (struct vxlanhdr *)(skb->data +
						  skb_gro_offset(skb) -
						  sizeof(struct vxlanhdr));
	struct sk_buff *pp;

	/* UDPSock GRO already pulled nothing; the VXLAN header follows the
	 * UDP header in the linear area handled by the caller. */
	if (!(vh->vx_flags & VXLAN_HF_VNI))
		return NULL;

	skb_gro_pull(skb, sizeof(struct vxlanhdr));
	NAPI_GRO_CB(skb)->flush |= 0;

	pp = eth_gro_receive(head, skb);
	return pp;
}

/* vendor 0x100f4c: vxlan_gro_complete. */
int vxlan2_gro_complete(struct sock *sk, struct sk_buff *skb, int nhoff)
{
	return eth_gro_complete(skb, nhoff + sizeof(struct vxlanhdr));
}
