/* SPDX-License-Identifier: GPL-2.0-only */
#ifdef SFP_DAEMON_SBX
#include "ngd_mod.h"
#endif
#include "sfp_i2c.h"
#include "sfp_dev.h"
#include "sfp_env.h"
#include "sfp_getopt.h"
#include "sfp_io.h"
#include "sfp_rd.h"
#include "sfp_chip.h"     /* the chip write's target (a0v_boot's line) */
#include "gpon_keys.h"
#include "../common/omng_host_lane.h"   /* the owner's choice of the router's lane (A0h byte 12 follows it) */
#include "co_pure.h"
#include "ucf/ucf.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include "ucf/ucf.h"
#include "crc32/crc32.h"         /* the snapshot's CRC */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/stat.h>

/* ------------------------------------------------------------------------------------ option tables */
#define OPT_CHIP_TEST 0x101                                  /* --chip-test: a value no letter has */
static const struct sfp_option long_options[] = {
	{ "help", 0, 'h' }, { "version", 0, 'v' }, { "activate-monitor", 0, 'a' }, { "default", 1, 'd' },
	{ "index", 1, 'i' }, { "length", 1, 'l' }, { "set-string", 1, 's' },
	{ "byte-access (default)", 0, '1' }, { "word-access", 0, '2' }, { "dword-access", 0, '4' },
	{ "read-location", 0, 'r' }, { "show-thresholds", 1, 't' }, { "mask", 1, 'm' },
	{ "get-gpon-sn", 0, 'g' }, { "base-addr-eeprom-0", 1, 'b' },
	{ "base-addr-eeprom-1", 1, 'B' }, { "processing", 1, 'P' },
	{ "chip-test", 0, OPT_CHIP_TEST },                   /* ours, long only: no short letter, so stock's letters stay as they were */
	{ 0, 0, 0 },
};
static const struct { char c; const char *name, *text; } help_rows[] = {
	{ 'h', "help", "show this text" },
	{ 'v', "version", "print the version" },
	{ 'a', "activate-monitor", "the monitoring daemon (keeps the live diagnostics in the EEPROM current) runs inside omci_ngd; "
	  "this option only says so" },
	{ 'd', "default", "load the EEPROM from the stored image, or the built-in defaults when none is\n"
	  "\t\tstored (CAUTION: overwrites what the EEPROM holds)\n"
	  "\t\tRequires the argument \"yes\" for safety" },
	{ 'e', NULL, "select the driver's current EEPROM instance: 0 (A0h) or 1 (A2h)" },
	{ 'i', "index", "the field for -s and -X, the byte offset for -r and -p" },
	{ 'l', "length", "length in bytes for -r (default: everything) and -p (default 1)" },
	{ 's', "set-string", "set a string field; -i selects:\n"
	  "\t\t0: vendor name\n\t\t1: vendor part number\n\t\t2: vendor revision\n"
	  "\t\t3: serial number\n\t\t4: date code\n\t\t5: vendor data\n\t\t6: equipment id of ONU2-G OMCI ME\n"
	  "\t\t7: vendor id of ONU-G OMCI ME\n\t\t8: GPON Serial Number\n\t\t9: LOID\n\t\t10: Logic password\n"
	  "\t\t11: PLOAM password" },
	{ 'X', NULL, "set the field -i selects (not 8) from hex digits, two per byte (a field that holds a 0x00)" },
	{ 'R', NULL, "load the STORED A2h image into the EEPROM after something else changed it (a configuration\n"
	  "\t\trestore): ident = the identity fields (6-11 and the authentication mode),\n"
	  "\t\timage = every byte the module does not rewrite itself; nothing is stored" },
	{ '1', "byte-access (default)", "-r reads bytes" },
	{ '2', "word-access", "-r reads 16-bit words" },
	{ '4', "dword-access", "-r reads 32-bit words" },
	{ 'r', "read-location", "print the EEPROM from offset -i (A0h 0-639, A2h from 640), -l bytes" },
	{ 't', "show-thresholds", "show threshold values (may be given several times):\n"
	  "\t\t0: high alarms\n\t\t1: low alarms\n\t\t2: high warnings\n"
	  "\t\t3: low warnings\n\t\t4: show raw (hex) values of the above selected" },
	{ 'm', "mask", "the write-protect mask for -p 2 (0-255)" },
	{ 'p', NULL, "write protection of -l bytes from offset -i (A0h 0-255, A2h 256-511):\n"
	  "\t\t1 or en: protect\n\t\t0 or dis: unprotect\n\t\t2 or mask: protect the bits -m names" },
	{ 'g', "get-gpon-sn", "print the GPON serial number held in the stored image (writes nothing)" },
	{ 'b', "base-addr-eeprom-0", "not supported: always refused" },
	{ 'B', "base-addr-eeprom-1", "not supported: always refused" },
	{ 'P', "processing", "enable or disable processing on the I2C bus: 0/1/dis[able]/en[able]\n"
	  "\t\t(the router reads the module only while it is enabled)" },
	{ 0, "chip-test", "check that the module can write the board's own EEPROM chip (needs\n"
	  "\t\tsfp_eeprom.default.chip_write 1): byte 255, which no field uses, is inverted,\n"
	  "\t\tread back, put back and read back; each step prints the driver's report" },
};
#define VERSION "sfp_i2c, version 2.3.0 (c) Copyright 2013 - 2015, Lantiq Beteiligungs-GmbH & Co. KG"

static void getopt_err(void *ctx, const char *m, u32 n) { (void)ctx; io_write_all(2, m, n); }

static bool g_env_failed;
static void env_unreadable(const char *what)
{
	g_env_failed = true;
	ERR("sfp_i2c: U-Boot environment unreadable (error %d): %s\n", env_read_error(), what);
	slog(LOG_ERR, "U-Boot environment unreadable (error %d): %s", env_read_error(), what);
}

/* --------------------------------------------------------- each bank's answer, from the driver's census of the router's bus */
static u32 g_loaded_here;                               /* bit m: this process loaded instance m (-d yes) — its own knowledge */
static void boot_id(char *out, u32 cap)
{
	long n = io_read_file("/proc/sys/kernel/random/boot_id", out, cap);
	if (n <= 0) { strlcpy(out, "-", cap); return; }
	for (long i = 0; i < n; i++) if (out[i] == '\n' || out[i] == ' ') { out[i] = 0; break; }
}
static bool census_get(struct sfp_census *c)
{
	static char txt[4096];
	long n = sio_read_vpe1_stats(txt, sizeof txt - 1);
	if (n <= 0) { memset(c, 0, sizeof *c); return false; }
	txt[n] = 0;
	return sfp_census_parse(txt, c) == 0;
}

/* may a host write of instance `minor` be saved? Only when its content was loaded this module lifetime — the
 * driver's own `loaded` flag (a ≥ 256-byte write from offset 0, i.e. a load — never the 96-byte checksum rewrite), or this very
 * process's load. `img` is unused: the bytes never decide it. */
static int driver_loaded(int minor)
{
	static char txt[4096];
	struct sfp_census c;
	long n = sio_read_vpe1_stats(txt, sizeof txt - 1);
	if (n == -ENOENT) return -1;
	if (n < 0) return -2;
	txt[n] = 0;
	(void)sfp_census_parse(txt, &c);           /* fills `loaded` whether or not a census is in the view */
	return c.have_loaded ? c.loaded[minor] : -2;
}

bool sfp_region_loaded(int minor, const u8 *img)
{
	(void)img;
	if (g_loaded_here >> minor & 1) return true;
	return driver_loaded(minor) == 1;
}

static int processing_enable(void)
{
	int r = dev_processing(1);
	if (r) { ERR("sfp_i2c: processing enable failed, ret=%d\n", r); return 1; }
	OUT("sfp_i2c: EEPROM processing enabled (the host can read the module)\n");
	return 0;
}

/* ------------------------------------------------------------------------------------ -d yes */
#define SFP_OFF 0xFFu
#define SFP_LISTEN 0x80u

enum { A0S_AUTO, A0S_CHIP, A0S_EMULATED };
#define A0S_KEY "sfp_eeprom.default.a0_source"

/* the device at 0x50 as the census read its A0h (/proc/driver/sfp_i2c/chip_a0, 256 bytes or nothing) —
 *   CHIP_VALID   module data: an SFF-8472 identifier (byte 0 03h SFP, byte 1 04h two-wire ID) — by those two bytes ALONE. A
 *                wrong checksum does not make it another device: it is still the chip that drives the data line (a write cut
 *                short leaves one, and its repair goes through this chip), so 'emulated' beside it would make both answer
 *   CHIP_BLANK   every byte 0xFF: a blank chip — it never drives a 0, so the emulated A0h can answer through it
 *   CHIP_INVALID read, neither
 *   CHIP_UNREAD  the census could not read it (or 0x50 was not occupied: nothing to read) */
enum { CHIP_UNREAD = -1, CHIP_INVALID = 0, CHIP_VALID = 1, CHIP_BLANK = 2 };
static int chip_a0_kind(void)
{
	u8 a0[257];                                 /* io_read_file keeps a byte for its terminator: 256 + 1, or -EFBIG */
	long n = sio_read_chip_a0(a0, sizeof a0);
	if (n != 256) return CHIP_UNREAD;
	u8 all = 0xFF;
	for (int i = 0; i < 256; i++) all &= a0[i];
	if (all == 0xFF) return CHIP_BLANK;
	return a0[0] == 0x03 && a0[1] == 0x04 ? CHIP_VALID : CHIP_INVALID;
}

bool sfp_chip_valid(void) { return chip_a0_kind() == CHIP_VALID; }

