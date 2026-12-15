/*
 *  ONU ethernet driver
 *
 *  Copyright (C) 2010 Ralph Hempel <ralph.hempel@lantiq.com>
 *
 *  This program is free software; you can redistribute it and/or modify it
 *  under the terms of the GNU General Public License version 2  as published
 *  by the Free Software Foundation.
 *
 */

#if defined(LINUX) && !defined(ONU_SIMULATION)

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/errno.h>
#include <linux/interrupt.h>
#include <linux/ioport.h>
#include <linux/spinlock.h>
#include <linux/platform_device.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/version.h>

#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if_arp.h>
#include <linux/ethtool.h>

#define ONU_NETDEV_MIN_TX_FRAME 64
#include <linux/skbuff.h>
#include <linux/workqueue.h>
#include <gpon_island.h>

#include "drv_onu_netdev.h"
#include "drv_onu_debug.h"
#include "drv_onu_types.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_lan_api_intern.h"
#include "drv_onu_resource.h"
#include "drv_onu_resource_gpe.h"

static struct net_device *onu_netdev_devs[ONU_NET_MAX_NETDEV_PORT];
static DEFINE_SPINLOCK(tx_lock);

STATIC __attribute__((__noipa__)) int onu_netdev_if_open(struct net_device *dev);
STATIC __attribute__((__noipa__)) int onu_netdev_if_stop(struct net_device *dev);
STATIC __attribute__((__noipa__)) int onu_netdev_if_hard_start_xmit(struct sk_buff *skb,
					 struct net_device *dev);
STATIC __attribute__((__noipa__)) void onu_netdev_if_change_rx_flags(struct net_device *dev, int change);
STATIC int onu_netdev_if_do_ioctl(struct net_device *dev, struct ifreq *rq,
				  int cmd);
STATIC __attribute__((__noipa__)) int onu_netdev_if_set_mac_address(struct net_device *dev, void *p);

#  if (LINUX_VERSION_CODE >= KERNEL_VERSION(2,6,30))

#  if (LINUX_VERSION_CODE >= KERNEL_VERSION(5,15,0))
STATIC int onu_netdev_if_siocdevprivate(struct net_device *dev, struct ifreq *rq,
					void __user *data, int cmd)
{
	return -ENODEV;
}

STATIC int onu_netdev_if_siocbond(struct net_device *dev, struct ifreq *rq, int cmd)
{
	return -ENODEV;
}

STATIC int onu_netdev_if_siocwandev(struct net_device *dev, struct if_settings *ifs)
{
	return -ENODEV;
}
#  endif

#define ONU_NETDEV_ISLAND_TXQ_MAX	256	/* frames waiting for CPU0 before the stack is told to stop */

STATIC int onu_netdev_if_hard_start_xmit(struct sk_buff *skb, struct net_device *dev);

static void onu_netdev_island_tx(struct work_struct *w)
{
	struct onu_netdev_if_priv *priv = container_of(w, struct onu_netdev_if_priv, island_tx_work);
	struct sk_buff *skb;

	local_bh_disable();		/* the stack's own xmit context: BH off */
	while ((skb = skb_dequeue(&priv->island_txq)) != NULL)
		(void)onu_netdev_if_hard_start_xmit(skb, priv->dev);
	local_bh_enable();
	smp_mb();
	/* a port going down (__LINK_STATE_START already clear) is never woken: its stop leaves the queue stopped */
	if (netif_running(priv->dev) && netif_queue_stopped(priv->dev) &&
	    skb_queue_len(&priv->island_txq) < ONU_NETDEV_ISLAND_TXQ_MAX)
		netif_wake_queue(priv->dev);
}

STATIC netdev_tx_t onu_netdev_if_xmit_island(struct sk_buff *skb, struct net_device *dev)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);

	/* on CPU0 with nothing waiting: the plain call. Otherwise behind the frames already queued (order kept: the stack
	   serialises start_xmit calls on this queue, and CPU0's work drains with BH off, so a CPU0 call cannot overtake) */
	if (gpon_island_here() && skb_queue_empty(&priv->island_txq))
		return onu_netdev_if_hard_start_xmit(skb, dev);
	skb_queue_tail(&priv->island_txq, skb);
	if (skb_queue_len(&priv->island_txq) >= ONU_NETDEV_ISLAND_TXQ_MAX) {
		netif_stop_queue(dev);
		smp_mb();
		if (skb_queue_len(&priv->island_txq) < ONU_NETDEV_ISLAND_TXQ_MAX)
			netif_wake_queue(dev);
	}
	queue_work_on(GPON_ISLAND_CPU, system_highpri_wq, &priv->island_tx_work);
	return NETDEV_TX_OK;
}

