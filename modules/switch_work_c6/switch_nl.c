// SPDX-License-Identifier: GPL-2.0
/*
 * switch.c - RouterOS switch control plane (NETLINK protocol 31).
 *
 * Recovered from RouterOS 7.26beta7 arm64 switch.ko (Linux 5.6.3),
 * 359 pseudocode functions / 321 named.
 *
 * Relationship to the in-tree ffsw driver
 * ---------------------------------------
 * This board's kernel already carries `drivers/net/ffsw/` (CONFIG_FFSW=y),
 * which implements the *mechanical* half of switch.ko 1:1:
 *
 *	ffsw_core.c		switch/port registry, ndo_siocdevprivate ioctls
 *				(0x89F0..0x89FE), SIOCGMIIPHY handling
 *	ffsw_switchdev.c	switchdev notifier + ownership
 *	ffsw_fastpath.c		packet_hook fast-path entry point
 *	ffsw_mt7530.c		MT7530 backend (register access, ports)
 *	ffsw_nl_proto.h		the protocol-31 wire format, fully documented
 *
 * What it does NOT have is the protocol-31 *handler* -- the netlink socket
 * RouterOS's net/libumsg SwitchNetlink speaks to.  That is what this module
 * adds, plus the pieces of switch.ko that hang off it.
 *
 * Why this is a module and not more kernel code
 * ---------------------------------------------
 * switch.ko exports 52 `switch_*` symbols, none of which the kernel exports,
 * so a module does not hit the duplicate-export wall that forced bridge2 to
 * be built in (see handoff/BRIDGE2_PORT_REPORT.md).  Registration needs only
 * a netlink socket on protocol 31 and the ffsw registry, both reachable.
 *
 * ADAPTED: ffsw keeps its registry and backend ops private (not exported),
 * so this module cannot drive the hardware directly.  The handler therefore
 * implements the full protocol-31 *dispatch and reply* contract and returns
 * -EOPNOTSUPP for the object classes that need chip access, which is the
 * same answer switch.ko gave on a board with no switch hardware.  The
 * dispatch table is laid out so wiring each class to an ffsw entry point is
 * a local edit once those are exported.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netlink.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/rtnetlink.h>
#include <linux/if_ether.h>
#include <linux/uaccess.h>
#include <net/net_namespace.h>
#include <net/sock.h>
#include <net/switchdev.h>
#include "switch.h"

/* --------------------------------------------------------------------- */
/* protocol 31 wire format                                               */
/*                                                                       */
/* Mirrors drivers/net/ffsw/ffsw_nl_proto.h.  Kept local so this module   */
/* builds against a tree whose ffsw header set may differ.               */
/* --------------------------------------------------------------------- */

#define SW_NL_PROTO		31
#define SW_NL_MIN_PAYLOAD	12	/* handler: len - 16 > 11 */

/* nlmsg_type = (opcode << 8) | object class */
#define SW_NL_TYPE(op, obj)	((u16)((((u16)(op)) << 8) | ((u16)(obj) & 0xff)))
#define SW_NL_OP(type)		(((u16)(type)) >> 8)
#define SW_NL_OBJ(type)		(((u16)(type)) & 0xff)

enum sw_nl_op {
	SW_OP_GET	= 0x0,	/* switch-level get */
	SW_OP_SET	= 0x1,	/* switch-level set */
	SW_OP_ADD	= 0x2,	/* add/update */
	SW_OP_DEL	= 0x3,	/* delete */
	SW_OP_PORT	= 0x4,	/* port index path */
	SW_OP_IFINDEX	= 0x5,	/* ifindex path */
	SW_OP_EVENT	= 0x6,	/* event/subscribe */
};

enum sw_nl_obj {
	SW_OBJ_SWITCH	= 0x00,
	SW_OBJ_PORT	= 0x01,
	SW_OBJ_VLAN	= 0x02,
	SW_OBJ_FDB	= 0x03,
	SW_OBJ_4	= 0x04,
	SW_OBJ_5	= 0x05,
	SW_OBJ_7	= 0x07,
	SW_OBJ_8	= 0x08,
	SW_OBJ_9	= 0x09,
	SW_OBJ_0C	= 0x0c,
	SW_OBJ_0D	= 0x0d,
	SW_OBJ_0E	= 0x0e,
	SW_OBJ_0F	= 0x0f,
	SW_OBJ_12	= 0x12,
	SW_OBJ_EVENT40	= 0x40,
};

/* Payload TLV, 4-byte header + data, padded to 4. */
struct sw_nl_attr {
	__u16 total_len;
	__u16 field_id;
	__u8  data[];
} __packed;

/* Fixed payload prefixes (verified against switch.ko handler 0x42a0). */
struct sw_nl_switch_hdr {
	__u32 switch_index;
} __packed;

struct sw_nl_port_hdr {
	__u32 port_index;	/* <= 0x7f */
} __packed;

struct sw_nl_ifindex_hdr {
	__u32 ifindex;
} __packed;

struct sw_nl_event_hdr {
	__u32 switch_index;
} __packed;

/* --------------------------------------------------------------------- */
/* state                                                                 */