/* the device at 0x50, read once per decision: only an OCCUPIED 0x50 has one */
static int chip_of(const struct sfp_census *c)
{
	return c->v[0] == SFP_CENSUS_OCCUPIED ? chip_a0_kind() : CHIP_UNREAD;
}

static int a0_source(const struct sfp_census *c, int chip)
{
	char v[32], why[192];
	int g = ucf_get_str(A0S_KEY, v, sizeof v);
	if (g == -ENOBUFS) strlcpy(v, "?", sizeof v);           /* longer than any value: refused below, never cut into one */
	else if (g != 0) return A0S_AUTO;
	co_trim(v);                                            /* gpon_keys.h BLANKS: never part of a value */
	if (!v[0]) return A0S_AUTO;
	if (gk_check(A0S_KEY, v, NULL, NULL, why, sizeof why) != GK_OK) {
		slog(LOG_WARNING, "%s; the census of the router's bus decides who answers it at A0h (auto)", why);
		return A0S_AUTO;
	}
	int s = str_eq(v, "chip") ? A0S_CHIP : str_eq(v, "emulated") ? A0S_EMULATED : A0S_AUTO;
	if (s == A0S_CHIP && c->v[0] == SFP_CENSUS_FREE) {
		slog(LOG_WARNING, A0S_KEY " 'chip' is ignored: nothing else answers the router at 0x50, so without the emulated A0h "
				  "the router could not identify the module");
		return A0S_AUTO;
	}
	if (s == A0S_EMULATED && c->v[0] == SFP_CENSUS_OCCUPIED) {
		/* a device whose data could not be read is refused as a valid one is */
		if (chip == CHIP_VALID || chip == CHIP_UNREAD) {
			slog(LOG_WARNING, chip == CHIP_VALID ? A0S_KEY " 'emulated' is ignored: the module's own EEPROM chip answers the "
						  "router at 0x50 with valid module data, and both would answer at the same address"
						: A0S_KEY " 'emulated' is ignored: another device answers the router at 0x50 and its data could "
						  "not be read, so both would answer at the same address");
			return A0S_AUTO;
		}
		if (chip == CHIP_INVALID)   /* beside a blank chip the router reads ours exactly: the census line says so */
			slog(LOG_WARNING, A0S_KEY " is 'emulated' beside a device at 0x50 that holds no valid module data: the emulated "
					  "A0h answers too, and the router reads both together");
	}
	return s;
}

/* the address bank n is set to (chip: chip_of's word on the device at 0x50) */
static u8 bank_addr(int n, int src, const struct sfp_census *c, int chip)
{
	u8 a = (u8)(0x50 + n);
	if (n == 0 && src == A0S_CHIP) return c->v[0] == SFP_CENSUS_OCCUPIED ? SFP_OFF : (u8)(SFP_LISTEN | a);
	if (n == 0 && src == A0S_EMULATED) return a;
	if (n == 0 && chip == CHIP_BLANK) return a;   /* auto beside a blank chip — the router reads ours through it */
	return c->v[n] == SFP_CENSUS_FREE ? a : c->v[n] == SFP_CENSUS_OCCUPIED ? SFP_OFF : (u8)(SFP_LISTEN | a);
}

static const char *bank_says(u8 addr)
{
	return addr == SFP_OFF ? "off" : addr & SFP_LISTEN ? "listening (served once nobody else answers)" : "served";
}

/* one line in the log: what the census found on the router's bus and what each bank does (the evidence a report carries).
 * A0h OFF beside a device whose data the census read and found without module data = a WARNING — the router reads that
 * device alone and may not recognise the module — naming the owner's one switch; A0h served beside a blank chip says why both
 * answer */
static void census_report(const struct sfp_census *c, int src, const u8 addr[2], int chip)
{
	static const char *const word[] = { "not decided yet", "free", "taken by another device" };
	char how[96] = "";
	if (src == A0S_CHIP) strlcpy(how, "; " A0S_KEY " is 'chip'", sizeof how);
	else if (src == A0S_EMULATED) strlcpy(how, "; " A0S_KEY " is 'emulated'", sizeof how);
	if (!c->ran) {
		slog(LOG_WARNING, "EEPROM: the driver measured nothing on the router's I2C bus%s; A0h %s, A2h %s%s",
		     c->nodrive ? " (its own check could not drive the bus pins)" : "", bank_says(addr[0]), bank_says(addr[1]), how);
		return;
	}
	bool unknown_id = addr[0] == SFP_OFF && (chip == CHIP_BLANK || chip == CHIP_INVALID);
	const char *dev = c->v[0] != SFP_CENSUS_OCCUPIED ? "" : chip == CHIP_VALID ? " (a chip with valid module data)"
		: chip == CHIP_BLANK ? " (a blank chip: every byte reads 0xFF)"
		: chip == CHIP_INVALID ? " (a device without valid module data)" : " (its data could not be read)";
	const char *why = unknown_id ? "; the router may not recognise the module: setting " A0S_KEY " to 'emulated' makes the "
				       "emulated A0h answer beside that device (the router then reads both together)"
		: c->v[0] == SFP_CENSUS_OCCUPIED && chip == CHIP_BLANK && addr[0] != SFP_OFF
		? "; both answer at 0x50: a blank chip never pulls the data line low, so the router reads the emulated A0h" : "";
	slog(unknown_id ? LOG_WARNING : c->v[0] == SFP_CENSUS_OCCUPIED || c->v[1] == SFP_CENSUS_OCCUPIED ? LOG_NOTICE : LOG_INFO,
	     "EEPROM: on the router's I2C bus (before the emulation started) 0x50 is %s%s, 0x51 is %s; A0h %s, A2h %s%s%s",
	     word[c->v[0]], dev, word[c->v[1]], bank_says(addr[0]), bank_says(addr[1]), how, why);
}

static const char *img_key(int minor) { return minor ? "sfp_a2_info" : "sfp_a0_low_128"; }

int sfp_env_image(int minor, u8 *buf, bool print_errors, u32 *decoded)
{
	static char val[ENV_V];
	if (decoded) *decoded = 0;
	int g = env_get(img_key(minor), val, sizeof val);
	if (g == ENV_UNREADABLE) return -1;
	if (g == 0) {
		u32 dec = 0;
		if (sfp_decode(val, buf, &dec) == 0) {
			if (decoded) *decoded = dec;
			if (dec < SFP_IMG)                     /* a full image decodes to 641: the trailer quad adds 1 */
				slog(LOG_WARNING, "%s decodes to %u bytes, not 640: the rest of the EEPROM keeps its "
					  "previous bytes", img_key(minor), dec);
			return 1;
		}
		if (print_errors) OUT(minor ? "sfp_a2_info decode error %d\n" : "sfp_a0_info decode error %d\n", -1);
	}
	return 0;                                          /* buf untouched: stock loads its built-in default */
}

/* load both EEPROMs from the env (or the built-in defaults); A0h is not loaded when its bank is OFF (another device
 * serves the router's A0h). A2h is ALWAYS loaded: its region is also the module's own store — omcid reads the
 * vendor and equipment ids from it, the monitor the identity — so OFF means "do not answer the router", never "do not load".
 * after the A2 load, thr_restore() may put the MA5671A factory thresholds over all-zero stored ones. */
static void thr_restore(const u8 *a0id, const u8 *a2, u32 dec);
/* SFP-BR-LANE: A0[0..95] as this run left them in the driver (the load, then a0v_boot's fields) — br_boot's base (0..63) and
 * eo_boot's (64..95), kept here so the boot derivation costs no extra EEPROM read (the ioctl stream stays stock's) */
static u8 g_a0_now[96];
static void cc_repair(int minor, u8 *img)
{
	u8 old[2];
	u32 bad = sfp_cc_fix(img, minor, old);
	if (!bad || minor) return;
	char t[96];
	int n = 0;
	if (bad & SFP_CC_BASE) n += snprintf(t + n, sizeof t - (size_t)n, "base 0x%02x -> 0x%02x", old[0], img[63]);
	if (bad & SFP_CC_EXT) snprintf(t + n, sizeof t - (size_t)n, "%sextended 0x%02x -> 0x%02x", n ? ", " : "", old[1], img[95]);
	slog(LOG_NOTICE, "EEPROM A0h: the stored %s has a wrong checksum (%s): the router reads the corrected value; the stored "
		  "copy is corrected at its next save", img_key(0), t);
}
static int load_defaults(const u8 addr[2])
{
	static u8 buf[SFP_IMG];
	u8 a0id[64];                                            /* A0[0..63] as this run loaded it (buf is shared) */
	memset(buf, 0, sizeof buf);
	memset(a0id, 0, sizeof a0id);
	buf[0] = 0xff;
	for (int m = 0; m < 2; m++) {
		if (m == 0 && addr[0] == SFP_OFF) { OUT("skip A0 init value\n"); continue; }
		u32 dec = 0;
		int from_env = sfp_env_image(m, buf, true, &dec);
		if (from_env < 0) {
			env_unreadable("the EEPROM set-up loaded nothing: the built-in defaults are never loaded in place of an env that "
				       "could not be read");
			return -1;
		}
		if (from_env) cc_repair(m, buf);                /* SFP-CC: the served copy carries correct sums, the env is not written */
		int r = from_env ? dev_set(m, buf, SFP_IMG, 0)
				 : dev_set(m, m ? sfp_default_a2 : sfp_default_a0, m ? 384 : 256, 0);
		if (r) return r;
		g_loaded_here |= 1u << m;
		if (m == 0) {
			memcpy(a0id, from_env ? buf : sfp_default_a0, sizeof a0id);
			memcpy(g_a0_now, from_env ? buf : sfp_default_a0, sizeof g_a0_now);
		}
		/* only a STORED A2 image (an absent one loads the built-in default: nothing stored to repair), decoded
		 * whole (a short one keeps A0's tail in the shared buffer, S16 — never stored back as A2), and only when this
		 * run loaded an emulated A0 (a physical A0 EEPROM is another module: a0id stays zero, never an MA5671A) */
		else if (from_env) thr_restore(a0id, buf, dec);
	}
	return 0;
}

