/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_unitsnap.c — see omng_unitsnap.h. PURE above the #if (host tests compile it), SYS (MIPS) below. */
#include "omng_bootjob.h"
#include "omng_unitsnap.h"
#include "uenv/uenv.h"
#include "sha256/sha256.h"
#include "co_goi.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>

struct ue_name { const char *name; u8 cls; };
static const struct ue_name UE_NAMES[] = {
	/* boot control and slot state */
	{ "bootcmd", UE_C_BOOT }, { "flash_flash", UE_C_BOOT }, { "select_image", UE_C_BOOT }, { "boot_image", UE_C_BOOT },
	{ "boot_image0", UE_C_BOOT }, { "boot_image1", UE_C_BOOT }, { "boot_image_err", UE_C_BOOT },
	{ "kernel0_from_sf", UE_C_BOOT }, { "kernel1_from_sf", UE_C_BOOT }, { "kernel0_from_sf_std", UE_C_BOOT },
	{ "kernel1_from_sf_std", UE_C_BOOT }, { "kernel0_offs", UE_C_BOOT }, { "kernel1_offs", UE_C_BOOT },
	{ "image0_addr", UE_C_BOOT }, { "image1_addr", UE_C_BOOT }, { "ram_addr", UE_C_BOOT }, { "magic_addr", UE_C_BOOT },
	{ "magic_val", UE_C_BOOT }, { "act_img_addr", UE_C_BOOT }, { "max_kernel_size", UE_C_BOOT }, { "addip", UE_C_BOOT },
	{ "addmtdparts0", UE_C_BOOT }, { "addmtdparts1", UE_C_BOOT }, { "machtype", UE_C_BOOT }, { "committed_image", UE_C_BOOT },
	{ "image0_is_valid", UE_C_BOOT }, { "image1_is_valid", UE_C_BOOT }, { "preboot", UE_C_BOOT }, { "stdin", UE_C_BOOT },
	{ "stdout", UE_C_BOOT }, { "stderr", UE_C_BOOT }, { "ethact", UE_C_BOOT }, { "ethprime", UE_C_BOOT }, { "ver", UE_C_BOOT },
	{ "env_offs", UE_C_BOOT }, { "env_offs_redund", UE_C_BOOT }, { "image0_version", UE_C_BOOT },
	{ "image1_version", UE_C_BOOT }, { "next_active", UE_C_BOOT },
	/* the U-Boot page's user rows (not slot state) */
	{ "bootdelay", UE_C_UBOOT_USER }, { "baudrate", UE_C_UBOOT_USER }, { "flashargs", UE_C_UBOOT_USER },
	{ "addmisc", UE_C_UBOOT_USER },
	/* U-Boot maintenance / info */
	{ "image_name", UE_C_UBOOT_INFO }, { "load_kernel", UE_C_UBOOT_INFO }, { "load_uboot", UE_C_UBOOT_INFO },
	{ "save_uboot", UE_C_UBOOT_INFO }, { "update_uboot", UE_C_UBOOT_INFO }, { "reset_uboot_env", UE_C_UBOOT_INFO },
	{ "update_image0", UE_C_UBOOT_INFO }, { "update_image1", UE_C_UBOOT_INFO }, { "update_openwrt", UE_C_UBOOT_INFO },
	{ "net_nfs", UE_C_UBOOT_INFO }, { "nfsargs", UE_C_UBOOT_INFO }, { "nfsoptions", UE_C_UBOOT_INFO },
	{ "serverip", UE_C_UBOOT_INFO }, { "fileaddr", UE_C_UBOOT_INFO }, { "filesize", UE_C_UBOOT_INFO },
	{ "gphy0_phyaddr", UE_C_UBOOT_INFO }, { "gphy1_phyaddr", UE_C_UBOOT_INFO },
	/* factory hardware: this unit's own, never crosses units */
	{ "ethaddr", UE_C_FACTORY }, { "goi_config", UE_C_FACTORY }, { "goi_calibrated", UE_C_FACTORY },
	{ "sfp_a0_low_128", UE_C_FACTORY }, { "gSerial", UE_C_FACTORY }, { "tx_fault_pin", UE_C_FACTORY },
	{ "temp_slope", UE_C_FACTORY }, { "temp_offset", UE_C_FACTORY }, { "serial#", UE_C_FACTORY }, { "flash_bad", UE_C_FACTORY },
	/* the GPON identity as the env holds it */
	{ "nSerial", UE_C_IDENTITY }, { "nPassword", UE_C_IDENTITY }, { "omci_loid", UE_C_IDENTITY },
	{ "omci_lpwd", UE_C_IDENTITY }, { "sfp_a2_info", UE_C_IDENTITY },
	{ "nOntVersion", UE_C_ANCHOR }, { "nOmcidVersion", UE_C_ANCHOR },
	{ "ipaddr", UE_C_LCT }, { "netmask", UE_C_LCT }, { "gatewayip", UE_C_LCT },
	{ "asc0", UE_C_CONSOLE }, { "asc", UE_C_CONSOLE },
	{ "mib_file", UE_C_SETTING }, { "omci_iop_mask", UE_C_SETTING }, { "olt_type", UE_C_SETTING },
	{ "sgmii_mode", UE_C_SETTING }, { "bertEnable", UE_C_SETTING }, { "gDtiaGentEnable", UE_C_SETTING },
	{ "is1PPS_mode", UE_C_SETTING }, { "isTod_init", UE_C_SETTING }, { "sfp_i2c_addr_eeprom_0", UE_C_SETTING },
	{ "sfp_i2c_addr_eeprom_1", UE_C_SETTING },
	/* counters and runtime state (not in the snapshot) */
	{ "rebootcause", UE_C_RUNTIME }, { "reboottry", UE_C_RUNTIME }, { "omcidreboot", UE_C_RUNTIME },
	{ "ploam_emergency_stop_state", UE_C_RUNTIME }, { "nDyingGaspEnable", UE_C_RUNTIME },
	{ OMNG_BOOTJOB_RESET, UE_C_RUNTIME }, { "pp_start", UE_C_RUNTIME },
	/* what mod_sfp_i2c serves before the boot's load — derived (the EEPROM monitor rewrites it when what the module
	 * serves changes): never in a backup, deleted by a reset (the next start writes it again) */
	{ "sfp_snapshot", UE_C_RUNTIME },
	/* vendor leftovers */
	{ "swlog_0", UE_C_LEFTOVER }, { "recordPointer", UE_C_LEFTOVER }, { "ssh_username", UE_C_LEFTOVER },
	{ "ssh_password", UE_C_LEFTOVER }, { "ssh_public_key", UE_C_LEFTOVER },
};

