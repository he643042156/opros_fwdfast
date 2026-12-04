#!/usr/bin/env python3
"""Install RouterOS-compatible fast-path hooks into a writable kernel tree.

Usage: python3 apply_kernel_support.py <kernel-dir>

The script is idempotent: files that already contain the ROS_FASTPATH marker
are left untouched.  It never modifies the original PONWRT build tree.
"""
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MARK = "ROS_FASTPATH_HOOKS"

DEV_DEFS = f"""
/* ---- {MARK}: RouterOS-compatible private hook points --------------- */
int (*rx_handler_hook)(struct sk_buff *skb) __read_mostly;
EXPORT_SYMBOL_GPL(rx_handler_hook);
int (*tx_handler_hook)(struct sk_buff *skb) __read_mostly;
EXPORT_SYMBOL_GPL(tx_handler_hook);
void (*netif_receive_try_fp)(struct sk_buff *skb) __read_mostly;
EXPORT_SYMBOL_GPL(netif_receive_try_fp);
void (*fp_ptype_all_changed)(int add) __read_mostly;
EXPORT_SYMBOL_GPL(fp_ptype_all_changed);
void (*fp_nf_changed)(int add, u8 pf) __read_mostly;
EXPORT_SYMBOL_GPL(fp_nf_changed);
void (*fp_xfrm_changed)(int add) __read_mostly;
EXPORT_SYMBOL_GPL(fp_xfrm_changed);

DEFINE_STATIC_KEY_FALSE(rx_handler_jump);
EXPORT_SYMBOL_GPL(rx_handler_jump);
DEFINE_STATIC_KEY_FALSE(tx_handler_jump);
EXPORT_SYMBOL_GPL(tx_handler_jump);

DEFINE_PER_CPU(int, per_cpu_netif_receive_depth);
EXPORT_PER_CPU_SYMBOL_GPL(per_cpu_netif_receive_depth);

"""

ADD_PACK_OLD = """void dev_add_pack(struct packet_type *pt)
{
\tstruct list_head *head = ptype_head(pt);

\tif (WARN_ON_ONCE(!head))
\t\treturn;

\tspin_lock(&ptype_lock);
\tlist_add_rcu(&pt->list, head);
\tspin_unlock(&ptype_lock);
}"""

ADD_PACK_NEW = f"""void dev_add_pack(struct packet_type *pt)
{{
\tstruct list_head *head = ptype_head(pt);

\tif (WARN_ON_ONCE(!head))
\t\treturn;

\tspin_lock(&ptype_lock);
\tlist_add_rcu(&pt->list, head);
\tspin_unlock(&ptype_lock);
\t/* {MARK}_PTYPE_ADD */
\tif (pt->type == htons(ETH_P_ALL) && fp_ptype_all_changed)
\t\tfp_ptype_all_changed(1);
}}"""

RX_OLD = """\t\t__vlan_hwaccel_clear_tag(skb);
\t}

\ttype = skb->protocol;"""

RX_NEW = f"""\t\t__vlan_hwaccel_clear_tag(skb);
\t}}

\t/* {MARK}_RX: RouterOS rx_handler_hook (Image726 0xBCF758). */
\tif (static_branch_unlikely(&rx_handler_jump) && rx_handler_hook) {{
\t\tif (rx_handler_hook(skb)) {{
\t\t\tret = NET_RX_DROP;
\t\t\tgoto out;
\t\t}}
\t}}

\ttype = skb->protocol;"""

TX_OLD = """\ttrace_net_dev_queue(skb);
\tif (q->enqueue) {"""

TX_NEW = f"""\ttrace_net_dev_queue(skb);
\t/* {MARK}_TX: RouterOS tx_handler_hook (Image726 0xBCF748). */
\tif (static_branch_unlikely(&tx_handler_jump) && tx_handler_hook) {{
\t\tif (tx_handler_hook(skb)) {{
\t\t\trc = NET_XMIT_SUCCESS;
\t\t\tgoto out;
\t\t}}
\t}}
\tif (q->enqueue) {{"""

NF_REG_OLD = """\t} else {
\t\terr = __nf_register_net_hook(net, reg->pf, reg);
\t\tif (err < 0)
\t\t\treturn err;
\t}

\treturn 0;
}"""

NF_REG_NEW = f"""\t}} else {{
\t\terr = __nf_register_net_hook(net, reg->pf, reg);
\t\tif (err < 0)
\t\t\treturn err;
\t}}

\t/* {MARK}_NF_REG */
\tif (fp_nf_changed)
\t\tfp_nf_changed(1, reg->pf);

\treturn 0;
}}"""


