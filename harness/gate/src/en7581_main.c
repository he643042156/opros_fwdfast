// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_main.c - EN7581 fast-path backend: platform driver and module glue.
 *
 * WP0+WP1 foundation.  The module is a standalone vendor-layer backend
 * modelled on alder_eth.ko:
 *
 *   - it owns the FE registration window, both QDMA windows and (through
 *     the switch phandle) the GSW window;
 *   - it creates the switch0 master netdev with alloc_switchdev() so the
 *     frozen switch.ko can build the front-panel ports on top;
 *   - it registers switch_type id 51, matching the frozen
 *     "rb,switch-mt7531ae" {51,39} entry;
 *   - it binds packet_hook's ndo_fast_path_xmit/ndo_xmit_commit and
 *     switch_rx_fast contracts in later WPs.
 *
 * Probe order (design section 7.3):
 *   DT parse -> resets + FE init -> WP2 QDMA init -> WP4 GSW init ->
 *   switch0 alloc/register -> WP5 GDM netdevs (eth0/eth1) ->
 *   switch_init_of() -> per-port pcpu stats -> WP8-lite PON netdev (eth5) ->
 *   WP5 PHY init.
 *
 * The hardware movers, GSW register ops and GDM netdevs are the strong
 * WP2..WP5 objects; en7581_wip_stubs.c is gone (every weak symbol has a
 * strong owner).
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/platform_device.h>
#include <linux/of_device.h>
#include <linux/of_net.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/rtnetlink.h>
#include <linux/if_ether.h>
#include <linux/string.h>
#include <linux/slab.h>

#include "en7581_fp.h"
#include "en7581_gsw.h"

/* ------------------------------------------------------------- globals */

struct en7581_fp *en7581_fp;

/*
 * Frozen switch_type queue map (design section 7.1): four master queues,
 * each record is 16 bytes {u16 port, u16 queue, 6 x u16 pad}; the fifth
 * record is the 0xffff sentinel that switch.ko's walk expects at qm[8].
 */
const u16 en7581_queue_map[] = {
	0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
	0x0000, 0x0001, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
	0x0000, 0x0002, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
	0x0000, 0x0003, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
	0xffff, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
};
static_assert(sizeof(en7581_queue_map) == 5 * 16);

/* --------------------------------------------------------- MDIO adapters */

/*
 * mac->mii callbacks installed by switch_port_create(); the GSW indirect
 * MDIO engine is WP4's en7581_gsw_mdio_read/write.  Before hardware init
 * as well as with no registered PHY, 0xffff is the legal "no PHY" response
 * for phy_helper's detection path.
 */
static int en7581_master_mdio_read(struct net_device *dev, int phy_id,
				   int loc)
{
	(void)dev;
	if (!en7581_fp)
		return 0xffff;
	return en7581_gsw_mdio_read(en7581_fp, phy_id, loc);
}

static void en7581_master_mdio_write(struct net_device *dev, int phy_id,
				     int loc, int val)
{
	(void)dev;
	if (en7581_fp)
		en7581_gsw_mdio_write(en7581_fp, phy_id, loc, val);
}

/* ----------------------------- master TX wrappers (WP1 initial table) */

static netdev_tx_t en7581_master_start_xmit(struct sk_buff *skb,
					    struct net_device *dev)
{
	en7581_tx_skb(dev, skb);
	return NETDEV_TX_OK;
}

static int en7581_master_fast_xmit(struct net_device *dev,
				   struct fp_buf *fpb)
{
	return en7581_tx_fast(dev, fpb);
}

static int en7581_master_xmit_commit(struct net_device *dev)
{
	return en7581_tx_commit(dev);
}

/* -------------------------------------------------------- master ioctls */

/*
 * WP7e: 6.18 split the vendor 5.6 `ndo_do_ioctl` entry point.  The
 * SIOCDEVPRIVATE range (0x89f0..0x89fe) is now delivered only through
 * ndo_siocdevprivate(), and SIOCGMIIPHY/SIOCGMIIREG/SIOCSMIIREG only
 * through ndo_eth_ioctl(); dev_ioctl() returns -EOPNOTSUPP when the
 * corresponding 6.18 slot is absent and never falls back to ndo_do_ioctl.
 * The frozen switch core exports a single switch_ioctl() that implements
 * both halves (it already contains the 0x8948/0x8949 MII accessors), so
 * route the 6.18 slots to it.  switch_port.c does the same for the port
 * netdevs; the master tables were still using ndo_do_ioctl alone, which
 * made every RouterOS switch ioctl on switch0 fail with -EOPNOTSUPP.
 */