u8 ue_class_of(const char *name)
{
	for (u32 i = 0; i < ARRAY_LEN(UE_NAMES); i++)
		if (str_eq(UE_NAMES[i].name, name)) return UE_NAMES[i].cls;
	return UE_C_UNKNOWN;
}

const char *ue_class_name(u8 c)
{
	static const char *const n[UE_C_N] = { "unknown", "boot", "uboot_info", "uboot_user", "factory", "identity", "anchor",
					       "lct", "console", "setting", "runtime", "leftover" };
	return c < UE_C_N ? n[c] : "?";
}

const char *ue_env_get(const u8 *data, u32 dlen, const char *name)
{
	return uenv_get(data, dlen, name);
}

/* ================================================================================================ the chip */

int ue_uid_parse(const char *text, char *hex, u32 cap)
{
	const char *p = text, *e;
	while (*p == ' ' || *p == '\t') p++;
	e = p;
	while (hex_digit(*e) >= 0) e++;
	u32 n = (u32)(e - p);
	for (const char *q = e; *q; q++)
		if (*q != '\n' && *q != ' ' && *q != '\r' && *q != '\t') return -1;
	if (n < 2 || n > 32 || n % 2 || n + 1 > cap) return -1;
	for (u32 i = 0; i < n; i++) hex[i] = (p[i] >= 'A' && p[i] <= 'F') ? (char)(p[i] - 'A' + 'a') : p[i];
	hex[n] = 0;
	return (int)(n * 4);
}

static int hex_bytes(const char *hex, u8 *out, u32 cap)
{
	u32 n = (u32)strlen(hex);
	if (!n || n % 2 || n / 2 > cap) return -1;
	for (u32 i = 0; i < n / 2; i++) {
		int a = hex_digit(hex[2 * i]), b = hex_digit(hex[2 * i + 1]);
		if (a < 0 || b < 0) return -1;
		out[i] = (u8)(a << 4 | b);
	}
	return (int)(n / 2);
}