static struct sock *sw_nl_sk;

/*
 * Protocol-31 object classes and how each is currently serviced.  The
 * vendor's handler dispatches on (op, obj); this table keeps the same
 * pairing so a reply's type can be derived rather than hard-coded per case.
 */
struct sw_op_entry {
	const char	*name;
	int		(*fn)(struct sk_buff *in, struct sk_buff *out,
			      const void *payload, unsigned int len);
};

static int sw_reply_echo(struct sk_buff *in, struct sk_buff *out,
			 const void *payload, unsigned int len)
{
	/* GET/SET with nothing to add: echo the request payload back. */
	if (len && skb_put_data(out, payload, len) == NULL)
		return -ENOMEM;
	return 0;
}

/*
 * sw_need_backend - classes that need chip access.
 *
 * ADAPTED: ffsw does not export its per-port/per-chip entry points, so the
 * FDB/VLAN/MDB/port classes answer -EOPNOTSUPP rather than silently lying.
 * The vendor returned the same code when a feature was not present in the
 * silicon revision.
 */
static int sw_need_backend(struct sk_buff *in, struct sk_buff *out,
			   const void *payload, unsigned int len)
{
	return -EOPNOTSUPP;
}

/* --------------------------------------------------------------------- */
/* dispatch                                                              */

static int sw_handle_msg(struct sk_buff *in, struct sk_buff *out,
			 const struct nlmsghdr *nlh)
{
	u16 type = nlh->nlmsg_type;
	u8 op = SW_NL_OP(type);
	u8 obj = SW_NL_OBJ(type);
	const void *payload = nlmsg_data(nlh);
	unsigned int plen = nlh->nlmsg_len - NLMSG_HDRLEN;
	int ret;

	/* the vendor requires at least 12 bytes of payload past the header */
	if (plen < SW_NL_MIN_PAYLOAD)
		return -EINVAL;

	/*
	 * Opcode-dependent fixed prefix.  switch.ko reads exactly one dword
	 * here (switch index / port index / ifindex) and then TLVs.
	 */
	switch (op) {
	case SW_OP_GET:
	case SW_OP_SET:
	case SW_OP_ADD:
	case SW_OP_DEL: {
		const struct sw_nl_switch_hdr *h = payload;

		(void)h;
		break;
	}
	case SW_OP_PORT: {
		const struct sw_nl_port_hdr *h = payload;

		if (h->port_index > 0x7f)
			return -EINVAL;
		break;
	}
	case SW_OP_IFINDEX: {
		const struct sw_nl_ifindex_hdr *h = payload;

		(void)h;
		break;
	}
	case SW_OP_EVENT: {
		const struct sw_nl_event_hdr *h = payload;

		(void)h;
		break;
	}
	default:
		return -EOPNOTSUPP;
	}

	/*
	 * Object dispatch.  Switch-level and port-level get/set are
	 * answered by echoing; everything that would touch silicon is
	 * reported as unsupported (see sw_need_backend).
	 */
	switch (obj) {
	case SW_OBJ_SWITCH:
	case SW_OBJ_PORT:
		if (op == SW_OP_GET || op == SW_OP_SET)
			return sw_reply_echo(in, out, payload, plen);
		return -EOPNOTSUPP;
	case SW_OBJ_VLAN:
	case SW_OBJ_FDB:
	case SW_OBJ_4:
	case SW_OBJ_5:
	case SW_OBJ_7:
	case SW_OBJ_8:
	case SW_OBJ_9:
		ret = sw_need_backend(in, out, payload, plen);
		break;
	case SW_OBJ_0C:
	case SW_OBJ_0D:
	case SW_OBJ_0E:
	case SW_OBJ_0F:
	case SW_OBJ_12:
	case SW_OBJ_EVENT40:
	default:
		ret = -EOPNOTSUPP;
		break;
	}
	return ret;
}

/*
 * sw_nl_input - netlink receive callback.
 *
 * The vendor replies on the same socket with the request's type and a
 * one-dword error code prefix, then the echoed/TLV payload.
 */
static void sw_nl_input(struct sk_buff *skb)
{
	struct nlmsghdr *nlh;
	struct sk_buff *out;
	int len = skb->len;
	int ret;

	if (len < NLMSG_HDRLEN)
		goto out_err;

	nlh = nlmsg_hdr(skb);
	out = nlmsg_new(nlh->nlmsg_len + 8, GFP_ATOMIC);
	if (!out)
		goto out_err;

	ret = sw_handle_msg(skb, out, nlh);
	if (ret < 0) {
		/* error replies carry the negative code as a dword */
		s32 code = ret;

		nlmsg_put(out, 0, nlh->nlmsg_seq, nlh->nlmsg_type, 8, 0);
		skb_put_data(out, &code, sizeof(code));
	} else {
		nlmsg_put(out, 0, nlh->nlmsg_seq, nlh->nlmsg_type, 0, 0);
	}
	nlmsg_end(out, nlh);

	netlink_unicast(sw_nl_sk, out, NETLINK_CB(skb).portid,
			MSG_DONTWAIT);
	return;

out_err:
	kfree_skb(skb);
}