STATIC void onu_netdev_if_change_rx_flags(struct net_device *dev, int change);

static void onu_netdev_island_promisc(struct work_struct *w)
{
	struct onu_netdev_if_priv *priv = container_of(w, struct onu_netdev_if_priv, island_promisc_work);

	onu_netdev_if_change_rx_flags(priv->dev, IFF_PROMISC);	/* applies dev->flags as they are now */
}

STATIC void onu_netdev_if_change_rx_flags_island(struct net_device *dev, int change)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);

	if (gpon_island_here())
		onu_netdev_if_change_rx_flags(dev, change);
	else if (change & IFF_PROMISC)
		queue_work_on(GPON_ISLAND_CPU, system_highpri_wq, &priv->island_promisc_work);
}

static long onu_netdev_open_on_island(void *dev)
{
	return onu_netdev_if_open(dev);
}

STATIC int onu_netdev_if_open_island(struct net_device *dev)
{
	return (int)gpon_island_call(onu_netdev_open_on_island, dev, "onu_netdev open");
}

static long onu_netdev_stop_on_island(void *dev)
{
	return onu_netdev_if_stop(dev);
}

STATIC int onu_netdev_if_stop_island(struct net_device *dev)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);

	flush_work(&priv->island_tx_work);
	flush_work(&priv->island_promisc_work);
	skb_queue_purge(&priv->island_txq);
	return (int)gpon_island_call(onu_netdev_stop_on_island, dev, "onu_netdev stop");
}

struct onu_netdev_island_mac { struct net_device *dev; void *p; };

static long onu_netdev_mac_on_island(void *arg)
{
	struct onu_netdev_island_mac *a = arg;

	return onu_netdev_if_set_mac_address(a->dev, a->p);
}

STATIC int onu_netdev_if_set_mac_address_island(struct net_device *dev, void *p)
{
	struct onu_netdev_island_mac a = { dev, p };

	return (int)gpon_island_call(onu_netdev_mac_on_island, &a, "onu_netdev set_mac");
}

static const struct net_device_ops onu_netdev_ops = {
	.ndo_open = onu_netdev_if_open_island,
	.ndo_stop = onu_netdev_if_stop_island,
	.ndo_start_xmit = onu_netdev_if_xmit_island,
	.ndo_change_rx_flags = onu_netdev_if_change_rx_flags_island,
	.ndo_eth_ioctl = onu_netdev_if_do_ioctl,
#  if (LINUX_VERSION_CODE >= KERNEL_VERSION(5,15,0))
	.ndo_siocdevprivate = onu_netdev_if_siocdevprivate,
	.ndo_siocbond = onu_netdev_if_siocbond,
	.ndo_siocwandev = onu_netdev_if_siocwandev,
#  endif
	.ndo_set_mac_address = onu_netdev_if_set_mac_address_island
};


STATIC int onu_netdev_if_get_ts_info(struct net_device *dev,
				     struct kernel_ethtool_ts_info *info)
{
	(void)dev;
	info->so_timestamping = SOF_TIMESTAMPING_TX_SOFTWARE |
				SOF_TIMESTAMPING_RX_SOFTWARE |
				SOF_TIMESTAMPING_SOFTWARE;
	info->phc_index = -1;
	info->tx_types = HWTSTAMP_TX_OFF;
	info->rx_filters = HWTSTAMP_FILTER_NONE;
	return 0;
}

STATIC int onu_netdev_if_nway_reset(struct net_device *dev)
{
	(void)dev;
	return -EOPNOTSUPP;
}

STATIC void onu_netdev_if_get_drvinfo(struct net_device *dev,
				      struct ethtool_drvinfo *info)
{
	(void)dev;
	strscpy(info->driver, ONU_NETDEV_NAME, sizeof(info->driver));	/* $LC0, "onu_netdev" */
	strscpy(info->version, "7.5.1.0", sizeof(info->version));	/* $LC1 */
}