int en7581_master_siocdevprivate(struct net_device *dev, struct ifreq *ifr,
				 void __user *data, int cmd)
{
	(void)data;	/* identical to ifr->ifr_data */
	pr_info_once("%s: first SIOCDEVPRIVATE cmd=0x%x on %s\n",
		     EN7581_FP_NAME, cmd, dev->name);
	return switch_ioctl(dev, ifr, cmd);
}

int en7581_master_eth_ioctl(struct net_device *dev, struct ifreq *ifr,
			    int cmd)
{
	return switch_ioctl(dev, ifr, cmd);
}

/* ----------------------------------------------------------- master open */

int en7581_master_open(struct net_device *dev)
{
	struct switch_mac *mac = netdev_priv(dev);
	struct en7581_fp *fp = en7581_fp;
	int ret;

	if (!fp || WARN_ON(fp->mac != mac))
		return -ENODEV;
	if (test_and_set_bit(EN7581_STATE_OPEN, &fp->state))
		return -EBUSY;

	/* Buffer class first: WP2 allocates RX buffers from this size. */
	skb_bin_request(dev->name,
			(int)dev->l2mtu + EN7581_SKB_BIN_HEADROOM);

	ret = en7581_qdma_start(fp);
	if (ret)
		goto err_release;

	ret = en7581_dp_open(fp);
	if (ret)
		goto err_qdma;

	/*
	 * WP7e: the frozen switch core's start path must NOT run here.
	 * switch_pre_start() calls register_switchdev_blocking_notifier(),
	 * and in 6.18 that helper takes RTNL internally (5.6.3 did not; see
	 * en7581_probe).  ndo_open is already called under RTNL, so calling
	 * switch_start() from this path is an RTNL self-deadlock.  The core
	 * is started once in en7581_probe() outside RTNL instead; this guard
	 * only makes a racing open fail loudly before the core is up.
	 */
	if (!test_bit(EN7581_STATE_SWITCH_STARTED, &fp->state)) {
		ret = -ENODEV;
		goto err_dp;
	}

	en7581_update_fp_stats(mac);
	return 0;

err_dp:
	en7581_dp_stop(fp);
err_qdma:
	en7581_qdma_stop(fp);
err_release:
	skb_bin_release(dev->name);
	clear_bit(EN7581_STATE_OPEN, &fp->state);
	return ret;
}

int en7581_master_stop(struct net_device *dev)
{
	struct en7581_fp *fp = en7581_fp;

	if (!fp)
		return 0;
	if (!test_and_clear_bit(EN7581_STATE_OPEN, &fp->state))
		return 0;

	/*
	 * WP7e: do not call switch_stop() here.  ndo_stop runs under RTNL
	 * and switch_stop() unregisters the switchdev blocking notifier,
	 * whose 6.18 helper takes RTNL internally (same self-deadlock as the
	 * start path).  The switch core stays started until ->remove, where
	 * switch_stop() runs outside RTNL.  Only the data path is torn down
	 * per close, exactly as the frozen port-close path expects.
	 */
	en7581_dp_stop(fp);
	en7581_qdma_stop(fp);
	skb_bin_release(dev->name);
	return 0;
}

/*
 * L2-MTU ndo.  Foundation version: program the GDM1 receiver length and let
 * the frozen core update the master/port fields (and close/reopen ports if
 * grown while up).  WP5 extends this for eth0/eth1 and WP4 provides the GSW
 * side through type->set_l2mtu.
 */
int en7581_master_change_l2mtu(struct net_device *dev, int new_l2mtu)
{
	if (new_l2mtu < 68 || new_l2mtu > EN7581_L2MTU_MAX)
		return -EINVAL;

	if (en7581_fp)
		en7581_gdm_set_frame_size(en7581_fp, EN7581_GDM1_IDX,
					  (u32)new_l2mtu + ETH_FCS_LEN);

	return switch_change_l2mtu(dev, new_l2mtu);
}

/* ------------------------------------------------------- ethtool master */

static void en7581_master_get_drvinfo(struct net_device *dev,
				      struct ethtool_drvinfo *info)
{
	struct switch_mac *mac = netdev_priv(dev);

