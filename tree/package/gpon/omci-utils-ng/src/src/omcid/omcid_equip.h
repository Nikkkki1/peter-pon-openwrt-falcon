/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_EQUIP_H
#define OMCID_EQUIP_H

#include "omcid.h"
#include "base/base.h"

/* ================================================================================ ioctl ids (DATA) */
#define OMCID_IOC_GTC_CFG_SET           0x803a0301u
#define OMCID_IOC_GTC_CFG_GET           0x403a0302u
#define OMCID_IOC_GTC_STATUS_GET        0x402c0304u
#define OMCID_IOC_GTC_SERIAL_NUMBER_GET 0x40080314u
#define OMCID_IOC_GPE_TOD_SYNC_SET      0x80140426u
#define OMCID_IOC_GPE_TOD_SYNC_GET      0x40140428u
#define OMCID_IOC_ONU_SYNC_TIME_SET     0x80080109u
#define OMCID_IOC_PSM_CFG_SET           0x80280800u
#define OMCID_IOC_BOSA_RX_CFG_SET       0x8016cf00u
#define OMCID_IOC_BOSA_RX_CFG_GET       0x4016cf01u
#define OMCID_IOC_BOSA_TX_CFG_SET       0x8022cf02u
#define OMCID_IOC_BOSA_TX_CFG_GET       0x4022cf03u
#define OMCID_IOC_BOSA_RX_STATUS_GET    0x4020cf0cu
#define OMCID_IOC_BOSA_TX_STATUS_GET    0x4018cf0du
#define OMCID_IOC_MM_LASER_TEMPERATURE_GET 0x4002cb03u
#define OMCID_IOC_MM_DDMI_ELECTRICAL_VOLTAGE_GET 0x4004cb0au
#define OMCID_IOC_SFP_EEPROM_GET        0xc2845301u
#define OMCID_SFP_PAYLOAD               644u

#define OMCID_SZ_GTC_CFG     58u
#define OMCID_SZ_GTC_STATUS  44u
#define OMCID_SZ_GPE_CFG     32u
#define OMCID_SZ_TOD_SYNC    20u
#define OMCID_SZ_SYNC_TIME    8u   /* interval_enable@0 interval_supervision_ext@4 */
#define OMCID_SZ_PSM_CFG     40u   /* 10 words; word0 = mode (driver: 0/1/2/4 valid, drv_onu_gpe.c psm_cfg_set) */
#define OMCID_SZ_BOSA_RX_CFG 22u
#define OMCID_SZ_BOSA_TX_CFG 34u
#define OMCID_SZ_BOSA_RX_STATUS 32u
#define OMCID_SZ_BOSA_TX_STATUS 24u

#define OMCID_MT_TEST          18u
#define OMCID_MT_TEST_RESULT   27u
#define OMCID_TEST_SELF        7u

/* ================================================================================ explicit big-endian accessors */

#define OMCID_ENV_ABSENT (-16)
#define OMCID_OLT_TYPE_PATH "/etc/omci-ng/olt_type"
struct omcid_equip_hooks {
	void *user;
	int (*sfp_ioctl)(void *user, u32 dev, u32 cmd, void *payload, u32 size);
	int (*env_get)(void *user, const char *name, char *buf, u32 cap);
	int (*estop_set)(void *user, u8 state);
	int (*olt_type_get)(void *user, char *buf, u32 cap);
	int (*olt_type_set)(void *user, const char *value);
	u64 (*clock_us)(void *user);
	int (*test_defer)(void *user, u32 delay_ms, u16 class_id, u16 instance, u16 tci, u8 dev_id);
	int (*reboot)(void *user, u32 delay_ms);
	int (*uni_lock)(struct omci_ctx *ctx, u16 uni_me_id);
};
void omcid_equip_hooks_set(const struct omcid_equip_hooks *h);   /* copied; NULL clears every hook. A clock_us hook
                                                                  * read here is the SysUpTime origin. */
bool omcid_equip_uptime_us(u64 *us);   /* false: no clock hook */
const struct omcid_equip_hooks *omcid_equip_hooks_get(void);
struct omcid_olt_id;
void omcid_equip_olt_type(const struct omcid_olt_id *id, bool vendor_in_write);