int ue_chip_compute(struct ue_chip *c, const char *uid_hex, const u8 salt[UE_SALT_LEN])
{
	u8 id[16];
	int n = hex_bytes(uid_hex, id, sizeof id);
	memset(c, 0, sizeof *c);
	if (n < 1) return -1;
	struct sha256 h;
	memcpy(c->salt, salt, UE_SALT_LEN);
	sha256_init(&h);
	sha256_update(&h, c->salt, UE_SALT_LEN);
	sha256_update(&h, id, (size_t)n);
	sha256_final(&h, c->hash);
	c->bits = (u32)n * 8;
	c->known = true;
	memset(id, 0, sizeof id);
	return 0;
}

int ue_chip_match(const struct ue_chip *stored, const char *uid_hex)
{
	struct ue_chip now;
	if (!stored || !stored->known || !uid_hex || !uid_hex[0]) return -1;
	if (ue_chip_compute(&now, uid_hex, stored->salt)) return -1;
	return now.bits == stored->bits && !memcmp(now.hash, stored->hash, sizeof now.hash);
}

/* ================================================================================================ build */
/* a name the "name value" line form can carry, and fw_setenv -s reads back as that name */
static bool name_ok(const char *n, u32 len)
{
	if (!len || n[0] == '#') return false;
	for (u32 i = 0; i < len; i++) {
		u8 c = (u8)n[i];
		if (c <= 0x20 || c == 0x7f || c == '=') return false;
	}
	return true;
}

static bool value_ok(const char *v)
{
	for (; *v; v++)
		if (*v == '\n') return false;
	return true;
}

struct ent { const char *e; u32 nlen; };
static int ent_cmp(const void *a, const void *b)
{
	const struct ent *x = a, *y = b;
	u32 m = MIN(x->nlen, y->nlen);
	int r = memcmp(x->e, y->e, m);
	return r ? r : (x->nlen < y->nlen ? -1 : x->nlen > y->nlen ? 1 : 0);
}

#define GOI "goi_config"
#define KEPT_LINE "# kept " GOI " "

/* v is a calibration archive that unpacks; its etc/config/goi_config in *m (inside g) */
static bool goi_open(struct co_goi *g, const char *v, const struct co_goi_member **m)
{
	char wb[120];
	strbuf why;
	sb_init(&why, wb, sizeof wb);
	if (!v || co_goi_unpack(g, v, &why)) return false;
	*m = co_goi_find(g, CO_GOI_REQUIRED);
	return *m != NULL;
}

int ue_snap_calib(struct ue_snap_calib *k, char *text, u32 len, const char *now, bool same_chip)
{
	const char *cand[UE_SNAP_KEPT_MAX + 1];
	char *last = NULL;
	const u32 kl = sizeof KEPT_LINE - 1, bl = sizeof GOI;        /* (bl: the name and the blank after it) */
	u32 nc = 0;
	memset(k, 0, sizeof *k);
	if (!text) return 0;
	for (char *p = text, *end = text + len, *e; p < end && (e = memchr(p, '\n', (size_t)(end - p))) != NULL; p = e + 1) {
		*e = 0;
		if (nc < UE_SNAP_KEPT_MAX && !strncmp(p, KEPT_LINE, kl)) cand[nc++] = p + kl;
		else if (!strncmp(p, GOI " ", bl)) last = p + bl;
	}
	if (now && !now[0]) now = NULL;
	if (last && !str_eq(last, now)) cand[nc++] = last;
	if (!nc) return 0;
	struct co_goi *g = malloc(2 * sizeof *g);
	if (!g) return -ENOMEM;
	for (u32 i = 0; i < nc; i++) {
		const struct co_goi_member *a, *b;
		if (!goi_open(&g[0], cand[i], &a)) continue;
		if (!now && same_chip && cand[i] == last) {
			last[-1] = '=';
			k->carry = last - bl;
			continue;
		}
		bool known = goi_open(&g[1], now, &b) && a->size == b->size && !memcmp(a->data, b->data, a->size);
		for (u32 j = 0; j < k->n && !known; j++)
			known = goi_open(&g[1], k->kept[j], &b) && a->size == b->size && !memcmp(a->data, b->data, a->size);
		if (!known && k->n < UE_SNAP_KEPT_MAX) k->kept[k->n++] = cand[i];
	}
	explicit_bzero(g, 2 * sizeof *g);
	free(g);
	return 0;
}

