/* SPDX-License-Identifier: GPL-2.0-only */
#include "pf.h"
#include "omng_paths.h"
#include "omng_status.h"
#include "omng_ubus.h"
#include "omng_draft.h"   /* the draft `try` reads (omcid's profile_resolve reads the same) */
#include "gpon_keys.h"    /* a custom profile section's name (gk_profile_section) */
#include "profile_fields.h"   /* a plan row's name, for a person */
#include "proc/proc.h"
#include "io/io.h"
#include "mono/mono.h"
#include "ucf/ucf.h"
#include "arena/arena.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <arpa/inet.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <netinet/in.h>

extern char **environ;

enum { RC_OK = 0, RC_FAIL = 1, RC_USAGE = 2, RC_LOADER = 3, RC_SCAN = 4, RC_TRIAL = 5, RC_OMCID = 6 };

static bool g_json;

/* ------------------------------------------------------------------------------------------------------------ paths */
static const char *root(void)
{
	static const char *r;
	if (!r) {
		r = getenv("OMNG_PROFILE_ROOT");
		if (!r) r = "";
	}
	return r;
}

static const char *rp(const char *rel)
{
	static char ring[8][PATH_MAX];
	static u32 k;
	char *o = ring[k++ & 7u];
	snprintf(o, PATH_MAX, "%s%s", root(), rel);
	return o;
}

/* ------------------------------------------------------------------------------------------------------------ output */
static int usage_fd(int fd)
{
	dprintf(fd,
		"usage: omng profile COMMAND …   the ONT profile (what the OLT sees of the module): export it, check it, import one\n"
		"  export [--out FILE] [--operator TEXT] [--country CC] [--json]\n"
		"         the profile in force, from omcid, with the line it ran on: the model with its own MIB template and rows,\n"
		"         and which of those rows were in force (rows not in force here stay not in force after an import). Refused\n"
		"         (exit 4) when it holds a value of this unit's credentials or identity, or one shaped like a serial, a MAC or\n"
		"         encoded data — the field is named\n"
		"  scan FILE [--json]       the same check over any file\n"
		"  import FILE [--plan | --install-only [--replace]] [--json]\n"
		"         an exported profile, as the model to use: --plan says which of this module's own values would replace\n"
		"         the model's (nothing written); --install-only installs it under %s (the line does not change);\n"
		"         neither = install it and try it as the model: only the model setting changes, and the trial reverts by\n"
		"         itself, and removes the file, unless the line then holds\n"
		"         --replace (with --install-only): replace the installed profile of that name (the editor's save)\n"
		"  doc NAME [--json]        the profile document of NAME (a model of the library, an installed profile x_…, or a\n"
		"         custom profile u_…) as this unit would resolve it — the editor's document; it stays on the unit (no scan)\n"
		"  list [--json]            the installed profiles (at most %u) and which setting uses each\n"
		"  remove NAME              remove an installed profile (refused while a setting uses it: the model, or a custom\n"
		"         profile's base)\n"
		"  try FILE [--dry-run] [--i-understand] [--json]\n"
		"         try the changes FILE holds (one JSON object: an identity option of gpon.onu, or of the custom profile\n"
		"         the model setting names, and its value, \"\" to unset it, a list for a list option): the trial reverts by\n"
		"         itself unless the line then holds; --dry-run says what it would cost and changes nothing\n"
		"exit: 0 done · 1 failed · 2 usage · 3 refused (the file, its size, the number of profiles; remove: a setting uses\n"
		"      it; try: the draft) · 4 refused by the check for this unit's values · 5 the trial could not start\n"
		"      · 6 omcid is not running\n",
		OMNG_MODELS_DIR, PF_LOCAL_MAX);
	return fd == 1 ? RC_OK : RC_USAGE;
}

static int bad(const char *what, const char *arg)
{
	dprintf(2, "profile: %s: %s\n", what, arg);
	usage_fd(2);
	return RC_USAGE;
}

/* a refusal or a failure: --json one line {ok:false, code, error, …extra}, and the sentence on stderr — a terminal, and the sentence
 * may quote the file's own words: a control byte of theirs is shown as '?' (the JSON escapes it) */