	strscpy(info->driver, EN7581_FP_NAME, sizeof(info->driver));
	strscpy(info->version, "0.1", sizeof(info->version));
	snprintf(info->bus_info, sizeof(info->bus_info), "switch%d",
		 mac->switch_index);
}

static const struct ethtool_ops en7581_master_ethtool_ops = {
	.get_drvinfo		= en7581_master_get_drvinfo,
	.get_link		= ethtool_op_get_link,
	.get_strings		= switch_get_strings,
	.get_sset_count		= switch_get_sset_count,
	.get_ethtool_stats	= switch_get_ethtool_stats,
};

/*
 * WP12e F3 (wp12e_wedge_rea.md §3.3): NETDEV watchdog false-positive
 * guard for the master device.
 *
 * The frozen port ndo_tx_timeout (switch_port_tx_timeout()) forwards here
 * after dumping the port queues.  A queue that is stopped with
 * in_transmit == 0 is a state false positive: the close path and the
 * queue-budget path are the only queue stoppers, and the budget path
 * keeps in_transmit above zero.  The vendor switch_tx_timeout() ->
 * switch_restart_task() recovery closes and reopens every port
 * (including management), so it must not run for a state false positive.
 * Wake such queues in place and refresh trans_start.  Only when a stopped
 * queue really has frames in flight do we escalate to the vendor path.
 *
 * in_transmit is read as a lockless snapshot; mac->ports[] is stable for
 * the module lifetime.  READ_ONCE + bounds keep the watchdog heuristic
 * safe enough without taking a lock from the timer context.
 */
static void en7581_master_tx_timeout(struct net_device *dev,
                                     unsigned int txqueue)
{
	struct switch_mac *mac = netdev_priv(dev);
	bool inflight = false;
	u32 i, q;

	if (!mac) {
		switch_tx_timeout(dev, txqueue);
		return;
	}

	for (i = 0; i < mac->port_count && i < 128; i++) {
		struct switch_port *port = READ_ONCE(mac->ports[i]);
		struct net_device *pdev;

		if (!port || !(pdev = READ_ONCE(port->dev)))
			continue;
		for (q = 0; q < pdev->num_tx_queues && q < 128; q++) {
			struct netdev_queue *txq = netdev_get_tx_queue(pdev, q);

			if (!netif_xmit_stopped(txq))
				continue;
			if (port->tx_queues[q].in_transmit > 0) {
				inflight = true;    /* real in-flight frames */
				continue;
			}
			/* Empty stopped queue: wake in place, no chip reset. */
			netif_tx_wake_queue(txq);
			WRITE_ONCE(txq->trans_start, jiffies);
		}
	}

	if (inflight)
		switch_tx_timeout(dev, txqueue);
}

static const struct net_device_ops en7581_master_netdev_ops = {
	.ndo_open		= en7581_master_open,
	.ndo_stop		= en7581_master_stop,
	.ndo_start_xmit		= en7581_master_start_xmit,
	.ndo_fast_path_xmit	= en7581_master_fast_xmit,
	.ndo_xmit_commit	= en7581_master_xmit_commit,
	.ndo_select_queue	= switch_select_queue,
	.ndo_change_mtu		= switch_change_mtu,
	.ndo_change_l2mtu	= en7581_master_change_l2mtu,
	/*
	 * NOTE: design section 6.3 also names switch_eth_ioctl() and
	 * switch_siocdevprivate().  The frozen switch.ko export set contains
	 * only switch_ioctl() (verified against switch/Module.symvers), and
	 * the per-port private ioctls are installed internally by
	 * switch_port_create().  WP7e: the master installs switch_ioctl on
	 * all three 6.18 ioctl slots (see en7581_master_siocdevprivate).
	 */
	.ndo_do_ioctl		= switch_ioctl,
	.ndo_siocdevprivate	= en7581_master_siocdevprivate,
	.ndo_eth_ioctl		= en7581_master_eth_ioctl,
	.ndo_set_mac_address	= switch_set_mac_address,
	.ndo_validate_addr	= eth_validate_addr,
	.ndo_tx_timeout		= en7581_master_tx_timeout,
	.ndo_get_stats64	= fast_path_get_stats64,
};

/* ---------------------------------------------------------- stats setup */

