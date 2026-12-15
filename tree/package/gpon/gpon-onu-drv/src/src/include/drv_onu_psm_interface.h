/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
/* The power-save-mode (PSM) ioctl numbers (magic 8, new in the vendor's 7.5.1 driver).
 * The table that dispatches them is in drv_onu_psm.c. */
#ifndef _DRV_ONU_PSM_INTERFACE_H
#define _DRV_ONU_PSM_INTERFACE_H

#ifndef PSM_MAGIC
#define PSM_MAGIC 8
#endif

#define FIO_PSM_CFG_SET                          0x80280800u  /* nr 0 */
#define FIO_PSM_CFG_GET                          0x40280801u  /* nr 1 */
#define FIO_PSM_FSM_STATE_GET                    0x40080802u  /* nr 2 */
#define FIO_PSM_FSM_ENABLE                       0x20000803u  /* nr 3 */
#define FIO_PSM_FSM_DISABLE                      0x20000804u  /* nr 4 */
#define FIO_PSM_FSM_EVENT_SET                    0x80040805u  /* nr 5 */
#define FIO_PSM_FSM_EVENT_GET                    0x40040806u  /* nr 6 */
#define FIO_PSM_FSM_TIME_GET                     0x402c0807u  /* nr 7 */
#define FIO_PSM_FSM_CFG_SET                      0x80080808u  /* nr 8 */
#define FIO_PSM_FSM_CFG_GET                      0x40080809u  /* nr 9 */
#define FIO_PSM_FSM_EVENT_MASK_SET               0x8004080au  /* nr 10 */
#define FIO_PSM_FSM_EVENT_MASK_GET               0x4004080bu  /* nr 11 */
#define FIO_PSM_COUNTER_GET                      0xc020080cu  /* nr 12 */
#define FIO_PSM_COUNTER_RESET                    0x8008080du  /* nr 13 */
#define FIO_PSM_TOTAL_COUNTER_GET                0x4018080eu  /* nr 14 */

#endif /* _DRV_ONU_PSM_INTERFACE_H */
