/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef _drv_onu_us_pause_h
#define _drv_onu_us_pause_h

struct seq_file;

/** fsqm_init has just built the free list (and written the thresholds 0): the pair again when it is in force */
void onu_us_pause_fsqm_ready(void);
/** the router's lane was programmed at a rate (sgmii_bringup): true = 2.5 Gbit/s */
void onu_us_pause_lane_speed(bool lane_2500);
/** the flow argument for eim_serdes_autonegotiation_setup (the page the module sends) for a stored flow word */
uint32_t onu_us_pause_page_flow(uint32_t stored);
/** the MAC's flow mode against the router's page (ps1 = its PAUSE bit) for a stored word; resolved = 7.5.1's */
uint32_t onu_us_pause_resolve(uint32_t stored, uint32_t ps1, uint32_t resolved);
/** the router lane's flow mode when the router sent no page (the fallback's forced mode): LAN_FLOW_CONTROL_MODE_TX while the
    switch is not off, else resolved as it was */
uint32_t onu_us_pause_unasked_flow(uint32_t resolved);
/** what the 1000BASE-X poll resolved, for the view: no page, the router's page, the flow mode written */
void onu_us_pause_link(bool no_page, uint16_t page, uint32_t flow);
/** /proc/driver/onu/us_pause */
void onu_us_pause_dump(struct seq_file *s);

#endif /* _drv_onu_us_pause_h */