/* the A0h source switch applied AT ONCE — the EEPROM monitor's reload (sfp_daemon.c on_signal SIGHUP: omci_ngd
 * sfp_reload, an sfp_eeprom commit, LuCI's Save & Apply) runs it before the A0 vendor fields and the bit rate are re-applied: the
 * decision of `-d yes` (a0_source + bank_addr) on the driver's census, never a new measurement. It sets the HOST's request
 * (the bank's i2c_addr) only when that request changes: the engine's own decisions (LISTEN -> served / OFF, served -> LISTEN) live
 * in the engine and survive a request set again unchanged, so a reload never re-enables a bank the engine turned OFF
 * beside a chip, and an owner's change of the switch always starts the bank from the new request. A move onto 0x50 of an A0h never
 * loaded loads it first, as the boot load would. Returns the A0h request left (0..255), or -1 when it could not be read. */
int sfp_a0_source_live(void)
{
	struct sfp_census c;
	census_get(&c);
	int chip = chip_of(&c);
	int s = a0_source(&c, chip);
	u8 cur = 0;
	if (dev_addr_get(0, &cur)) {
		slog(LOG_ERR, "reload: the A0h address could not be read: " A0S_KEY " not applied");
		return -1;
	}
	u8 want = bank_addr(0, s, &c, chip);
	if (want == cur) return cur;
	if (want != SFP_OFF && !sfp_region_loaded(0, NULL)) {
		static u8 img[SFP_IMG];
		memset(img, 0, sizeof img);
		img[0] = 0xff;
		env_invalidate();
		int from_env = sfp_env_image(0, img, false, NULL);
		env_invalidate();
		if (from_env < 0) {
			slog(LOG_ERR, "reload: the U-Boot environment could not be read, so the emulated A0h was not loaded and stays off");
			return cur;
		}
		if (from_env) cc_repair(0, img);
		int r = from_env ? dev_set(0, img, SFP_IMG, 0) : dev_set(0, sfp_default_a0, 256, 0);
		if (r) {
			slog(LOG_ERR, "reload: loading the emulated A0h failed (error %d): it stays off", r);
			return cur;
		}
		g_loaded_here |= 1u;
	}
	int r = dev_addr_set(0, want);
	if (r) {
		slog(LOG_ERR, "reload: the A0h address could not be set to 0x%02X (error %d)", (u32)want, r);
		return cur;
	}
	slog(LOG_NOTICE, "reload: the emulated A0h is %s now (" A0S_KEY "); A2h unchanged", bank_says(want));
	return want;
}

bool sfp_load_needed(void)
{
	int l = driver_loaded(1);
	return l == 0 || l == -2;
}

/* recompute the checksums of instance `minor` in the driver */
static int fix_checksums(int minor)
{
	u8 b[96];
	int r = dev_get(minor, b, 96, 0);
	if (r < 0) return r;
	sfp_checksums(b, minor);
	return dev_set(minor, b, 96, 0);
}

/* ------------------------------------------------------------------------------------ SFP-BR-LANE */
bool sfp_br_run(struct sfp_br *b)
{
	char t[SFP_BR_REC_MAX], id[64];
	long n = io_read_file(SFP_BR_RUN, t, sizeof t);
	if (n <= 0) return false;
	boot_id(id, sizeof id);
	return sfp_br_rec_parse(t, (u32)n, id, b);
}

void sfp_br_run_write(const struct sfp_br *b)
{
	char t[SFP_BR_REC_MAX], id[64];
	boot_id(id, sizeof id);
	u32 n = sfp_br_rec_format(t, sizeof t, id, b);
	mkdir("/var/run", 0755);
	mkdir("/var/run/omci-ng", 0755);
	int r = io_replace_file(SFP_BR_RUN, t, n, 0644);
	if (r) slog(LOG_WARNING, "%s not written (error %d): a save of the EEPROM this boot may store the bit rate %u MBd "
			 "in the U-Boot environment", SFP_BR_RUN, r, (u32)b->value * 100u);
}

bool sfp_br_unapply(u8 *img)
{
	struct sfp_br b;
	return sfp_br_run(&b) && b.applied && sfp_br_store_view(img, b.base);
}

int sfp_br_config(u8 *ovr, bool to_stderr)
{
	char v[16];
	int g = ucf_get_str("sfp_eeprom.default.a0_br_nominal", v, sizeof v);
	int src = g == 0 ? sfp_br_parse(v, ovr) : g == -ENOBUFS ? SFP_BR_SRC_INVALID : SFP_BR_SRC_LANE;
	if (src == SFP_BR_SRC_INVALID) {
		const char *m = "sfp_eeprom.default.a0_br_nominal not applied: not 'factory' and not a number 1..255 (units of 100 "
				"MBd); the EEPROM bit rate follows the host lane";
		slog(LOG_WARNING, "%s", m);
		if (to_stderr) ERR("sfp_i2c: %s\n", m);
		src = SFP_BR_SRC_LANE;
	}
	return src;
}

int sfp_br_host_link(bool to_stderr)
{
	char v[16];
	int g = ucf_get_str(OMNG_HOST_LINK_KEY, v, sizeof v);
	if (g == 0) co_trim(v);
	int hl = g == 0 ? omng_host_link_parse(v) : g == -ENOBUFS ? -1 : OMNG_HL_AUTO;
	if (hl < 0) {
		const char *m = "gpon.onu.host_link not applied: not auto, 1g or 2g5; the EEPROM bit rate follows the automatic lane";
		slog(LOG_WARNING, "%s", m);
		if (to_stderr) ERR("sfp_i2c: %s\n", m);
		hl = OMNG_HL_AUTO;
	}
	return hl;
}

/* ------------------------------------------------------------------------------------ SFP-EO (A0h byte 93) */
bool sfp_eo_run(struct sfp_eo *e)
{
	char t[SFP_BR_REC_MAX], id[64];
	long n = io_read_file(SFP_EO_RUN, t, sizeof t);
	if (n <= 0) return false;
	boot_id(id, sizeof id);
	return sfp_eo_rec_parse(t, (u32)n, id, e);
}

void sfp_eo_run_write(const struct sfp_eo *e)
{
	char t[SFP_BR_REC_MAX], id[64];
	boot_id(id, sizeof id);
	u32 n = sfp_eo_rec_format(t, sizeof t, id, e);
	mkdir("/var/run", 0755);
	mkdir("/var/run/omci-ng", 0755);
	int r = io_replace_file(SFP_EO_RUN, t, n, 0644);
	if (r) slog(LOG_WARNING, "%s not written (error %d): a save of the EEPROM this boot may store the enhanced options byte 0x%02x "
			 "in the U-Boot environment", SFP_EO_RUN, r, (u32)e->value);
}

bool sfp_a0_unapply(u8 *img)
{
	struct sfp_eo e;
	bool ch = sfp_br_unapply(img);
	if (sfp_eo_run(&e) && e.applied && sfp_eo_store_view(img, e.ext)) ch = true;
	return ch;
}

int sfp_eo_config(u8 *ovr, bool to_stderr)
{
	char v[16];
	int g = ucf_get_str(SFP_EO_KEY, v, sizeof v);
	int src = g == 0 ? sfp_eo_parse(v, ovr) : g == -ENOBUFS ? SFP_EO_SRC_INVALID : SFP_EO_SRC_FACTORY;
	if (src == SFP_EO_SRC_INVALID) {
		const char *m = SFP_EO_KEY " not applied: not 'factory', a number 0..255 or 0x00..0xff; the router reads the module's own "
				"enhanced options byte";
		slog(LOG_WARNING, "%s", m);
		if (to_stderr) ERR("sfp_i2c: %s\n", m);
		src = SFP_EO_SRC_FACTORY;
	}
	return src;
}

void sfp_eo_chip_refused(bool to_stderr)
{
	u8 v;
	if (sfp_eo_config(&v, false) != SFP_EO_SRC_OVERRIDE) return;
	const char *m = SFP_EO_KEY " is not applied: this board's own EEPROM chip answers the router at A0h, and the module does not "
			"change that byte in it";
	slog(LOG_WARNING, "%s", m);
	if (to_stderr) ERR("sfp_i2c: %s\n", m);
}

/* ------------------------------------------------------------------------------------ saving images */
bool sfp_same_image(u32 i, const char *stored, void *ctx, const char **value)
{
	static u8 st[SFP_IMG], kv[SFP_IMG];
	static char enc[4][SFP_ENC_MAX];
	struct sfp_same *c = ctx;
	if (i >= 4 || c->minor[i] < 0) return false;
	c->ident[i] = 0;
	memset(st, 0, sizeof st);
	u32 dec = 0;
	if (sfp_decode(stored, st, &dec) != 0) return false;
	if (sfp_img_unchanged(c->minor[i], c->img[i], st)) return true;
	if (c->minor[i] == 1 && dec >= SFP_IMG) c->ident[i] = sfp_ident_changed(st, c->img[i]);
	memcpy(kv, c->img[i], SFP_IMG);
	if (dec >= SFP_IMG && sfp_img_keep_stored_volatile(c->minor[i], kv, st) &&
	    sfp_encode(enc[i], sizeof enc[i], img_key(c->minor[i]), kv, SFP_IMG))
		*value = enc[i];
	return false;
}