/*
 * switch.ko creates the port netdevs with alloc_etherdev_mqs() and never
 * asks register_netdevice() for per-CPU stats, but switch_rx_fast() and
 * switch_port_xmit() call dev_sw_netstats_*_add() on them.  Allocate the
 * standard pcpu_sw_netstats block once the ports exist (same workaround as
 * alder_dp_init_port_stats(); harmless if RP5 later repeats it).
 */
void en7581_init_port_stats(struct switch_mac *mac)
{
	u32 i;

	if (!mac)
		return;

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		struct pcpu_sw_netstats __percpu *stats;

		if (!port || !port->dev)
			continue;
		if (port->dev->pcpu_stat_type != NETDEV_PCPU_STAT_NONE)
			continue;

		stats = netdev_alloc_pcpu_stats(struct pcpu_sw_netstats);
		if (!stats) {
			netdev_warn(port->dev,
				    "no per-CPU stats block allocated\n");
			continue;
		}
		port->dev->tstats = stats;
		port->dev->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS;
	}
}

/*
 * Point packet_hook's per-device transmit selector at the fast variant for
 * the master, every front-panel port and every backend GDM netdev
 * (design section 6.3).  Devices without a packet_hook stats block are
 * skipped by fast_path_update_stats() itself.
 */
void en7581_update_fp_stats(struct switch_mac *mac)
{
	struct en7581_fp *fp = en7581_fp;
	u32 i;

	if (!mac)
		return;
	if (mac->dev)
		fast_path_update_stats(mac->dev);

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];

		if (port && port->dev)
			fast_path_update_stats(port->dev);
	}

	if (!fp)
		return;
	for (i = 0; i < ARRAY_SIZE(fp->eth_gdm); i++)
		if (fp->eth_gdm[i])
			fast_path_update_stats(fp->eth_gdm[i]);
}

/* -------------------------------------------------------------- probe */

static int en7581_master_create(struct en7581_fp *fp)
{
	struct device *dev = fp->dev;
	struct net_device *nd;
	struct switch_mac *mac;
	u8 addr[ETH_ALEN];
	int ret;

	if (fp->sw.mac_valid)
		ether_addr_copy(addr, fp->sw.mac);
	else
		eth_random_addr(addr);

	nd = alloc_switchdev(0, sizeof(struct switch_mac),
			     EN7581_NUM_SWITCH_QUEUES);
	if (!nd)
		return -ENOMEM;

	nd->l2mtu = EN7581_DEFAULT_L2MTU;
	nd->watchdog_timeo = EN7581_WATCHDOG_TIMEO;
	nd->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS;
	nd->ethtool_ops = &en7581_master_ethtool_ops;
	nd->netdev_ops = &en7581_master_netdev_ops;
	nd->addr_len = ETH_ALEN;
	eth_hw_addr_set(nd, addr);
	SET_NETDEV_DEV(nd, dev);

	mac = netdev_priv(nd);
	mac->dev = nd;
	mac->tx_buffer_count = EN7581_TX_BUFFER_COUNT;
	mac->l2mtu_limit = EN7581_L2MTU_MAX;
	mac->flags |= 1;
	mac->mii.phy_id = -1;
	mac->mii.phy_id_mask = 0x1f;
	mac->mii.reg_num_mask = 0x1f;
	mac->mii.supports_gmii = 1;
	mac->mii.dev = nd;
	mac->mii.mdio_read = en7581_master_mdio_read;
	mac->mii.mdio_write = en7581_master_mdio_write;
	/* Vendor layout shadows (alder_dp.c keeps the same two copies). */
	memcpy((u8 *)mac + 0x28, &mac->mii, sizeof(struct mii_if_info));
	memcpy(&mac->master_phy.mii, &mac->mii, sizeof(struct mii_if_info));

	rtnl_lock();
	ret = register_netdevice(nd);
	rtnl_unlock();
	if (ret) {
		dev_err(dev, "register_netdevice(%s) failed: %d\n", nd->name,
			ret);
		free_netdev(nd);
		return ret;
	}

	fp->master = nd;
	fp->mac = mac;
	set_bit(EN7581_STATE_MASTER, &fp->state);
	return 0;
}

