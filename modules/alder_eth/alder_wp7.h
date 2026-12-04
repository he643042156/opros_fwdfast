/* SPDX-License-Identifier: GPL-2.0 */
/*
 * alder_wp7.h - private interface of the WP7 RX/TX + data-plane files.
 *
 * Vendor: RouterOS 7.26beta7 arm64 alder_eth.ko (Linux 5.6.3)
 * Target: Linux 6.18.60, XG-040G-MD (IPQ9574)
 *
 * The netdev_ops tables live in alder_dp.c, the EDMA movers in
 * alder_edma_txrx.c.  Only the cross-file entry points are declared here.
 * edma_alder_switch_port_xmit_fast() is also declared (identically) in
 * alder_wp5.h; the duplicate prototype is legal and keeps this header
 * self-contained.
 */
#ifndef _ALDER_WP7_H
#define _ALDER_WP7_H

#include <linux/types.h>

struct net_device;
struct sk_buff;
struct fp_buf;
struct switch_port;

/* alder_edma_txrx.c */
int edma_alder_switch_port_xmit_fast(struct switch_port *port,
				     struct fp_buf *fpb, void *iso_ctx);
int edma_alder_switch_xmit_fast(struct net_device *dev, struct fp_buf *fpb);
int edma_switch_xmit_fast(struct net_device *dev, struct fp_buf *fpb);
int edma_standalone_xmit_fast(struct net_device *dev, struct fp_buf *fpb);
int edma_xmit_commit(struct net_device *dev);
int edma_standalone_start_xmit(struct sk_buff *skb, struct net_device *dev);

#endif /* _ALDER_WP7_H */
