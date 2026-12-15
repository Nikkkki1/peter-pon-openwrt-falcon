/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CO_PURE_H
#define CO_PURE_H

#include "base/base.h"

/* shell_trim(): strip leading and trailing ' ', '\t', '\r', '\n' in place. */
void co_trim(char *s);
/* toupper() over ASCII (uClibc C locale), in place. */
void co_upper(char *s);
/* true iff s is non-empty and every byte is '0'..'9'. */
bool co_digits(const char *s);

/* atoi() == (int)strtol(s, NULL, 10) on uClibc/32-bit: leading isspace, one sign, digits, saturating at
 * LONG_MIN/LONG_MAX on overflow. */
int co_atoi(const char *s);

/* hex_to_ascii() EXACTLY as stock: for each pair of characters, strtol(pair, NULL, 16) becomes one byte (the
 * string ends at the first 0 byte, a pair that does not parse yields 0). Output bounded by cap. */
void co_hex_to_ascii(const char *hex, char *out, size_t cap);

#define CO_PLOAM_LEN 10
/* co_ploam_bytes results: */
#define CO_PW_SET 0              /* out = the 10 bytes */
#define CO_PW_EMPTY 1            /* no password configured (an empty value in either notation) */
#define CO_PW_E_FMT (-1)         /* the notation is neither "text" (or absent / "") nor "hex" */
#define CO_PW_E_TEXT_CHAR (-2)   /* text: a byte outside printable ASCII 0x20..0x7e */
#define CO_PW_E_TEXT_LONG (-3)   /* text: more than 10 characters */
#define CO_PW_E_HEX_CHAR (-4)    /* hex: a character that is not a hex digit, a separator or a "0x" prefix */
#define CO_PW_E_HEX_LEN (-5)     /* hex: not exactly 10 bytes (20 digits) nor the short "0x" form, or an odd group */
int co_ploam_bytes(const char *fmt, const char *val, u8 out[CO_PLOAM_LEN]);
const char *co_ploam_error(int code);         /* the reason of a refusal, in English, without the value */
/* 10 bytes -> the notation LuCI shows: printable ASCII followed only by 0x00 padding -> text (returns 0: "text"; ten
 * 0x00 = ""), anything else -> 20 lower-case hex digits (returns 1: "hex"). out cap >= 21. */
int co_ploam_notation(const u8 b[CO_PLOAM_LEN], char *out, size_t cap);
/* the 10 bytes as the hex argument of `sfp_i2c -i11 -X` (20 lower-case digits, no separator); out cap >= 21 */
void co_ploam_hex(const u8 b[CO_PLOAM_LEN], char *out, size_t cap);

enum { CO_NPW_BAD = -1, CO_NPW_EMPTY = 0, CO_NPW_PAIRS = 1, CO_NPW_TOKENS = 2 };
int co_npassword_bytes(const char *env, u8 out[CO_PLOAM_LEN], u32 *n);

int co_sn_boot_wire(const char *v, u8 out[8]);
int co_pw_boot_bytes(const char *v, u8 out[CO_PLOAM_LEN]);
#define CO_PW_VENDOR_DEFAULT_WORDS "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30"

#define CO_ID_SET 0
#define CO_ID_BLANK 1
#define CO_ID_UNUSABLE (-1)
#define CO_SN_TEXT_LEN 13
#define CO_PW_WORDS_LEN 50
void co_sn_normalise(const char *ns, char *sn, size_t sncap, char *vendor, size_t vcap);
int co_sn_config(const char *cfg, char out[CO_SN_TEXT_LEN]);
int co_pw_config(const char *fmt, const char *raw, char *words, size_t cap, u8 b[CO_PLOAM_LEN]);

/* `cut -f <field> -d <delim>` of the FIRST line of text (a line with no delimiter is printed whole, as cut does
 * without -s), then atoi() — i.e. get_cmd_output_int("… | cut -f 3 -d '='", 0) when the command produced output. */
int co_cut_atoi(const char *text, char delim, int field);

/* `cat /proc/mtd | grep image | cut -c 31` captured, shell_trim()'d, first character: the first line containing
 * "image" whose 31st byte exists and is not whitespace. Returns that byte, or 0. */
char co_mtd_slot_char(const char *text, size_t len);

bool co_gpio_driven_low(const char *direction, const char *value, const char *active_low);

/* Line iterator over a buffer: returns the next line start (NULL at the end) and its length (without '\n'). */
const char *co_next_line(const char *text, size_t len, const char *cur, size_t *llen);


bool co_lct_ip4(const char *s, size_t len, u32 lim, char *out, size_t cap);
bool co_lct_addr(const char *ipaddr, const char *netmask, char *addr, size_t acap, char *mask, size_t mcap);