static int done_err(int rc, const char *code, const char *extra, const char *fmt, ...) ATTR_PRINTF(4, 5);
static int done_err(int rc, const char *code, const char *extra, const char *fmt, ...)
{
	char msg[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	if (g_json) {
		static char b[2048];
		strbuf sb;
		sb_init(&sb, b, sizeof b);
		sb_puts(&sb, "{\"ok\":false,\"code\":");
		omng_json_str(&sb, code);
		sb_puts(&sb, ",\"error\":");
		omng_json_str(&sb, msg);
		if (extra) sb_puts(&sb, extra);
		sb_puts(&sb, "}\n");
		io_write_str(1, sb_str(&sb));
	}
	for (char *c = msg; *c; c++)
		if ((unsigned char)*c < 0x20 || *c == 0x7f) *c = '?';
	dprintf(2, "profile: %s\n", msg);
	return rc;
}

/* ------------------------------------------------------------------------------------------------------------ files */
/* a whole regular file into a malloc()ed buffer (NUL-terminated, *n bytes), READ TO ITS END and never sized by stat(): the kernel's
 * files state size 0 (procfs makes their text at the read; sysfs states a page) whatever they hold — sized by st_size, /proc/net/
 * fib_trie and if_inet6 read as nothing and this unit's addresses were never searched. NULL when absent,
 * unreadable, not a regular file or larger than max; *err (optional) = why: -errno, -EISDIR / -EINVAL for a directory / another
 * kind of file, -EFBIG over max (opened non-blocking: a FIFO in a regular file's place never hangs the read) */
static char *slurp(const char *path, u32 max, u32 *n, int *err)
{
	size_t lim = (size_t)max + 1u, cap = 0, got = 0;   /* (lim: one byte past max tells "more than max" from "exactly max") */
	char *b = NULL;
	struct stat st;
	int e = 0, fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (n) *n = 0;
	if (fd < 0) e = -errno;
	else if (fstat(fd, &st)) e = -errno;
	else if (!S_ISREG(st.st_mode)) e = S_ISDIR(st.st_mode) ? -EISDIR : -EINVAL;
	else if ((u64)st.st_size > max) e = -EFBIG;
	else e = io_set_nonblock(fd, false);
	while (!e) {
		if (got == cap) {
			if (cap == lim) {
				e = -EFBIG;
				break;
			}
			size_t nc = MAX(cap ? cap * 2u : (size_t)4096, (size_t)st.st_size + 1u);
			char *x = realloc(b, MIN(nc, lim) + 1u);
			if (!x) {
				e = -ENOMEM;
				break;
			}
			b = x;
			cap = MIN(nc, lim);
		}
		ssize_t r = read(fd, b + got, cap - got);
		if (r < 0 && errno == EINTR) continue;
		if (r < 0) e = -errno;
		if (r <= 0) break;
		got += (size_t)r;
	}
	if (fd >= 0) close(fd);
	if (err) *err = e;
	if (e) {
		free(b);
		return NULL;
	}
	b[got] = 0;
	if (n) *n = (u32)got;
	return b;
}

/* a needle source: its text (*t, malloc()ed, *n bytes), or none when it is not there (it holds no value: a kernel without IPv6 has
 * no if_inet6, the EEPROM daemon has not written sfp_i2c.json yet); false (why) when it is there and cannot be read whole — the
 * scan then cannot know this unit's values, so the caller refuses: never a silent "nothing to search for" */
static bool source_read(const char *name, u32 max, char **t, u32 *n, char *why, u32 cap)
{
	int e = 0;
	*t = slurp(rp(name), max, n, &e);
	if (*t || e == -ENOENT) return true;
	snprintf(why, cap, "%s cannot be read (%s): this unit's values in it cannot be searched for", name,
		 e == -EFBIG ? "larger than expected" : strerror(-e));
	return false;
}

static int mkdir_p(const char *path, mode_t mode)
{
	char p[PATH_MAX];
	snprintf(p, sizeof p, "%s", path);
	for (char *s = p + 1; *s; s++) {
		if (*s != '/') continue;
		*s = 0;
		if (mkdir(p, mode) && errno != EEXIST) return -errno;
		*s = '/';
	}
	if (mkdir(p, mode) && errno != EEXIST) return -errno;
	return 0;
}

/* ------------------------------------------------------------------------------------------------------------ UCI */
static ucf_pkg g_gpon;
static struct ucf_big g_big;
static int g_gpon_rc = 1;

static void gpon_load(void)
{
	static struct arena a;
	char cd[PATH_MAX], sd[PATH_MAX];
	if (g_gpon_rc != 1) return;
	snprintf(cd, sizeof cd, "%s/etc/config", root());
	snprintf(sd, sizeof sd, "%s/tmp/.uci", root());
	struct ucf_dirs d = { cd, sd };
	g_gpon_rc = ucf_load_grow(&g_gpon, &a, "gpon", &d, &g_big);
}

/* "gpon.SEC.OPT" -> its value (a list joined by one space), NULL when not set */
static const char *opt_get(void *u, const char *uci)
{
	static char ring[4][1024];
	static u32 k;
	char sec[64], opt[64];
	(void)u;
	gpon_load();
	if (g_gpon_rc || strncmp(uci, "gpon.", 5)) return NULL;
	const char *dot = strchr(uci + 5, '.');
	if (!dot || (size_t)(dot - uci - 5) >= sizeof sec) return NULL;
	snprintf(sec, sizeof sec, "%.*s", (int)(dot - uci - 5), uci + 5);
	snprintf(opt, sizeof opt, "%s", dot + 1);
	char *o = ring[k++ & 3u];
	strbuf sb;
	sb_init(&sb, o, sizeof ring[0]);
	if (ucf_get_joined(&g_gpon, sec, opt, &sb) || !sb_ok(&sb) || !o[0]) return NULL;
	return o;
}

/* ------------------------------------------------------------------------------------------------------------ needles */
/* NAME=VALUE lines of the boot loader's settings (fw_printenv), kept for the lookups below */
static char g_env[64 * 1024];
static bool g_env_ok;

static const char *env_get(const char *name)
{
	size_t l = strlen(name);
	for (const char *p = g_env; *p; ) {
		const char *nl = strchr(p, '\n');
		size_t n = nl ? (size_t)(nl - p) : strlen(p);
		if (n > l && !strncmp(p, name, l) && p[l] == '=') {
			static char v[1024];
			snprintf(v, sizeof v, "%.*s", (int)(n - l - 1), p + l + 1);
			return v;
		}
		if (!nl) break;
		p = nl + 1;
	}
	return NULL;
}

static void env_read(void)
{
	const char *argv[] = { rp(OMNG_BIN_FW_PRINTENV), NULL };
	int st = 0;
	long r = proc_capture(argv, g_env, sizeof g_env, 20000, &st);
	g_env_ok = r > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0 && strchr(g_env, '=');
}

/* the local IPv4 addresses: in /proc/net/fib_trie an address line "|-- A.B.C.D" is followed by its "/32 host LOCAL" line */
static bool addrs_v4(struct pf_needles *s, char *why, u32 cap)
{
	u32 n = 0;
	char *t, last[48] = "";
	if (!source_read("/proc/net/fib_trie", 1024 * 1024, &t, &n, why, cap)) return false;
	if (!t) return true;
	for (char *l = t; l && *l; ) {
		char *nl = strchr(l, '\n');
		if (nl) *nl = 0;
		const char *a = strstr(l, "|-- ");
		if (a) snprintf(last, sizeof last, "%s", a + 4);
		else if (last[0] && strstr(l, "/32 host LOCAL") && strncmp(last, "127.", 4)) pf_needle_add(s, "an address of this unit", PF_V_ADDR, last);
		l = nl ? nl + 1 : NULL;
	}
	free(t);
	return true;
}

/* the IPv6 addresses: /proc/net/if_inet6, one per line (32 hex digits, then the interface's numbers and name) */
static bool addrs_v6(struct pf_needles *s, char *why, u32 cap)
{
	u32 n = 0;
	char *t;
	if (!source_read("/proc/net/if_inet6", 256 * 1024, &t, &n, why, cap)) return false;
	if (!t) return true;
	for (char *l = t; l && *l; ) {
		char *nl = strchr(l, '\n');
		if (nl) *nl = 0;
		struct in6_addr a;
		u32 k = 0;
		for (; k < 16 && isxdigit((unsigned char)l[2 * k]) && isxdigit((unsigned char)l[2 * k + 1]); k++) {
			unsigned x;
			sscanf(l + 2 * k, "%2x", &x);
			a.s6_addr[k] = (u8)x;
		}
		char h[INET6_ADDRSTRLEN];
		if (k == 16 && !IN6_IS_ADDR_LOOPBACK(&a) && inet_ntop(AF_INET6, &a, h, sizeof h)) {
			pf_needle_add(s, "an address of this unit", PF_V_ADDR, h);
			char hx[33];
			snprintf(hx, sizeof hx, "%.32s", l);
			pf_needle_add(s, "an address of this unit", PF_V_ADDR, hx);
		}
		l = nl ? nl + 1 : NULL;
	}
	free(t);
	return true;
}

/* every source of this unit's values -> the needles; false (why) when a source cannot be read */
static bool gather(struct pf_needles *s, char *why, u32 cap)
{
	pf_needles_init(s);
	gpon_load();
	if (g_gpon_rc) {
		snprintf(why, cap, "the module's settings (/etc/config/gpon) cannot be read: this unit's credentials cannot be searched for");
		return false;
	}
	env_read();
	if (!g_env_ok) {
		snprintf(why, cap, "the boot loader's settings cannot be read (fw_printenv): this unit's credentials cannot be searched for");
		return false;
	}
	pf_needle_add(s, "the GPON serial", PF_V_SERIAL, opt_get(NULL, "gpon.onu.nSerial"));
	pf_needle_add(s, "the PLOAM password", PF_V_SECRET, opt_get(NULL, "gpon.onu.ploam_password"));
	pf_needle_add(s, "the PLOAM password", PF_V_SECRET, opt_get(NULL, "gpon.ploam.nPassword"));
	pf_needle_add(s, "the LOID", PF_V_TEXT, opt_get(NULL, "gpon.onu.omci_loid"));
	pf_needle_add(s, "the LOID password", PF_V_TEXT, opt_get(NULL, "gpon.onu.omci_lpwd"));
	pf_needle_add(s, "the GPON serial", PF_V_SERIAL, env_get("nSerial"));
	pf_needle_add(s, "the PLOAM password", PF_V_SECRET, env_get("nPassword"));
	pf_needle_add(s, "the LOID", PF_V_TEXT, env_get("omci_loid"));
	pf_needle_add(s, "the LOID password", PF_V_TEXT, env_get("omci_lpwd"));
	pf_needle_add(s, "the GPON serial", PF_V_SERIAL, env_get("onu_serial"));
	pf_needle_add(s, "the PLOAM password", PF_V_SECRET, env_get("onu_ploam"));
	pf_needle_add(s, "the LOID", PF_V_TEXT, env_get("onu_loid"));
	pf_needle_add(s, "the LOID password", PF_V_TEXT, env_get("onu_loid_password"));
	pf_needle_add(s, "the factory serial", PF_V_SERIAL, env_get("gSerial"));
	pf_needle_add(s, "the MAC address", PF_V_MAC, env_get("ethaddr"));
	pf_needle_add(s, "an address of this unit", PF_V_ADDR, env_get("ipaddr"));
	{
		static char uc[48u * 128u + 1u];
		strbuf sb;
		sb_init(&sb, uc, sizeof uc);
		int r = ucf_get_joined(&g_gpon, "onu", "unit_cell", &sb);
		if (r && r != -ENOENT) {
			snprintf(why, cap, "the unit's own card values (gpon.onu.unit_cell) cannot be read whole: they cannot be searched for");
			return false;
		}
		for (const char *p = r ? "" : uc; *p;) {
			size_t l = strcspn(p, " ");
			char item[GK_PCELL_ITEM_MAX + 1u], w[160];
			struct gk_ucell u;
			if (l && l < sizeof item) {
				memcpy(item, p, l);
				item[l] = 0;
				if (gk_ucell_parse(item, &u, w, sizeof w))
					pf_needle_add_bytes(s, "a card value of this unit", u.b, u.len);
				else if (strchr(item, '='))
					pf_needle_add(s, "a card value of this unit", PF_V_TEXT, strchr(item, '=') + 1);
			}
			p += l;
			if (*p)
				p++;
		}
	}
	/* the EEPROM's identity (sfp_i2c.json, absent on a unit whose EEPROM daemon has not written it yet: no value to read) */
	u32 n = 0;
	char *d;
	if (!source_read(OMNG_STATUS_DIR "/sfp_i2c.json", 256 * 1024, &d, &n, why, cap)) return false;
	if (d) {
		struct jv doc = jv_at(d, d + n);
		static const char *const P[][3] = {
			{ "sfp_i2c.identity.gpon_sn", "the GPON serial", "s" },
			{ "sfp_i2c.identity.vendor_sn", "the EEPROM's serial number (A0h)", "t" },
			{ "sfp_i2c.identity_original.vendor_sn", "the EEPROM's serial number (A0h)", "t" },
		};
		for (u32 i = 0; i < ARRAY_LEN(P); i++) {
			char v[96];
			struct jv x;
			long k;
			if (P[i][2][0] == 's') {
				if (jv_get_str(doc, P[i][0], v, sizeof v))
					pf_needle_add(s, P[i][1], PF_V_SERIAL, v);
			} else if (jv_get(doc, P[i][0], &x) && (k = jv_bytes(x, (u8 *)v, sizeof v - 1u)) >= 0) {
				v[k] = 0;
				pf_needle_add(s, P[i][1], PF_V_TEXT, v);
			}
		}
		free(d);
	}
	/* every interface's MAC (an interface gone between the listing and the read holds none) */
	DIR *dir = opendir(rp("/sys/class/net"));
	if (!dir && errno != ENOENT) {
		snprintf(why, cap, "/sys/class/net cannot be read (%s): this unit's MAC addresses cannot be searched for", strerror(errno));
		return false;
	}
	if (dir) {
		struct dirent *e;
		bool ok = true;
		while (ok && (e = readdir(dir))) {
			char p[PATH_MAX], v[64];
			if (e->d_name[0] == '.') continue;
			snprintf(p, sizeof p, "%s/sys/class/net/%s/address", root(), e->d_name);
			long r = io_read_file(p, v, sizeof v);
			if (r > 0) pf_needle_add(s, "a MAC address of this unit", PF_V_MAC, v);
			else if (r < 0 && r != -ENOENT) {
				snprintf(why, cap, "the MAC address of %s cannot be read (%s): it cannot be searched for", e->d_name,
					 strerror((int)-r));
				ok = false;
			}
		}
		closedir(dir);
		if (!ok) return false;
	}
	/* every address: the kernel's own lists (the local IPv4 addresses of /proc/net/fib_trie, /proc/net/if_inet6) — read as
	 * files, not through a netlink dump (getifaddrs loops for ever under qemu-user's netlink translation, and a file is what a
	 * test can plant); loopback is no unit's */
	return addrs_v4(s, why, cap) && addrs_v6(s, why, cap);
}

/* the reply members of a scan: ,"not_scannable":[{"value","why"}] */
static void put_skips(strbuf *sb, const struct pf_needles *s)
{
	sb_puts(sb, ",\"not_scannable\":[");
	for (u32 i = 0; i < s->nsk; i++) {
		sb_puts(sb, i ? ",{\"value\":" : "{\"value\":");
		omng_json_str(sb, s->sk[i].name);
		sb_puts(sb, ",\"why\":");
		omng_json_str(sb, s->sk[i].why);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
}

static void say_skips(const struct pf_needles *s)
{
	for (u32 i = 0; i < s->nsk; i++) dprintf(2, "profile: not searched — %s: %s\n", s->sk[i].name, s->sk[i].why);
}

/* the refusal of the scan (rc 4): the field and what it holds, never the value */
static int refuse_scan(const struct pf_hit *h, const struct pf_needles *s, bool text_member)
{
	static char x[2048];
	/* what the owner can do (pf_scan.c: in a model's own text an ordinary word may equal the value) */
	const char *adv = h->advice ? h->advice : "change that value and try again";
	strbuf sb;
	sb_init(&sb, x, sizeof x);
	if (text_member) sb_puts(&sb, ",\"text\":null");
	sb_puts(&sb, ",\"refused\":{\"field\":");
	omng_json_str(&sb, h->field);
	sb_puts(&sb, ",\"why\":");
	omng_json_str(&sb, h->what);
	sb_puts(&sb, ",\"advice\":");
	omng_json_str(&sb, adv);
	sb_putc(&sb, '}');
	put_skips(&sb, s);
	return done_err(RC_SCAN, "refused", sb_str(&sb), "%s holds %s: %s", h->field, h->what, adv);
}

/* ------------------------------------------------------------------------------------------------------------ export */
static u64 now_ms(void)
{
	char b[64];
	if (root()[0] && io_read_file(rp("/proc/uptime"), b, sizeof b) > 0) {
		u64 s = 0, f = 0;
		u32 k = 0;
		const char *p = b;
		while (*p >= '0' && *p <= '9') s = s * 10u + (u64)(*p++ - '0');
		if (*p == '.')
			for (p++; *p >= '0' && *p <= '9' && k < 3; p++, k++) f = f * 10u + (u64)(*p - '0');
		while (k++ < 3) f *= 10u;
		return s * 1000u + f;
	}
	return mono_ms();
}

/* the image's revision (DISTRIB_REVISION of /etc/openwrt_release), NULL when unknown */
static const char *made_with(void)
{
	static char v[64];
	char b[2048];
	if (io_read_file(rp("/etc/openwrt_release"), b, sizeof b) <= 0) return NULL;
	const char *p = strstr(b, "DISTRIB_REVISION=");
	if (!p) return NULL;
	p += 17;
	if (*p == '\'' || *p == '"') p++;
	u32 n = 0;
	while (p[n] && p[n] != '\'' && p[n] != '"' && p[n] != '\n' && n + 1 < sizeof v) n++;
	snprintf(v, sizeof v, "%.*s", (int)n, p);
	return v[0] ? v : NULL;
}

static struct jv doc_of(char **keep, const char *name)
{
	u32 n = 0;
	*keep = slurp(rp(name), 512 * 1024, &n, NULL);
	return *keep ? jv_at(*keep, *keep + n) : (struct jv){ NULL, 0 };
}

/* the export document of the profile in force (omcid's answer -> the allow-list writer -> the credential scan) into a malloc()ed
 * *text (*len bytes); 0, or the rc of the refusal or failure already said (done_err). *s = the needles it was scanned with */
static int export_make(const char *op, const char *cc, struct pf_needles *s, char **text_out, u32 *len_out)
{
	char why[512];
	*text_out = NULL;
	*len_out = 0;
	if (!gather(s, why, sizeof why)) return done_err(RC_FAIL, "failed", ",\"text\":null,\"refused\":null", "%s", why);
	char *ans = malloc(PF_FILE_MAX + 1);
	if (!ans) return done_err(RC_FAIL, "failed", NULL, "out of memory");
	u32 len = 0;
	bool cut = false;
	int spawn = 0;
	int r = omng_ubus_call_ex("omcid", "profile_export", "{}", 20, ans, PF_FILE_MAX + 1, true, &len, &cut, &spawn);
	if (r < 0 || r == 4 || r == 255 || r == 249) {
		free(ans);
		return done_err(RC_OMCID, "omcid-down", ",\"text\":null,\"refused\":null",
				"omcid is not running: the profile in force is exported from a running omcid");
	}
	if (r == 253) {
		free(ans);
		return done_err(RC_OMCID, "omcid-old", ",\"text\":null,\"refused\":null",
				"this omcid cannot export a profile (it has no profile_export)");
	}
	if (r != 0 || cut) {
		free(ans);
		return done_err(RC_FAIL, "failed", ",\"text\":null,\"refused\":null", "omcid's answer could not be read whole");
	}
	char *k1 = NULL, *k2 = NULL, *k3 = NULL;
	struct pf_export_in in = { jv_at(ans, ans + len), op, cc, doc_of(&k1, OMNG_OMCID_DOC),
				   doc_of(&k2, OMNG_STATUS_DIR "/omci_stats.json"), doc_of(&k3, OMNG_STATUS_DIR "/service_map.json"),
				   now_ms(), made_with() };
	char *text = malloc(PF_FILE_MAX + 1);
	strbuf sb;
	int rc = RC_OK;
	if (!text) {
		rc = done_err(RC_FAIL, "failed", NULL, "out of memory");
		goto end;
	}
	sb_init(&sb, text, PF_FILE_MAX + 1);
	if (pf_export_write(&in, &sb, why, sizeof why)) {
		rc = done_err(RC_FAIL, "failed", ",\"text\":null,\"refused\":null", "%s", why);
		goto end;
	}
	struct pf_hit h;
	if (!pf_scan_file(s, sb_str(&sb), sb.len, &h)) {   /* (the one reading of a file: an export is a document) */
		rc = refuse_scan(&h, s, true);
		goto end;
	}
	*text_out = text;
	*len_out = sb.len;
	text = NULL;
end:
	free(ans);
	free(text);
	free(k1);
	free(k2);
	free(k3);
	return rc;
}

static int cmd_export(const char *out, const char *op, const char *cc)
{
	if (op && !pf_operator_ok(op))
		return bad("--operator takes 1 to 40 letters, digits, blanks and . , - & ( ) ' / +, not", op);
	if (cc && !pf_country_ok(cc)) return bad("--country takes two capital letters (PT, DE …), not", cc);
	static struct pf_needles s;
	char *text = NULL;
	u32 len = 0;
	int rc = export_make(op, cc, &s, &text, &len);
	if (rc) return rc;
	strbuf sb;
	sb.buf = text;
	sb.len = len;
	sb.cap = len + 1u;
	sb.overflow = false;
	say_skips(&s);
	if (out) {
		int e = io_replace_file(out, sb_str(&sb), sb.len, 0644);
		if (e < 0) {
			rc = done_err(RC_FAIL, "failed", ",\"text\":null,\"refused\":null", "%s cannot be written: %s", out, strerror(-e));
			goto end;
		}
	}
	if (g_json) {
		strbuf o;
		char *ob = malloc(2u * PF_FILE_MAX + 4096u);
		if (!ob) {
			rc = done_err(RC_FAIL, "failed", NULL, "out of memory");
			goto end;
		}
		sb_init(&o, ob, 2u * PF_FILE_MAX + 4096u);
		sb_puts(&o, "{\"ok\":true,\"code\":\"exported\",\"text\":");
		omng_json_strn(&o, sb_str(&sb), sb.len);
		sb_puts(&o, ",\"refused\":null,\"file\":");
		if (out) omng_json_str(&o, out);
		else sb_puts(&o, "null");
		put_skips(&o, &s);
		sb_puts(&o, "}\n");
		io_write_all(1, sb_str(&o), o.len);
		free(ob);
	} else if (out) {
		dprintf(1, "the profile is written to %s\n", out);
	} else {
		io_write_all(1, sb_str(&sb), sb.len);
	}
end:
	free(text);
	return rc;
}

/* the profile DOCUMENT of NAME, as this unit would resolve it with gpon.onu.persona = NAME (`omcid --profile-export --persona
 * NAME`: nothing started, nothing written), through the allow-list writer an export goes through — the custom-profile editor's
 * document (luci.gpon profile_doc_get). It never leaves the unit through this command: no scan (the export and the import scan) */
static int cmd_doc(const char *name)
{
	char why[400];
	size_t nl = strlen(name);
	if (nl == 0 || nl > 40)
		return bad("NAME takes 1 to 40 letters, digits, _ and -, not", name);
	for (size_t i = 0; i < nl; i++)
		if (!isalnum((unsigned char)name[i]) && name[i] != '_' && name[i] != '-')
			return bad("NAME takes 1 to 40 letters, digits, _ and -, not", name);
	const char *argv[] = { rp(OMNG_BIN_OMCID), "--profile-export", "--persona", name, NULL };
	char *ans = malloc(PF_FILE_MAX + 1), *text = malloc(PF_FILE_MAX + 1);
	int st = 0, rc = RC_OK;
	if (!ans || !text) {
		free(ans);
		free(text);
		return done_err(RC_FAIL, "failed", NULL, "out of memory");
	}
	long r = proc_capture_ex(argv, (const char *const *)environ, PROC_NULL, ans, PF_FILE_MAX + 1, 30000, &st, NULL);
	if (r < 0 || (u64)r >= PF_FILE_MAX || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
		rc = done_err(r >= 0 && WIFEXITED(st) && WEXITSTATUS(st) == 2 ? RC_USAGE : RC_FAIL, "failed", NULL,
			      "the profile %s cannot be resolved as a document (omcid --profile-export: %s)", name,
			      r < 0 ? "not run" : (u64)r >= PF_FILE_MAX ? "its answer is too long" : "refused");
		goto end;
	}
	ans[r] = 0;
	struct pf_export_in in = { jv_at(ans, ans + r), NULL, NULL, (struct jv){ NULL, 0 }, (struct jv){ NULL, 0 },
				   (struct jv){ NULL, 0 }, now_ms(), made_with() };
	strbuf sb;
	sb_init(&sb, text, PF_FILE_MAX + 1);
	if (pf_export_write(&in, &sb, why, sizeof why)) {
		rc = done_err(RC_FAIL, "failed", NULL, "%s", why);
		goto end;
	}
	const char *origin = !strncmp(name, "x_", 2) ? "imported" : !strncmp(name, "u_", 2) ? "section" : "library";
	if (g_json) {
		strbuf o;
		char *ob = malloc(2u * PF_FILE_MAX + 4096u);
		if (!ob) {
			rc = done_err(RC_FAIL, "failed", NULL, "out of memory");
			goto end;
		}
		sb_init(&o, ob, 2u * PF_FILE_MAX + 4096u);
		sb_puts(&o, "{\"ok\":true,\"code\":\"doc\",\"name\":");
		omng_json_str(&o, name);
		sb_puts(&o, ",\"origin\":");
		omng_json_str(&o, origin);
		sb_puts(&o, ",\"text\":");
		omng_json_strn(&o, sb_str(&sb), sb.len);
		sb_puts(&o, "}\n");
		io_write_all(1, sb_str(&o), o.len);
		free(ob);
	} else
		io_write_all(1, sb_str(&sb), sb.len);
end:
	free(ans);
	free(text);
	return rc;
}

/* ------------------------------------------------------------------------------------------------------------ scan */
static int cmd_scan(const char *file)
{
	struct pf_needles s;
	char why[512];
	u32 n = 0;
	int e = 0;
	char *t = slurp(file, PF_FILE_MAX, &n, &e);
	bool big = e == -EFBIG;
	if (!t)
		return done_err(big ? RC_LOADER : RC_FAIL, big ? "too-big" : "failed", NULL, big ? "%s is larger than a profile may be"
				: "%s cannot be read", file);
	if (!gather(&s, why, sizeof why)) {
		free(t);
		return done_err(RC_FAIL, "failed", NULL, "%s", why);
	}
	struct pf_hit h;
	bool clean = pf_scan_file(&s, t, n, &h);
	free(t);
	if (!clean) return refuse_scan(&h, &s, false);
	say_skips(&s);
	if (g_json) {
		static char b[4096];
		strbuf sb;
		sb_init(&sb, b, sizeof b);
		sb_puts(&sb, "{\"ok\":true,\"code\":\"clean\",\"refused\":null");
		put_skips(&sb, &s);
		sb_puts(&sb, "}\n");
		io_write_str(1, sb_str(&sb));
	} else {
		dprintf(1, "%s holds no value of this unit's and nothing shaped like a serial, a MAC or encoded data\n", file);
	}
	return RC_OK;
}

/* ------------------------------------------------------------------------------------------------------------ import */
static int lock_take(void)
{
	char d[PATH_MAX];
	snprintf(d, sizeof d, "%s", rp(OMNG_STATUS_DIR));
	(void)mkdir_p(d, 0755);
	int fd = open(rp(OMNG_STATUS_DIR "/profile.lock"), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if (fd < 0) return -errno;
	int e = io_flock_timeout(fd, LOCK_EX, 10000);
	if (e < 0) {
		close(fd);
		return e;
	}
	return fd;
}

/* the installed local profiles' names (x_*.json) -> count; *same = NAME's file is there */
static u32 installed(const char *name, bool *same)
{
	u32 n = 0;
	DIR *d = opendir(rp(OMNG_MODELS_DIR));
	if (same) *same = false;
	if (!d) return 0;
	struct dirent *e;
	while ((e = readdir(d))) {
		size_t l = strlen(e->d_name);
		if (l < 8 || strncmp(e->d_name, "x_", 2) || strcmp(e->d_name + l - 5, ".json")) continue;
		if (name && strlen(name) == l - 5 && !strncmp(e->d_name, name, l - 5)) {
			if (same) *same = true;
			continue;
		}
		n++;
	}
	closedir(d);
	return n;
}

#define PF_LOADER_ANS_MAX (OMNG_PERSONA_DOC_MAX + OMNG_OWNER_DOC_MAX + 16384u)   /* the one-shot's answer, at most */
static int loader(const char *file, bool resolve, char **ans, char *why, u32 cap)
{
	static char small[8192];
	const char *argv[] = { rp(OMNG_BIN_OMCID), "--check-profile", file, resolve ? "--resolve" : NULL, NULL };
	u32 ocap = resolve ? PF_LOADER_ANS_MAX : (u32)sizeof small;
	char *out = resolve ? malloc(ocap) : small;
	int st = 0;
	long r;
	if (!out) {
		snprintf(why, cap, "out of memory");
		return RC_FAIL;
	}
	r = proc_capture_ex(argv, (const char *const *)environ, PROC_NULL, out, ocap, 30000, &st, NULL);
	if (r < 0 || (u64)r + 1u >= ocap) {
		snprintf(why, cap, r < 0 ? "omcid could not be run to check the profile" : "omcid's answer could not be read whole");
		if (resolve)
			free(out);
		return RC_FAIL;
	}
	if (resolve)
		*ans = out;
	struct jv doc = jv_at(out, out + strlen(out)), v;
	bool ok = false;
	char err[400] = "";
	bool have = jv_is(doc, '{') && jv_get(doc, "ok", &v) && jv_bool(v, &ok);
	(void)jv_get_str(doc, "error", err, sizeof err);
	int rc = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
	if (have && ok && rc == 0) return 0;
	if (have && !ok && rc == 1) {
		snprintf(why, cap, "the profile is refused: %s", err[0] ? err : "omcid's loader does not take it");
		return RC_LOADER;
	}
	snprintf(why, cap, "omcid could not check the profile (exit %d)%s%s", rc, err[0] ? ": " : "", err);
	return RC_FAIL;
}

struct staged {
	char dir[PATH_MAX], dev[PATH_MAX];
};

static void unstage(struct staged *g)
{
	if (g->dev[0]) unlink(g->dev);
	if (g->dir[0]) rmdir(g->dir);
	memset(g, 0, sizeof *g);
}

/* the export read, staged as the files that would be installed, judged by the loader, scanned; the plan made. 0, or an rc */
struct imported {
	char *text;
	u32 n;
	struct pf_imp imp;
	strbuf dev;
	char *devb;
	struct staged g;
	struct pf_needles s;
	bool resolve;   /* the plan: the loader's one-shot resolves the candidate (x->ans its answer) */
	char *ans;
};

/* x->text (malloc()ed, x->n bytes: x owns it from here) scanned, staged and judged by the loader. THE SCAN FIRST, over the file
 * as it came, by the one reading `scan FILE` uses (pf_scan_file: its paths name the fields): the reader's and the loader's
 * refusals name a member or quote a line of the file, so none is said before the scan has found no value of this unit in it */
static int prepare_text(struct imported *x)
{
	char why[600];
	struct pf_hit h;
	if (!gather(&x->s, why, sizeof why)) return done_err(RC_FAIL, "failed", NULL, "%s", why);
	if (!pf_scan_file(&x->s, x->text, x->n, &h)) return refuse_scan(&h, &x->s, false);
	x->devb = malloc(PF_DEVICE_MAX + 1);
	if (!x->devb) return done_err(RC_FAIL, "failed", NULL, "out of memory");
	sb_init(&x->dev, x->devb, PF_DEVICE_MAX + 1);
	if (pf_import_read(x->text, x->n, &x->imp, &x->dev, why, sizeof why))
		return done_err(RC_LOADER, "refused", NULL, "%s", why);
	/* the staged file: exactly the bytes that get installed */
	snprintf(x->g.dir, sizeof x->g.dir, "%s/tmp/omng_profile.XXXXXX", root());
	if (!mkdtemp(x->g.dir)) {
		x->g.dir[0] = 0;
		return done_err(RC_FAIL, "failed", NULL, "no temporary directory for the profile");
	}
	snprintf(x->g.dev, sizeof x->g.dev, "%s/%s.json", x->g.dir, x->imp.name);
	if (io_replace_file(x->g.dev, sb_str(&x->dev), x->dev.len, 0600) < 0)
		return done_err(RC_FAIL, "failed", NULL, "the profile cannot be staged in %s", x->g.dir);
	int r = loader(x->g.dev, x->resolve, &x->ans, why, sizeof why);
	if (r) return done_err(r, r == RC_LOADER ? "refused" : "failed", NULL, "%s", why);
	return 0;
}

static int prepare(const char *file, bool resolve, struct imported *x)
{
	int e = 0;
	memset(x, 0, sizeof *x);
	x->resolve = resolve;
	x->text = slurp(file, PF_FILE_MAX, &x->n, &e);
	bool big = e == -EFBIG;
	if (!x->text)
		return done_err(big ? RC_LOADER : RC_FAIL, big ? "refused" : "failed", NULL, big ?
				"%s is larger than a profile may be (%u KiB)" : "%s cannot be read", file, PF_FILE_MAX / 1024u);
	return prepare_text(x);
}

static void release(struct imported *x)
{
	unstage(&x->g);
	free(x->text);
	free(x->devb);
	free(x->ans);
}

/* the profile installed (its one file); *was = that very profile was installed already */
static int install(struct imported *x, bool *was, bool replace)
{
	char why[400];
	int fd = lock_take();
	if (fd < 0) return done_err(RC_FAIL, "busy", NULL, "another profile installation is running");
	bool same = false;
	u32 n = installed(x->imp.name, &same);
	int rc = RC_OK;
	char dst[PATH_MAX];
	snprintf(dst, sizeof dst, "%s/%s.json", rp(OMNG_MODELS_DIR), x->imp.name);
	*was = false;
	if (same) {
		u32 l = 0;
		char *cur = slurp(dst, PF_DEVICE_MAX, &l, NULL);
		bool eq = cur && l == x->dev.len && !memcmp(cur, sb_str(&x->dev), l);
		free(cur);
		if (eq) {
			*was = true;
			goto end;
		}
		if (!replace) {
			rc = done_err(RC_LOADER, "refused", NULL, "a different profile named %s is installed already: remove it first "
				      "(omng profile remove %s)", x->imp.name, x->imp.name);
			goto end;
		}
	}
	if (!same && n >= PF_LOCAL_MAX) {
		rc = done_err(RC_LOADER, "refused", NULL, "%u profiles are installed already, the most there may be: remove one first "
			      "(omng profile list)", n);
		goto end;
	}
	snprintf(why, sizeof why, "%s", rp(OMNG_MODELS_DIR));
	if (mkdir_p(why, 0755) < 0) {
		rc = done_err(RC_FAIL, "failed", NULL, "%s cannot be made", why);
		goto end;
	}
	if (io_replace_file(dst, sb_str(&x->dev), x->dev.len, 0644) < 0) {
		unlink(dst);
		rc = done_err(RC_FAIL, "failed", NULL, "the profile cannot be written to %s (flash full?)", rp(OMNG_MODELS_DIR));
	}
end:
	close(fd);
	return rc;
}

static const char *journal_code(const char *code)
{
	static const char *const PASS[] = { "experiment-open", "attempt-limit", "busy" };
	for (u32 i = 0; i < ARRAY_LEN(PASS); i++)
		if (!strcmp(code, PASS[i]))
			return PASS[i];
	return "trial-failed";
}

static int trial(struct imported *x, const char *file)
{
	static char out[16384];
	char abs[PATH_MAX], note[96], prog[PATH_MAX];
	const char *av[16];
	u32 ac = 0;
	const char *alt = getenv("OMNG_PROFILE_AGENT");
	if (!realpath(file, abs)) return done_err(RC_TRIAL, "trial-failed", NULL, "%s cannot be named by its full path", file);
	snprintf(prog, sizeof prog, "%s", rp(OMNG_AGENT_PROG));
	if (!alt && access(prog, R_OK))
		return done_err(RC_TRIAL, "no-trials", NULL, "this firmware has no trial mechanism: "
				"install the profile with --install-only and choose it on the page");
	if (alt) {
		av[ac++] = alt;
	} else {
		av[ac++] = OMNG_BIN_UCODE;
		av[ac++] = prog;
	}
	av[ac++] = "try";
	static char pw[PATH_MAX + 16];
	snprintf(pw, sizeof pw, "profile:%s", abs);
	av[ac++] = pw;
	snprintf(note, sizeof note, "import %s", x->imp.name);
	av[ac++] = "--keep-if-held";
	av[ac++] = "--note";
	av[ac++] = note;
	av[ac++] = "--json";
	av[ac] = NULL;
	int st = 0;
	long r = proc_capture_ex(av, (const char *const *)environ, PROC_NULL, out, sizeof out, 120000, &st, NULL);
	if (r < 0) return done_err(RC_TRIAL, "trial-failed", NULL, "the trial mechanism could not be run");
	struct jv d = jv_at(out, out + strlen(out)), v, t;
	bool ok = false;
	char err[400] = "", id[32] = "", code[32] = "";
	s64 rin = -1;
	if (!jv_is(d, '{') || !jv_get(d, "ok", &v) || !jv_bool(v, &ok))
		return done_err(RC_TRIAL, "trial-failed", NULL, "the trial mechanism gave no answer (exit %d)",
				WIFEXITED(st) ? WEXITSTATUS(st) : -1);
	(void)jv_get_str(d, "error", err, sizeof err);
	(void)jv_get_str(d, "id", id, sizeof id);
	(void)jv_get_str(d, "code", code, sizeof code);
	if (jv_get(d, "trial", &t)) rin = jv_get_s64(t, "revert_in_s", -1);
	if (!ok) {
		static char ex[600];
		strbuf sb;
		sb_init(&sb, ex, sizeof ex);
		sb_puts(&sb, ",\"experiment\":null,\"revert_in_s\":null,\"name\":");
		omng_json_str(&sb, x->imp.name);
		return done_err(RC_TRIAL, journal_code(code), sb_str(&sb), "the trial did not start: %s", err[0] ? err : "refused");
	}
	if (g_json) {
		static char b[1024];
		strbuf sb;
		sb_init(&sb, b, sizeof b);
		sb_puts(&sb, "{\"ok\":true,\"code\":\"trial\",\"name\":");
		omng_json_str(&sb, x->imp.name);
		sb_puts(&sb, ",\"experiment\":");
		if (id[0]) omng_json_str(&sb, id);
		else sb_puts(&sb, "null");
		sb_puts(&sb, ",\"revert_in_s\":");
		if (rin >= 0) sb_printf(&sb, "%lld", (long long)rin);
		else sb_puts(&sb, "null");
		sb_puts(&sb, ",\"error\":null}\n");
		io_write_str(1, sb_str(&sb));
	} else {
		dprintf(1, "the profile %s is installed and on trial (%s): it reverts by itself in %lld s, and is removed, unless the "
			"line then holds — omng agent status shows the trial\n", x->imp.name, id[0] ? id : "trial", (long long)rin);
	}
	return RC_OK;
}

/* the plan for a person (the same document, plain): what a trial does, then each override and each refused value, by the row's
 * name (PROFILE_FIELDS) */
static void plan_say(const char *pb, u32 n, const char *file)
{
	struct jv d = jv_at(pb, pb + n), list, x, v;
	struct jit it;
	char name[PF_NAME_MAX + 1] = "", label[160] = "";
	u32 k = 0;
	(void)jv_get_str(d, "name", name, sizeof name);
	(void)jv_get_str(d, "label", label, sizeof label);
	dprintf(1, "a trial of %s%s%s%s installs it and makes it the model to use; no other setting changes\n", name,
		label[0] ? " (" : "", label, label[0] ? ")" : "");
	if (jv_get(d, "overrides", &list) && jit_start(list, &it))
		while (jit_next(&it, NULL, &x)) {
			char id[32] = "", ov[128] = "", mv[128] = "";
			const struct profile_field *f;
			(void)jv_get_str(x, "id", id, sizeof id);
			(void)jv_get_str(x, "owner.value", ov, sizeof ov);
			bool none = !jv_get_str(x, "model.value", mv, sizeof mv);
			f = profile_field_find(id);
			dprintf(1, "  %s: this module's own %s replaces the model's %s\n", f && f->name ? f->name : id, ov,
				none ? "(it states none)" : mv);
			k++;
		}
	if (jv_get(d, "checks", &list) && jit_start(list, &it))
		while (jit_next(&it, NULL, &x)) {
			char uci[64] = "", why[200] = "";
			bool ok = true;
			if (jv_get(x, "ok", &v) && jv_bool(v, &ok) && !ok) {
				(void)jv_get_str(x, "uci", uci, sizeof uci);
				(void)jv_get_str(x, "why", why, sizeof why);
				dprintf(1, "  %s is not used (%s): the model's value applies\n", uci, why);
			}
		}
	if (!k) dprintf(1, "  none of this module's own values replaces the model's\n");
	dprintf(1, "the plan in full: omng profile import %s --plan --json\n", file);
}

static int cmd_import(const char *file, bool plan, bool only, bool replace)
{
	struct imported x;
	int rc = prepare(file, plan, &x);
	if (rc) {
		release(&x);
		return rc;
	}
	if (plan) {
		char *pb = malloc(64 * 1024);
		strbuf sb;
		char why[400];
		if (!pb) {
			release(&x);
			return done_err(RC_FAIL, "failed", NULL, "out of memory");
		}
		sb_init(&sb, pb, 64 * 1024);
		if (pf_plan(&x.imp, jv_at(x.ans, x.ans + strlen(x.ans)), &sb, why, sizeof why))
			rc = done_err(RC_FAIL, "failed", NULL, "%s", why);
		else if (g_json)
			io_write_all(1, sb_str(&sb), sb.len);
		else
			plan_say(pb, sb.len, file);
		free(pb);
		release(&x);
		return rc;
	}
	if (only) {
		bool was = false;
		rc = install(&x, &was, replace);
		if (!rc) {
			if (g_json) {
				dprintf(1, "{\"ok\":true,\"code\":\"%s\",\"name\":\"%s\",\"file\":\"%s/%s.json\"}\n", was ? "unchanged" : "installed",
					x.imp.name, OMNG_MODELS_DIR, x.imp.name);
			} else {
				dprintf(1, "the profile %s is %s %s (the line does not change until it is chosen)\n", x.imp.name,
					was ? "already installed in" : "installed in", OMNG_MODELS_DIR);
			}
		}
		release(&x);
		return rc;
	}
	rc = trial(&x, file);
	release(&x);
	return rc;
}

/* ------------------------------------------------------------------------------------------------------------ try */
/* a draft of the identity options (omng_draft.h) tried through the journal; the journal's own --json reply is the answer */
static int cmd_try(const char *file, bool dry, bool iu)
{
	static struct omng_draft d;
	static char wbuf[64 * 1024], out[16384];
	static const char *av[256];
	char why[400], prog[PATH_MAX];
	const char *alt = getenv("OMNG_PROFILE_AGENT");
	u32 n = 0, ac = 0;
	int e = 0;
	char *text = slurp(file, OMNG_DRAFT_TEXT_MAX, &n, &e);
	bool big = e == -EFBIG;
	if (!text)
		return done_err(big ? RC_LOADER : RC_FAIL, big ? "refused" : "failed", NULL, big ?
				"%s is larger than a draft may be (%u bytes)" : "%s cannot be read", file, OMNG_DRAFT_TEXT_MAX);
	int pr = omng_draft_parse(text, n, &d, why, sizeof why);
	free(text);
	if (pr) return done_err(RC_LOADER, "refused", NULL, "%s", why);
	if (!d.n) return done_err(RC_LOADER, "refused", NULL, "the draft names no option: there is nothing to try");
	/* a custom profile's keys: the section the draft's own, else the saved, gpon.onu.persona names (as omcid's preview judges
	 * them, omcid_config.c omcid_cfg_resolve_draft) — before the journal writes anything */
	if (omng_draft_section(&d, opt_get(NULL, "gpon.onu.persona"), why, sizeof why))
		return done_err(RC_LOADER, "refused", NULL, "%s", why);
	snprintf(prog, sizeof prog, "%s", rp(OMNG_AGENT_PROG));
	if (!alt && access(prog, R_OK))
		return done_err(RC_TRIAL, "no-trials", NULL, "this firmware has no trial mechanism: "
				"save the changes instead");
	if (alt) {
		av[ac++] = alt;
	} else {
		av[ac++] = OMNG_BIN_UCODE;
		av[ac++] = prog;
	}
	av[ac++] = "try";
	int nw = omng_draft_words(&d, wbuf, sizeof wbuf, av + ac, (u32)ARRAY_LEN(av) - ac - 8u);
	if (nw < 0) return done_err(RC_FAIL, "failed", NULL, "the draft's changes do not fit the trial's command line");
	ac += (u32)nw;
	av[ac++] = "--keep-if-held";
	av[ac++] = "--note";
	av[ac++] = "the ONT profile page";
	if (dry) av[ac++] = "--dry-run";
	if (iu) av[ac++] = "--i-understand";
	av[ac++] = "--json";
	av[ac] = NULL;
	int st = 0;
	long r = proc_capture_ex(av, (const char *const *)environ, PROC_NULL, out, sizeof out, 120000, &st, NULL);
	if (r < 0) return done_err(RC_TRIAL, "trial-failed", NULL, "the trial mechanism could not be run");
	struct jv rep_doc = jv_at(out, out + strlen(out)), v;
	bool ok = false;
	char err[400] = "";
	if (!jv_is(rep_doc, '{') || !jv_get(rep_doc, "ok", &v) || !jv_bool(v, &ok))
		return done_err(RC_TRIAL, "trial-failed", NULL, "the trial mechanism gave no answer (exit %d)",
				WIFEXITED(st) ? WEXITSTATUS(st) : -1);
	(void)jv_get_str(rep_doc, "error", err, sizeof err);
	if (g_json) {
		/* the journal's reply as it is: one line */
		size_t l = strcspn(out, "\n");
		(void)io_write_all(1, out, (u32)l);
		io_write_str(1, "\n");
	} else if (ok) {
		char id[32] = "";
		(void)jv_get_str(rep_doc, "id", id, sizeof id);
		if (dry)
			dprintf(1, "the trial would make these changes; nothing was changed (omng profile try %s --json shows the costs)\n", file);
		else
			dprintf(1, "the changes are on trial (%s): they revert by themselves unless the line then holds — omng agent status "
				"shows the trial\n", id[0] ? id : "trial");
	}
	if (!ok) {
		if (!g_json) dprintf(2, "profile: the trial did not start: %s\n", err[0] ? err : "refused");
		return RC_TRIAL;
	}
	return RC_OK;
}

/* ------------------------------------------------------------------------------------------------------------ list / remove */
/* what names the installed model NAME: gpon.onu.persona, and each custom profile section's base (gpon.u_NAME.base) — into json
 * (a JSON array) and text ("A and B"); the count, or -1 when the module's settings cannot be read */
static int named_by(const char *name, strbuf *json, char *text, u32 cap)
{
	const char *p;
	int k = 0;
	strbuf tx;
	gpon_load();
	if (g_gpon_rc) return -1;
	sb_init(&tx, text, cap);
	sb_putc(json, '[');
	if ((p = opt_get(NULL, "gpon.onu.persona")) && str_eq(p, name)) {
		sb_puts(json, "\"gpon.onu.persona\"");
		sb_puts(&tx, "gpon.onu.persona");
		k++;
	}
	for (const ucf_sec *s = g_gpon.secs; s; s = s->next) {
		const ucf_opt *o;
		if (!s->name || !gk_profile_section(s->name, strlen(s->name))) continue;
		if (!(o = ucf_find_opt(s, "base")) || o->is_list || !o->vals || !str_eq(o->vals->v, name)) continue;
		if (k) sb_putc(json, ',');
		sb_printf(json, "\"gpon.%s.base\"", s->name);
		sb_printf(&tx, "%sgpon.%s.base", k ? " and " : "", s->name);
		k++;
	}
	sb_putc(json, ']');
	return k;
}

static int cmd_list(void)
{
	char *omd = NULL;
	struct jv pd = doc_of(&omd, OMNG_PERSONA_DOC), local = { NULL, 0 };
	if (pd.n) (void)jv_get(pd, "persona.library.local", &local);
	static char b[16384];
	strbuf sb;
	sb_init(&sb, b, sizeof b);
	sb_printf(&sb, "{\"ok\":true,\"code\":\"listed\",\"max\":%u,\"profiles\":[", PF_LOCAL_MAX);
	DIR *d = opendir(rp(OMNG_MODELS_DIR));
	u32 k = 0;
	if (!g_json) dprintf(1, "the installed profiles (%s, at most %u):\n", OMNG_MODELS_DIR, PF_LOCAL_MAX);
	if (d) {
		struct dirent *e;
		while ((e = readdir(d))) {
			size_t l = strlen(e->d_name);
			if (l < 8 || strncmp(e->d_name, "x_", 2) || strcmp(e->d_name + l - 5, ".json")) continue;
			char name[PF_NAME_MAX + 8], p[PATH_MAX], label[160] = "", grade[24] = "", lerr[200] = "", nb[512], nt[512];
			strbuf nj;
			snprintf(name, sizeof name, "%.*s", (int)(l - 5), e->d_name);
			snprintf(p, sizeof p, "%s/%s", rp(OMNG_MODELS_DIR), e->d_name);
			u32 n = 0;
			char *t = slurp(p, PF_DEVICE_MAX, &n, NULL);
			if (t) {
				(void)jv_get_str(jv_at(t, t + n), "device.label", label, sizeof label);
				(void)jv_get_str(jv_at(t, t + n), "device.evidence", grade, sizeof grade);
			}
			free(t);
			sb_init(&nj, nb, sizeof nb);
			nt[0] = 0;
			int nn = named_by(name, &nj, nt, sizeof nt);
			int loaded = -1;
			struct jit it;
			struct jv x, v;
			if (local.n && jit_start(local, &it))
				while (jit_next(&it, NULL, &x)) {
					char nm[64];
					bool lb = false;
					if (jv_get_str(x, "file", nm, sizeof nm) && str_eq(nm, e->d_name) && jv_get(x, "loaded", &v) &&
					    jv_bool(v, &lb)) {
						loaded = lb;
						(void)jv_get_str(x, "error", lerr, sizeof lerr);
					}
				}
			sb_puts(&sb, k++ ? ",{\"name\":" : "{\"name\":");
			omng_json_str(&sb, name);
			sb_puts(&sb, ",\"label\":");
			if (label[0]) omng_json_str(&sb, label);
			else sb_puts(&sb, "null");
			sb_puts(&sb, ",\"grade\":");
			if (grade[0]) omng_json_str(&sb, grade);
			else sb_puts(&sb, "null");
			sb_puts(&sb, ",\"named_by\":");
			sb_puts(&sb, nn >= 0 ? sb_str(&nj) : "null");
			sb_printf(&sb, ",\"loaded\":%s,\"error\":", loaded < 0 ? "null" : loaded ? "true" : "false");
			if (lerr[0]) omng_json_str(&sb, lerr);
			else sb_puts(&sb, "null");
			sb_putc(&sb, '}');
			if (!g_json)
				/* (custom): its label may be the shipped model's it was made from */
				dprintf(1, "  %-24s %s (custom)%s%s%s%s\n", name, label[0] ? label : "(no label)", nn > 0 ? " — used by " : "",
					nn > 0 ? nt : "", loaded == 0 ? " — omcid does not load it: " : "", loaded == 0 ? lerr : "");
		}
		closedir(d);
	}
	sb_puts(&sb, "]}\n");
	free(omd);
	if (g_json) io_write_str(1, sb_str(&sb));
	else if (!k) dprintf(1, "  none\n");
	return RC_OK;
}

static int cmd_remove(const char *name)
{
	char nb[512], nt[512];
	strbuf nj;
	if (!pf_name_ok(name)) return bad("an installed profile's name is x_ and up to 38 of a-z, 0-9 and _, not", name);
	sb_init(&nj, nb, sizeof nb);
	int nn = named_by(name, &nj, nt, sizeof nt);
	if (nn < 0)
		return done_err(RC_FAIL, "failed", NULL, "the module's settings (/etc/config/gpon) cannot be read: whether a setting uses "
				"%s is not known", name);
	if (nn > 0) {
		static char ex[600];
		strbuf sb;
		sb_init(&sb, ex, sizeof ex);
		sb_puts(&sb, ",\"named_by\":");
		sb_puts(&sb, sb_str(&nj));
		return done_err(RC_LOADER, "in-use", sb_str(&sb), "%s is in use by %s: choose another model there first", name, nt);
	}
	int fd = lock_take();
	if (fd < 0) return done_err(RC_FAIL, "busy", NULL, "another profile installation is running");
	char p[PATH_MAX];
	snprintf(p, sizeof p, "%s/%s.json", rp(OMNG_MODELS_DIR), name);
	bool had = !access(p, F_OK);
	int e1 = unlink(p) && errno != ENOENT ? -errno : 0;
	close(fd);
	if (e1)
		return done_err(RC_FAIL, "failed", NULL, "%s cannot be removed: %s", name, strerror(-e1));
	if (g_json) dprintf(1, "{\"ok\":true,\"code\":\"%s\",\"name\":\"%s\"}\n", had ? "removed" : "absent", name);
	else dprintf(1, "%s %s\n", name, had ? "is removed" : "is not installed: nothing to remove");
	return RC_OK;
}

/* ------------------------------------------------------------------------------------------------------------ main */
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	const char *verb = argc > 1 ? argv[1] : NULL;
	if (verb && (str_eq(verb, "--help") || str_eq(verb, "-h") || str_eq(verb, "help"))) return usage_fd(1);
	if (!verb) {
		io_write_str(2, "profile: a command is needed: export, scan, import, doc, list, remove or try\n");
		return usage_fd(2);
	}
	bool is_export = str_eq(verb, "export"), is_scan = str_eq(verb, "scan"), is_import = str_eq(verb, "import"),
	     is_list = str_eq(verb, "list"), is_remove = str_eq(verb, "remove"), is_try = str_eq(verb, "try"),
	     is_doc = str_eq(verb, "doc");
	if (!is_export && !is_scan && !is_import && !is_list && !is_remove && !is_try && !is_doc)
		return bad(verb[0] == '-' ? "a command first, not" : "unknown command", verb);
	const char *out = NULL, *op = NULL, *cc = NULL, *arg = NULL;
	bool plan = false, only = false, dry = false, iu = false, replace = false;
	for (int i = 2; i < argc; i++) {
		const char *a = argv[i];
		if (str_eq(a, "--json")) g_json = true;
		else if (str_eq(a, "--help") || str_eq(a, "-h")) return usage_fd(1);
		else if (is_export && str_eq(a, "--out") && i + 1 < argc) out = argv[++i];
		else if (is_export && str_eq(a, "--operator") && i + 1 < argc) op = argv[++i];
		else if (is_export && str_eq(a, "--country") && i + 1 < argc) cc = argv[++i];
		else if (is_import && str_eq(a, "--plan")) plan = true;
		else if (is_import && str_eq(a, "--install-only")) only = true;
		else if (is_import && str_eq(a, "--replace")) replace = true;
		else if (is_try && str_eq(a, "--dry-run")) dry = true;
		else if (is_try && str_eq(a, "--i-understand")) iu = true;
		else if (a[0] == '-') return bad("unknown option here (or it needs a value)", a);
		else if (!arg && (is_scan || is_import || is_remove || is_try || is_doc)) arg = a;
		else return bad("unexpected argument", a);
	}
	if (plan && only) return bad("--plan and --install-only exclude each other", "--install-only");
	if (replace && !only) return bad("--replace goes with --install-only", "--replace");
	if ((is_scan || is_import || is_try) && !arg) return bad("a FILE is needed after", verb);
	if ((is_remove || is_doc) && !arg) return bad("a NAME is needed after", verb);
	if (is_doc) return cmd_doc(arg);
	if (is_export) return cmd_export(out, op, cc);
	if (is_scan) return cmd_scan(arg);
	if (is_import) return cmd_import(arg, plan, only, replace);
	if (is_list) return cmd_list();
	if (is_try) return cmd_try(arg, dry, iu);
	return cmd_remove(arg);
}