static const struct ethtool_ops onu_ethtool_ops = {
	.get_drvinfo	= onu_netdev_if_get_drvinfo,
	.nway_reset	= onu_netdev_if_nway_reset,
	.get_link	= ethtool_op_get_link,
	.get_ts_info	= onu_netdev_if_get_ts_info,
};

/** \todo   dev->watchdog_timeo     = ONU_TX_TIMEOUT;*/

#endif

STATIC void netdev_util_remove_vlan_tag(struct sk_buff *skb)
{
	memmove(skb->data + 4, skb->data, 12);
	skb_pull(skb, 4);
}

#define ONU_NETDEV_IP_ALIGN	2

STATIC int onu_netdev_buf_alloc(const uint32_t len, struct net_buf *buf)
{
	struct sk_buff *skb;

	if (!len || !buf)
		return -1;

	skb = dev_alloc_skb(len + ONU_NETDEV_IP_ALIGN);
	if (skb == NULL)
		return -1;

	skb_reserve(skb, ONU_NETDEV_IP_ALIGN);

	buf->skb = (void*)skb;
	buf->len = len;
	buf->off = 0;
	buf->data = (uint8_t*)skb->data;

	return 0;
}

STATIC void onu_netdev_buf_free(struct net_buf *buf)
{
	struct sk_buff *skb;

	if (!buf)
		return;

	skb = (struct sk_buff *)buf->skb;
	if (skb == NULL)
		return;

	dev_kfree_skb_any(skb);
	buf->skb = NULL;
}

STATIC int onu_netdev_rx(struct net_device *dev, struct net_buf *buf)
{
	struct sk_buff *skb;

	if (!dev) {
		SW_ERR("no dev\n");
		return -1;
	}

	if (!netif_running(dev)) {
		SW_ERR("netif not running\n");
		return -1;
	}

	skb = (struct sk_buff *)buf->skb;

	if (skb == NULL) {
		dev->stats.rx_errors++;
		return -3;
	}

	if (buf->len == 0) {
		dev_kfree_skb_any(skb);
		buf->skb = NULL;
		dev->stats.rx_errors++;
		dev->stats.rx_length_errors++;
		if (0)		/** \todo add crc errors */
			dev->stats.rx_crc_errors++;
		return -5;
	}

	if (skb) {
		skb_put(skb, buf->len + buf->off);

		if (buf->off == 0 && skb->data[12] == 0x81 && skb->data[13] == 0x00)
			netdev_util_remove_vlan_tag(skb);

		if (buf->off)
			skb_pull(skb, buf->off);

		skb->dev = dev;
		skb->protocol = eth_type_trans(skb, dev);
		skb->ip_summed = CHECKSUM_NONE;
		netif_rx(skb);
		dev->stats.rx_packets++;
		dev->stats.rx_bytes += buf->len;
	}

	return 0;
}

STATIC int onu_netdev_irq(void *handle, struct net_buf *buf)
{
	int ret;

	ret = onu_netdev_rx(handle, buf);

	return ret;
}

STATIC int onu_netdev_lan_link_status(void *handle, const uint8_t link_up)
{
	struct onu_netdev_if_priv *priv =
					netdev_priv((struct net_device*)handle);

	if (link_up && !netif_carrier_ok((struct net_device*)handle)) {
		SW_DBG("lct%u up\n", priv->port_number - ONU_NET_NETDEV_LAN0_PORT);
		net_rx_enable(priv->port_number, true);
		netif_carrier_on((struct net_device*)handle);
	} else if (!link_up && netif_carrier_ok((struct net_device*)handle)){
		SW_DBG("lct%u down (carrier held up: lan-link-always)\n",
		       priv->port_number - ONU_NET_NETDEV_LAN0_PORT);
		return 0;
	} else {
		return 0;
	}

	return 0;
}

STATIC int onu_netdev_wan_link_status(void *handle, const uint8_t link_up)
{
	struct onu_netdev_if_priv *priv =
					netdev_priv((struct net_device*)handle);

	if (link_up && !netif_carrier_ok((struct net_device*)handle)) {
		SW_DBG("wan up\n");
		net_rx_enable(priv->port_number, true);
		netif_carrier_on((struct net_device*)handle);
	} else if (!link_up && netif_carrier_ok((struct net_device*)handle)){
		SW_DBG("wan down\n");
		net_rx_enable(priv->port_number, false);
		netif_carrier_off((struct net_device*)handle);
	} else {
		return 0;
	}

	return 0;
}