int ue_snap_build(strbuf *out, const u8 *data, u32 dlen, const struct ue_chip *chip, const char *image,
		  const struct ue_snap_calib *kept)
{
	/* heap, not static: a long-lived writer (the sfp_i2c daemon runs the write-through) must not keep ~100 KiB resident */
	struct ent *ents = malloc(UE_SNAP_VARS_MAX * sizeof *ents);
	char (*skipped)[64] = malloc(UE_SNAP_VARS_MAX * sizeof *skipped);
	char *body = malloc(UE_SNAP_MAX);
	int r = 0;
	u32 n = 0, ns = 0;
	if (!ents || !skipped || !body) { r = -ENOMEM; goto out; }
	for (const char *e = uenv_next(data, dlen, NULL); e; e = uenv_next(data, dlen, e)) {
		const char *eq = strchr(e, '=');
		if (!eq) continue;                                  /* U-Boot's own envmatch never finds such an entry */
		u32 nl = (u32)(eq - e);
		char nm[128];
		bool carry = nl < sizeof nm && name_ok(e, nl) && value_ok(eq + 1);
		if (nl < sizeof nm) {
			memcpy(nm, e, nl);
			nm[nl] = 0;
			if (uenv_get(data, dlen, nm) != eq + 1) continue;  /* a later duplicate: every reader sees the first */
			if (!ue_class_in_snapshot(ue_class_of(nm))) continue;
		}
		if (!carry) {
			if (ns < UE_SNAP_VARS_MAX) {
				u32 k = 0;
				for (const char *q = e; q < eq && k + 1 < sizeof skipped[0]; q++)
					skipped[ns][k++] = ((u8)*q > 0x20 && (u8)*q < 0x7f) ? *q : '?';
				skipped[ns++][k] = 0;
			}
			continue;
		}
		if (n == UE_SNAP_VARS_MAX) { r = -E2BIG; goto out; }
		ents[n].e = e;
		ents[n++].nlen = nl;
	}
	if (kept && kept->carry && n < UE_SNAP_VARS_MAX) {
		ents[n].e = kept->carry;
		ents[n++].nlen = sizeof GOI - 1;
	}
	qsort(ents, n, sizeof ents[0], ent_cmp);
	/* the body first (its hash goes into the header) */
	strbuf b;
	sb_init(&b, body, UE_SNAP_MAX);
	for (u32 i = 0; i < n; i++) {
		sb_putn(&b, ents[i].e, ents[i].nlen);
		sb_putc(&b, ' ');
		sb_puts(&b, ents[i].e + ents[i].nlen + 1);
		sb_putc(&b, '\n');
	}
	if (!sb_ok(&b)) { r = -ENOBUFS; goto out; }
	u8 h[32];
	struct sha256 c;
	sha256_init(&c);
	sha256_update(&c, body, b.len);
	sha256_final(&c, h);
	sb_puts(out, UE_SNAP_MAGIC "\n# image ");
	sb_puts(out, image && image[0] ? image : "?");
	sb_putc(out, '\n');
	if (chip && chip->known) {
		sb_printf(out, "# chip %u ", chip->bits);
		sb_puthex(out, chip->salt, UE_SALT_LEN);
		sb_putc(out, ' ');
		sb_puthex(out, chip->hash, sizeof chip->hash);
		sb_putc(out, '\n');
	} else {
		sb_puts(out, "# chip none\n");
	}
	for (u32 i = 0; i < ns; i++) sb_printf(out, "# skipped %s\n", skipped[i]);
	for (u32 i = 0; kept && i < kept->n; i++) sb_printf(out, KEPT_LINE "%s\n", kept->kept[i]);
	sb_printf(out, "# vars %u\n# sha256 ", n);
	sb_puthex(out, h, sizeof h);
	sb_putc(out, '\n');
	sb_putn(out, body, b.len);
	if (!sb_ok(out)) r = -ENOBUFS;
out:
	free(ents);
	free(skipped);
	if (body) explicit_bzero(body, UE_SNAP_MAX);   /* it held credentials */
	free(body);
	return r;
}

/* ================================================================================================ parse */
static bool chip_from_line(const char *l, u32 len, struct ue_chip *c)
{
	/* "# chip <bits> <32 hex> <64 hex>" */
	char t[160];
	memset(c, 0, sizeof *c);
	if (len >= sizeof t) return false;
	memcpy(t, l, len);
	t[len] = 0;
	char salt[40], hash[72];
	unsigned bits;
	char tail;
	if (sscanf(t, "# chip %u %39s %71s %c", &bits, salt, hash, &tail) != 3) return false;
	if (strlen(salt) != 2 * UE_SALT_LEN || strlen(hash) != 64 || !bits || bits > 128 || bits % 8) return false;
	if (hex_bytes(salt, c->salt, UE_SALT_LEN) != (int)UE_SALT_LEN || hex_bytes(hash, c->hash, 32) != 32) {
		memset(c, 0, sizeof *c);
		return false;
	}
	c->bits = bits;
	c->known = true;
	return true;
}