/* one env_update for one image, masked compare under the write's own lock and read */
int sfp_store_image(int minor, const u8 *img, const char *why, bool *written)
{
	static char enc[SFP_ENC_MAX];
	static u8 view[SFP_IMG];
	if (minor == 0) {                                   /* SFP-BR-LANE: the stored A0 keeps its own byte 12 */
		memcpy(view, img, SFP_IMG);
		if (sfp_a0_unapply(view)) img = view;
	}
	if (!sfp_encode(enc, sizeof enc, img_key(minor), img, SFP_IMG)) { OUT("Base64 encoding error\n"); return -1; }
	const char *n[1] = { img_key(minor) }, *v[1] = { enc };
	struct sfp_same c = { { (s8)minor, -1, -1, -1 }, { img, 0, 0, 0 }, { 0, 0, 0, 0 } };
	return env_update(n, v, 1, why, written, sfp_same_image, &c);   /* written only if it differs */
}

static int save_image(int minor, const char *why, u8 *img)
{
	memset(img, 0, SFP_IMG);
	if (dev_get(minor, img, SFP_IMG, 0)) { OUT("Reading EEPROM %d info Error\n", minor); return -1; }
	if (!sfp_region_loaded(minor, img)) return 1;
	return sfp_store_image(minor, img, why, 0);
}

/* the auth mode an EMPTY write of LOID field idx (9/10) leaves — a2 = the A2
 * after the field write, prev / pw_before = A2[232] / A2[191..200] before it. env nPassword is read only here (a clear is rare)
 * and only in -g's own form; the reason goes to syslog, never a value. Returns the mode, *pw as sfp_loid_write_mode. */
static u8 loid_clear_mode(u32 idx, const u8 *a2, u8 prev, const u8 *pw_before, const u8 **pw, u8 envb[10])
{
	static char v[ENV_V];
	int g = env_get("nPassword", v, sizeof v);
	bool known = g != ENV_UNREADABLE, have = g == 0 && sfp_npw_canon(v, envb);
	explicit_bzero(v, sizeof v);
	u8 m = sfp_loid_write_mode(idx, a2, prev, pw_before, known, have ? envb : 0, pw);
	const struct sfp_field *o = &sfp_fields[idx == 9 ? 10 : 9];
	const char *why = prev == 2 ? "PLOAM-password mode kept" : prev != 1 ? "no auth mode before: an empty write creates none"
		: sfp_loid_has_value(a2 + o->off, o->len) ? "the other LOID field still holds a value"
		: !known ? "the U-Boot environment could not be read" : m == 2 ? "PLOAM password from env nPassword"
		: g == 0 ? "env nPassword is not in sfp_i2c -g's form" : "no nPassword in the U-Boot environment";
	slog(LOG_NOTICE, "%s cleared: auth mode A2[232] %u -> %u (%s)", idx == 9 ? "LOID" : "LOID password",
		  prev, m, why);
	return m;
}

static int patch_stored_image(int minor, u32 idx, const u8 *field, u32 off, u32 len)
{
	u8 img[SFP_IMG];
	memset(img, 0, sizeof img);
	img[0] = 0xff;
	int e = sfp_env_image(minor, img, false, 0);
	if (e < 0) {
		env_unreadable("-s before -d yes: the field is in the EEPROM but NOT stored (the stored image could not be "
			       "read)");
		return -1;
	}
	if (!e) memcpy(img, minor ? sfp_default_a2 : sfp_default_a0, minor ? 384 : 256);
	u8 prev = img[232], pwb[10], envb[10];
	memcpy(pwb, img + 191, sizeof pwb);
	if (minor == 1) {
		sfp_checksums(img, 1);                          /* what `-d yes` does after loading */
		if (idx == 9 || idx == 10) img[232] = 1;
		else if (idx == 11) {                           /* the byte follows the field (sfp_pw_write_mode) */
			bool wr;
			img[232] = sfp_pw_write_mode(field, prev, &wr);
			if (!wr) return 0;
		}
	}
	memcpy(img + off, field, len);
	if (minor == 1 && (idx == 9 || idx == 10) && !sfp_loid_has_value(field, len)) {     /* the stored image's own mode */
		const u8 *pw;
		img[232] = loid_clear_mode(idx, img, prev, pwb, &pw, envb);
		if (pw) memcpy(img + 191, pw, 10);
	}
	explicit_bzero(pwb, sizeof pwb);
	explicit_bzero(envb, sizeof envb);
	if (minor == 0) sfp_checksums(img, 0);
	slog(LOG_NOTICE, "EEPROM %d not loaded yet: field %u written into the stored %s instead", minor,
		  idx, img_key(minor));
	int r = sfp_store_image(minor, img, "set-string before load", 0);
	if (r == ENV_EUNREADABLE) env_unreadable("-s before -d yes: the field is in the EEPROM but NOT stored");
	return r;
}

static void save_or_patch(int minor, u32 idx, const u8 *field, u32 off, u32 len)
{
	u8 img[SFP_IMG];
	char why[24];
	snprintf(why, sizeof why, "set-string %u", idx);
	int r = save_image(minor, why, img);
	if (r == 1) patch_stored_image(minor, idx, field, off, len);
	else if (r == ENV_EUNREADABLE) env_unreadable("-s: the field is in the EEPROM but NOT stored in the env");
}

/* ----------------------------------------------------------------------------------------- A0h vendor fields */
u32 sfp_a0v_config(u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], u32 *refused, bool to_stderr)
{
	u32 set = 0;
	*refused = 0;
	for (u32 f = 0; f < SFP_A0V_N; f++) {
		char path[64], v[80];
		snprintf(path, sizeof path, "sfp_eeprom.default.%s", sfp_a0v_fields[f].opt);
		int g = ucf_get_str(path, v, sizeof v);
		int r = g == 0 ? sfp_a0v_parse(f, v, want[f]) : g == -ENOBUFS ? SFP_A0V_E_LONG : SFP_A0V_EMPTY;
		if (r == SFP_A0V_SET) set |= 1u << f;
		else if (r < 0) {
			*refused |= 1u << f;
			slog(LOG_WARNING, "sfp_eeprom.default.%s not applied: %s", sfp_a0v_fields[f].opt, sfp_a0v_error(r));
			if (to_stderr) ERR("sfp_i2c: sfp_eeprom.default.%s not applied: %s\n", sfp_a0v_fields[f].opt, sfp_a0v_error(r));
		}
		explicit_bzero(v, sizeof v);                     /* the serial is personal: no copy left behind */
	}
	return set;
}

void sfp_a0v_names(char *out, u32 cap, u32 mask)
{
	strbuf sb;
	sb_init(&sb, out, cap);
	for (u32 f = 0; f < SFP_A0V_N; f++)
		if (mask >> f & 1) sb_printf(&sb, "%s%s", sb.len ? ", " : "", sfp_a0v_fields[f].opt);
	if (!sb.len) sb_puts(&sb, "-");
}

bool sfp_a0v_original(u8 *a0)
{
	char t[SFP_A0V_REC_LEN + 8];
	long n = io_read_file(SFP_A0V_RECORD, t, sizeof t);
	return n > 0 && sfp_a0v_rec_parse(t, (u32)n, a0);
}

void sfp_a0v_record(const u8 *a0_before)
{
	char t[SFP_A0V_REC_LEN + 1];
	struct stat st;
	if (stat(SFP_A0V_RECORD, &st) == 0) return;                      /* written once, never replaced */
	u32 n = sfp_a0v_rec_format(t, a0_before);
	mkdir("/etc/omci-ng", 0755);
	int r = io_replace_file(SFP_A0V_RECORD, t, n, 0600);
	if (r) slog(LOG_WARNING, "the record of the original A0 vendor fields (%s) could not be written (error %d): "
			 "the change is applied all the same", SFP_A0V_RECORD, r);
	else slog(LOG_NOTICE, "the A0 vendor fields as they were before this first change are kept in %s",
		       SFP_A0V_RECORD);
}

/* `-d yes` (the boot load, S11 and S26): after both instances were loaded, put the configured fields over the A0 this run
 * loaded — in the driver and in the stored image (ONE env_update, only when a field's bytes differ from what was loaded;
 * so a value is written ONCE: the next boot loads it from the stored image and finds nothing to do). Nothing happens for a
 * physical A0 EEPROM (another module answers 0x50; `-d yes` skipped A0), an A0 this run did not load, or an env that
 * could not be read. One stderr + syslog line naming the fields (never a value). The exit code is unchanged. */
static void a0v_boot(bool hw_present)
{
	static u8 img[SFP_IMG];
	u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], before[96];
	char names[128], msg[256];
	u32 refused = 0, set = sfp_a0v_config(want, &refused, true);
	if (!set) return;
	if (hw_present) {
		static u8 chip[257], t[256];
		bool held = sio_read_chip_a0(chip, sizeof chip) == 256 && !sfp_chip_target(chip, want, set, -1, t);
		explicit_bzero(chip, sizeof chip);
		explicit_bzero(t, sizeof t);
		explicit_bzero(want, sizeof want);
		if (!held)
			slog(LOG_WARNING, "the board's own EEPROM chip answers the router at A0h: the sfp_eeprom a0_* vendor fields reach the "
				  "router only when they are written into it (sfp_eeprom.default.chip_write 1, then Save & Apply)");
		return;
	}
	if (!(g_loaded_here & 1) || g_env_failed) return;
	memset(img, 0, sizeof img);
	if (dev_get(0, img, SFP_IMG, 0) < 0) return;
	memcpy(before, img, sizeof before);
	u32 ch = sfp_a0v_apply(img, want, set);
	explicit_bzero(want, sizeof want);
	if (!ch) return;                                                    /* the loaded A0 already holds them */
	sfp_a0v_record(before);
	sfp_a0v_names(names, sizeof names, ch);
	int r = dev_set(0, img, 96, 0);
	if (r) {
		snprintf(msg, sizeof msg, "A0 vendor fields (%s) NOT set: writing the EEPROM failed (ret=%d)", names, r);
	} else {
		memcpy(g_a0_now, img, sizeof g_a0_now);     /* SFP-BR-LANE: br_boot's base is what the driver holds now */
		bool written = false;
		r = sfp_store_image(0, img, "A0 vendor fields", &written);
		if (r == ENV_EUNREADABLE) env_unreadable("A0 vendor fields set in the EEPROM but NOT stored");
		snprintf(msg, sizeof msg, "A0 vendor fields set from sfp_eeprom: %s (%s)", names,
			    r ? "in the EEPROM for this boot; storing them in the U-Boot environment FAILED, the next boot tries "
				"again" : "stored");
	}
	ERR("sfp_i2c: %s\n", msg);
	slog(r ? LOG_ERR : LOG_NOTICE, "%s", msg);
}