STATIC int onu_netdev_exc_link_status(void *handle, const uint8_t link_up)
{
	struct onu_netdev_if_priv *priv =
					netdev_priv((struct net_device*)handle);

	if (link_up && !netif_carrier_ok((struct net_device*)handle)) {
		SW_DBG("exc up\n");
		net_rx_enable(priv->port_number, true);
		netif_carrier_on((struct net_device*)handle);
	} else if (!link_up && netif_carrier_ok((struct net_device*)handle)){
		SW_DBG("exc down\n");
		net_rx_enable(priv->port_number, false);
		netif_carrier_off((struct net_device*)handle);
	} else {
		return 0;
	}

	return 0;
}

static const struct net_cb_ops onu_netdev_wan_ops = { onu_netdev_irq, onu_netdev_wan_link_status };
static const struct net_cb_ops onu_netdev_lan_ops = { onu_netdev_irq, onu_netdev_lan_link_status };

STATIC int onu_netdev_if_open(struct net_device *dev)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);
	struct net_cb cb_list;
	const struct net_cb_ops *ops = &onu_netdev_wan_ops;
	uint8_t up;

	SW_DBG("open %p on %s\n", dev, dev->name);

	up = (uint8_t)net_is_port_up((int)priv->port_number);
	switch (priv->port_number) {
	case ONU_NET_NETDEV_WAN_PORT:
	case ONU_NET_NETDEV_FE_PORT:
		onu_netdev_wan_link_status(dev, up);
		break;
	case ONU_NET_NETDEV_LAN0_PORT:
	case ONU_NET_NETDEV_LAN1_PORT:
	case ONU_NET_NETDEV_LAN2_PORT:
	case ONU_NET_NETDEV_LAN3_PORT:
		ops = &onu_netdev_lan_ops;
		onu_netdev_lan_link_status(dev, up);
		break;
	case ONU_NET_NETDEV_EXC_PORT:
	case ONU_NET_NETDEV_TAP_PORT:
		onu_netdev_exc_link_status(dev, up);
		break;
	}

	cb_list.net_dev = dev;
	cb_list.ops = ops;
	if (net_cb_list_register((uint8_t)priv->port_number, &cb_list) < 0)
		return -1;

	netif_start_queue(dev);

	return 0;
}

STATIC int onu_netdev_if_stop(struct net_device *dev)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);
	struct net_cb cb_list = {0};

	SW_DBG("stop on %s\n", dev->name);

	net_rx_enable((uint8_t)priv->port_number, false);

	netif_stop_queue(dev);

	netif_carrier_off(dev);
	net_cb_list_register((uint8_t)priv->port_number, &cb_list);

	return 0;
}

STATIC int onu_netdev_if_hard_start_xmit(struct sk_buff *skb,
					 struct net_device *dev)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);
	int ret;

	if ((skb_shinfo(skb)->tx_flags & SKBTX_SW_TSTAMP) &&
	    !(skb_shinfo(skb)->tx_flags & SKBTX_IN_PROGRESS))
		skb_tstamp_tx(skb, NULL);

	if (skb->len < ONU_NETDEV_MIN_TX_FRAME) {
		const unsigned int pad = ONU_NETDEV_MIN_TX_FRAME - skb->len;

		if (skb_shared(skb) || skb_cloned(skb) || skb_is_nonlinear(skb) ||
		    skb_tailroom(skb) < pad) {
			struct sk_buff *nskb = skb_copy_expand(skb, 2, pad, GFP_ATOMIC);

			if (nskb == NULL) {
				dev->stats.tx_dropped++;
				dev_kfree_skb_any(skb);
				return NETDEV_TX_OK;
			}
			consume_skb(skb);
			skb = nskb;
		}
		memset(skb->data + skb->len, 0, pad);
		skb_put(skb, pad);
	}

	SW_DBG("xmit on %s\n", dev->name);

	ret = net_pdu_write((uint8_t)priv->port_number, skb->len, skb->data);

	spin_lock_irq(&tx_lock);
	if (ret != 0) {
		SW_DBG("%s unable to transmit, packet dropped\n", dev->name);
		dev->stats.tx_dropped++;
	} else {
		netif_trans_update(dev);
		dev->stats.tx_packets++;
		dev->stats.tx_bytes += skb->len;
	}
	spin_unlock_irq(&tx_lock);
	dev_kfree_skb_any(skb);

	return 0;
}