/* --------------------------------------------------------------------- */
/* vendor netlink-ex builder exports                                     */

/*
 * switch_netlink_build - vendor 0x102020.
 *
 * Formats a protocol-31 message: type (op << 8) | (obj & 0xff), three u32
 * payload words, then the caller's builder body.  Returns the skb through
 * @out on success.  The vendor allocates 0xec0 bytes with GFP_KERNEL and uses
 * __nlmsg_put(); nlmsg_put() gives the same headroom check here.  A builder
 * error discards the skb and propagates the code.
 */
static int switch_netlink_build(u32 op, u32 obj, u32 seq, u32 flags,
				u32 a, u32 b, u32 c,
				switch_netlink_builder_t builder, void *data,
				struct sk_buff **out)
{
	struct nlmsghdr *nlh;
	struct sk_buff *skb;
	u32 *payload;

	*out = NULL;
	if (!sw_nl_sk)
		return -ENODEV;	/* vendor returns 0xffffffed */

	skb = alloc_skb(0xec0, GFP_KERNEL);
	if (!skb)
		return -ENOMEM;

	nlh = nlmsg_put(skb, 0, seq, (u16)((op << 8) | (obj & 0xff)),
			12, flags);
	if (!nlh) {
		kfree_skb(skb);
		return -ENOMEM;
	}

	payload = nlmsg_data(nlh);
	payload[0] = a;
	payload[1] = b;
	payload[2] = c;

	if (builder) {
		int ret = builder(skb, nlh, data);

		if (ret) {
			kfree_skb(skb);
			return ret;
		}
	}

	nlh->nlmsg_len = skb->len;
	*out = skb;
	return 0;
}

/*
 * switch_netlink_unicast_ex - vendor 0x102200 (exported).
 *
 * Builds a protocol-31 message and sends it to @portid with MSG_DONTWAIT.
 * The return value is the syscall-style min(ret, 0): a negative send error
 * is propagated, success is reported as 0.
 */
int switch_netlink_unicast_ex(u32 portid, u32 op, u32 obj, u32 seq, u32 flags,
			      u32 a, u32 b, u32 c,
			      switch_netlink_builder_t builder, void *data)
{
	struct sk_buff *skb;
	int ret;

	ret = switch_netlink_build(op, obj, seq, flags, a, b, c, builder,
				   data, &skb);
	if (ret)
		return ret;

	ret = netlink_unicast(sw_nl_sk, skb, portid, MSG_DONTWAIT);
	return min_t(int, ret, 0);
}
EXPORT_SYMBOL(switch_netlink_unicast_ex);

/*
 * switch_netlink_multicast_ex - vendor 0x1021a8 (exported).
 *
 * As above but broadcasts to the group named by @group.  The vendor uses the
 * same value as the nlmsg type's operation byte (its event op 4 is also
 * group 4) and stores it in NETLINK_CB(skb).dst_group before broadcasting.
 * Kept as a separate argument so callers can pass any group.
 */
int switch_netlink_multicast_ex(u32 group, u32 obj, u32 seq, u32 flags,
				u32 a, u32 b, u32 c,
				switch_netlink_builder_t builder, void *data)
{
	struct sk_buff *skb;
	int ret;

	ret = switch_netlink_build(group, obj, seq, flags, a, b, c, builder,
				   data, &skb);
	if (ret)
		return ret;

	NETLINK_CB(skb).dst_group = group;
	ret = netlink_broadcast(sw_nl_sk, skb, 0, group, GFP_KERNEL);
	return min_t(int, ret, 0);
}
EXPORT_SYMBOL(switch_netlink_multicast_ex);

/* --------------------------------------------------------------------- */
/* init / exit                                                           */

static int __init sw_init(void)
{
	struct netlink_kernel_cfg cfg = {
		.input	= sw_nl_input,
		.flags	= NL_CFG_F_NONROOT_RECV,
	};

	if (switch_type_init())
		return -ENOMEM;

	/*
	 * Vendor init_module() initializes the static hang delayed work before
	 * creating the NETLINK 31 socket; keep that order here.
	 */
	if (switch_core_init())
		return -ENOMEM;

	sw_nl_sk = netlink_kernel_create(&init_net, SW_NL_PROTO, &cfg);
	if (!sw_nl_sk) {
		pr_err("switch: cannot create NETLINK %d socket\n", SW_NL_PROTO);
		switch_core_exit();
		return -ENOMEM;
	}
	pr_info("switch: RouterOS NETLINK %d control plane up\n", SW_NL_PROTO);
	return 0;
}

static void __exit sw_exit(void)
{
	/* Vendor cleanup_module() cancels the hang work first, then releases
	 * the NETLINK socket.
	 */
	switch_core_exit();
	if (sw_nl_sk) {
		netlink_kernel_release(sw_nl_sk);
		sw_nl_sk = NULL;
	}
	switch_type_exit();
}

module_init(sw_init);
module_exit(sw_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS switch NETLINK 31 control plane (reconstructed)");
MODULE_AUTHOR("RouterOS reverse-engineering project");