static int en7581_probe(struct platform_device *pdev)
{
	struct en7581_fp *fp;
	int ret;

	if (en7581_fp)
		return -EBUSY;

	fp = devm_kzalloc(&pdev->dev, sizeof(*fp), GFP_KERNEL);
	if (!fp)
		return -ENOMEM;

	fp->dev = &pdev->dev;
	fp->pdev = pdev;
	mutex_init(&fp->lock);
	spin_lock_init(&fp->gsw_lock);
	spin_lock_init(&fp->mdio_lock);
	platform_set_drvdata(pdev, fp);
	en7581_fp = fp;

	ret = dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(32));
	if (ret) {
		dev_err(&pdev->dev, "failed to configure 32-bit DMA mask\n");
		goto err_global;
	}

	ret = en7581_dts_parse(fp);
	if (ret)
		goto err_global;

	ret = en7581_hw_init(fp);
	if (ret)
		goto err_dts;

	ret = en7581_master_create(fp);
	if (ret)
		goto err_hw;

	/*
	 * WP5 integration (NOTES_EN7581_WP5.md 9.2): eth0/eth1 must be
	 * registered before switch_init_of() so the frozen port constructor
	 * allocates eth2..eth4.  dp_init only programs the FE/GDM forwarding
	 * and LAN MAC range and registers the two GDM netdevs here; its
	 * master_hold guard refuses opens until EN7581_STATE_SWITCH_INIT is
	 * set, and its own error path rolls the netdevs back.
	 */
	ret = en7581_dp_init(fp);
	if (ret) {
		dev_err(&pdev->dev, "data-plane init failed: %d\n", ret);
		goto err_master;
	}

	rtnl_lock();
	ret = switch_init_of(fp->mac, fp->sw.np, fp->sw.data);
	if (ret) {
		/*
		 * Unwind the WP5 GDM netdevs while RTNL is still held and
		 * EN7581_STATE_SWITCH_INIT is clear: dp_cleanup() interprets
		 * the clear bit as "caller owns RTNL".  The current err_master
		 * path assumes no WP5 netdevs exist.
		 */
		en7581_dp_cleanup(fp);
	} else {
		set_bit(EN7581_STATE_SWITCH_INIT, &fp->state);

		/*
		 * Port-id audit (wp12d_bridge_switch_rea.md §2.1/§8.1 P2):
		 * switch_port->id comes from each DT port node's "reg"
		 * (lan2/lan3/lan4 = 2/3/4); every non-CPU port must be
		 * inside USER_PMAP or the GSW matrix code would address a
		 * non-existent or CPU port.
		 */
		en7581_gsw_validate_ports(fp->mac);

		/*
		 * WP8 (NETLINK-31 switch reply contract): RouterOS net reads
		 * SIOCDEVPRIVATE 0x89FA from the switch master to learn the
		 * CPU-port bitmap (word1: two 16-bit ids, 0xffff is the
		 * "no bitmap" sentinel).  The frozen switch_ioctl() computes
		 * word1 from mac->reserved_c0 | mac->unknown_c4 << 16, and
		 * switch_init_add_overhead() fills both with -1 when the
		 * backend resolves the type (the vendor alder default).
		 * With word1 = 0xffffffff net's switch-add path (net 0x63410
		 * -> FUN_00061214) skips its CPU-port map insert and never
		 * creates the switch-level object
		 * /nova/store/net/switch-ports:16777216, so the RouterOS
		 * loader stalls before user/parser/mepty.
		 *
		 * Project A's healthy boot (ffsw_core.c fa_word1 default 0)
		 * returned word1 = 0 for the same query, which makes net
		 * insert port id 0 and create switch0-cpu plus the
		 * switch-level store record.  Reproduce that wire value
		 * backend-side, without touching the frozen module.
		 * reserved_c0 is otherwise only the mac-wide switchdev key
		 * (front-panel switch_port ids on this board are the DTS
		 * "reg" values 2/3/4; the 5..7 values seen in the net store
		 * are RouterOS store keys, not port ids, so 0 does not
		 * collide); unknown_c4 has no other consumer.
		 */
		fp->mac->reserved_c0 = 0;
		fp->mac->unknown_c4 = 0;
		/*
		 * Program the FE LAN MAC high register from the same DT seed
		 * switch.ko used for the ports, so FE forwarding accepts the
		 * generated port addresses immediately.  WP5 re-programs it
		 * when eth0/eth1 come up; the operation is idempotent.
		 */
		if (fp->sw.mac_valid)
			en7581_gdm_set_mac(fp, EN7581_GDM1_IDX, fp->sw.mac);
		en7581_init_port_stats(fp->mac);

		/*
		 * WP8-lite (MERGE_DESIGN 3.3): eth5 = GDM2 exists only for the
		 * driver-agnostic portinfo shim.  It is created after
		 * switch_init_of() so eth0/eth1 and the switch ports eth2..eth4
		 * already own their names; a missing PON node or a taken name
		 * must not keep the Ethernet fast path from probing.
		 */
		if (en7581_dp_create_pon(fp))
			dev_warn(&pdev->dev,
				 "PON netdev eth5 not created; RouterOS PON status will not appear\n");

		en7581_update_fp_stats(fp->mac);
	}
	rtnl_unlock();
	if (ret) {
		dev_err(&pdev->dev, "switch_init_of() failed: %d\n", ret);
		goto err_master;
	}

	ret = en7581_phy_init(fp);
	if (ret) {
		dev_err(&pdev->dev, "phy init failed: %d\n", ret);
		goto err_dp;
	}

	/*
	 * WP7e: run the frozen switch core's start sequence here, once per
	 * probe and outside RTNL.  switch_pre_start() calls
	 * register_switchdev_blocking_notifier(), and in 6.18 that helper
	 * takes RTNL internally (rtnl_lock/rtnl_unlock around
	 * raw_notifier_chain_register) while the 5.6.3 vendor kernel's
	 * helper was a bare blocking_notifier_chain_register (vendor
	 * vmlinux 0x735810).  The vendor called switch_start() from
	 * ndo_open, which is always under RTNL; on 6.18 that is an RTNL
	 * self-deadlock, so the start moves to this no-RTNL probe context.
	 * type->reset/check re-running here is harmless (GSW init already
	 * ran) and no port netdev is up yet.
	 */
	ret = switch_start(fp->mac);
	if (ret) {
		dev_err(&pdev->dev, "switch_start() failed: %d\n", ret);
		goto err_dp;
	}
	set_bit(EN7581_STATE_SWITCH_STARTED, &fp->state);

	/*
	 * C19: arm hardware LAG.  The mac and every port netdev exist by now
	 * (switch_init_of above) and the frozen work queue was created by
	 * switch_pre_start(), so the notifier can safely hand events to
	 * switch_bond_add/del/set_state().  A failure here is not fatal for
	 * the rest of the backend: LAG simply stays unavailable.
	 */
	if (en7581_gsw_lag_start(fp))
		dev_warn(&pdev->dev,
			 "C19 LAG unavailable; continuing without link aggregation\n");

	/*
	 * Read-only on-board observability (wp12d_bridge_switch_rea.md
	 * §3.4 item 4 / §8.1 P1): debugfs/en7581_gsw/{matrix,vtu,atu}.
	 * Created last so no probe error path has to undo it; ->remove()
	 * deletes the directory before any backend object is torn down.
	 */
	en7581_gsw_debugfs_init(fp);

	dev_info(&pdev->dev,
		 "%s ready: switch0 id=%u variant=%u ports=%u CPU port GSW6 -> GDM1\n",
		 EN7581_FP_NAME, fp->mac->id, fp->mac->variant,
		 fp->mac->port_count);
	return 0;