/* SFP-BR-LANE: `-d yes`, after a0v_boot (which stores what it changes — byte 12 is not derived yet, so its save
 * is the plain one): A0h byte 12:= the host lane's value (or the override) in the EEPROM ONLY, CC_BASE recomputed; the run
 * record says so for every later save this boot. base = the A0[0..63] this run loaded (= the stored image, a0v_boot's fields
 * included). Nothing for a physical A0 EEPROM, an A0 this run did not load, or an env that could not be read (no record: a
 * save stores the live bytes, which are the stored ones). One syslog line when the byte differs from the stored one. */
static void br_boot(bool hw_present)
{
	u8 img[64];
	struct sfp_br b;
	memset(&b, 0, sizeof b);
	if (hw_present || !(g_loaded_here & 1) || g_env_failed) { unlink(SFP_BR_RUN); return; }
	memcpy(img, g_a0_now, sizeof img);
	memcpy(b.base, img, 64);
	u8 ovr = 0;
	b.src = sfp_br_config(&ovr, true);
	b.lane = b.src == SFP_BR_SRC_LANE ? sfp_br_host_link(true) : -1;
	b.value = sfp_br_want(b.src, ovr, b.lane, b.base);
	if (sfp_br_put(img, b.value, b.base)) {
		int r = dev_set(0, img, 64, 0);
		b.applied = r == 0;
		if (r) {
			slog(LOG_ERR, "EEPROM bit rate NOT set to %u MBd: writing the EEPROM failed (error %d)",
				  (u32)b.value * 100u, r);
			b.value = b.base[SFP_BR_OFF];
		} else {
			slog(LOG_NOTICE, "EEPROM bit rate %u -> %u MBd %s (the router reads it at its next EEPROM read)",
				  (u32)b.base[SFP_BR_OFF] * 100u, (u32)b.value * 100u, sfp_br_why(b.src, b.lane));
		}
	}
	sfp_br_run_write(&b);
}

/* SFP-EO: `-d yes`, after br_boot: A0h byte 93 := a0_enh_options' value in the EEPROM ONLY, CC_EXT recomputed; the run record says
 * so for every later save this boot. ext = A0[64..95] as this run left them (the stored image, a0v_boot's fields included).
 * Nothing for a physical A0 EEPROM (one line when the option holds a value), an A0 this run did not load, or an env that could not
 * be read. One syslog line when the byte differs from the stored one. */
static void eo_boot(bool hw_present)
{
	u8 img[96];
	struct sfp_eo e;
	memset(&e, 0, sizeof e);
	if (hw_present) { sfp_eo_chip_refused(true); unlink(SFP_EO_RUN); return; }
	if (!(g_loaded_here & 1) || g_env_failed) { unlink(SFP_EO_RUN); return; }
	memcpy(img, g_a0_now, sizeof img);
	memcpy(e.ext, img + SFP_EO_EXT, sizeof e.ext);
	u8 ovr = 0;
	e.src = sfp_eo_config(&ovr, true);
	e.value = e.src == SFP_EO_SRC_OVERRIDE ? ovr : img[SFP_EO_OFF];
	if (sfp_eo_put(img, e.value, e.ext)) {
		int r = dev_set(0, img + SFP_EO_EXT, 32, SFP_EO_EXT);
		e.applied = r == 0;
		if (r) {
			slog(LOG_ERR, "EEPROM enhanced options NOT set to 0x%02x: writing the EEPROM failed (error %d)", (u32)e.value, r);
			e.value = e.ext[SFP_EO_OFF - SFP_EO_EXT];
		} else {
			slog(LOG_NOTICE, "EEPROM enhanced options 0x%02x -> 0x%02x as set in sfp_eeprom a0_enh_options (the router reads it "
				  "at its next EEPROM read)", (u32)e.ext[SFP_EO_OFF - SFP_EO_EXT], (u32)e.value);
		}
	}
	sfp_eo_run_write(&e);
}

int sfp_wp_config(bool to_stderr)
{
	char v[16];
	int g = ucf_get_str("sfp_eeprom.default.write_protect", v, sizeof v);
	const char *t = g == 0 ? v : NULL;
	/* the truth is gk_flag's (the option table's one flag rule); a value it reads as off that is no default form ('0' or
	 * absent) is said, as before */
	bool on = gk_flag("sfp_eeprom.default.write_protect", t);
	if (!on && !gk_def_has(gk_row("sfp_eeprom.default.write_protect"), t)) {
		slog(LOG_WARNING, "sfp_eeprom.default.write_protect is neither '1' nor '0': write protection left off");
		if (to_stderr) ERR("sfp_i2c: sfp_eeprom.default.write_protect is neither '1' nor '0': write protection left off\n");
	}
	return on ? 1 : 0;
}

/* the SDK set into the driver for one minor: ONE wp_mask_set of all 256 bytes from the table (sfp_wp_sdk — the single source of
 * the set, so the bytes in the driver are the table's, A2h 110's 0x87 included), with whatever the driver held above the set's
 * 0..127 kept (OR-ed in: a `sfp_i2c -p` there stays; read back first with wp_mask_get — if that fails, the table alone).
 * The same result as the SDK script's three lines. 0 or the write's rc. */
int sfp_wp_apply_sdk(int minor)
{
	u8 t[256], cur[256];
	sfp_wp_sdk(minor, t);
	if (dev_wp_get(minor, cur) == 0)
		for (u32 i = SFP_WP_SDK_END; i < 256; i++) t[i] |= cur[i];
	return dev_wp_mask_set(minor, t, 256, 0);
}

/* `-d yes` (S11 sfp_eeprom_early, before its `-P enable`; again at S26): with write_protect '1' the SDK set goes into the
 * driver before the host can reach the EEPROM. With '0' NOTHING is issued (the module's init zeroed wp[]; the daemon lifts a
 * set it finds on a later SIGHUP). Never a flash write: wp[] lives in the driver's region only. */
static void wp_boot(void)
{
	if (sfp_wp_config(true) != 1) return;
	for (int m = 0; m < 2; m++) {
		int r = sfp_wp_apply_sdk(m);
		if (r) {
			ERR("sfp_i2c: write protection of EEPROM %d NOT set, ret=%d\n", m, r);
			slog(LOG_ERR, "write protection of EEPROM %d NOT set (ret=%d)", m, r);
		}
	}
	slog(LOG_NOTICE, "write protection on (sfp_eeprom.default.write_protect): the host cannot change A0h 0-127, "
		  "A2h 0-127 or A2h 110 bits 7/2/1/0");
}

static int wp_cli(int mode, int index, int length, s64 mask)
{
	int minor;
	u32 start, count = length < 1 ? 1u : (u32)length;
	if (!sfp_wp_index((u32)index, &minor, &start)) {
		ERR("Error: -p index %d is past A2h (0..511: A0h 0..255, A2h 256..511)\n", index);
		return 1;
	}
	int r;
	if (mode == 2) {
		if (mask < 0 || mask > 0xFF) {
			ERR("Error: -p 2 needs -m <mask> (one byte, 0..0xff)\n");
			return 1;
		}
		u8 b[256];
		memset(b, (int)mask, sizeof b);
		r = count > 256 ? -3 : dev_wp_mask_set(minor, b, count, start);
	} else {
		r = dev_wp_range(minor, mode == 1, start, count);
	}
	if (r) {
		ERR("Error: write protection of EEPROM %d bytes %u..%u failed, ret=%d\n", minor, start, start + count - 1, r);
		return 1;
	}
	if (mode == 2)
		slog(LOG_NOTICE, "write protection: A%ch %u..%u mask 0x%02x (sfp_i2c -p 2)", minor ? '2' : '0', start,
			  start + count - 1, (u32)mask);
	else
		slog(LOG_NOTICE, "write protection: A%ch %u..%u %s (sfp_i2c -p %d)", minor ? '2' : '0', start,
			  start + count - 1, mode ? "protected" : "released", mode);
	return 0;
}

#define THR_MARKER "/var/run/omci-ng/sfp_i2c.thr_restored"
static bool thr_marker(u32 *at_s, bool *stored)
{
	char id[64], buf[128];
	long n = io_read_file(THR_MARKER, buf, sizeof buf - 1);
	if (n <= 0) return false;
	buf[n] = 0;
	boot_id(id, sizeof id);
	u32 l = (u32)strlen(id), a = 0, st = 0;
	if (strncmp(buf, id, l) || buf[l] != ' ') return false;              /* another boot's (or no) marker */
	char *p = buf + l + 1, *q = p;
	while (*q && *q != ' ') q++;
	if (*q != ' ') return false;
	*q++ = 0;
	for (char *e = q; *e; e++) if (*e == '\n') { *e = 0; break; }
	if (parse_u32_full(p, 10, &a) || parse_u32_full(q, 10, &st) || st > 1) return false;
	if (at_s) *at_s = a;
	if (stored) *stored = st == 1;
	return true;
}
bool sfp_thr_restored(u32 *at_s, bool *stored) { return thr_marker(at_s, stored); }

