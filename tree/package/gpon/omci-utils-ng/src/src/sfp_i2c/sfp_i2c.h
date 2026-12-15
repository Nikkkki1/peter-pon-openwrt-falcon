/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_i2c.h — shared declarations of the sfp_i2c drop-in (the verbs in sfp_i2c.c, the daemon in sfp_daemon.c). */
#ifndef SFP_I2C_H
#define SFP_I2C_H

#include "base/base.h"
#include <stdio.h>
#include <errno.h>
#include "sfp_img.h"

#include "slog/slog.h"
#define OUT(...) slog_cprintf(1, __VA_ARGS__)
#define ERR(...) slog_cprintf(2, __VA_ARGS__)

int sfp_env_image(int minor, u8 *shared, bool print_errors, u32 *decoded);   /* decoded: sfp_decode's count, or NULL */
/* Store an explicit 640-byte image (`-s`, the patch path): one env_update, skipped when the stored image equals it
 * outside the A2 live bytes; a written A2 image keeps the stored one's live bytes. 0 / < 0 / ENV_EUNREADABLE. */
int sfp_store_image(int minor, const u8 *img, const char *why, bool *written);
/* env_update's `same` callback for images: key i is image minor[i] (-1 = not an image: compared exactly); a differing A2
 * image is written as sfp_img_keep_stored_volatile makes it */
struct sfp_same { s8 minor[4]; const u8 *img[4]; u32 ident[4]; };
bool sfp_same_image(u32 i, const char *stored, void *ctx, const char **value);
/* has instance `minor` (whose 640 bytes the caller read into img) been loaded by `-d yes`? */
bool sfp_region_loaded(int minor, const u8 *img);
/* did a `-d yes` of THIS boot replace all-zero stored thresholds with the MA5671A factory table? true = yes,
 * *at_s = CLOCK_MONOTONIC seconds of the attempt (the envelope's updated_s clock), *stored = the env write succeeded
 * (false: the driver got the table for this boot only; the next boot tries again). Reads the per-boot marker
 * /var/run/omci-ng/sfp_i2c.thr_restored. */
bool sfp_thr_restored(u32 *at_s, bool *stored);

/* the A0h vendor fields an Expert user may set (sfp_img.h SFP_A0V_*).
 * sfp_a0v_config: the six sfp_eeprom.default.a0_* options -> want[f]; returns the mask of the fields to set; *refused = the
 * mask of options holding a value that cannot be written (each logged — option name and reason, never the value — on
 * syslog, and on stderr when to_stderr). An absent, empty or unreadable configuration sets nothing. */
u32 sfp_a0v_config(u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], u32 *refused, bool to_stderr);
/* the record of the A0 vendor fields as they were before the FIRST change made from those options (/etc/omci-ng is kept by
 * sysupgrade): written once from a0_before (A0[0..95]) — never replaced; read back (true = present and valid) */
void sfp_a0v_record(const u8 *a0_before);
bool sfp_a0v_original(u8 *a0_96);
/* "vendor name, part number" — the option names of `mask`, for a log line */
void sfp_a0v_names(char *out, u32 cap, u32 mask);

#define SFP_BR_RUN "/var/run/omci-ng/sfp_i2c.br"
int sfp_br_config(u8 *ovr, bool to_stderr);
int sfp_br_host_link(bool to_stderr);
bool sfp_br_run(struct sfp_br *b);
void sfp_br_run_write(const struct sfp_br *b);
bool sfp_br_unapply(u8 *img);

#define SFP_EO_RUN "/var/run/omci-ng/sfp_i2c.eo"
#define SFP_EO_KEY "sfp_eeprom.default.a0_enh_options"
int sfp_eo_config(u8 *ovr, bool to_stderr);
bool sfp_eo_run(struct sfp_eo *e);
void sfp_eo_run_write(const struct sfp_eo *e);
void sfp_eo_chip_refused(bool to_stderr);
bool sfp_a0_unapply(u8 *img);

/* SFP-WP: sfp_eeprom.default.write_protect -> 1 / 0 (an invalid value logged, read as 0); the SDK set into one
 * minor's wp[] (0 or the failing ioctl's rc) */
int sfp_wp_config(bool to_stderr);
/* sfp_eeprom.default.a0_source applied at once on the monitor's reload (SIGHUP); the A0h address left, -1 unread */
int sfp_a0_source_live(void);
bool sfp_load_needed(void);
int sfp_eeprom_load(void);
int sfp_wp_apply_sdk(int minor);
/* env sfp_snapshot:= what the module serves now (addr: what each bank answers; the monitor's D.addr), written only
 * when it differs from the stored value (1 written, 0 nothing to do, -1 not done). The EEPROM monitor (sfp_daemon.c snap_at) calls
 * it SFP_SNAP_SETTLE_MS after the last event that can change what is served, or at its stop (one write per settled change) */
#define SFP_SNAP_SETTLE_MS 30000u
int sfp_snapshot_sync(const u8 addr[2]);
/* the stored value as known from the caller's current env read (the monitor's start-up one), for sfp_snapshot_sync's compare */
void sfp_snapshot_note_stored(void);

/* Writing the board's own EEPROM chip at A0h (sfp_chip.h: the pure parts; sfp_chipw.c: these). */
struct sfp_chip_view;
bool sfp_chip_valid(void);                      /* sfp_i2c.c: the device at 0x50 holds valid module data (03 04, CC_BASE right) */
bool sfp_chip_armed(void);                      /* sfp_eeprom.default.chip_write is 1 */
bool sfp_chip_answers(void);                    /* the engine's A0h bank is off: the board's own chip answers the router */
void sfp_chip_view_get(struct sfp_chip_view *v);  /* the status object's fields, the driver's stats lines included */
/* the journal at a start (the monitor's, `-d yes`): SFP_CJ_NONE / SFP_CJ_PENDING / SFP_CJ_BAD (sfp_chip.h) */
int sfp_chip_start(bool to_stderr);
/* the monitor's write of the configured fields (want / set: sfp_a0v_config) into the chip, at a SIGHUP and once at its start
 * (at_start: nothing at all unless chip_write is 1); one log line */
void sfp_chip_a0v(u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], u32 set, bool at_start);
int sfp_chip_test(void);                        /* `sfp_i2c --chip-test`: its exit code */

/* -t / the daemon's Realtime Values (sfp_dev.c) */
void sfp_print_values(const char *name, bool raw, const u16 v[5]);
int sfp_read_thresholds(u16 thr[4][5]);
int sfp_daemon(int ctl);

#endif