CT_DESTROY_DEFS = f"""
/* {MARK} */
/* packet_hook.ko leaves trafflow_destroy_conntrack undefined and installs
 * its trafflow_conn_destr() callback here at runtime.  It is invoked from
 * nf_ct_destroy() while the conntrack's tuples are still valid.
 */
void (*trafflow_destroy_conntrack)(struct nf_conn *ct) __read_mostly;
EXPORT_SYMBOL_GPL(trafflow_destroy_conntrack);

"""

CT_DESTROY_CALL = (
	f"\t/* {MARK}_CT_DESTROY: packet_hook's trafflow state; the\n"
	"\t * conntrack and its tuples are still valid here.\n"
	"\t */\n"
	"\tif (trafflow_destroy_conntrack)\n"
	"\t\ttrafflow_destroy_conntrack(ct);\n"
	"\n")


ND_MTU_OLD = "\tunsigned int\t\tmtu;\n"
ND_MTU_NEW = ("\tunsigned int\t\tmtu;\n"
	      "\tunsigned int\t\tl2mtu;\n"
	      "\tunsigned int\t\tmplsmtu;\n")

ND_NDO_OLD = ("\tnetdev_tx_t\t\t(*ndo_start_xmit)(struct sk_buff *skb,\n"
	      "\t\t\t\t\t\t  struct net_device *dev);\n")
ND_NDO_NEW = (ND_NDO_OLD +
	      "\tint\t\t\t(*ndo_fast_path_xmit)(struct net_device *dev,\n"
	      "\t\t\t\t\t       struct fp_buf *fpb);\n"
	      "\tint\t\t\t(*ndo_xmit_commit)(struct net_device *dev);\n"
	      "\tint\t\t\t(*ndo_change_l2mtu)(struct net_device *dev,\n"
	      "\t\t\t\t\t\t     int new_l2mtu);\n")

ND_FP_OLD = "\tstruct list_head\tnet_notifier_list;\n"
ND_FP_NEW = "\tstruct fp_dev\t\tfp;\n\n" + ND_FP_OLD

MPLS_OLD = """unsigned int mpls_dev_mtu(const struct net_device *dev)
{
\t/* The amount of data the layer 2 frame can hold */
\treturn dev->mtu;
}"""

MPLS_NEW = """unsigned int mpls_dev_mtu(const struct net_device *dev)
{
\tunsigned int mtu = dev->l2mtu ? dev->l2mtu : dev->mtu;

\t/* The amount of data the layer 2 frame can hold */
\tif (dev->mplsmtu && dev->mplsmtu < mtu)
\t\tmtu = dev->mplsmtu;
\treturn mtu;
}"""


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def write(path, text):
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def replace_once(path, old, new, what):
    text = read(path)
    if old in text:
        if text.count(old) != 1:
            raise SystemExit(
                f"anchor not unique in {path} for {what}: {text.count(old)}")
        write(path, text.replace(old, new))
        print(f"patched: {what}")
        return
    if new in text:
        print(f"skip (already patched): {what}")
        return
    raise SystemExit(f"anchor not found in {path} for {what}")


def insert_once(path, anchor, insert, what, before=False):
    text = read(path)
    marker = insert.strip().splitlines()[0]
    if marker in text:
        print(f"skip (already patched): {what}")
        return
    if text.count(anchor) != 1:
        raise SystemExit(f"anchor not unique in {path} for {what}: {text.count(anchor)}")
    repl = (insert + anchor) if before else (anchor + insert)
    write(path, text.replace(anchor, repl))
    print(f"patched: {what}")


def append_once(path, text, what):
    t = read(path)
    if text.strip() in t:
        print(f"skip (already patched): {what}")
        return
    write(path, t + "\n" + text + "\n")
    print(f"patched: {what}")