err_dp:
	en7581_phy_cleanup(fp);
	en7581_dp_cleanup(fp);

	/*
	 * WP7e: switch_stop() unregisters the switchdev blocking notifier,
	 * whose 6.18 helper takes RTNL; call it with no RTNL held.  In this
	 * unwind path no front-panel netdev was brought up, so
	 * switch_stop_all_ports() does not call dev_close().
	 */
	if (test_and_clear_bit(EN7581_STATE_SWITCH_STARTED, &fp->state))
		switch_stop(fp->mac);

	/* DP/PHY are unwound; now tear down the switch and the master. */
	rtnl_lock();
	switch_cleanup(fp->mac);
	unregister_netdevice(fp->master);
	rtnl_unlock();
	clear_bit(EN7581_STATE_SWITCH_INIT, &fp->state);
	free_netdev(fp->master);
	fp->master = NULL;
	fp->mac = NULL;
	clear_bit(EN7581_STATE_MASTER, &fp->state);
	goto err_hw;
err_master:
	rtnl_lock();
	unregister_netdevice(fp->master);
	rtnl_unlock();
	free_netdev(fp->master);
	fp->master = NULL;
	fp->mac = NULL;
	clear_bit(EN7581_STATE_MASTER, &fp->state);
err_hw:
	en7581_hw_cleanup(fp);