struct thr_same { const u8 *orig; bool raced; };
/* env_update's check under the write's own lock and read: write only if the stored image is STILL the one this run
 * loaded (byte for byte). Anything else — another writer in between — drops the key: nothing is written. */
static bool thr_same(u32 i, const char *stored, void *ctx, const char **value)
{
	static u8 st[SFP_IMG];
	struct thr_same *c = ctx;
	u32 dec = 0;
	(void)i;
	(void)value;                                    /* the stored image itself, A2[0..39] replaced: nothing to keep */
	memset(st, 0, sizeof st);
	/* SFP-CC: orig is the image as the load SERVED it (cc_repair corrected its CC_DMI), so compare the stored one the same way —
	 * else a stored stale CC_DMI reads as another writer and the restore is never stored */
	if (sfp_decode(stored, st, &dec) == 0 && dec >= SFP_IMG && (sfp_cc_fix(st, 1, 0), !memcmp(st, c->orig, SFP_IMG)))
		return false;
	c->raced = true;
	return true;
}

static void thr_say(int prio, const char *msg)
{
	ERR("sfp_i2c: %s\n", msg);
	slog(prio, "%s", msg);
}

static void thr_restore(const u8 *a0id, const u8 *a2, u32 dec)
{
	static u8 orig[SFP_IMG], img[SFP_IMG];
	static char enc[SFP_ENC_MAX], msg[320];
	/* cheapest first: on every healthy boot the first test ends it */
	if (!sfp_thresholds_zero(a2) || dec < SFP_IMG || !sfp_a0_is_ma5671a(a0id) || !sfp_region_loaded(1, a2)) return;
	int r = dev_set(1, sfp_ma5671a_thresholds, sizeof sfp_ma5671a_thresholds, 0);
	if (r) {
		snprintf(msg, sizeof msg, "the stored A2 alarm thresholds are all zero, but writing the MA5671A factory ones "
			    "to the EEPROM failed (ret=%d): nothing restored", r);
		thr_say(LOG_ERR, msg);
		return;
	}
	bool stored_before = false;
	if (thr_marker(0, &stored_before)) {               /* this boot already tried (and the stored ones are still 0) */
		snprintf(msg, sizeof msg, "restored the MA5671A factory A2 alarm thresholds in the EEPROM for this boot (the "
			    "stored ones are still all zero); storing them was already tried this boot: the next boot tries again");
		thr_say(LOG_WARNING, msg);
		return;
	}
	memcpy(orig, a2, SFP_IMG);
	memcpy(img, a2, SFP_IMG);
	memcpy(img, sfp_ma5671a_thresholds, sizeof sfp_ma5671a_thresholds);     /* A2[0..39], and so CC_DMI: */
	sfp_checksums(img, 1);              /* SFP-CC: the stored image's CC_DMI over the thresholds it stores, as -d's */
	bool written = false;
	struct thr_same c = { orig, false };
	if (!sfp_encode(enc, sizeof enc, img_key(1), img, SFP_IMG)) r = -1;
	else {
		const char *n[1] = { img_key(1) }, *v[1] = { enc };
		r = env_update(n, v, 1, "factory alarm thresholds", &written, thr_same, &c);
	}
	bool ok = !r && written && !c.raced;
	char mk[112], id[64];
	boot_id(id, sizeof id);
	int ml = snprintf(mk, sizeof mk, "%s %u %u\n", id, (u32)(mono_ms() / 1000u), ok ? 1u : 0u);
	mkdir("/var/run", 0755);
	mkdir("/var/run/omci-ng", 0755);
	io_replace_file(THR_MARKER, mk, (size_t)ml, 0644);
	if (ok)
		snprintf(msg, sizeof msg, "restored the MA5671A factory A2 alarm thresholds: the stored ones were all zero");
	else if (c.raced)
		snprintf(msg, sizeof msg, "restored the MA5671A factory A2 alarm thresholds in the EEPROM for this boot (the "
			    "stored ones were all zero), NOT stored: sfp_a2_info changed since it was read; the next boot tries again");
	else
		snprintf(msg, sizeof msg, "restored the MA5671A factory A2 alarm thresholds in the EEPROM for this boot (the "
			    "stored ones were all zero), but storing them in the U-Boot environment failed (error %d): the next "
			    "boot tries again", r);
	thr_say(ok ? LOG_NOTICE : LOG_ERR, msg);
}

/* ------------------------------------------------------------------------------------ -s */
/* the field idx (not 8) := buf[0..len): the auth-mode byte, the device, the checksums, the stored image — shared by -s and -X */
static int set_field(u32 idx, const u8 *buf)
{
	/* an EMPTY LOID / LOID password (nothing -g would mirror) no longer forces LOID mode — the field first, then
	 * the mode loid_clear_mode decides from the EEPROM's own bytes (read before and after); a device read that fails keeps
	 * stock's order and its mode 1 */
	u8 a2[227], prev = 1;
	bool clr = idx - 9 < 2 && !sfp_loid_has_value(buf, sfp_fields[idx].len) && !dev_get8(1, 232, &prev) &&
		   !dev_get(1, a2, sizeof a2, 0);
	if (idx - 9 < 2 && !clr) dev_set8(1, 232, 1);
	else if (idx == 11) {
		/* the byte follows the field (sfp_img.h sfp_pw_write_mode) — a cleared password is the factory
		 * mode, never 2; a clear in LOID mode writes nothing. A value is stock's 2 with stock's ioctls (the mode before is
		 * read only for a clear); the mode before unreadable: 0 */
		u8 pp = 0;
		bool wr = true, val = sfp_pw_has_value(buf);
		u8 m = val ? 2 : !dev_get8(1, 232, &pp) ? sfp_pw_write_mode(buf, pp, &wr) : 0;
		if (!wr) return 0;
		dev_set8(1, 232, m);
	}
	if (idx >= 12) return -1;
	const struct sfp_field *f = &sfp_fields[idx];
	int r = dev_set(f->minor, buf, f->len, f->off);
	if (r) return r;
	if (clr) {
		u8 pwb[10], envb[10];
		const u8 *pw;
		memcpy(pwb, a2 + 191, sizeof pwb);
		memcpy(a2 + f->off, buf, f->len);            /* the A2 as it is now */
		u8 m = loid_clear_mode(idx, a2, prev, pwb, &pw, envb);
		if (pw) dev_set(1, pw, 10, 191);
		dev_set8(1, 232, m);
		explicit_bzero(pwb, sizeof pwb);
		explicit_bzero(envb, sizeof envb);
		explicit_bzero(a2, sizeof a2);
	}
	if (f->minor == 0) {
		r = fix_checksums(0);
		if (r) return r;
	}
	save_or_patch(f->minor, idx, buf, f->off, f->len);
	return 0;
}

static int set_string(u32 idx, const char *str)
{
	if (idx == 8) {                                  /* the GPON SN parser */
		u8 sn[8];
		sfp_sn_bytes(sn, str);                      /* S7 */
		int r = dev_set(1, sn, 8, 233);
		if (r) return r;
		save_or_patch(1, 8, sn, 233, 8);
		return 0;
	}
	if (idx >= 12) return -1;                        /* stock: no write (its mode-byte tests are false here) */
	u8 buf[256];
	sfp_field_fill(buf, &sfp_fields[idx], str);
	return set_field(idx, buf);
}

/* X1 (ours): `-i<idx> -X <hex>` — the field's bytes as 2..2*len hex digits, the rest of the field padded like -s pads it
 * (sfp_fields[idx].pad). An argv string ends at its first 0x00, so this is the only way a field can hold a 0x00 before
 * other bytes (config_onu: a PLOAM password in hex notation). Index 8 has its own parser (-s) and is refused, as is an
 * index >= 12 and any malformed hex: SET_HEX_BAD, the EEPROM untouched (the auth-mode byte included), nothing printed of
 * the value. Otherwise set_field's result (a device error as -s reports it). */
#define SET_HEX_BAD (-1000)
static int set_hex(u32 idx, const char *hex)
{
	if (idx >= 12 || idx == 8) return SET_HEX_BAD;
	const struct sfp_field *f = &sfp_fields[idx];
	u8 buf[256];
	int n = sfp_hex_bytes(hex, buf, f->len);
	if (n < 0) return SET_HEX_BAD;
	for (u32 i = (u32)n; i < f->len; i++) buf[i] = (u8)f->pad;
	int r = set_field(idx, buf);
	explicit_bzero(buf, sizeof buf);
	return r;
}

/* ------------------------------------------------------------------------------------ -r */
static int read_location(int width, int len, u32 pos)
{
	while (len >= 1) {
		OUT("%08x: ", pos);
		u32 cur = pos;                                 /* u32 — `-i 2147483647` wrapped a signed int (UB) */
		int rem = len - width, err = 0;
		for (;;) {
			int minor = (int)(cur / 640), off = (int)(cur % 640);
			if (width == 1) {
				u8 b;
				err = dev_get8(minor, (u32)off, &b);
				if (!err) OUT(" %02x", b);
			} else if (width == 2) {
				u16 w;
				err = dev_get16(minor, (u32)off, &w);
				if (!err) OUT(" %04x", w);
			} else if (width == 4) {
				u32 d;
				err = dev_get32(minor, (u32)off, &d);
				if (!err) OUT(" %08lx", (unsigned long)d);
			}
			cur += (u32)width;
			len = rem;
			if (cur - pos >= 16u || rem < 1) {
				OUT("\n");
				if (err) return err;
				pos = cur;
				break;
			}
			rem -= width;
		}
	}
	return 0;
}