#define OMCID_OMCC_DEFAULT 0xA0u
u8   omcid_omcc_version_of(u32 v);   /* what omcid_omcc_version_set stores for v, nothing stored */
void omcid_omcc_version_set(u8 v);
bool omcid_omcc_known(u32 v);        /* v is one of the versions above (else omcid reports 0x82) */
u8   omcid_omcc_version(void);
u8   omcid_omcc_presented_of(int cell, u8 run);
u8   omcid_omcc_presented(void);   /* the live one: the applied identity's cell, else the version run now */
u32  omcid_omcc_bit(void);           /* the one-hot bit */
bool omcid_omcc_supports(u32 mask);
u8   omcid_onu_g_traff_mgmt_latched(void);
#define OMCID_PQ_SCALE_OWN 48u
#define OMCID_ONUG_LOGICAL_DEFAULT true   /* the daemon's start value AND omcid_equip_config_reset()'s */
void omcid_onu_g_logical_set(bool on);
bool omcid_onu_g_logical_any_omcc(void);
/* gpon.onu.power_saving in force (omcid_me_equip.c, the one rule of ME 336's update): false = never (the default — the OLT's
 * mode stored and read back, the driver handed mode 0), true = olt (the OLT's mode handed to the driver). The daemon calls
 * omcid_power_saving_apply whenever a configuration comes into force: on a change of the value it tells the driver at once
 * (never: mode 0; olt: the mode an OLT's Set stored, if any), the stored ME 336 values unchanged. omcid_power_saving_set only
 * sets the value (tests); omcid_equip_config_reset() puts back never */
void omcid_power_saving_apply(struct omci_ctx *ctx, struct mib *mib, bool follow_olt);
void omcid_power_saving_set(bool follow_olt);
bool omcid_power_saving_olt(void);
/* the owner's read-out of ONU-G (omcid_cli.c me_read: meg / meadg / me.get / mib.dump): attributes 10 / 11 as the OLT's Get
 * answers them below OMCC 0xA1 (the configured pair, else the env — read now, never stored), so the read-out the validity
 * rule opens (omcid_attr_valid) shows the OLT's value, not the ME's zeros. A no-op for another class. */
void omcid_onu_g_logical_readout(const struct me *me, u8 *data);
void omcid_equip_state_reset(void);
/* the configuration back to defaults: hooks cleared, OMCC version 0xA0 (tests; the daemon configures once) */
void omcid_equip_config_reset(void);
u8   omcid_equip_api_traff_mgmt_opt(void);
u16  omcid_equip_api_gem_blk_override(void);
void omcid_equip_api_reset(void);           /* api state + hooks */

/* ================================================================================ omcid_api_equip.c — the omci_api layer
 * Return 0 or <0 (an ioctl's -errno, or OMCI_API_ERROR). me_id = the OMCI instance. */
int omci_api_sfp_eeprom_get(u32 dev, u16 offset, u8 *buf, u16 len);
int omci_api_onu_g_serial_number_get(struct omci_ctx *ctx, u16 me_id, u8 sn[8]);
int omci_api_onu_g_update(struct omci_ctx *ctx, u16 me_id, u8 battery_backup, u8 traff_mgmt_opt);
int omci_api_onu2_g_update(struct omci_ctx *ctx, u16 me_id, u8 security_mode, u8 cur_conn_mode,
			   u16 prio_queue_scale);
int omci_api_onu2_g_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_olt_g_update(struct omci_ctx *ctx, u16 me_id, u32 multiframe_count, u16 tod_extended_seconds,
			  u32 tod_seconds, u32 tod_nano_seconds);
int omci_api_sync_time(struct omci_ctx *ctx);
int omci_api_ani_g_update(struct omci_ctx *ctx, u16 me_id, u16 gem_block_len, u8 sf_thr, u8 sd_thr,
			  u8 lower_optical_thr, u8 upper_optical_thr, u8 lower_tx_thr, u8 upper_tx_thr);