STATIC void onu_netdev_if_change_rx_flags(struct net_device *dev, int change)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);

	if (!(change & IFF_PROMISC))
		return;

	if ((uint32_t)(priv->port_number - 1) >= 4)
		return;

	SW_DBG("promisc change on %s -> %d\n", dev->name,
	       (dev->flags & IFF_PROMISC) ? 1 : 0);

	(void)net_lan_promisc_mode_enable(priv->port_number,
					  (dev->flags & IFF_PROMISC) ? 1 : 0);
}

STATIC int onu_netdev_if_set_mac_address(struct net_device *dev, void *p)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);
	struct sockaddr *addr = p;

	SW_DBG("set mac address\n");

	if (addr->sa_data[0] & 0x01)
		return 0;

	if (((uint8_t)addr->sa_data[0] | (uint8_t)addr->sa_data[1] |
	     (uint8_t)addr->sa_data[2] | (uint8_t)addr->sa_data[3] |
	     (uint8_t)addr->sa_data[4] | (uint8_t)addr->sa_data[5]) == 0)
		return 0;

	eth_hw_addr_set(dev, addr->sa_data);

	if (net_mac_set(priv->port_number, addr->sa_data) != 0)
		return -1;

	return 0;
}

STATIC int onu_netdev_if_do_ioctl(struct net_device *dev, struct ifreq *rq,
				  int cmd)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);

	(void)priv;

	SW_DBG("ioctl on %s\n", dev->name);

	switch (cmd) {
	default:
		return -ENODEV;
	}
	return 0;
}

STATIC struct net_device *onu_netdev_if_alloc(void)
{
	struct net_device *dev;
	struct onu_netdev_if_priv *priv;

	SW_DBG("alloc\n");

	dev = alloc_etherdev(sizeof(*priv));
	if (!dev)
		return NULL;

	priv = netdev_priv(dev);
	priv->dev = dev;
	skb_queue_head_init(&priv->island_txq);			/* gpon cpu0 island */
	INIT_WORK(&priv->island_tx_work, onu_netdev_island_tx);
	INIT_WORK(&priv->island_promisc_work, onu_netdev_island_promisc);

#  if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,30))
	/** \todo crosscheck irq
	*/
	/* dev->irq          = 42; */
	dev->open = onu_netdev_if_open;
	dev->hard_start_xmit = onu_netdev_if_hard_start_xmit;
	dev->stop = onu_netdev_if_stop;
	dev->set_multicast_list = NULL;
	dev->do_ioctl = onu_netdev_if_do_ioctl;
	dev->tx_timeout = onu_netdev_if_tx_timeout;
	dev->watchdog_timeo = ONU_TX_TIMEOUT;
	dev->set_mac_address = onu_netdev_if_set_mac_address;
#  else
	dev->netdev_ops = &onu_netdev_ops;
	dev->ethtool_ops = &onu_ethtool_ops;
#  endif

	return dev;
}

STATIC void onu_netdev_cleanup(void)
{
	int i;

	SW_DBG("cleanup\n");

	for (i = 0; i < ONU_NET_MAX_NETDEV_PORT; i++) {
		struct net_device *dev = onu_netdev_devs[i];
		if (dev) {
			struct onu_netdev_if_priv *priv = netdev_priv(dev);

			unregister_netdev(dev);
			cancel_work_sync(&priv->island_promisc_work);
			cancel_work_sync(&priv->island_tx_work);
			skb_queue_purge(&priv->island_txq);
			free_netdev(dev);
		}
		onu_netdev_devs[i] = NULL;
	}
}

static const char onu_netdev_names[ONU_NET_MAX_NETDEV_PORT][IFNAMSIZ] = {
	ONU_NETDEV_NAME_WAN, "lct0", "lct1", "lct2", "lct3",
	ONU_NETDEV_NAME_EXC, ONU_NETDEV_NAME_DBG, ONU_NETDEV_NAME_DBC
};