def patch_addrconf_helper(k):
    """Export a module-callable IPv6 disable/enable helper.

    RouterOS's packet_hook `util` ioctl 0x40087801 flips a per-device IPv6
    disable flag and rebuilds address configuration, the same way the
    disable_ipv6 sysctl does.  In 6.18 that path is addrconf_ifdown() plus a
    NETDEV_UP notification, both private to net/ipv6/addrconf.c, so a small
    wrapper is added there and exported.
    """
    ac = os.path.join(k, "net/ipv6/addrconf.c")
    helper = (
        "\n/* ROS_FASTPATH: module-callable IPv6 enable/disable.\n"
        " *\n"
        " * Equivalent to writing the per-device disable_ipv6 sysctl: set the\n"
        " * flag under rtnl and let the normal addrconf paths tear down or\n"
        " * rebuild the addresses.  Used by packet_hook's util char device.\n"
        " */\n"
        "int ros_addrconf_set_disable_ipv6(struct net_device *dev, bool disable)\n"
        "{\n"
        "\tstruct inet6_dev *idev;\n"
        "\n"
        "\tidev = __in6_dev_get(dev);\n"
        "\tif (!idev)\n"
        "\t\treturn -EINVAL;\n"
        "\n"
        "\trtnl_lock();\n"
        "\tif (!idev->dead && !!idev->cnf.disable_ipv6 != !!disable) {\n"
        "\t\tidev->cnf.disable_ipv6 = !!disable;\n"
        "\t\tif (disable)\n"
        "\t\t\taddrconf_ifdown(dev, 0);\n"
        "\t\telse\n"
        "\t\t\taddrconf_notify(NULL, NETDEV_UP, dev);\n"
        "\t}\n"
        "\trtnl_unlock();\n"
        "\treturn 0;\n"
        "}\n"
        "EXPORT_SYMBOL_GPL(ros_addrconf_set_disable_ipv6);\n")
    text = read(ac)
    if "ros_addrconf_set_disable_ipv6" in text:
        print("skip (already patched): addrconf helper")
        return
    write(ac, text + helper)
    print("patched: ros_addrconf_set_disable_ipv6 export")