err_dts:
	en7581_dts_cleanup(fp);
err_global:
	en7581_fp = NULL;
	platform_set_drvdata(pdev, NULL);
	return ret;
}

static void en7581_remove(struct platform_device *pdev)
{
	struct en7581_fp *fp = platform_get_drvdata(pdev);
	struct net_device *master;
	bool switch_init;
	bool switch_started;
	bool registered;

	if (!fp)
		return;

	/* Drop the debugfs files first: they hold fp as private data. */
	en7581_gsw_debugfs_exit();

	/* C19: type->stop() also disarms LAG, but ->remove may run on a mac
	 * that never reached switch_start(); make the idempotent call here so
	 * the notifier can never outlive the module.
	 */
	en7581_gsw_lag_stop(fp);

	master = fp->master;
	registered = test_and_clear_bit(EN7581_STATE_MASTER, &fp->state);
	switch_init = test_and_clear_bit(EN7581_STATE_SWITCH_INIT, &fp->state);
	switch_started = test_and_clear_bit(EN7581_STATE_SWITCH_STARTED,
					    &fp->state);

	rtnl_lock();
	if (master && netif_running(master))
		dev_close(master);
	/*
	 * WP7e: bring every front-panel port down while RTNL is held, so
	 * the switch_stop() below (which must run without RTNL) never has
	 * to dev_close() a running port on its own.
	 */
	if (switch_started && fp->mac) {
		u32 i;

		for (i = 0; i < fp->mac->port_count && i < 128; i++) {
			struct switch_port *port = fp->mac->ports[i];

			if (port && port->dev && netif_running(port->dev))
				dev_close(port->dev);
		}
	}
	rtnl_unlock();

	/*
	 * WP7e: unregister the switchdev notifiers, destroy the ordered
	 * workqueue and call type->stop() with no RTNL held: the 6.18
	 * unregister_switchdev_blocking_notifier() takes RTNL itself.
	 */
	if (switch_started && fp->mac)
		switch_stop(fp->mac);

	rtnl_lock();
	if (switch_init)
		switch_cleanup(fp->mac);
	en7581_phy_cleanup(fp);
	en7581_dp_cleanup(fp);
	if (master && registered)
		unregister_netdevice(master);
	rtnl_unlock();

	if (master)
		free_netdev(master);

	fp->master = NULL;
	fp->mac = NULL;

	en7581_hw_cleanup(fp);
	en7581_dts_cleanup(fp);
	en7581_fp = NULL;
	platform_set_drvdata(pdev, NULL);

	dev_info(&pdev->dev, "%s removed\n", EN7581_FP_NAME);
}

/* ------------------------------------------------------------- match */

static const struct of_device_id en7581_fp_of_match[] = {
	{ .compatible = EN7581_DT_ETH_COMPATIBLE },
	{ }
};
MODULE_DEVICE_TABLE(of, en7581_fp_of_match);

static struct platform_driver en7581_fp_driver = {
	.probe		= en7581_probe,
	.remove		= en7581_remove,
	.driver		= {
		.name		= EN7581_FP_NAME,
		.of_match_table	= en7581_fp_of_match,
	},
};

/* --------------------------------------------------------- init / exit */

int __init en7581_fp_init_orig(void)
{
	int ret;

	/*
	 * The switch type must be registered before the platform driver: the
	 * board DTB already contains the node, so platform_driver_register()
	 * probes synchronously and switch_init_of() resolves id 51.
	 */
	register_switch_type(&en7581_switch_type);

	ret = platform_driver_register(&en7581_fp_driver);
	if (ret) {
		unregister_switch_type(&en7581_switch_type);
		pr_err(EN7581_FP_NAME ": platform driver registration failed: %d\n",
		       ret);
		return ret;
	}

	pr_info(EN7581_FP_NAME ": loaded (switch_type id %d)\n",
		EN7581_SWITCH_TYPE_ID);
	return 0;
}

void __exit en7581_fp_exit_orig(void)
{
	platform_driver_unregister(&en7581_fp_driver);
	unregister_switch_type(&en7581_switch_type);
	pr_info(EN7581_FP_NAME ": unloaded\n");
}

/* gate build: module_init/module_exit live in merge_gate_main.c */

MODULE_LICENSE("GPL");
MODULE_AUTHOR("RouterOS fast-path recovery");
MODULE_DESCRIPTION("Airoha EN7581 RouterOS fast-path backend");