STATIC int onu_netdev_probe(struct platform_device *pdev)
{
	int i, err;
	uint8_t max_lan_port;

	max_lan_port = net_lan_max_port_get();

	for (i = 0; i < ONU_NET_MAX_NETDEV_PORT; i++) {
		struct net_device *dev;
		struct onu_netdev_if_priv *priv;

		/* skip unavailable LAN ports */
		if ((i == ONU_NET_NETDEV_LAN0_PORT && max_lan_port < 1) ||
		    (i == ONU_NET_NETDEV_LAN1_PORT && max_lan_port < 2) ||
		    (i == ONU_NET_NETDEV_LAN2_PORT && max_lan_port < 3) ||
		    (i == ONU_NET_NETDEV_LAN3_PORT && max_lan_port < 4))
			continue;

		dev = onu_netdev_if_alloc();
		if (!dev) {
			err = -ENOMEM;
			goto err;
		}

		onu_netdev_devs[i] = dev;
		priv = netdev_priv(dev);

		memcpy(dev->name, onu_netdev_names[i], IFNAMSIZ);
		switch (i) {
		case ONU_NET_NETDEV_EXC_PORT:
		case ONU_NET_NETDEV_TAP_PORT:
			dev->type = ARPHRD_VOID;
			break;
		default:
			/* host, lct0-3: alloc_etherdev's ARPHRD_ETHER.
			   dbc (ONU_NET_NETDEV_FE_PORT): */
			break;
		}

		priv->port_number = i;

		err = register_netdev(dev);
		if (err) {
			SW_INFO("%s register failed, error=%d\n",
				READ_ONCE(dev->reg_state) == NETREG_REGISTERED ?
					dev->name : "(unregistered net_device)",
				err);
			goto err;
		}
		netif_carrier_off(dev);
	}

	return 0;

err:
	onu_netdev_cleanup();

	SW_ERR("init failed\n");
	return err;
}

STATIC void onu_netdev_remove(struct platform_device *dev)
{
	SW_DBG("remove %s\n", dev->name);
	onu_netdev_cleanup();
}

static struct platform_driver onu_netdev_driver = {
	.probe = onu_netdev_probe,
	.remove = onu_netdev_remove,
	.driver = {
		   .name = ONU_NETDEV_NAME,
		   },
};

STATIC __attribute__((__noipa__)) int __init onu_netdev_mod_init(void)	/* noipa: gpon cpu0 island */
{
	int ret;
	struct net_dev dev  = { onu_netdev_buf_alloc, onu_netdev_buf_free };

	printk(KERN_INFO ONU_NETDEV_DESC ", Version " ONU_NETDEV_VERSION
	       " (c) Copyright 2017, Intel Corporation - Testpatch GPONSW-3406 v H05\n");
	ret = platform_driver_register(&onu_netdev_driver);
	if (ret) {
		SW_ERR("Error registering platform driver\n");
	}
	ret =  net_buf_ops_register(&dev);
	if (ret != 0) {
		SW_ERR("Error registering net_buf_ops\n");
		platform_driver_unregister(&onu_netdev_driver);
		return -ENODEV;
	}

	return 0;
}

STATIC __attribute__((__noipa__)) void __exit onu_netdev_mod_exit(void)	/* noipa: gpon cpu0 island */
{
	SW_DBG("exit\n");

	net_buf_ops_register(NULL);

	platform_driver_unregister(&onu_netdev_driver);
}

static long __init onu_netdev_init_on_island(void *arg)
{
	return onu_netdev_mod_init();
}

static int __init onu_netdev_mod_init_island(void)
{
	return (int)gpon_island_call(onu_netdev_init_on_island, NULL, "mod_onu_netdev init");
}

static long __exit onu_netdev_exit_on_island(void *arg)
{
	onu_netdev_mod_exit();
	return 0;
}

static void __exit onu_netdev_mod_exit_island(void)
{
	gpon_island_call(onu_netdev_exit_on_island, NULL, "mod_onu_netdev exit");
}

module_init(onu_netdev_mod_init_island);
module_exit(onu_netdev_mod_exit_island);

MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("Ralph Hempel <ralph.hempel@lantiq.com>");
MODULE_DESCRIPTION(ONU_NETDEV_DESC);
MODULE_VERSION(ONU_NETDEV_VERSION);

#endif				/* defined(LINUX) && !defined(ONU_SIMULATION) */
