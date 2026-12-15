/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_dev.h — the driver calls, byte-for-byte as stock issues them (SYS).
 *
 * /dev/sfp_eeprom0|1 (mod_sfp_i2c, magic 'S'): every call passes a 12-byte control block {u32 rc; u32 len; void
 * *pdata}, rc = 0, len = the buffer size stock passes (644 for the data verbs, 4 masked_set, 1 addr/processing,
 * 0 current_set); data verbs use a 648-byte {be16 count; be16 start; u8 data[640]} buffer (stock's stack buffer,
 * zeroed then filled). Result = ioctl() != 0 ? (stderr "ERROR: ioctl.err = %i, ex.error = %i\n", -1) : ctrl.rc;
 * an fd that cannot be opened is returned as the (negative) result, silently.
 * /dev/optic0, /dev/onu0: Lantiq fio_exchange {s32 error; u32 length; void *p_data}; a READ-only command zeroes the
 * buffer first; result = min(ioctl() < 0 ? -1 : 0, error). */
#ifndef SFP_DEV_H
#define SFP_DEV_H

#include "base/base.h"

#define SFP_NR_SET 0x82845300u
#define SFP_NR_GET 0xc2845301u
#define SFP_NR_ADDR_SET 0x80015302u
#define SFP_NR_ADDR_GET 0x40015303u
#define SFP_NR_WR_GET 0xc2845306u
#define SFP_NR_RD_GET 0xc2845307u
#define SFP_NR_CURRENT_SET 0x20005308u
#define SFP_NR_MASKED_SET 0x8004530bu
#define SFP_NR_PROCESSING 0x8001530cu
#define SFP_NR_WP_RANGE_SET 0x80045304u
#define SFP_NR_WP_RANGE_CLEAR 0x80045305u
#define SFP_NR_WP_MASK_SET 0x82845309u
#define SFP_NR_WP_MASK_GET 0xc284530au

int dev_sfp_fd(int minor);                                   /* lazy open, cached; < 0 on failure */
int dev_set(int minor, const u8 *data, u32 len, u32 start);
int dev_get(int minor, u8 *out, u32 len, u32 start);
int dev_set8(int minor, u32 off, u8 v);
int dev_get8(int minor, u32 off, u8 *v);
int dev_set16(int minor, u32 off, u16 v);                    /* big-endian */
int dev_get16(int minor, u32 off, u16 *v);
int dev_get32(int minor, u32 off, u32 *v);
int dev_masked8(int minor, u32 off, u8 v, u8 mask);          /* nr 11 */
int dev_addr_set(int minor, u8 addr);
int dev_addr_get(int minor, u8 *addr);
int dev_current_set(int minor);
int dev_processing(int on);                                  /* nr 12 on minor 0 */
int dev_wr_get(int minor, u8 flags[256]);                    /* nr 6, clear-on-read */
int dev_rd_get(int minor, u8 flags[256]);                    /* nr 7, clear-on-read */
int dev_wp_range(int minor, bool set, u32 start, u32 count); /* nr 4 (set: 0xFF) / nr 5 (clear: 0x00), {be16 count, be16 start} */
int dev_wp_mask_set(int minor, const u8 *mask, u32 count, u32 start);  /* nr 9, wp[start..] = mask[] */
int dev_wp_get(int minor, u8 wp[256]);                       /* nr 10, the whole wp[]; SILENT on failure (like rd_get) */
void dev_close_all(void);

int dev_fio(int fd, u32 cmd, void *buf, u32 len);

#endif