bool ue_snap_chip_line(const char *text, u32 len, struct ue_chip *c)
{
	const char *p = text, *end = text + len;
	memset(c, 0, sizeof *c);
	while (p < end && *p == '#') {
		const char *e = memchr(p, '\n', (size_t)(end - p));
		u32 ll = e ? (u32)(e - p) : (u32)(end - p);
		if (ll > 7 && !memcmp(p, "# chip ", 7)) return chip_from_line(p, ll, c);
		if (!e) break;
		p = e + 1;
	}
	return false;
}

static int var_cmp(const void *a, const void *b)
{
	return strcmp(((const struct ue_snap_var *)a)->name, ((const struct ue_snap_var *)b)->name);
}

int ue_snap_parse(struct ue_snap *s, char *text, u32 len, const char **why)
{
	memset(s, 0, sizeof *s);
	*why = "malformed";
	u32 ml = (u32)strlen(UE_SNAP_MAGIC);
	if (len < ml + 1 || memcmp(text, UE_SNAP_MAGIC, ml) || text[ml] != '\n') {
		*why = len >= 24 && !memcmp(text, "# omng unit_env snapshot", 24) ? "an unknown snapshot version" : "not a snapshot";
		return -EINVAL;
	}
	char *p = text, *end = text + len;
	long nvars = -1;
	u8 want[32];
	bool have_hash = false;
	/* header */
	while (p < end && *p == '#') {
		char *e = memchr(p, '\n', (size_t)(end - p));
		if (!e) return -EINVAL;
		u32 ll = (u32)(e - p);
		if (ll > 8 && !memcmp(p, "# image ", 8)) {
			u32 k = MIN(ll - 8, (u32)sizeof s->image - 1);
			memcpy(s->image, p + 8, k);
			s->image[k] = 0;
		} else if (ll > 7 && !memcmp(p, "# chip ", 7)) {
			if (!(ll == 11 && !memcmp(p, "# chip none", 11)) && !chip_from_line(p, ll, &s->chip)) return -EINVAL;
		} else if (ll > 7 && !memcmp(p, "# vars ", 7)) {
			char t[16];
			if (ll - 7 >= sizeof t) return -EINVAL;
			memcpy(t, p + 7, ll - 7);
			t[ll - 7] = 0;
			char *q;
			nvars = strtol(t, &q, 10);
			if (*q || nvars < 0 || nvars > (long)UE_SNAP_VARS_MAX) return -EINVAL;
		} else if (ll > 9 && !memcmp(p, "# sha256 ", 9)) {
			char t[80];
			if (ll - 9 != 64) return -EINVAL;
			memcpy(t, p + 9, 64);
			t[64] = 0;
			if (hex_bytes(t, want, 32) != 32) return -EINVAL;
			have_hash = true;
		} else if (ll > 10 && !memcmp(p, "# skipped ", 10)) {
			s->skipped++;
		}
		p = e + 1;
	}
	if (nvars < 0 || !have_hash) return -EINVAL;
	/* body: its hash first, then the lines */
	u8 got[32];
	struct sha256 c;
	sha256_init(&c);
	sha256_update(&c, p, (size_t)(end - p));
	sha256_final(&c, got);
	if (memcmp(got, want, 32)) {
		*why = "damaged (its checksum does not match)";
		return -EBADMSG;
	}
	while (p < end) {
		char *e = memchr(p, '\n', (size_t)(end - p));
		if (!e) { *why = "damaged (a line is cut)"; return -EBADMSG; }
		*e = 0;
		char *sp = strchr(p, ' ');
		if (!sp || sp == p || !name_ok(p, (u32)(sp - p))) return -EINVAL;
		*sp = 0;
		if (s->n == UE_SNAP_VARS_MAX) return -E2BIG;
		s->v[s->n].name = p;
		s->v[s->n++].value = sp + 1;
		p = e + 1;
	}
	if ((long)s->n != nvars) {
		*why = "damaged (the variable count does not match)";
		return -EBADMSG;
	}
	qsort(s->v, s->n, sizeof s->v[0], var_cmp);
	for (u32 i = 1; i < s->n; i++)
		if (!strcmp(s->v[i - 1].name, s->v[i].name)) return -EINVAL;   /* one line per variable */
	*why = "";
	return 0;
}