/* ------------------------------------------------------------------------------------ -g */
static bool ascii_run(const u8 *img, u32 from, u32 to)
{
	for (u32 i = from; i < to; i++) {
		if (img[i] & 0x80) { ERR("[%d] 0x%x is not an ascii character.\n", (int)i, img[i]); return false; }
		if (!img[i]) break;
	}
	return true;
}

static void get_gpon_sn(void)
{
	static char val[ENV_V], sn[24];
	static u8 img[SFP_IMG];
	int bad;
	bool ctrl;
	memset(sn, 0, sizeof sn);
	memset(img, 0, sizeof img);
	int g = env_get("sfp_a2_info", val, sizeof val);
	if (g == ENV_UNREADABLE) { env_unreadable("-g printed nothing"); return; }
	if (g == 0) {
		if (sfp_decode(val, img, 0)) { ERR("sfp_a2_info decode error %d\n", -1); return; }
		/* stock's ASCII checks of the LOID pair in LOID mode (A2[232] == 1): their stderr lines are kept, nothing is mirrored */
		if (img[232] == 1) {
			(void)ascii_run(img, 191, 215);
			(void)ascii_run(img, 215, 227);
		}
		int r = sfp_a2_serial(img, sn, &bad, &ctrl);        /* the ONE rule (sfp_img.h), config_onu's too */
		if (r < 0) { ERR("[%d] 0x%x is not an ascii character.\n", bad, img[233 + bad]); return; }
		if (r > 0) { OUT("nSerial=%s\n", sn); return; }
		if (ctrl) slog(LOG_WARNING, "A2 serial number holds a control character: using the A0 vendor serial");
	}
	/* the A0 fallback: the vendor serial number A0[68..83] up to the first space */
	g = env_get("sfp_a0_low_128", val, sizeof val);
	if (g == ENV_UNREADABLE) { env_unreadable("-g printed nothing"); return; }
	if (g != 0) return;
	if (sfp_decode(val, img, 0)) { ERR("sfp_a0_info decode error %d\n", -1); return; }
	/* the A0 vendor serial is ALSO a host-facing field an Expert user may set (sfp_eeprom a0_vendor_sn). That
	 * must never move the GPON serial: this fallback reads the serial the A0 held BEFORE the first such change (the record
	 * sfp_a0v_record keeps), and, without a record while a0_vendor_sn is configured, none at all */
	u8 orig[96];
	char cfg[80];
	int cg;
	cfg[0] = 0;
	bool rec = sfp_a0v_original(orig);
	bool set = !rec && (((cg = ucf_get_str("sfp_eeprom.default.a0_vendor_sn", cfg, sizeof cfg)) == 0 && cfg[0]) || cg == -ENOBUFS);
	explicit_bzero(cfg, sizeof cfg);
	if (!sfp_a0_serial(img, rec ? orig : NULL, set, sn))
		slog(LOG_WARNING, "the A0 vendor serial is set from sfp_eeprom (a0_vendor_sn) and %s is missing: the GPON serial "
			  "is not taken from it", SFP_A0V_RECORD);
	if (!sn[0]) slog(LOG_WARNING, "no serial number in A0 either: no GPON serial printed");
	OUT("nSerial=%s\n", sn);
}

static int reload_a2(bool whole)
{
	static u8 st[SFP_IMG], live[SFP_IMG], want[SFP_IMG];
	u32 dec = 0, n = 0;
	int rc = 1;
	memset(st, 0, sizeof st);
	st[0] = 0xff;
	int e = sfp_env_image(1, st, false, &dec);
	if (e < 0) {
		env_unreadable("-R loaded nothing into the EEPROM");
		goto out;
	}
	if (!e || dec < SFP_IMG) {
		ERR("sfp_i2c: -R: no whole stored A2h image (sfp_a2_info) to load from\n");
		goto out;
	}
	memset(live, 0, sizeof live);
	if (dev_get(1, live, SFP_IMG, 0)) {
		OUT("Reading EEPROM %d info Error\n", 1);
		goto out;
	}
	if (!sfp_region_loaded(1, live)) {
		slog(LOG_NOTICE, "EEPROM 1 not loaded yet: nothing loaded now, the boot load takes the stored image");
		rc = 0;
		goto out;
	}
	memcpy(want, live, sizeof want);
	if (whole) {
		for (u32 i = 0; i < SFP_IMG; i++)
			if (!sfp_a2_volatile(i)) want[i] = st[i];
	} else {
		sfp_a2_identity_copy(want, st);
	}
	for (u32 i = 0; i < SFP_IMG;) {
		if (want[i] == live[i]) {
			i++;
			continue;
		}
		u32 j = i;
		while (j < SFP_IMG && want[j] != live[j]) j++;
		if (dev_set(1, want + i, j - i, i)) {
			ERR("sfp_i2c: -R: EEPROM 1 write at byte %u failed\n", i);
			goto out;
		}
		n += j - i;
		i = j;
	}
	if (whole && n) fix_checksums(1);
	if (n) slog(LOG_NOTICE, "EEPROM 1: %u byte(s) of the %s loaded from the stored image", n,
		    whole ? "image" : "identity fields");
	rc = 0;
out:
	explicit_bzero(st, sizeof st);
	explicit_bzero(live, sizeof live);
	explicit_bzero(want, sizeof want);
	return rc;
}

static bool eeprom_setup(void)
{
	struct sfp_census c;
	census_get(&c);
	int chip = chip_of(&c);                     /* the device at 0x50, read once */
	int src = a0_source(&c, chip);              /* auto / chip / emulated, guarded by the census */
	u8 addr[2] = { bank_addr(0, src, &c, chip), bank_addr(1, A0S_AUTO, &c, CHIP_UNREAD) };
	for (int m = 0; m < 2; m++) {
		int r = dev_addr_set(m, addr[m]);
		if (r) ERR("EEPROM %d address 0x%02X set failed, ret=%d\n", m, (u32)addr[m], r);
	}
	census_report(&c, src, addr, chip);
	int lr = load_defaults(addr);
	bool loaded = !g_env_failed && !lr;         /* nothing was loaded -> no CC_DMI over the zero region */
	a0v_boot(addr[0] == SFP_OFF);               /* the configured A0 vendor fields over the loaded A0 */
	br_boot(addr[0] == SFP_OFF);                /* SFP-BR-LANE: A0h byte 12, the EEPROM only */
	eo_boot(addr[0] == SFP_OFF);                /* SFP-EO: A0h byte 93, the EEPROM only */
	wp_boot();                                  /* SFP-WP: write_protect '1' -> the SDK set, before -P enable */
	return loaded;
}

int sfp_eeprom_load(void)
{
	if (!eeprom_setup()) return -1;
	fix_checksums(1);
	return 0;
}

static char g_snap_stored[SFP_SNAP_B64 + 1];           /* the stored value ("" = absent), or the one whose write failed … */
static bool g_snap_known;                               /* … when known */

/* the stored value, from the env snapshot the caller's process holds (the monitor's start-up read) */
void sfp_snapshot_note_stored(void)
{
	static char cur[ENV_V];
	int g = env_get(SFP_SNAP_VAR, cur, sizeof cur);
	g_snap_known = g == ENV_ABSENT || (g == 0 && strlen(cur) <= SFP_SNAP_B64);
	if (g_snap_known) strlcpy(g_snap_stored, g == 0 ? cur : "", sizeof g_snap_stored);
}

int sfp_snapshot_sync(const u8 addr[2])
{
	static u8 a0[256], a2[128], bin[SFP_SNAP_BIN];
	static char val[SFP_SNAP_B64 + 1];
	static bool loaded[2];                             /* the driver's `loaded` is set once per module lifetime and never cleared:
							    * once seen, the stats view is not read for it again */
	u8 banks = 0;
	if (!loaded[1]) loaded[1] = sfp_region_loaded(1, NULL);
	if (!loaded[1]) return 0;                          /* nothing loaded since the module started: nothing to snapshot */
	if (addr[0] == 0x50 && !loaded[0]) loaded[0] = sfp_region_loaded(0, NULL);
	if (addr[0] == 0x50 && loaded[0]) banks |= 1;
	if (addr[1] == 0x51) banks |= 2;
	memset(a0, 0, sizeof a0);
	memset(a2, 0, sizeof a2);
	if (((banks & 1) && dev_get(0, a0, sizeof a0, 0) < 0) || ((banks & 2) && dev_get(1, a2, sizeof a2, 0) < 0)) {
		slog(LOG_ERR, "EEPROM snapshot not stored: the EEPROM could not be read");
		return -1;
	}
	val[0] = 0;
	if (sfp_snap_bin(banks, a0, a2, bin)) {
		sfp_snap_seal(bin, crc32_ieee(0, bin, SFP_SNAP_CRC_OFF));
		sfp_snap_b64(bin, val);
	}
	if (!g_snap_known) {                               /* the start-up read did not say: read it now */
		env_invalidate();
		sfp_snapshot_note_stored();
		env_invalidate();
		if (!g_snap_known) return -1;                  /* sfp_env.c said why */
	}
	if (str_eq(g_snap_stored, val)) return 0;
	const char *n[1] = { SFP_SNAP_VAR }, *v[1] = { val };
	bool written = false;
	int r = env_set(n, v, 1, "EEPROM snapshot", &written);
	if (r == ENV_EUNREADABLE || r == -ESTALE) {        /* locked, unreadable or replaced since: nothing was written */
		g_snap_known = false;                          /* env_update said why; the next look reads what is stored */
		return -1;
	}
	strlcpy(g_snap_stored, val, sizeof g_snap_stored); /* written, already there under the write's own lock, or tried */
	if (r) return 0;                                   /* env_update said why */
	if (written)
		slog(LOG_NOTICE, "EEPROM: %s (what the module answers the router before the next boot's load: %s%s%s)",
		     val[0] ? "snapshot stored" : "snapshot deleted", banks & 1 ? "A0h" : "", banks == 3 ? " and " : "",
		     banks & 2 ? "A2h" : val[0] ? "" : "nothing");
	return written ? 1 : 0;
}