/* THE LCT GATEWAY RULE: is `gw` a gateway netifd can install a default route through on the LCT? It must be a HOST of
 * one of the LCT's own IPv4 subnets other than the unit itself — not 0.0.0.0, not outside every subnet, not a subnet's
 * network or broadcast address (prefixes up to /30; a /31 has neither, a /32 has no other host). Stock's env default
 * 192.168.2.0 (Huawei's factory value) fails twice: another subnet, and its network address. netifd keeps such a gateway in
 * the interface's status (LuCI's Overview shows it) while the kernel refuses the route.
 * ipaddr / netmask as co_lct_addr reads them (network.lct.ipaddr joined by `uci get`: a plain address takes `netmask`; a CIDR
 * entry its own prefix), but EVERY entry of the list counts (netifd puts them all on lct0). The prefix is netifd's own reading
 * of a mask (parse_netmask_string: its leading one bits); an entry without a usable mask is a /32, netifd's default.
 * The gateway itself: four dotted decimal fields each < 256 (a usable host may hold a 255 field, 10.0.255.1/8). The writers
 * of the U-Boot env apply the lct step's narrower `ip=` rule (co_lct_ip4, each field < 255) on top.
 * Returns CO_GW_OK with out = the canonical address, else the reason (out = ""). One rule for the three places that decide a
 * gateway: the boot's lct step (C, co_lct_gw in process), config_onu's Save & Apply into the env (apply_lct_net) and the restore
 * (src/unit_env/ue_core.c pass_lct) — an unusable gateway is treated everywhere as NO gateway. */
enum { CO_GW_OK = 0, CO_GW_ABSENT, CO_GW_NOT_IPV4, CO_GW_NO_ADDRESS, CO_GW_ZERO, CO_GW_SELF, CO_GW_NETWORK, CO_GW_BROADCAST,
       CO_GW_OUTSIDE };
int co_lct_gw(const char *ipaddr, const char *netmask, const char *gw, char *out, size_t cap);
/* the reason as plain words for a log line ("it is the network address of the LCT subnet"); "" for CO_GW_OK */
const char *co_lct_gw_why(int v);


enum { CO_MH_IF_NONE = 0, CO_MH_IF_DROPPED, CO_MH_IF_MOVED };   /* what became of network.<iface>.macaddr */
/* what a dropped network.<iface>.macaddr held (N4: the log line says that, not whether it was "in force") */
enum { CO_MH_DROP_SAME = 0, CO_MH_DROP_UNUSABLE, CO_MH_DROP_DIFFERS };
struct ucf_pkg;
struct ucf_sec;
struct co_mh_plan {
	char iface[16], netdev[32], home[40];   /* home = netdev + "_dev" */
	struct ucf_sec *sec;                 /* the section netifd uses (valid for the planned model only); NULL = nothing to do */
	bool rename;                         /* it is renamed to `home` */
	u32 dups;                            /* further `config device` sections naming the netdev, deleted */
	int iface_mac;                       /* CO_MH_IF_* */
	int dropped;                         /* CO_MH_DROP_* (CO_MH_IF_DROPPED): the copy was the home's address, no usable one, or
					      * a usable OTHER address than the home's usable one */
	u8 dropped_mac[6];                   /* that other address (CO_MH_DROP_DIFFERS) — compared, never logged */
	char moved[64];                      /* the value moved (CO_MH_IF_MOVED) */
	char why[160];                       /* nothing done, and why ("" = done or nothing due) */
};
/* plan for iface on netdev; 0 (p filled; p->sec NULL = nothing to do). Never fails. */
int co_mac_home_plan(struct ucf_pkg *net, const char *iface, const char *netdev, struct co_mh_plan *p);
/* how many changes the plan makes (0 = nothing to do) */
u32 co_mac_home_changes(const struct co_mh_plan *p);
/* make the plan on the model it was planned on: > 0 changed, 0 nothing, < 0 a ucf error (the model may be half-changed:
 * the caller's transaction then writes nothing) */
int co_mac_home_apply(struct ucf_pkg *net, const struct co_mh_plan *p);
/* the log line of a plan that was COMMITTED ("" = nothing to say): what was done, by option names, never a MAC value.
 * A removed copy holding ANOTHER usable address than the home's is said as such, with the key that would use it; ethaddr = the
 * boot loader's (the env's, NULL = not known): only when it holds exactly that address does the line say a reset to defaults
 * starts from it */
bool co_mac_home_note(const struct co_mh_plan *p, const char *label, const char *ethaddr, char *out, size_t cap);

bool co_unexport_done(long written, long len);

bool co_omcc_known(u32 v);
u32 co_omcc_bit(u32 v);
#define CO_OMCC_STOCK_ELSE "the original firmware sent 130 (0x82) for any other code"
int co_omcc_check(const char *omcc, char *why, size_t cap);

#endif
