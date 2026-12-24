// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the probe's evaluation (probe.h) — facts in, ONE document and ONE verdict out. PURE: no transport, no file.
 *
 * WHAT DECIDES WHAT
 *   board, model, maker   omci-utils-ng's stick_id core (sid_eval): the U-Boot partition's sha256 and U-Boot's flash map
 *                         (mtdparts= on the kernel command line) against its board table; the factory env marks; on Peter-Pon
 *                         the EEPROM driver's census. Its document is rendered and read back here, so this program states what
 *                         the module's own `omng stick_id` would.
 *   the flash map         /proc/mtd (the kernel's partitions and their mtdN) + mtdparts= (each top-level partition's offset)
 *   the flash             its size = the end of the last top-level partition; its part = the kernel's (sysfs partname on a
 *                         recent kernel, else the SPI flash driver's probe line in the kernel log), its maker by the part's
 *                         name (the spi-nor tables' prefixes)
 *   the firmware family   /etc/peterpon_release names Peter-Pon (and its revision); an /etc/openwrt_release of the Lantiq SDK
 *                         (DISTRIB_REVISION *_ltq) is the vendor's userland — the vendors' firmwares and the community builds
 *                         made from them carry the same release file, so the two are one family here; any other OpenWrt
 *                         release file is another OpenWrt build
 *   the slots             which one RUNS: the partition the kernel calls "linux" (U-Boot renames the started slot so), or on the
 *                         T&W boot loader's map the ImageA / ImageB that holds the root file system window; which one STARTS
 *                         NEXT: the boot settings as the boot loader's start command reads them (the select chain's
 *                         committed_image with the validity flags, CIG's next_active / commit, T&W's active_image, a bootcmd
 *                         that starts one slot directly). A one-time switch request in the boot loader's RAM mailbox is not
 *                         visible from Linux: the answer is the settings', and the document says which rule it read
 *   identity              present / absent from the env (nSerial, nPassword, omci_loid, omci_lpwd, ethaddr, goi_config), Peter-
 *                         Pon's configuration (asked on the module as set / unset), and the T&W factory record (the
 *                         calibration's store, its CRC). No value is ever written into the document
 * THE VERDICT (what to OFFER; whether a write is possible is the script's own dry run):
 *   peterpon     Peter-Pon runs (its release file)
 *   supported    the stick_id board is one this program cross-flashes (the MA5671A's board "sps", the Nokia G-010S-A's
 *                "cig", the Zyxel PMG3000-D20B's "tw"), its verdict is certain or likely (U-Boot or the flash map names that
 *                board, and nothing names another), the boot environment was read and the running slot is known
 *   unsupported  anything else, with the reasons
 */
#include "probe.h"
#include "lang.h"
#include "sid.h"
#include "ui.h"
#include "omng_status.h"
#include "json/json.h"
#include "mtd/mtd.h"
#include "fm.h"
#include "about.h"
#include "crc32/crc32.h"
#include <stdlib.h>
#include <string.h>

#define DOC_CAP (96u << 10)
#define UBOOT_CAP (1u << 20)              /* the module reader's cap of the U-Boot partition (sid_read.h SID_UBOOT_CAP) */

/* an image's name as the console says it: "image 0", "the firmware image" (one image), "ImageB" as the vendor names it */
static const char *image_words(const char *name)
{
	return !strcmp(name, "image0") ? "image 0" : !strcmp(name, "image1") ? "image 1" : !strcmp(name, "linux") ? "the firmware image"
		: name;
}

const char *verdict_name(int v)
{
	return v == V_PETERPON ? "peterpon" : v == V_SUPPORTED ? "supported" : "unsupported";
}

/* ---------------------------------------------------------------------------------------------------- the env */
struct env {
	struct sid_kv kv[SID_MAX_ENV];
	u32 n;
	bool cut;
};

/* fw_printenv's text (name=value lines) as entries; lines without '=' or with an empty name are skipped. text is the caller's
 * copy: each value's line end is overwritten with a NUL, so a value is also a C string (flash_map's reader takes those) */
static void env_parse(char *text, size_t len, struct env *e)
{
	size_t i = 0;
	e->n = 0;
	e->cut = false;
	while (i < len) {
		size_t s = i;
		while (i < len && text[i] != '\n')
			i++;
		size_t end = i;
		if (i < len)
			i++;
		if (end > s && text[end - 1] == '\r')
			end--;
		size_t q = s;
		while (q < end && text[q] != '=')
			q++;
		if (q == end || q == s)
			continue;
		if (e->n == SID_MAX_ENV) {
			e->cut = true;
			break;
		}
		e->kv[e->n].k = text + s;
		e->kv[e->n].kl = (u32)(q - s);
		e->kv[e->n].v = text + q + 1;
		e->kv[e->n].vl = (u32)(end - q - 1);
		text[end] = 0;
		e->n++;
	}
}

/* flash_map's getter: the value of name, NULL when absent */
static const char *fm_env_get(const void *ctx, const char *name)
{
	const struct env *e = ctx;
	size_t kl = strlen(name);
	for (u32 i = 0; i < e->n; i++)
		if (e->kv[i].kl == kl && !memcmp(e->kv[i].k, name, kl))
			return e->kv[i].v;
	return NULL;
}

/* the value of k (NUL-terminated copy into out); false when absent */
static bool env_get(const struct env *e, const char *k, char *out, size_t cap)
{
	size_t kl = strlen(k);
	for (u32 i = 0; i < e->n; i++)
		if (e->kv[i].kl == kl && !memcmp(e->kv[i].k, k, kl)) {
			size_t n = e->kv[i].vl < cap - 1 ? e->kv[i].vl : cap - 1;
			memcpy(out, e->kv[i].v, n);
			out[n] = 0;
			return true;
		}
	return false;
}

static bool env_set(const struct env *e, const char *k)
{
	size_t kl = strlen(k);
	for (u32 i = 0; i < e->n; i++)
		if (e->kv[i].kl == kl && !memcmp(e->kv[i].k, k, kl))
			return e->kv[i].vl > 0;
	return false;
}

/* ---------------------------------------------------------------------------------------------------- the map */
#define MAXP 32
struct map {
	struct mtd_row m[MAXP];                 /* /proc/mtd */
	u32 nm;
	struct mtdparts_part p[MAXP];           /* mtdparts= (top level, with offsets) */
	int np;
	u64 flash_end;
};

static void map_read(const struct facts *f, struct map *mp)
{
	memset(mp, 0, sizeof *mp);
	if (f->r[PF_MTD].ok) {
		u32 k = mtd_rows(buf_str(&f->r[PF_MTD].out), f->r[PF_MTD].out.n, mp->m, MAXP);
		mp->nm = k < MAXP ? k : MAXP;
	}
	mp->np = -1;
	if (f->r[PF_CMDLINE].ok) {
		size_t vl = 0;
		const char *v = mtdparts_value(buf_str(&f->r[PF_CMDLINE].out), f->r[PF_CMDLINE].out.n, &vl);
		if (v)
			mp->np = mtdparts_parse(v, vl, mp->p, MAXP);
	}
	for (int i = 0; i < mp->np; i++) {
		u64 size = mp->p[i].size;
		if (mp->p[i].rest) {                    /* '-': the kernel's row says how much was left */
			int r = mtd_row_find(mp->m, mp->nm, mp->p[i].name);
			size = r >= 0 ? mp->m[r].size : 0;
		}
		if (mp->p[i].offset + size > mp->flash_end)
			mp->flash_end = mp->p[i].offset + size;
	}
}

/* the mtdparts entry named n, -1 none */
static int part_find(const struct map *mp, const char *n)
{
	return mp->np > 0 ? mtdparts_find(mp->p, mp->np, n) : -1;
}

/* ---------------------------------------------------------------------------------------------------- the slots */
struct slots {
	const char *layout;                     /* two_slots | one_slot | tw_two_slots | unknown */
	const char *names[2];
	u32 nnames;
	const char *running;                    /* a name of names[], NULL unknown */
	const char *next;                       /* the same, NULL unknown */
	const char *next_rule;                  /* which setting decided (a fixed code), NULL none */
};

static void slots_read(const struct map *mp, const struct env *e, bool env_ok, struct slots *s)
{
	memset(s, 0, sizeof *s);
	s->layout = "unknown";
	bool lin = mtd_row_find(mp->m, mp->nm, "linux") >= 0;
	bool i0 = mtd_row_find(mp->m, mp->nm, "image0") >= 0, i1 = mtd_row_find(mp->m, mp->nm, "image1") >= 0;
	bool ia = mtd_row_find(mp->m, mp->nm, "ImageA") >= 0, ib = mtd_row_find(mp->m, mp->nm, "ImageB") >= 0;
	if (lin && (i0 || i1)) {
		s->layout = "two_slots";
		s->names[0] = "image0";
		s->names[1] = "image1";
		s->nnames = 2;
		int run = mtd_slot_by_names(mp->m, mp->nm);
		s->running = run == 0 ? "image0" : run == 1 ? "image1" : NULL;
	} else if (lin && !ia && !ib) {
		s->layout = "one_slot";
		s->names[0] = "linux";
		s->nnames = 1;
		s->running = "linux";
	} else if (ia && ib) {
		/* the T&W boot loader's own map: tw_boot hands the kernel the window of the started image's root file system */
		s->layout = "tw_two_slots";
		s->names[0] = "ImageA";
		s->names[1] = "ImageB";
		s->nnames = 2;
		int r = part_find(mp, "rootfs"), a = part_find(mp, "ImageA"), b = part_find(mp, "ImageB");
		if (r >= 0 && a >= 0 && b >= 0) {
			u64 o = mp->p[r].offset;
			if (o >= mp->p[a].offset && o < mp->p[a].offset + mp->p[a].size)
				s->running = "ImageA";
			else if (o >= mp->p[b].offset && o < mp->p[b].offset + mp->p[b].size)
				s->running = "ImageB";
		}
	}
	if (!env_ok)
		return;
	char bootcmd[256] = "", ff[256] = "", sel[2048] = "", v[64];
	env_get(e, "bootcmd", bootcmd, sizeof bootcmd);
	env_get(e, "flash_flash", ff, sizeof ff);
	env_get(e, "select_image", sel, sizeof sel);
	int slot = -1;
	if (!strcmp(bootcmd, "run boot_image0") || !strcmp(bootcmd, "run boot_image1")) {
		slot = bootcmd[strlen(bootcmd) - 1] - '0';
		s->next_rule = "bootcmd_direct";
	} else if (strstr(bootcmd, "tw_boot")) {
		if (env_get(e, "active_image", v, sizeof v) && (!strcmp(v, "A") || !strcmp(v, "B"))) {
			s->next = v[0] == 'A' ? "ImageA" : "ImageB";
			s->next_rule = "tw_boot_active_image";
		}
		return;
	} else if (!strcmp(bootcmd, "run flash_flash") && !strcmp(ff, "run select_image boot_image")) {
		if (strstr(sel, "next_active")) {
			/* CIG's (and the community build's on that board): next_active, else the committed one */
			char na[16] = "", base[16] = "";
			env_get(e, "next_active", na, sizeof na);
			if (!env_get(e, strstr(sel, "$commit ") || strstr(sel, "$commit;") ? "commit" : "committed_image", base, sizeof base))
				base[0] = 0;
			const char *c = !strcmp(na, "0") || !strcmp(na, "1") ? na : !strcmp(na, "-1") ? base : "";
			if (!strcmp(c, "0") || !strcmp(c, "1")) {
				slot = c[0] - '0';
				s->next_rule = "select_image_next_active";
			}
		} else if (strstr(sel, "committed_image")) {
			char ci[16] = "", v0[8] = "1", v1[8] = "1";
			env_get(e, "committed_image", ci, sizeof ci);
			env_get(e, "image0_is_valid", v0, sizeof v0);
			env_get(e, "image1_is_valid", v1, sizeof v1);
			if (!strcmp(ci, "0") || !strcmp(ci, "1")) {
				slot = ci[0] - '0';
				/* select_image's own fallbacks: an invalid slot gives way to the other */
				if (slot == 0 && !strcmp(v0, "0"))
					slot = 1;
				else if (slot == 1 && !strcmp(v1, "0"))
					slot = 0;
				if (!strcmp(v0, "0") && !strcmp(v1, "0"))
					slot = -1;
				if (slot >= 0)
					s->next_rule = "select_image_committed_image";
			}
		}
	}
	if (slot >= 0)
		s->next = !strcmp(s->layout, "one_slot") ? "linux" : slot ? "image1" : "image0";
}

/* ---------------------------------------------------------------------------------------------------- the firmware */
struct fw {
	const char *family;                     /* peterpon | vendor_sdk | openwrt | unknown */
	char name[64], revision[32], release[64], description[96], kernel[64];
	bool rom_erofs;                         /* our firmware booted from flash: an EROFS /rom */
};

static void fw_read(const struct facts *f, struct fw *w)
{
	memset(w, 0, sizeof *w);
	w->family = "unknown";
	const char *pp = buf_str(&f->r[PF_REL_PETERPON].out), *ow = buf_str(&f->r[PF_REL_OPENWRT].out);
	if (f->r[PF_VERSION].ok) {
		const char *v = strstr(buf_str(&f->r[PF_VERSION].out), "Linux version ");
		if (v) {
			v += 14;
			size_t n = strcspn(v, " \n");
			snprintf(w->kernel, sizeof w->kernel, "%.*s", (int)(n < 60 ? n : 60), v);
		}
	}
	if (f->r[PF_MOUNTS].ok) {
		for (const char *l = buf_str(&f->r[PF_MOUNTS].out); l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
			const char *a = strchr(l, ' ');
			if (a && !strncmp(a, " /rom erofs ", 12))
				w->rom_erofs = true;
		}
	}
	if (f->r[PF_REL_OPENWRT].ok) {
		kv_get(ow, "DISTRIB_RELEASE", w->release, sizeof w->release);
		kv_get(ow, "DISTRIB_DESCRIPTION", w->description, sizeof w->description);
	}
	if (f->r[PF_REL_PETERPON].ok && (kv_get(pp, "PETERPON_NAME", w->name, sizeof w->name) ||
					 kv_get(pp, "PETERPON_REVISION", w->revision, sizeof w->revision))) {
		w->family = "peterpon";
		kv_get(pp, "PETERPON_REVISION", w->revision, sizeof w->revision);
		if (!w->name[0])
			snprintf(w->name, sizeof w->name, "Peter-Pon");
		return;
	}
	if (f->r[PF_REL_OPENWRT].ok) {
		char rev[64] = "";
		kv_get(ow, "DISTRIB_REVISION", rev, sizeof rev);
		size_t n = strlen(rev);
		w->family = n > 4 && !strcmp(rev + n - 4, "_ltq") ? "vendor_sdk" : "openwrt";
		snprintf(w->revision, sizeof w->revision, "%s", rev);
	}
}

/* ---------------------------------------------------------------------------------------------------- the identity */
enum { ID_SERIAL, ID_PLOAM, ID_LOID, ID_LPWD, ID_MAC, ID_CAL, ID_N };
static const char *const ID_NAME[ID_N] = { "serial", "ploam_password", "loid", "loid_password", "mac", "calibration" };
static const char *const ID_WORDS[ID_N] = { "serial", "PLOAM password", "LOID", "LOID password", "MAC", "calibration" };
static const char *const ID_ENV[ID_N] = { "nSerial", "nPassword", "omci_loid", "omci_lpwd", "ethaddr", "goi_config" };
static const char *const ID_CFG[ID_N] = { "gpon.onu.nSerial", "gpon.onu.ploam_password", "gpon.onu.omci_loid",
					  "gpon.onu.omci_lpwd", "network.host_dev.macaddr", NULL };
struct ident {
	int present[ID_N];                      /* 1 / 0 / -1 unknown */
	const char *source[ID_N];               /* env | configuration | factory_record | NULL */
};

/* the module's "<option> set|unset" line for k: 1 / 0 / -1 none */
static int cfg_state(const struct facts *f, const char *k)
{
	if (!f->r[PF_IDENT_CONFIG].ok)
		return -1;
	size_t kl = strlen(k);
	for (const char *l = buf_str(&f->r[PF_IDENT_CONFIG].out); l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
		if (!strncmp(l, k, kl) && l[kl] == ' ')
			return !strncmp(l + kl + 1, "set", 3) ? 1 : 0;
	return -1;
}

/* ---------------------------------------------------------------------------------------------------- what each slot holds */
struct simg {
	const char *name;                       /* image0 / image1 / ImageA / ImageB / linux (one slot) */
	const char *holds;                      /* peterpon | other | none (nothing a boot loader would start) | unknown (not read) */
	char release[32], image_name[40];       /* holds peterpon: its release (the uImage's name); the name a uImage carries */
	u32 bytes;                              /* the slot (the partition) */
	bool runs, starts_next;
	int bootable;                           /* the boot settings' imageN_is_valid: 1 / 0 / -1 not said */
};

static int hexval(char c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* the first 512 bytes of slot `name` as the probe read them (hex after "@@NAME "): their count, 0 when not read */
static u32 slot_head(const struct facts *f, const char *name, u8 out[512])
{
	if (!f->r[PF_SLOT_HEADS].ran)
		return 0;
	const char *t = buf_str(&f->r[PF_SLOT_HEADS].out);
	char key[24];
	snprintf(key, sizeof key, "@@%s ", name);
	for (const char *l = t; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
		if (strncmp(l, key, strlen(key)))
			continue;
		const char *h = l + strlen(key);
		u32 n = 0;
		while (n < 512 && hexval(h[0]) >= 0 && hexval(h[1]) >= 0) {
			out[n++] = (u8)(hexval(h[0]) << 4 | hexval(h[1]));
			h += 2;
		}
		return n;
	}
	return 0;
}

static u32 be32(const u8 *p)
{
	return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}

/* what a slot's head says it holds: a legacy uImage (Peter-Pon by its name, else another firmware), the T&W boot loader's
 * 512-byte header (its CRC over the header with that field zeroed), else nothing a boot loader would start */
static void head_holds(const u8 *h, u32 n, struct simg *g)
{
	g->holds = "unknown";
	if (n < 64)
		return;
	if (be32(h) == 0x27051956) {
		snprintf(g->image_name, sizeof g->image_name, "%.32s", (const char *)h + 32);
		if (!strncmp(g->image_name, "Peter-Pon ", 10)) {
			g->holds = "peterpon";
			snprintf(g->release, sizeof g->release, "%.*s", (int)strcspn(g->image_name + 10, " "), g->image_name + 10);
		} else
			g->holds = "other";
		return;
	}
	if (n == 512) {
		u8 c[512];
		memcpy(c, h, 512);
		u32 stored = (u32)h[32] | (u32)h[33] << 8 | (u32)h[34] << 16 | (u32)h[35] << 24;
		memset(c + 32, 0, 4);
		if (crc32_ieee(0, c, 512) == stored || crc32_ieee(0, c, 512) == be32(h + 32)) {
			g->holds = "other";
			return;
		}
	}
	g->holds = "none";
}

/* the slots' images: what each holds, its size, whether it runs and starts next, whether the boot settings call it bootable */
static u32 slot_images(const struct facts *f, const struct map *mp, const struct env *e, bool env_ok, const struct slots *sl,
		       const struct fw *w, struct simg *g)
{
	u32 n = 0;
	for (u32 i = 0; i < sl->nnames && n < 2; i++) {
		struct simg *x = &g[n++];
		memset(x, 0, sizeof *x);
		x->name = sl->names[i];
		x->runs = sl->running && !strcmp(sl->running, x->name);
		x->starts_next = sl->next && !strcmp(sl->next, x->name);
		/* U-Boot names the started slot "linux" in the kernel's table: its head and size are read under that name */
		const char *mtdname = x->runs && strcmp(sl->layout, "tw_two_slots") ? "linux" : x->name;
		int r = mtd_row_find(mp->m, mp->nm, mtdname);
		x->bytes = r >= 0 ? mp->m[r].size : 0;
		u8 h[512];
		u32 hn = slot_head(f, mtdname, h);
		head_holds(h, hn, x);
		if (x->runs) {
			/* the slot that runs: its own release file says it better than a header */
			if (!strcmp(w->family, "peterpon")) {
				x->holds = "peterpon";
				snprintf(x->release, sizeof x->release, "%s", w->revision);
			} else if (strcmp(w->family, "unknown"))
				x->holds = "other";
		}
		x->bootable = -1;
		char k[24], v[8];
		snprintf(k, sizeof k, "%s_is_valid", x->name);
		if (env_ok && !strncmp(x->name, "image", 5) && env_get(e, k, v, sizeof v))
			x->bootable = !strcmp(v, "1") ? 1 : !strcmp(v, "0") ? 0 : -1;
	}
	return n;
}

static void ident_read(const struct facts *f, const struct env *e, bool env_ok, const char *board, const char *frec_state,
		       struct ident *id)
{
	bool tw = board && !strcmp(board, "tw");
	for (int i = 0; i < ID_N; i++) {
		id->present[i] = -1;
		id->source[i] = NULL;
		int c = ID_CFG[i] ? cfg_state(f, ID_CFG[i]) : -1;
		if (c == 1) {
			id->present[i] = 1;
			id->source[i] = "configuration";
			continue;
		}
		if (env_ok && env_set(e, ID_ENV[i])) {
			id->present[i] = 1;
			id->source[i] = "env";
			continue;
		}
		if (i == ID_CAL && tw) {
			/* the T&W board keeps the calibration in its factory record, never in the env */
			if (frec_state) {
				id->present[i] = !strcmp(frec_state, "read");
				id->source[i] = "factory_record";
			}
			continue;
		}
		if (tw && i != ID_MAC)
			continue;                           /* where the vendor firmware keeps it on this board: not read here */
		if (env_ok || c == 0)
			id->present[i] = 0;
	}
}

/* ---------------------------------------------------------------------------------------------------- the flash part */
struct chip {
	char part[48];
	const char *source;                     /* sysfs | kernel_log | NULL */
	u32 kbytes;                             /* from the kernel log's line, 0 unknown */
};

static void chip_read(const struct facts *f, struct chip *c)
{
	memset(c, 0, sizeof *c);
	if (f->r[PF_FLASH_SYSFS].ok && f->r[PF_FLASH_SYSFS].out.n) {
		first_line(buf_str(&f->r[PF_FLASH_SYSFS].out), c->part, sizeof c->part);
		if (c->part[0])
			c->source = "sysfs";
	}
	/* "m25p80 spi0.0: w25q128 (16384 Kbytes)" (a 3.10 kernel), "spi-nor spi0.0: s25fl128s1 (16384 Kbytes)" */
	for (const char *l = buf_str(&f->r[PF_FLASH_LOG].out); *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : "") {
		const char *k = strstr(l, " Kbytes)"), *o = k;
		const char *nl = strchr(l, '\n');
		if (!k || (nl && k > nl))
			continue;
		while (o > l && o[-1] != '(')
			o--;
		if (o <= l)
			continue;
		c->kbytes = (u32)strtoul(o, NULL, 10);
		const char *ne = o - 1;                 /* the '(' */
		while (ne > l && ne[-1] == ' ')
			ne--;
		const char *ns = ne;
		while (ns > l && ns[-1] != ' ')
			ns--;
		if (!c->part[0] && ne > ns && ns - l >= 2 && ns[-2] == ':') {
			snprintf(c->part, sizeof c->part, "%.*s", (int)(ne - ns), ns);
			c->source = "kernel_log";
		}
		break;
	}
}

/* ---------------------------------------------------------------------------------------------------- the document */
static void kv_str(strbuf *sb, const char *k, const char *v, bool comma)
{
	if (comma)
		sb_putc(sb, ',');
	omng_json_key(sb, k);
	if (v)
		omng_json_str(sb, v);
	else
		sb_puts(sb, "null");
}

/* the maker of a SPI NOR part by its name's prefix, as the kernel's spi-nor tables name them (NULL: not one listed here) */
static const char *chip_maker(const char *part)
{
	static const char *const T[][2] = { { "w25", "Winbond" }, { "s25", "Spansion" }, { "gd25", "GigaDevice" }, { "mx25", "Macronix" },
					    { "en25", "EON" }, { "n25q", "Micron" }, { "mt25", "Micron" }, { "is25", "ISSI" },
					    { "xm25", "XMC" }, { "sst25", "SST" }, { "at25", "Atmel" } };
	for (size_t i = 0; part && i < sizeof T / sizeof T[0]; i++)
		if (!strncmp(part, T[i][0], strlen(T[i][0])))
			return T[i][1];
	return NULL;
}

static void kv_tri(strbuf *sb, const char *k, int v, bool comma)
{
	if (comma)
		sb_putc(sb, ',');
	omng_json_key(sb, k);
	sb_puts(sb, v < 0 ? "null" : v ? "true" : "false");
}

/* a member of the stick_id document copied as it is (null when absent) */
static void kv_raw(strbuf *sb, const char *k, struct jv doc, const char *path, bool comma)
{
	struct jv v;
	if (comma)
		sb_putc(sb, ',');
	omng_json_key(sb, k);
	if (jv_get(doc, path, &v))
		jv_put(sb, v);
	else
		sb_puts(sb, "null");
}

static bool supported_board(const char *id)
{
	return id && (!strcmp(id, "sps") || !strcmp(id, "cig") || !strcmp(id, "tw"));
}

int probe_eval(const struct facts *f, const struct probe_opts *o, struct buf *json, struct buf *text)
{
	static struct sid_in in;
	static struct sid_out so;
	static struct env e;
	static struct ui u;
	static char sidj[SID_JSON_CAP];
	static char doc[DOC_CAP];
	char rel[64] = "";
	memset(&in, 0, sizeof in);
	memset(&so, 0, sizeof so);

	/* ---- the stick_id core's inputs, as its reader on the module takes them */
	if (f->r[PF_UBOOT].ok && f->r[PF_UBOOT].out.n) {
		const struct buf *b = &f->r[PF_UBOOT].out;
		u32 n = b->n > UBOOT_CAP ? UBOOT_CAP : (u32)b->n;
		ui_init(&u, b->p, n, b->n);
		ui_inspect(&u);
		in.uboot_read = true;
		in.uboot_bytes = n;
		memcpy(in.uboot_sha256, u.d_whole.sha256, 32);
		if (o && o->uboot_sha256)
			memcpy(in.uboot_sha256, o->uboot_sha256, 32);
		if (u.nbanners && u.banners[0].release.len && u.banners[0].release.len < sizeof rel) {
			memcpy(rel, u.buf + u.banners[0].release.off, u.banners[0].release.len);
			rel[u.banners[0].release.len] = 0;
			in.uboot_release = rel;
		}
	} else if (f->r[PF_UBOOT].ran)
		in.errs[in.nerrs++] = "uboot_read_failed";
	in.uboot_dev = f->uboot_dev[0] ? f->uboot_dev : NULL;
	if (f->r[PF_CMDLINE].ok) {
		in.cmdline = buf_str(&f->r[PF_CMDLINE].out);
		in.cmdline_len = (u32)f->r[PF_CMDLINE].out.n;
	} else
		in.errs[in.nerrs++] = "cmdline_unreadable";
	bool env_ok = f->r[PF_ENV].ok;
	char *etext = NULL;                         /* the env's private copy: wiped at the end (it holds identity values) */
	if (env_ok) {
		etext = xstrndup(buf_str(&f->r[PF_ENV].out), f->r[PF_ENV].out.n);
		env_parse(etext, f->r[PF_ENV].out.n, &e);
		in.env = e.kv;
		in.nenv = e.n;
		in.env_cut = e.cut;
		in.env_readable = true;
	} else {
		e.n = 0;
		in.errs[in.nerrs++] = "env_unreadable";
	}
	if (f->r[PF_SFP_STATS].ok && f->r[PF_SFP_STATS].out.n) {
		in.sfp_stats = buf_str(&f->r[PF_SFP_STATS].out);
		in.sfp_stats_len = (u32)f->r[PF_SFP_STATS].out.n;
	}
	if (f->r[PF_CHIP_A0].ok && f->r[PF_CHIP_A0].out.n) {
		in.chip_a0 = f->r[PF_CHIP_A0].out.p;
		in.chip_a0_len = (u32)f->r[PF_CHIP_A0].out.n;
	}
	if (f->r[PF_FREC].ok && f->r[PF_FREC].out.n && f->r[PF_FREC].out.n <= (64u << 10)) {
		in.frec = f->r[PF_FREC].out.p;
		in.frec_len = (u32)f->r[PF_FREC].out.n;
		in.frec_part = f->frec_part;
	}
	sid_eval(&in, &so);
	strbuf ss;
	sb_init(&ss, sidj, sizeof sidj);
	struct sid_cost cost = { 0, 0, 0, 0 };
	sid_render_json(&in, &so, &cost, &ss);
	struct jv sd = { 0 }, sdoc = sb_ok(&ss) ? jv_at(sidj, sidj + ss.len) : (struct jv){ 0 };
	if (!sdoc.n || !jv_get(sdoc, "stick_id", &sd))
		sd = (struct jv){ "{}", 2 };
	char board_id[16] = "", board_verdict[24] = "", board_name[96] = "", model[64] = "";
	jv_get_str(sd, "board.id", board_id, sizeof board_id);
	jv_get_str(sd, "board.verdict", board_verdict, sizeof board_verdict);
	jv_get_str(sd, "board.name", board_name, sizeof board_name);
	jv_get_str(sd, "board.model", model, sizeof model);
	bool converted = false;
	struct jv cv;
	if (jv_get(sd, "board.converted", &cv))
		jv_bool(cv, &converted);

	/* ---- the rest */
	static struct map mp;
	struct slots sl;
	struct fw w;
	struct ident id;
	struct chip ch;
	map_read(f, &mp);
	slots_read(&mp, &e, env_ok, &sl);
	fw_read(f, &w);
	struct simg img[2];
	u32 nimg = slot_images(f, &mp, &e, env_ok, &sl, &w, img);
	ident_read(f, &e, env_ok, board_id[0] ? board_id : NULL, so.frec_state, &id);
	chip_read(f, &ch);

	/* ---- the verdict */
	int v;
	const char *script = NULL;
	struct buf why = { 0 };
	bool known = !strcmp(board_verdict, "certain") || !strcmp(board_verdict, "likely");
	if (!strcmp(w.family, "peterpon")) {
		v = V_PETERPON;
		buf_printf(&why, "Peter-Pon %s runs on this module", w.revision[0] ? w.revision : "(no revision named)");
	} else if (supported_board(board_id) && known && env_ok && sl.running) {
		v = V_SUPPORTED;
		script = !strcmp(board_id, "tw") ? "pmg3000.sh" : !strcmp(board_id, "cig") && !converted ? "g010sa.sh" : "install.sh";
		buf_printf(&why, "the board is %s (%s)", board_name, board_verdict);
	} else {
		v = V_UNSUPPORTED;
		if (!f->r[PF_MTD].ok)
			buf_adds(&why, "the module's partition table could not be read; ");
		if (!board_id[0] || !strcmp(board_verdict, "unknown"))
			buf_adds(&why, "this module's boot loader and flash layout are not recognised; ");
		else if (!strcmp(board_verdict, "conflicting"))
			buf_adds(&why, "its boot loader and its flash map name two different boards; ");
		else if (!supported_board(board_id))
			buf_printf(&why, "%s is not supported by this program; ", board_name);
		if (!env_ok)
			buf_adds(&why, "its boot settings could not be read; ");
		if (!sl.running)
			buf_adds(&why, "the running image could not be determined; ");
		if (!why.n)
			buf_adds(&why, "this module is not supported by this program; ");
		why.n -= 2;
		why.p[why.n] = 0;
	}

	/* ---- the document */
	strbuf sb;
	sb_init(&sb, doc, sizeof doc);
	sb_puts(&sb, "{");
	kv_str(&sb, "schema", PONF_SCHEMA, false);
	kv_str(&sb, "document", "detect", true);
	kv_str(&sb, "program", PONF_NAME " " PONF_VERSION, true);
	sb_puts(&sb, ",\"connection\":{");
	kv_str(&sb, "address", f->address, false);
	kv_str(&sb, "transport", f->transport, true);
	kv_str(&sb, "login", f->login, true);
	kv_str(&sb, "host_key_type", f->host_key_type && *f->host_key_type ? f->host_key_type : NULL, true);
	kv_str(&sb, "host_key_sha256", f->host_key_sha256 && *f->host_key_sha256 ? f->host_key_sha256 : NULL, true);
	sb_puts(&sb, "}");

	sb_puts(&sb, ",\"verdict\":{");
	kv_str(&sb, "verdict", verdict_name(v), false);
	kv_str(&sb, "script", script, true);
	kv_str(&sb, "why", buf_str(&why), true);
	sb_puts(&sb, "}");
	/* what an install may choose here (the pages' Where / Then start from / Carry): two slots and a known running one, on
	 * Peter-Pon (in place, the other image, both) or on another firmware whose install is install.sh (the other image, both);
	 * one slot, a conversion, or an unknown running slot: the script's only way (nothing to choose) */
	bool two = !strcmp(sl.layout, "two_slots") && sl.running && nimg == 2;
	bool pp = v == V_PETERPON && two, fs = v == V_SUPPORTED && two && script && !strcmp(script, "install.sh");
	sb_puts(&sb, ",\"install_choices\":{\"where\":");
	sb_puts(&sb, pp ? "[\"inplace\",\"other\",\"both\"]" : fs ? "[\"other\",\"both\"]" : "[]");
	sb_puts(&sb, ",\"start\":");
	sb_puts(&sb, pp || fs ? "[\"new\",\"keep\"]" : "[]");
	sb_puts(&sb, ",\"carry\":");
	omng_json_bool(&sb, pp);
	sb_puts(&sb, "}");

	sb_puts(&sb, ",\"board\":{");
	kv_raw(&sb, "verdict", sd, "board.verdict", false);
	kv_raw(&sb, "id", sd, "board.id", true);
	kv_raw(&sb, "name", sd, "board.name", true);
	kv_raw(&sb, "model", sd, "board.model", true);
	kv_raw(&sb, "model_basis", sd, "board.model_basis", true);
	kv_raw(&sb, "models", sd, "board.models", true);
	kv_raw(&sb, "fits", sd, "board.fits", true);
	kv_raw(&sb, "converted", sd, "board.converted", true);
	kv_raw(&sb, "uboot_read", sd, "board.uboot.read", true);
	kv_raw(&sb, "uboot_bytes", sd, "board.uboot.bytes", true);
	kv_raw(&sb, "uboot_sha256", sd, "board.uboot.sha256", true);
	kv_raw(&sb, "uboot_release", sd, "board.uboot.release", true);
	kv_raw(&sb, "uboot_match", sd, "board.uboot.match", true);
	kv_raw(&sb, "map_match", sd, "board.flash_map.match", true);
	kv_raw(&sb, "factory_record", sd, "board.factory_record", true);
	kv_raw(&sb, "maker", sd, "maker.verdict", true);
	kv_raw(&sb, "maker_vendor", sd, "maker.vendor", true);
	kv_raw(&sb, "maker_name", sd, "maker.name", true);
	kv_raw(&sb, "eeprom", sd, "eeprom.verdict", true);
	sb_puts(&sb, "}");

	sb_puts(&sb, ",\"flash\":{");
	sb_puts(&sb, "\"size_bytes\":");
	if (mp.flash_end)
		sb_putu64(&sb, mp.flash_end);
	else
		sb_puts(&sb, "null");
	kv_str(&sb, "part", ch.part[0] ? ch.part : NULL, true);
	kv_str(&sb, "maker", ch.part[0] ? chip_maker(ch.part) : NULL, true);
	kv_str(&sb, "part_source", ch.source, true);
	sb_puts(&sb, ",\"chip_kbytes\":");
	if (ch.kbytes)
		sb_putu(&sb, ch.kbytes);
	else
		sb_puts(&sb, "null");
	sb_puts(&sb, ",\"partitions\":[");
	bool first = true;
	for (u32 i = 0; i < mp.nm; i++) {
		int p = part_find(&mp, mp.m[i].name);
		sb_puts(&sb, first ? "{" : ",{");
		first = false;
		sb_puts(&sb, "\"mtd\":");
		sb_putu(&sb, mp.m[i].idx);
		kv_str(&sb, "name", mp.m[i].name, true);
		sb_puts(&sb, ",\"size\":");
		sb_putu(&sb, mp.m[i].size);
		sb_puts(&sb, ",\"offset\":");
		if (p >= 0)
			sb_putu64(&sb, mp.p[p].offset);
		else
			sb_puts(&sb, "null");
		kv_tri(&sb, "read_only", p >= 0 ? mp.p[p].ro : -1, true);
		kv_tri(&sb, "top_level", p >= 0, true);
		sb_puts(&sb, "}");
	}
	sb_puts(&sb, "]}");

	sb_puts(&sb, ",\"firmware\":{");
	kv_str(&sb, "family", w.family, false);
	kv_str(&sb, "name", w.name[0] ? w.name : NULL, true);
	kv_str(&sb, "revision", w.revision[0] ? w.revision : NULL, true);
	kv_str(&sb, "release", w.release[0] ? w.release : NULL, true);
	kv_str(&sb, "description", w.description[0] ? w.description : NULL, true);
	kv_str(&sb, "kernel", w.kernel[0] ? w.kernel : NULL, true);
	kv_tri(&sb, "root_erofs", f->r[PF_MOUNTS].ok ? w.rom_erofs : -1, true);
	/* the language Peter-Pon's settings name for its pages (null: none of those a release carries) */
	const char *ll = strstr(buf_str(&f->r[PF_IDENT_CONFIG].out), "luci.main.lang ");
	char lang[12] = "";
	if (ll)
		lang_of_setting(ll + 15, strcspn(ll + 15, "\n"), lang, sizeof lang);
	kv_str(&sb, "pages_language", lang[0] ? lang : NULL, true);
	sb_puts(&sb, "}");

	sb_puts(&sb, ",\"slots\":{");
	kv_str(&sb, "layout", sl.layout, false);
	sb_puts(&sb, ",\"names\":[");
	for (u32 i = 0; i < sl.nnames; i++) {
		if (i)
			sb_putc(&sb, ',');
		omng_json_str(&sb, sl.names[i]);
	}
	sb_puts(&sb, "]");
	kv_str(&sb, "running", sl.running, true);
	kv_str(&sb, "next", sl.next, true);
	kv_str(&sb, "next_rule", sl.next_rule, true);
	sb_puts(&sb, ",\"single\":");
	omng_json_bool(&sb, !strcmp(sl.layout, "one_slot"));
	sb_puts(&sb, ",\"images\":[");
	for (u32 i = 0; i < nimg; i++) {
		sb_puts(&sb, i ? ",{" : "{");
		kv_str(&sb, "name", img[i].name, false);
		kv_str(&sb, "holds", img[i].holds, true);
		kv_str(&sb, "release", img[i].release[0] ? img[i].release : NULL, true);
		kv_str(&sb, "image_name", img[i].image_name[0] ? img[i].image_name : NULL, true);
		sb_printf(&sb, ",\"bytes\":%u,\"runs\":%s,\"starts_next\":%s", img[i].bytes, img[i].runs ? "true" : "false",
			  img[i].starts_next ? "true" : "false");
		kv_tri(&sb, "bootable", img[i].bootable, true);
		sb_puts(&sb, "}");
	}
	sb_puts(&sb, "]");
	/* the layout the env declares, as the Flash page reads it (flash_map): two slots with image1 at a boundary, the single-slot
	 * layout, or not that form (the first variable that is not) — the MA5671A layout's grammar, so a vendor's own layout reads
	 * "unsupported" here */
	sb_puts(&sb, ",\"env_layout\":");
	if (env_ok) {
		struct fm_layout fl;
		fm_layout_parse(fm_env_get, &e, &fl);
		sb_puts(&sb, "{");
		kv_str(&sb, "kind", fm_kind_name(fl.kind), false);
		sb_puts(&sb, ",\"image1_offset\":");
		if (fl.kind == FM_L_TWO)
			sb_putu(&sb, fl.b);
		else
			sb_puts(&sb, "null");
		sb_puts(&sb, ",\"max_kernel_size\":");
		if (fl.kind != FM_L_UNSUPPORTED)
			sb_putu(&sb, fl.mks);
		else
			sb_puts(&sb, "null");
		kv_str(&sb, "not_in_form", fl.kind == FM_L_UNSUPPORTED ? fl.why : NULL, true);
		sb_puts(&sb, "}");
	} else
		sb_puts(&sb, "null");
	sb_puts(&sb, "}");

	sb_puts(&sb, ",\"identity\":{");
	for (int i = 0; i < ID_N; i++) {
		if (i)
			sb_putc(&sb, ',');
		omng_json_key(&sb, ID_NAME[i]);
		sb_puts(&sb, "{");
		kv_tri(&sb, "present", id.present[i], false);
		kv_str(&sb, "source", id.source[i], true);
		sb_puts(&sb, "}");
	}
	sb_puts(&sb, "}");

	sb_puts(&sb, ",\"module\":{");
	kv_tri(&sb, "env_readable", env_ok, false);
	sb_puts(&sb, ",\"env_entries\":");
	sb_putu(&sb, e.n);
	char uid[16] = "";
	if (f->r[PF_UID].ok)
		first_line(buf_str(&f->r[PF_UID].out), uid, sizeof uid);
	kv_tri(&sb, "root", uid[0] ? !strcmp(uid, "0") : -1, true);
	sb_puts(&sb, ",\"programs\":[");
	first = true;
	for (const char *l = buf_str(&f->r[PF_PROGRAMS].out); *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : "") {
		char p[32];
		first_line(l, p, sizeof p);
		if (!p[0])
			continue;
		if (!first)
			sb_putc(&sb, ',');
		first = false;
		omng_json_str(&sb, p);
	}
	sb_puts(&sb, "]}");

	sb_puts(&sb, ",\"errors\":[");
	first = true;
	for (unsigned i = 0; i < f->nerrs; i++) {
		if (!first)
			sb_putc(&sb, ',');
		first = false;
		omng_json_str(&sb, f->errs[i]);
	}
	struct jv errs, ev;
	struct jit it;
	if (jv_get(sd, "errors", &errs) && jit_start(errs, &it))
		while (jit_next(&it, NULL, &ev)) {
			char c[64];
			if (!jv_str(ev, c, sizeof c))
				continue;
			bool dup = false;
			for (unsigned i = 0; i < f->nerrs; i++)
				dup |= !strcmp(f->errs[i], c);
			if (dup)
				continue;
			if (!first)
				sb_putc(&sb, ',');
			first = false;
			omng_json_str(&sb, c);
		}
	sb_puts(&sb, "]}\n");
	buf_reset(json);
	if (sb_ok(&sb))
		buf_add(json, doc, sb.len);
	else
		buf_adds(json, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"detect\",\"errors\":[\"document_too_big\"]}\n");

	/* ---- the console summary */
	buf_reset(text);
	if (f->address)
		buf_printf(text, "Module at %s", f->address);
	if (f->host_key_sha256 && *f->host_key_sha256)
		buf_printf(text, " (host key %s %s, accepted for this session)", f->host_key_type, f->host_key_sha256);
	buf_adds(text, "\n");
	buf_printf(text, "  Board:     %s%s%s - %s", board_name[0] ? board_name : "unknown", model[0] ? ", model " : "", model,
		   board_verdict[0] ? board_verdict : "unknown");
	if (converted)
		buf_adds(text, " (the layout conversion's flash map)");
	buf_adds(text, "\n");
	buf_adds(text, "  Flash:     ");
	if (mp.flash_end)
		buf_printf(text, "%llu KiB", (unsigned long long)(mp.flash_end >> 10));
	else
		buf_adds(text, "size unknown");
	if (ch.part[0])
		buf_printf(text, ", %s", ch.part);
	buf_printf(text, "; %u partitions\n", mp.nm);
	buf_adds(text, "  Firmware:  ");
	if (!strcmp(w.family, "peterpon"))
		buf_printf(text, "Peter-Pon %s", w.revision);
	else if (!strcmp(w.family, "vendor_sdk"))
		buf_printf(text, "the vendor's firmware or a community build of it (%s)", w.description[0] ? w.description : w.release);
	else if (!strcmp(w.family, "openwrt"))
		buf_printf(text, "an OpenWrt build (%s)", w.description[0] ? w.description : w.release);
	else
		buf_adds(text, "not recognised");
	if (w.kernel[0])
		buf_printf(text, ", kernel %s", w.kernel);
	buf_adds(text, "\n");
	/* the images in words (the layout and the rule that chose the next one are in --json) */
	buf_printf(text, "  Images:    %s", !strcmp(sl.layout, "unknown") ? "not recognised" : !strcmp(sl.layout, "one_slot")
		   ? "a single image" : "two images");
	if (sl.running)
		buf_printf(text, ", %s runs", image_words(sl.running));
	if (sl.next)
		buf_printf(text, ", %s starts next", image_words(sl.next));
	/* the identity: which values are set, by the names a person reads (--json keeps the ids) */
	buf_adds(text, "\n  Identity: ");
	static const char *const STATE[3] = { "set", "not set", "not read" };
	bool any = false;
	for (int k = 0; k < 3; k++) {
		bool head = false;
		for (int i = 0; i < ID_N; i++) {
			int st = id.present[i] < 0 ? 2 : id.present[i] ? 0 : 1;
			if (st != k)
				continue;
			buf_printf(text, "%s%s", head ? ", " : any ? " · " : " ", head ? "" : STATE[k]);
			buf_printf(text, "%s%s", head ? "" : ": ", ID_WORDS[i]);
			head = any = true;
		}
	}
	buf_adds(text, "\n");
	/* the verdict in one sentence (--json: verdict.verdict, its id) */
	if (v == V_PETERPON)
		buf_printf(text, "Verdict: %s.\n", buf_str(&why));
	else if (v == V_SUPPORTED)
		buf_printf(text, "Verdict: this module can be cross-flashed to Peter-Pon (board: %s%s).\n",
			   board_display_name(board_id) ? board_display_name(board_id) : board_name,
			   !strcmp(board_verdict, "likely") ? ", most likely" : "");
	else
		buf_printf(text, "Verdict: this program installs nothing on this module: %s.\n", buf_str(&why));
	if (f->nerrs) {
		buf_adds(text, "Not read:");
		for (unsigned i = 0; i < f->nerrs; i++)
			buf_printf(text, " %s", f->errs[i]);
		buf_adds(text, "\n");
	}
	buf_free(&why);
	if (etext) {
		volatile char *wp = etext;
		for (size_t i = 0; i < f->r[PF_ENV].out.n; i++)
			wp[i] = 0;
		free(etext);
	}
	memset(&e, 0, sizeof e);
	return v;
}