const char *ue_snap_get(const struct ue_snap *s, const char *name)
{
	u32 lo = 0, hi = s->n;
	while (lo < hi) {
		u32 m = (lo + hi) / 2;
		int r = strcmp(s->v[m].name, name);
		if (!r) return s->v[m].value;
		if (r < 0) lo = m + 1;
		else hi = m;
	}
	return NULL;
}

/* ================================================================================================ SYS */
#if defined(__mips__)
#include "omng_env.h"
#include "io/io.h"
#include "slog/slog.h"
#include "omng_paths.h"
#include "omng_release.h"
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

const char *omng_unitsnap_path = OMNG_UNITSNAP_PATH;

void omng_unitsnap_image(char *out, u32 cap)
{
	/* the value as the one reader gives it (omng_release.h), every byte outside printable ASCII shown as '?' (the line format) */
	omng_release_get(OMNG_RELEASE, "PETERPON_REVISION", out, cap);
	for (u32 i = 0; out[i]; i++)
		if (out[i] <= 0x20 || out[i] >= 0x7f) out[i] = '?';
}

static void mkdir_parent(const char *path)
{
	char d[160];
	if (strlcpy(d, path, sizeof d) >= sizeof d) return;
	char *sl = strrchr(d, '/');
	if (sl && sl != d) {
		*sl = 0;
		mkdir(d, 0755);
	}
}

int omng_unitsnap_write(const char *path, const u8 *data, u32 dlen, const struct ue_chip *chip, bool *written)
{
	struct ue_chip keep;
	char image[40];
	if (written) *written = false;
	if (!path) return -EINVAL;
	/* heap, freed (and wiped: credentials) before returning — see ue_snap_build */
	char *cur = malloc(UE_SNAP_MAX + 1), *neu = malloc(UE_SNAP_MAX), *old = NULL;
	struct ue_snap_calib calib;
	int r;
	if (!cur || !neu) { r = -ENOMEM; goto out; }
	long cl = io_read_file(path, cur, UE_SNAP_MAX + 1);
	bool line = cl > 0 && ue_snap_chip_line(cur, (u32)cl, &keep);
	bool same = !chip || (line && !memcmp(keep.salt, chip->salt, sizeof keep.salt) && !memcmp(keep.hash, chip->hash, sizeof keep.hash));
	if (!chip) chip = line ? &keep : NULL;
	if (cl > 0 && !(old = malloc((size_t)cl))) { r = -ENOMEM; goto out; }
	if (old) memcpy(old, cur, (size_t)cl);
	r = ue_snap_calib(&calib, old, old ? (u32)cl : 0, ue_env_get(data, dlen, GOI), same);
	if (r) goto out;                                                     /* (the file stays: it may hold the only copy) */
	omng_unitsnap_image(image, sizeof image);
	strbuf sb;
	sb_init(&sb, neu, UE_SNAP_MAX);
	r = ue_snap_build(&sb, data, dlen, chip, image, &calib);
	if (r) goto out;
	if (cl == (long)sb.len && !memcmp(cur, neu, sb.len)) goto out;      /* compare-first: no overlay write */
	mkdir_parent(path);
	r = io_replace_file(path, neu, sb.len, 0600);
	if (!r && written) *written = true;
out:
	if (cur) explicit_bzero(cur, UE_SNAP_MAX + 1);
	if (neu) explicit_bzero(neu, UE_SNAP_MAX);
	if (old) explicit_bzero(old, (size_t)cl);
	free(old);
	free(cur);
	free(neu);
	return r;
}

void omng_unitsnap_after_write(struct omng_uenv *x)
{
	const struct uenv *e = &x->e;
	if (!omng_unitsnap_path || e->current < 0) return;
	u32 hdr = e->redundant ? 5 : 4;
	int r = omng_unitsnap_write(omng_unitsnap_path, e->img[e->current] + hdr, e->envsize - hdr, NULL, NULL);
	if (r)
		slog(LOG_WARNING, "The copy of the boot loader settings for backups (%s) could not be updated (error %d); the next "
		     "backup refreshes it.", omng_unitsnap_path, r);
}

void omng_unitsnap_install_hook(void)
{
	omng_env_written_hook = omng_unitsnap_after_write;
}
#endif
