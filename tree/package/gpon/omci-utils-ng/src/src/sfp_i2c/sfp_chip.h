/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_chip.h — writing the board's own SFP EEPROM chip at A0h: the PURE parts (the target image, the journal's bytes, the
 * driver's report lines, the reason words and their sentences, the status object). The steps that touch files and the driver
 * are sfp_chipw.c's (SYS).
 *
 * The driver (mod_sfp_i2c) does the write: one write(2) of the 256-byte TARGET image to /proc/driver/sfp_i2c/chip_a0. It
 * decides everything itself: the target may differ from the chip's current copy only in the six vendor fields (bytes 20-35,
 * 37-39, 40-55, 56-59, 68-83, 84-91), byte 12 (the bit rate, SFP-CHIP-BR) and the two checksums (63, 95), bytes 0-1 stay 03 04,
 * both checksums must be right, at most 11 pages of 8 bytes may differ; or in byte 255 alone (the built-in test). It answers 256 when the chip, read back
 * whole, equals the target; otherwise an errno, and its stats view says why in one reason word. */
#ifndef SFP_CHIP_H
#define SFP_CHIP_H

#include "base/base.h"
#include "sfp_img.h"

/* the files this feature keeps (the overlay: they survive a reboot and a sysupgrade that keeps settings) */
#define SFP_CHIP_DIR "/etc/omci-ng"
#define SFP_CHIP_JOURNAL SFP_CHIP_DIR "/chip_a0.journal"          /* a write that has not finished (see below) */
#define SFP_CHIP_JOURNAL_BAD SFP_CHIP_DIR "/chip_a0.journal.bad"  /* a damaged journal, moved aside and never used */
#define SFP_CHIP_ORIGINAL SFP_CHIP_DIR "/chip_a0.original"        /* the chip's first content: written once, never replaced */
#define SFP_CHIP_ENV_ORIGINAL SFP_CHIP_DIR "/chip_a0.env_original"

/* The target: the chip's copy with each field in `set` (bit f = sfp_a0v_fields[f]) placed by the registry's own forms
 * (want[] = sfp_a0v_config's output), byte 12 := br when br is 0..255 (SFP-CHIP-BR: an owner's explicit
 * sfp_eeprom.default.a0_br_nominal; -1 = left as the chip holds it), and both checksums recomputed when a byte changed. Returns
 * the mask of what changed — bit f a field, SFP_CHIP_BR_BIT byte 12; 0 = the target equals the copy byte for byte (nothing to
 * write). */
#define SFP_CHIP_BR_BIT (1u << SFP_A0V_N)
u32 sfp_chip_target(const u8 copy[256], u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], u32 set, int br, u8 target[256]);
/* the bytes the driver lets a target change (its sfp_chip_target.h sfp_ct_field — the same list, held equal by a0v_test's
 * cw_env groups and the driver's host test): 12, 20-35, 37-59, 63, 68-91, 95 */
bool sfp_chip_field_byte(u32 i);

#define SFP_ENVA0_ABSENT (-1)
#define SFP_ENVA0_SHAPE (-2)
#define SFP_ENVA0_HEX 128u
int sfp_enva0_parse(const char *v1, const char *v2, u8 out[128]);
u32 sfp_enva0_edit(const char *const cur[2], const char *const orig[2], const u8 target[128], char out[2][SFP_ENVA0_HEX + 1]);
int sfp_enva0_differs(const u8 img[128], const u8 copy[256]);

/* THE JOURNAL (written, synced and renamed into place before the first byte goes to the driver; deleted after a write that
 * returned 256): 524 bytes = the magic "SFPCJRN1" (8) + the 256 bytes before + the 256 bytes of the target + CRC-32 (IEEE,
 * zlib's) of the 520 bytes before it, big-endian. A file of any other length, magic or CRC is damaged. */
#define SFP_CHIP_JRN_MAGIC "SFPCJRN1"
#define SFP_CHIP_JRN_LEN 524u
void sfp_chip_jrn_build(u8 out[SFP_CHIP_JRN_LEN], const u8 before[256], const u8 target[256]);
/* true = a whole journal (n = the file's length); before / target filled. False leaves them untouched. */
bool sfp_chip_jrn_parse(const u8 *buf, long n, u8 before[256], u8 target[256]);

/* The driver's report, two lines of /proc/driver/sfp_i2c/stats:
 *   chip_wp: on|off|unknown
 *   chip_write: <state> <reason> pages <n> polls <n> retries <n> lost <n> away <n> at_us <t>
 * state never | ok | refused (nothing was put on the bus) | failed (something was); reason "-" or a word of the table below;
 * at_us = the kernel's monotonic clock in microseconds at the end of the last write, 0 for never. A line that does not have exactly this shape is not
 * taken (have_* false). */
enum { SFP_CW_NEVER, SFP_CW_OK, SFP_CW_REFUSED, SFP_CW_FAILED };
enum { SFP_CWP_UNKNOWN = -1, SFP_CWP_OFF = 0, SFP_CWP_ON = 1 };
struct sfp_chip_stats {
	bool have_write, have_wp;
	int wp;                       /* SFP_CWP_* */
	int state;                    /* SFP_CW_* */
	char reason[20];              /* "" for "-" */
	u32 pages, polls, retries, lost, away;
	u64 at_us;
};
void sfp_chip_stats_parse(const char *txt, struct sfp_chip_stats *out);
const char *sfp_chip_state_word(int state);           /* "never" / "ok" / "refused" / "failed" */
/* the two lines exactly as the view holds them, joined by "\n" (each without its newline); "" when absent */
void sfp_chip_stats_lines(const char *txt, char *out, u32 cap);

/* THE REASON WORDS and the one sentence a user reads for each — ONE table (sfp_chip.c), used by every log line and by
 * `sfp_i2c --chip-test`. The driver's words (its stats line): target no_chip second_device engine router_unlocked in_progress
 * bus_busy wp_control not_ready nak unchanged verify unread (the last six are all EIO: the word comes from the stats line, never from
 * the errno alone; a word this program does not know is passed through as the driver said it). This program's own: kernel (the driver has no write), not_armed (the option is not 1),
 * unreadable (the chip's copy could not be read), journal (the journal or the original record could not be saved), pending (an
 * earlier unfinished write could not be completed first), and the errno fallbacks busy / io / error, used only when the
 * driver's stats line does not say. sfp_chip_say(NULL or an unknown
 * word) = the "error" sentence. */
const char *sfp_chip_say(const char *word);
bool sfp_chip_word_known(const char *word);
/* the word for an errno when the stats line cannot say: EINVAL target, ENODEV no_chip, ENXIO second_device, EAGAIN bus_busy,
 * EBUSY busy, EIO io, anything else error (err: the positive errno) */
const char *sfp_chip_errno_word(int err);

enum { SFP_CJ_NONE, SFP_CJ_PENDING, SFP_CJ_BAD };
struct sfp_chip_view {
	bool supported;
	const char *why_not;          /* NULL, or no_chip / second_device / engine / kernel */
	bool armed;
	int journal;                  /* SFP_CJ_* */
	struct sfp_chip_stats st;     /* st.have_write false: state, reason, at and the counters are null */
	char stop[16];                /* "" or the userland's own stop of the last attempt (journal / pending / unreadable): shown as
	                               * state refused with that word, at stop_at_s (the updated_s clock), counters 0 */
	u32 stop_at_s;
};
/* `"chip_write": { … }` (no newline, no comma). Returns the length, 0 when it does not fit in cap. */
u32 sfp_chip_fmt(char *out, u32 cap, const struct sfp_chip_view *v);

#endif