def patch_ppp_exports(k):
    pg = os.path.join(k, "drivers/net/ppp/ppp_generic.c")
    replace_once(pg, "static void ppp_get_stats(struct ppp *ppp, struct ppp_stats *st);",
                 "void ppp_get_stats(struct ppp *ppp, struct ppp_stats *st);",
                 "ppp_get_stats prototype")
    replace_once(pg, "static netdev_tx_t\nppp_start_xmit(",
                 "netdev_tx_t\nppp_start_xmit(", "ppp_start_xmit definition")
    replace_once(pg, "static void\nppp_get_stats(",
                 "void\nppp_get_stats(", "ppp_get_stats definition")
    append_once(pg, "EXPORT_SYMBOL_GPL(ppp_start_xmit);\n"
                    "EXPORT_SYMBOL_GPL(ppp_get_stats);", "PPP exports")

    po = os.path.join(k, "drivers/net/ppp/pppoe.c")
    replace_once(po, "static unsigned int pppoe_net_id __read_mostly;",
                 "unsigned int pppoe_net_id __read_mostly;",
                 "pppoe_net_id global")
    replace_once(po, "static const struct ppp_channel_ops pppoe_chan_ops;",
                 "const struct ppp_channel_ops pppoe_chan_ops;",
                 "pppoe_chan_ops prototype")
    replace_once(po, "static const struct ppp_channel_ops pppoe_chan_ops = {",
                 "const struct ppp_channel_ops pppoe_chan_ops = {",
                 "pppoe_chan_ops definition")
    replace_once(po, "static int pppoe_xmit(struct ppp_channel *chan, struct sk_buff *skb)",
                 "int pppoe_xmit(struct ppp_channel *chan, struct sk_buff *skb)",
                 "pppoe_xmit global")
    append_once(po, "EXPORT_SYMBOL_GPL(pppoe_xmit);\n"
                    "EXPORT_SYMBOL_GPL(pppoe_chan_ops);\n"
                    "EXPORT_SYMBOL_GPL(pppoe_net_id);", "PPPoE exports")


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    k = os.path.abspath(sys.argv[1])

    src = os.path.join(HERE, "ros_fastpath.h")
    dst = os.path.join(k, "include/linux/ros_fastpath.h")
    if not os.path.exists(dst):
        shutil.copyfile(src, dst)
        print(f"installed: {dst}")

    dev = os.path.join(k, "net/core/dev.c")
    insert_once(dev, "#include <linux/netdevice.h>\n",
                "#include <linux/ros_fastpath.h>\n", "dev.c include")
    insert_once(dev,
                "DEFINE_PER_CPU_ALIGNED(struct softnet_data, softnet_data) = {",
                DEV_DEFS, "dev.c hook definitions", before=True)
    insert_once(dev,
                "DEFINE_PER_CPU_ALIGNED(struct softnet_data, softnet_data) = {",
                f"\n/* {MARK}_ARMIO */\n"
                "int arm_noncoherent_io __read_mostly;\n"
                "EXPORT_SYMBOL_GPL(arm_noncoherent_io);\n\n",
                "arm_noncoherent_io export", before=True)
    insert_once(dev,
                "DEFINE_PER_CPU_ALIGNED(struct softnet_data, softnet_data) = {",
                f"\n/* {MARK}_PERCPU */\n"
                "DEFINE_PER_CPU(struct net_device *, per_cpu_port);\n"
                "EXPORT_PER_CPU_SYMBOL_GPL(per_cpu_port);\n"
                "DEFINE_PER_CPU(u32, per_cpu_xmit_switched);\n"
                "EXPORT_PER_CPU_SYMBOL_GPL(per_cpu_xmit_switched);\n\n",
                "per_cpu_port/xmit_switched", before=True)
    replace_once(dev, ADD_PACK_OLD, ADD_PACK_NEW, "dev_add_pack ptype hook")
    insert_once(dev, "\t__dev_remove_pack(pt);\n",
                f"\t/* {MARK}_PTYPE_DEL */\n"
                "\tif (pt->type == htons(ETH_P_ALL) && fp_ptype_all_changed)\n"
                "\t\tfp_ptype_all_changed(-1);\n",
                "dev_remove_pack ptype hook")
    replace_once(dev, RX_OLD, RX_NEW, "rx_handler_hook call site")
    replace_once(dev, TX_OLD, TX_NEW, "tx_handler_hook call site")

    core = os.path.join(k, "net/netfilter/core.c")
    insert_once(core, "#include <linux/netdevice.h>\n",
                "#include <linux/ros_fastpath.h>\n", "netfilter core include")
    replace_once(core, NF_REG_OLD, NF_REG_NEW, "fp_nf_changed register hook")
    # The unregister callback is inserted before the closing brace above.
    text = read(core)
    anchor = "\t\t__nf_unregister_net_hook(net, reg->pf, reg);\n\t}\n}\n"
    if f"{MARK}_UNREG" not in text:
        if text.count(anchor) != 1:
            raise SystemExit("nf_unregister anchor not unique")
        new = ("\t\t__nf_unregister_net_hook(net, reg->pf, reg);\n\t}\n"
               f"\t/* {MARK}_UNREG */\n"
               "\tif (fp_nf_changed)\n"
               "\t\tfp_nf_changed(-1, reg->pf);\n}\n")
        write(core, text.replace(anchor, new))
        print("patched: fp_nf_changed unregister hook")

    # 6.18's final conntrack destructor is nf_ct_destroy() (the 5.6 tree
    # called it destroy_conntrack()); it runs once the last reference is
    # dropped, before nf_conntrack_free().  packet_hook.ko resolves the
    # data symbol to its trafflow_conn_destr(), which reads the tuples.
    ctc = os.path.join(k, "net/netfilter/nf_conntrack_core.c")
    insert_once(ctc, "EXPORT_SYMBOL_GPL(nf_conntrack_hash);\n",
                CT_DESTROY_DEFS, "trafflow_destroy_conntrack definition")
    insert_once(ctc,
                "\tnf_conntrack_free(ct);\n}\nEXPORT_SYMBOL(nf_ct_destroy);\n",
                CT_DESTROY_CALL, "trafflow_destroy_conntrack call site",
                before=True)

    sg = os.path.join(k, "net/sched/sch_generic.c")
    insert_once(sg, "#include <net/sch_generic.h>\n",
                "#include <linux/ros_fastpath.h>\n", "sch_generic include")
    insert_once(sg, "struct Qdisc noop_qdisc = {",
                f"\n/* {MARK}_QDISC: qdisc lockless classification hook. */\n"
                "dev_lockless_classify_t dev_lockless_classify;\n"
                "EXPORT_SYMBOL_GPL(dev_lockless_classify);\n\n",
                "dev_lockless_classify definition", before=True)

    # The per-qdisc argument and the call site that make the hook usable.
    # Vendor: q->lockless_classify_arg at qdisc+0x100; __dev_xmit_skb runs
    #   if (arg) { dev_lockless_classify(skb, arg, &res);
    #              if (res.classid) use it; }
    # Without this field and call the pointer installed by cls_fw is never
    # invoked, so fw filters could never classify on the lockless path.
    sgh = os.path.join(k, "include/net/sch_generic.h")
    insert_once(sgh, "\tstruct sk_buff_head\tskb_bad_txq;\n",
                f"\n\t/* {MARK}_QDISC_ARG: RouterOS lockless classification\n"
                "\t * argument (vendor qdisc+0x100).  Set by a qdisc whose\n"
                "\t * filters can classify without the qdisc lock.\n"
                "\t */\n"
                "\tvoid __rcu\t\t*lockless_classify_arg;\n",
                "Qdisc lockless_classify_arg field")
    # Tell out-of-tree classifiers the field exists, so they can publish
    # their head onto the qdisc (cls_fw gates on this).
    insert_once(sgh, "#define __NET_SCHED_GENERIC_H\n",
                "\n/* ROS_FASTPATH_QDISC_ARG: this tree carries\n"
                " * Qdisc.lockless_classify_arg and the __dev_xmit_skb classify\n"
                " * call site, so classifiers may publish their head here.\n"
                " */\n"
                "#define ROS_FASTPATH_QDISC_ARG 1\n",
                "ROS_FASTPATH_QDISC_ARG marker")
    # NOTE ON SEMANTICS: the vendor hands res[0] (a tc classid) to its
    # enqueue_classified() to skip the filter walk entirely.  6.18 has no
    # enqueue_classified(), so we cannot reproduce that part.  What this call
    # site does provide, faithfully, is *when* the classification happens and
    # which argument object it is given; the classid is recorded on the skb so
    # a qdisc that understands it can act on it.  The limitation is spelled
    # out in the generated comment rather than hidden.
    qc_new = (
        "\t{\n"
        f"\t\t/* {MARK}_QDISC_CLASSIFY: RouterOS lockless classification.\n"
        "\t\t * The vendor passes res[0] (a tc classid) to its private\n"
        "\t\t * enqueue_classified(); 6.18 has no such entry point, so the\n"
        "\t\t * classid lands in skb->priority for a qdisc to consume.\n"
        "\t\t */\n"
        "\t\tvoid *lc_arg = rcu_dereference_bh(q->lockless_classify_arg);\n"
        "\t\tif (lc_arg && dev_lockless_classify) {\n"
        "\t\t\tu64 lc_res[2] = { 0, 0 };\n"
        "\t\t\tdev_lockless_classify(skb, lc_arg, lc_res);\n"
        "\t\t\tif (lc_res[0])\n"
        "\t\t\t\tskb->priority = (u32)lc_res[0];\n"
        "\t\t}\n"
        "\t}\n")
    text = read(dev)
    if f"{MARK}_QDISC_CLASSIFY" not in text:
        anchor = "\tqdisc_calculate_pkt_len(skb, q);\n"
        if anchor not in text:
            raise SystemExit("qdisc classify anchor not found in dev.c")
        write(dev, text.replace(anchor, anchor + qc_new, 1))
        print("patched: qdisc lockless classify call site")
    else:
        print("skip (already patched): qdisc classify")

    nd = os.path.join(k, "include/linux/netdevice.h")
    insert_once(nd, "#include <linux/netdev_features.h>\n",
                "#include <linux/ros_fastpath.h>\n", "netdevice include")
    nd_text = read(nd)
    if ND_MTU_NEW not in nd_text:
        replace_once(nd, ND_MTU_OLD, ND_MTU_NEW,
                     "net_device l2mtu/mplsmtu")
    else:
        print("skip (already patched): net_device l2mtu/mplsmtu")
    nd_text = read(nd)
    if ND_NDO_NEW not in nd_text:
        if "\tint\t\t\t(*ndo_xmit_commit)(struct net_device *dev);\n" in nd_text:
            # An earlier version of this script installed only the first two
            # ops; add the l2mtu one without disturbing them.
            insert_once(nd,
                        "\tint\t\t\t(*ndo_xmit_commit)(struct net_device *dev);\n",
                        "\tint\t\t\t(*ndo_change_l2mtu)(struct net_device *dev,\n"
                        "\t\t\t\t\t\t     int new_l2mtu);\n",
                        "net_device_ops ndo_change_l2mtu")
        else:
            replace_once(nd, ND_NDO_OLD, ND_NDO_NEW,
                         "net_device_ops fast-path ops")
    else:
        print("skip (already patched): net_device_ops fast-path ops")
    nd_text = read(nd)
    if ND_FP_NEW not in nd_text:
        replace_once(nd, ND_FP_OLD, ND_FP_NEW,
                     "net_device embedded fp state")
    else:
        print("skip (already patched): net_device embedded fp state")

    mpls = os.path.join(k, "net/mpls/af_mpls.c")
    replace_once(mpls, MPLS_OLD, MPLS_NEW, "mpls_dev_mtu l2mtu")

    patch_ppp_exports(k)
    patch_addrconf_helper(k)

    print("done")


if __name__ == "__main__":
    main()
