/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_onu_lan_api_intern.h
*/
#ifndef _drv_onu_drv_lan_api_intern_h
#define _drv_onu_drv_lan_api_intern_h

#include "drv_onu_std_defs.h"

EXTERN_C_BEGIN

#ifndef SWIG

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \defgroup ONU_LAN_INTERNAL Ethernet Interface
   @{
*/

/** WAN Port Number*/
#define ONU_NET_NETDEV_WAN_PORT		0
/** LAN Port#0 Number*/
#define ONU_NET_NETDEV_LAN0_PORT	1
/** LAN Port#1 Number*/
#define ONU_NET_NETDEV_LAN1_PORT	2
/** LAN Port#2 Number*/
#define ONU_NET_NETDEV_LAN2_PORT	3
/** LAN Port#3 Number*/
#define ONU_NET_NETDEV_LAN3_PORT	4
/** WAN/LAN Exception Port Number*/
#define ONU_NET_NETDEV_EXC_PORT		5
#define ONU_NET_MAX_NETDEV_PORT		8

#define ONU_NET_NETDEV_TAP_PORT		6
#define ONU_NET_NETDEV_FE_PORT		7
#define ONU_NET_MAX_CB_SLOT		8

struct net_buf {
	void *skb;
	uint8_t *data;
	uint32_t len;
	uint32_t off;
};

typedef int (*onu_net_rx_cb_t) (void *handle, struct net_buf *buf);
typedef int (*onu_net_status_cb_t) (void *handle, const uint8_t link_up);

struct net_cb_ops {
	onu_net_rx_cb_t rx;		/* ops[0] */
	onu_net_status_cb_t status;	/* ops[1] */
};

struct net_cb {
	void *net_dev;			/* +0 */
	const struct net_cb_ops *ops;	/* +4 */
};

typedef int (*onu_net_buf_alloc_t) (const uint32_t len, struct net_buf *buf);
typedef void (*onu_net_buf_free_t) (struct net_buf *buf);

struct net_dev {
	onu_net_buf_alloc_t onu_net_buf_alloc;
	onu_net_buf_free_t onu_net_buf_free;
};

/**
   Register a callback list for the specified Netdev port number.

   \note The callback will be called in interrupt context.

   \param netdev_port   Netdev port number
   \param list       	Callback list.

   \return
   - -1 error
   - 0 success
*/
/* ⚠ FORWARD DECLARATION REQUIRED. This header never mentions `struct onu_control` otherwise, so
   without this line C scopes a NEW incomplete `struct onu_control` to the prototype below and every
   caller gets "passing argument 1 from incompatible pointer type".
   drv_onu_lan_api.h does not need it because it already uses the type earlier. */
struct onu_control;

struct lan_eee_status {
	uint8_t  phy_txclk;		/* +0x00, MMD 3.0x01 bit 6  */
	uint8_t  phy_rx_ind;		/* +0x01, bit 8             */
	uint8_t  phy_tx_ind;		/* +0x02, bit 9             */
	uint8_t  phy_rx_rcvd;		/* +0x03, bit 10            */
	uint8_t  phy_tx_rcvd;		/* +0x04, bit 11            */
	uint8_t  _hole;			/* +0x05, never written, never read */
	uint16_t eee_capability;	/* +0x06, MMD 3.0x14 raw    */
	uint16_t wake_err_cnt;		/* +0x08, MMD 3.0x16 raw    */
};

enum onu_errorcode lan_phy_eee_status_get(struct onu_control *ctrl,
					  const int8_t phy_addr,
					  struct lan_eee_status *out);

enum onu_errorcode lan_phy_led_i_set(struct onu_control *ctrl,
				     const int8_t phy_addr,
				     const uint32_t lan_led_index,
				     const uint32_t on,
				     const uint32_t slow_blink,
				     const uint32_t fast_blink,
				     const uint32_t pulse);

enum onu_errorcode lan_phy_led_c_set(struct onu_control *ctrl,
				    const int8_t phy_addr,
				    const uint32_t scan,
				    const uint32_t nacs,
				    const uint32_t complex_blink,
				    const uint32_t slow_blink_freq,
				    const uint32_t fast_blink_freq);

int net_cb_list_register(const uint8_t netdev_port, struct net_cb *list);

int net_buf_ops_register(struct net_dev *dev);

int net_is_port_up(const int netdev_port);

int net_mac_set(uint32_t netdev_port, const uint8_t *mac);

int net_lan_promisc_mode_enable(uint32_t netdev_port, uint8_t enable);

/** \todo add description
*/
uint8_t net_lan_max_port_get(void);

/** \todo add description
*/
int net_port_get(const uint8_t uni);

/** \todo add description
*/
int net_uni_get(const uint8_t netdev_port);

int onu_net_status_ani(const uint8_t status);

int onu_net_status_uni(const uint8_t port, const uint8_t status);

/**
   Enable Rx interrupt for the specified Netdev port number.

   \param netdev_port   Netdev port number
   \param enable     	If true the RX interrupt will be enabled.

   \return
   - -1 error
   - 0 success
*/
int net_rx_enable(const uint8_t netdev_port, const bool enable);

/**
   Retrieve received Ethernet PDU information.

   \param cpu_egress_port	CPU egress port number
   \param info			PDU info

   \return
   - -1 error
   - 0 success
*/
int net_pdu_info_get(const uint8_t cpu_egress_port, struct onu_pdu_info *info);

/**
   Write an Ethernet frame to the specified Netdev port. This function use
   the packet engine.

   \param netdev_port   Netdev port number
   \param plen       	data length
   \param data       	Ethernet frame (not padded, no FCS)

   \return
   - -1 error
   - 0 success
*/
int net_pdu_write(const uint8_t netdev_port, const uint32_t plen,
		  const uint8_t *data);

/**
   Read an Ethernet frame. This function use the packet engine.

   \param info       PDU info
   \param data       Ethernet frame (not padded, no FCS)

   \return
   - -1 error
   - 0 success
*/
int net_pdu_read(const struct onu_pdu_info *info, uint8_t *data);

/*! @} */

/*! @} */

#endif /* SWIG */

EXTERN_C_END

#endif