u64 omci_api_ani_g_tx_limits_tick(struct omci_ctx *ctx, u64 now_ms);                 /* (ours) when to call again, 0 = nothing due */
bool omci_api_ani_g_tx_alarm_held(u32 code, bool active);                            /* (ours) the driver's alarm 8 / 9: kept back? */
int omci_api_ani_g_sr_indication_get(struct omci_ctx *ctx, u16 me_id, u8 *v);
int omci_api_ani_g_response_time_get(struct omci_ctx *ctx, u16 me_id, u16 *v);
int omci_api_onu_id_get(struct omci_ctx *ctx, u32 *v);
int omci_api_ani_g_optical_signal_level_get(struct omci_ctx *ctx, u16 me_id, u16 *v);
int omci_api_ani_g_tx_optical_level_get(struct omci_ctx *ctx, u16 me_id, u16 *v);
/* the optical-line-supervision test result values (the ANI-G test thread's) */
int omci_api_ani_g_test_voltage_get(struct omci_ctx *ctx, u16 me_id, u16 *v);       /* 20 mV */
int omci_api_ani_g_test_rx_power_get(struct omci_ctx *ctx, u16 me_id, u16 *v);      /* dBuW, 0.002 dB */
int omci_api_ani_g_test_tx_power_get(struct omci_ctx *ctx, u16 me_id, u16 *v);      /* dBuW, 0.002 dB */
int omci_api_ani_g_test_bias_get(struct omci_ctx *ctx, u16 me_id, u16 *v);          /* 2 uA */
int omci_api_ani_g_test_temperature_get(struct omci_ctx *ctx, u16 me_id, u16 *v);   /* 1/256 degC */
int omci_api_onu_dyn_pwr_mngmt_ctrl_update(struct omci_ctx *ctx, u16 me_id, u8 mode, u32 max_sleep, u32 arg5,
					   u32 min_aware, u16 min_active_held, u32 ext_hi, u32 ext_lo);

/* the pure conversions (exported for the test; DATA formulas in omcid_api_equip.c) */
u16 omcid_conv_rx_power(u32 meas_power_1490_rssi, s16 offset_db);
u16 omcid_conv_tx_power(u16 slope, u16 bias, u16 mod, u16 laser_thr, s16 offset_db);
u32 omcid_conv_rx_threshold(u8 x, bool upper);                           /* 255 = default */
u16 omcid_conv_tx_threshold(u8 x, u16 slope, bool upper);                /* 129 = default */
u16 omcid_conv_temperature(u16 kelvin);
u16 omcid_conv_voltage(u32 v);
u16 omcid_conv_bias(u16 bias);

/* ================================================================================ omcid_me_equip.c */
/* ONU-G (256) / ONU2-G (257) hooks — wired into omcid_me_base.c's tables */
void omcid_onu_g_init(struct mib *mib, struct me *me);
/* what an ONU-G (which 0: vendor id, 4 B) / ONU2-G (which 1: equipment id, 20 B) init would present NOW — the
 * same EEPROM read and default as at a MIB build (the reload's drift check: config_onu rewrote the field); false = no
 * EEPROM hook (the unit test) */
bool omcid_equip_id_now(u32 which, u8 *out);
enum omci_result omcid_onu_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);
enum omci_result omcid_onu_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me);
enum omci_result omcid_onu_g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu_g_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu_g_sync_time(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				       const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_reboot(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp);
void omcid_onu2_g_init(struct mib *mib, struct me *me);
void omcid_onu2_g_shutdown(struct mib *mib, struct me *me);
enum omci_result omcid_onu2_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);
enum omci_result omcid_onu2_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me);
enum omci_result omcid_onu2_g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu2_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);

enum omci_result omcid_equip_volatile_read(struct omci_ctx *ctx, const struct me *me, u8 *data, u16 mask, bool upload);

int omcid_equip_test_result(struct omci_ctx *ctx, u16 class_id, u16 instance, u16 tci, u8 dev_id, u8 *buf, u32 cap);

/* ---- self-description (287/288/289): decoded, table contents built, NOT registered (see omcid_me_equip.c) ---- */
u32 omcid_selfdesc_me_type_table(struct mib *mib, u8 *buf, u32 cap);
u32 omcid_selfdesc_msg_type_table(u8 *buf, u32 cap);

#endif /* OMCID_EQUIP_H */