/* ------------------------------------------------------------------------------------ main */
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	int help = -1, version = -1, eeprom = -1, dflt = -1, index = -1, length = -1, readloc = -1, getsn = -1;
	int daemon = -1, maskset = -1, width = 1, addr0 = 0, addr1 = 0, proc_enable = 0, pmode = -1;
	int reload = 0;
	bool chiptest = false;                           /* --chip-test (ours) */
	s64 maskval = -1;                                /* SFP-WP: -m's value, for -p 2 */
	u32 tmask = 0;
	char *str = 0, *xhex = 0;
	struct sfp_getopt g;
	slog_open("sfp_i2c", SLOG_PID, LOG_DAEMON);
	env_lock_wait_ms(ENV_LOCK_WAIT_CLI_MS);
	sfp_getopt_init(&g, getenv("POSIXLY_CORRECT") != 0);
	g.err = getopt_err;
	g.ctx = 0;
	for (;;) {
		/* X1 / R1: -X and -R are ours and short-only (not in long_options), so -h and every long-option match stay stock's */
		int c = sfp_getopt_long(&g, argc, argv, "hvae:d:i:l:s:p:124rt:m:gb:B:P:X:R:", long_options);
		if (c == -1) {
			if (g.optind == 1 && argc > 1 && help != 2) {
				ERR("sfp_i2c: unexpected argument '%s' (every option starts with -)\n", argv[1]);
				help = 2;
			} else if (g.optind == 1 && help != 2) {
				help = 1;
			}
			break;
		}
		const char *oa = g.optarg;
		int e;
		switch (c) {
		case 'h': if (help != 2) help = 1; break;
		case '?': help = 2; break;                  /* a usage error, not a help request */
		case 'v': version = 1; break;
		case 'a': daemon = 1; break;
		case 'g': getsn = 1; break;
		case 'r': readloc = 1; break;
		case '1': case '2': case '4': width = c - '0'; break;
		case 'e':
			eeprom = (int)sfp_strtoul(oa, 0, 0);
			if ((u32)eeprom >= 2) { ERR("Error: allowed EEPROM range from 0 to %u!\n", 1u); return -1; }
			break;
		case 'd':
			if (str_eq(oa, "yes")) dflt = 1;
			else ERR("Warning: defaults will not be applied!\n");
			break;
		case 'i':
			if (index != -1) { ERR("Error: Only single index allowed!\n"); return -1; }
			index = (int)sfp_strtoul(oa, 0, 0);
			break;
		case 'l':
			if (length != -1) { ERR("Error: Only single length allowed!\n"); return -1; }
			length = (int)sfp_strtoul(oa, 0, 0);
			break;
		case 'm':
			if (maskset != -1) { ERR("Error: Only single mask allowed!\n"); return -1; }
			maskval = (s64)sfp_strtoul(oa, 0, 0);
			maskset = 1;
			break;
		case 'b':                                   /* S10 (kept): the slot is 0, never -1 — always refused */
			if (addr0 + 1) { ERR("Error: Only single EEPROM 0 address allowed!\n"); return -1; }
			break;
		case 'B':
			if (addr1 + 1) { ERR("Error: Only single EEPROM 1 address allowed!\n"); return -1; }
			break;
		case 's':
			if (str || xhex) { ERR("Error: Only single string allowed!\n"); return -1; }
			str = (char *)oa;
			break;
		case 'X':                                   /* X1 (ours): the field's bytes as hex */
			if (str || xhex) { ERR("Error: Only single string allowed!\n"); return -1; }
			xhex = (char *)oa;
			break;
		case OPT_CHIP_TEST: chiptest = true; break;     /* (ours) the chip write's built-in check */
		case 'R':                                   /* R1 (ours): the stored A2h image into the live EEPROM */
			if (str_eq(oa, "ident")) reload = 1;
			else if (str_eq(oa, "image")) reload = 2;
			else {
				ERR("sfp_i2c: -R needs 'ident' or 'image', not '%s'\n", oa);
				help = 2;
			}
			break;
		case 't': {
			s32 v = sfp_strtol(oa, &e, 0);
			if (!oa[e] && (u32)v < 5) tmask |= 1u << v;
			break;
		}
		case 'p': case 'P': {
			u32 v = sfp_strtoul(oa, &e, 0);
			s32 val = (s32)v;
			if (oa[e]) {
				if (!strncmp(oa, "en", 2)) val = 1;
				else if (!strncmp(oa, "dis", 3)) val = 0;
				else if (c == 'p' && !strncmp(oa, "mask", 4)) val = 2;
				else val = -1;
			}
			if ((u32)val >= (c == 'p' ? 3u : 2u)) val = -1;
			if (val == -1) ERR("Error: invalid argument!\n");
			if (c == 'P' && val == 1) proc_enable = 1;  /* acted on after the load (below) */
			if (c == 'p') pmode = val;                  /* SFP-WP: acted on after -s/-X (below); the last -p wins */
			break;
		}
		default:
			goto parsed;                            /* stock: an unhandled getopt value ends the loop */
		}
	}
parsed:
	if (help == 1 || help == 2) {
		/* an unknown or malformed option (getopt said so on stderr, naming it) is a usage error: the usage on
		 * stderr, exit 2. Stock printed the usage on stdout and exited 0, so a script's typo read as success. */
		int ufd = help == 2 ? 2 : 1;
		dprintf(ufd, "usage: sfp_i2c [options]\n");
		for (u32 i = 0; i < ARRAY_LEN(help_rows); i++) {
			if (!help_rows[i].c)                 /* a long-only option (ours) */
				dprintf(ufd, "     --%s\n\t\t%s\n", help_rows[i].name, help_rows[i].text);
			else if (help_rows[i].name)
				dprintf(ufd, " -%c, --%s\n\t\t%s\n", help_rows[i].c, help_rows[i].name, help_rows[i].text);
			else
				dprintf(ufd, " -%c\n\t\t%s\n", help_rows[i].c, help_rows[i].text);
		}
		return help == 2 ? 2 : 0;
	}
	if (version == 1) { OUT("%s\n", VERSION); return 0; }
	if (eeprom != -1 && dev_current_set(eeprom)) ERR("Error setting current EEPROM\n");
	bool did_defaults = dflt == 1 && eeprom_setup();
	/* the board's own chip: a write that did not finish (a power cut) is completed, or reported, at every boot load */
	if (dflt == 1) sfp_chip_start(true);
	int rr = reload ? reload_a2(reload == 2) : 0;   /* R1: after a load (if both are asked), before any -s save */
	if (str && index != -1 && set_string((u32)index, str)) ERR("Error setting string, invalid index?\n");
	bool xfail = false;                             /* a refused -X is exit 1 (stock's -s failure stays exit 0) */
	int xr = (xhex && index != -1) ? set_hex((u32)index, xhex) : 0;
	if (xr == SET_HEX_BAD)
		ERR("Error: -X needs an index 0..11 other than 8 and an even number of hex digits, at most two per byte of the field\n");
	else if (xr)
		ERR("Error setting string, invalid index?\n");    /* the device refused the write: -s's own message */
	xfail = xr != 0;
	if (xhex && index == -1) {
		ERR("Error: -X needs an index (-i)\n");
		xfail = true;
	}
	bool wpfail = pmode >= 0 && index != -1 && wp_cli(pmode, index, length, maskval) != 0;
	if (readloc != -1 && read_location(width, length < 1 ? 1280 : length, index < 0 ? 0u : (u32)index))
		ERR("Error reading location\n");
	if (getsn != -1) get_gpon_sn();
	if (did_defaults) fix_checksums(1);
	/* after the load and its checksum, never before — and never in a run whose own load failed (this process KNOWS it loaded
	 * nothing: an env it could not read, a driver write refused): processing on would serve an empty EEPROM */
	int proc_rc = 0;
	if (proc_enable && dflt == 1 && !did_defaults) {
		ERR("sfp_i2c: processing NOT enabled: this run's -d yes loaded nothing\n");
		proc_rc = 1;
	} else if (proc_enable)
		proc_rc = processing_enable();
	if (tmask & 15) {
		u16 thr[4][5];
		bool raw = tmask >> 4 & 1;
		sfp_read_thresholds(thr);
		if (tmask & 1) sfp_print_values("High Alarm", raw, thr[0]);
		if (tmask & 2) sfp_print_values("Low Alarm", raw, thr[1]);
		if (tmask & 4) sfp_print_values("High Warning", raw, thr[2]);
		if (tmask & 8) sfp_print_values("Low Warning", raw, thr[3]);
	}
	int chip_rc = chiptest ? sfp_chip_test() : 0;   /* after everything else this run was asked */
	if (daemon == 1) {
#ifdef SFP_DAEMON_SBX
		static struct ngd_mod m = { .name = "sfp_i2c", .run = sfp_daemon, .stoppable = true };
		return ngd_mod_host_main(&m);
#else
		/* the monitor is a module of omci_ngd — one way to run it, never a second copy */
		ERR("sfp_i2c: -a is not a separate program any more: the EEPROM monitor runs inside omci_ngd "
		    "(/etc/init.d/omci_ngd; its debug output: /etc/init.d/omci_ngd sfp_debug | sfp_peek)\n");
		return 1;
#endif
	}
	dev_close_all();
	if (proc_rc || xfail || wpfail || rr || chip_rc) return 1;
	return g_env_failed ? 1 : 0;
}
