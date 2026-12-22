/* SPDX-License-Identifier: GPL-2.0-only */
#include "co_sys.h"
#include "co_uboot.h"
#include "../common/omng_flashbad.h"
#include "../common/omng_status.h"
#include "../common/omng_board.h"
#include "str/str.h"
#include "io/io.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#define UNDO_DIR "/etc/omci-ng"
#define UNDO_FILE UNDO_DIR "/uboot_undo"
#define UNDO_HDR "# omng uboot_undo 1"
#define BATCH_MAX 16384

static const char *peek(const void *ctx, const char *n) { (void)ctx; return co_env_peek(n); }
static const struct cu_env g_cur = { peek, NULL };

static long mtd_read(void *ctx, u32 off, void *buf, u32 n)
{
	return io_pread_full(*(int *)ctx, buf, n, off);
}

static void facts_load(struct cu_facts *f, int idx[2])
{
	static char mtd[4096];
	u32 size[2];
	memset(f, 0, sizeof *f);
	f->identical = -1;
	long n = io_read_file("/proc/mtd", mtd, sizeof mtd);
	cu_slots_from_proc_mtd(mtd, n > 0 ? (u32)n : 0, idx, size);
	for (int s = 0; s < 2; s++) {
		if (idx[s] < 0) continue;
		char dev[24];
		snprintf(dev, sizeof dev, "/dev/mtd%d", idx[s]);
		int fd = open(dev, O_RDONLY | O_CLOEXEC, 0);
		if (fd < 0) fd = -errno;
		f->slot[s].present = true;
		if (fd < 0) {
			f->slot[s].size = size[s];
			f->slot[s].kind = 'b';
			f->slot[s].reason = "unreadable";
			continue;
		}
		cu_slot_check(mtd_read, &fd, size[s], &f->slot[s]);
		f->slot[s].present = true;
		close(fd);
		/* a slot a flash test retired (env flash_bad) is not bootable whatever it holds — so the page's
		 * validator refuses marking it valid (valid_bad) and choosing it to boot next (committed_bad) */
		if (omng_flash_bad_names(co_env_peek(OMNG_FLASH_BAD_VAR), s)) {
			f->slot[s].ok = false;
			f->slot[s].kind = 'b';
			f->slot[s].reason = "retired";
		}
	}
	struct co_env_health h;
	if (!co_env_health(&h) && h.redundant) f->identical = h.identical;
	f->board = co_board();
}

/* ---------------------------------------------------------------------------------------------------- JSON */
static void jstr(strbuf *sb, const char *s)
{
	omng_json_str(sb, s ? s : "");
}

static const char *kind_name(char k)
{
	return k == 'o' ? "ours" : k == 's' ? "stock" : k == 'e' ? "empty" : k == 'b' ? "bad" : "absent";
}

static long read_small(const char *path, char *buf, size_t cap)
{
	long n = io_read_file(path, buf, cap);
	if (n >= 0 && (size_t)n >= cap) return -EFBIG;
	if (n >= 0) buf[n] = 0;
	return n;
}

int co_uboot_state(void)
{
	static char out[8192], undo[BATCH_MAX + 1];
	strbuf sb;
	struct co_env_health h;
	struct cu_facts f;
	int idx[2];
	sb_init(&sb, out, sizeof out);
	int r = co_env_health(&h);
	if (r) {
		dprintf(1, "{\"readable\":false,\"error\":%d}\n", r);
		return 1;
	}
	facts_load(&f, idx);
	char base[9];
	cu_base_hash(&g_cur, base);
	sb_printf(&sb, "{\"readable\":true,\"redundant\":%s,\"copies\":[", h.redundant ? "true" : "false");
	for (int i = 0; i < (h.redundant ? 2 : 1); i++)
		sb_printf(&sb, "%s{\"crc_ok\":%s,\"flag\":%u,\"active\":%s}", i ? "," : "", h.crc_ok[i] ? "true" : "false",
			     h.flag[i], h.active == i ? "true" : "false");
	sb_printf(&sb, "],\"identical\":%s,\"fw_env_copy\":%d,\"used\":%u,\"total\":%u,\"base\":\"%s\",\"known_good_len\":%u,"
		     "\"slots\":[", h.identical ? "true" : "false", h.fw_env_copy, h.used, h.total, base, CU_KNOWN_GOOD_LEN);
	for (int s = 0; s < 2; s++) {
		const struct cu_slotfact *sf = &f.slot[s];
		sb_printf(&sb, "%s{\"slot\":%d,\"present\":%s", s ? "," : "", s, sf->present ? "true" : "false");
		if (sf->present) {
			sb_printf(&sb, ",\"dev\":\"mtd%d\",\"size\":%u,\"ok\":%s,\"kernel\":%u,\"kind\":\"%s\",\"reason\":", idx[s],
				     sf->size, sf->ok ? "true" : "false", sf->kernel, kind_name(sf->kind));
			jstr(&sb, sf->reason);
			sb_puts(&sb, ",\"name\":");
			jstr(&sb, sf->name);
		}
		sb_putc(&sb, '}');
	}
	int con = omng_board_console(f.board, cu_get(&g_cur, "asc0"));
	sb_printf(&sb, "],\"console\":%s", con == 1 ? "true" : con == 0 ? "false" : "null");
	/* the scripts whose value is the one this board ships with (omng_board_stock_env) — the page's validator reads it to say
	 * "the board's own" instead of "changed by hand" (gpon_uboot.js has no copy of the board table) */
	static const char *const STOCK_SCRIPTS[] = { "flashargs", "addmisc", "boot_image0", "boot_image1" };
	sb_puts(&sb, ",\"stock_scripts\":[");
	for (u32 i = 0, k = 0; i < ARRAY_LEN(STOCK_SCRIPTS); i++)
		if (omng_board_stock_env(f.board, STOCK_SCRIPTS[i], cu_get(&g_cur, STOCK_SCRIPTS[i]))) {
			if (k++) sb_putc(&sb, ',');
			jstr(&sb, STOCK_SCRIPTS[i]);
		}
	sb_putc(&sb, ']');
	sb_puts(&sb, ",\"undo\":{\"present\":");
	long un = read_small(UNDO_FILE, undo, sizeof undo);
	struct cu_diff ud;
	const char *why;
	if (un >= 0 && !cu_parse_batch(undo, &ud, &why)) {
		sb_puts(&sb, "true,\"names\":[");
		for (u32 i = 0; i < ud.n; i++) {
			if (i) sb_putc(&sb, ',');
			jstr(&sb, ud.name[i]);
		}
		sb_puts(&sb, "]}");
	} else {
		sb_puts(&sb, "false}");
	}
	sb_puts(&sb, "}\n");
	if (!sb_ok(&sb)) return 1;
	io_write_all(1, out, sb.len);
	return 0;
}

/* ---------------------------------------------------------------------------------------------------- set / undo */
static void say(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void say(const char *fmt, ...)
{
	char b[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	dprintf(1, "%s\n", b);
}

static int refuse(const char *why)
{
	say("refused: %s", why);
	co_log("U-Boot page change refused: %s.", why);
	return 2;
}

/* the whole batch, or rc 2/3. AB_UNDO = restoring UNDO_FILE (a delete-only name may be set back); AB_INTERNAL / AB_DEFAULTS =
 * config_onu's own change (uboot_sf / uboot_defaults): no undo file is written */
enum { AB_SET, AB_UNDO, AB_INTERNAL, AB_CHECK, AB_DEFAULTS };
static int apply_batch(struct cu_diff *d, const char *base, int mode)
{
	bool undo = mode == AB_UNDO, check = mode == AB_CHECK;
	for (u32 i = 0; i < d->n; i++) {
		int a = cu_allowed(d->name[i]);
		if (!a) {
			say("refused: %s is not a variable this page may write", d->name[i]);
			if (!check) co_log("U-Boot page change refused: %s is outside the allow-list.", d->name[i]);
			return 2;
		}
		if (a == 2 && d->value[i] && !undo) {
			say("refused: %s may only be removed", d->name[i]);
			if (!check) co_log("U-Boot page change refused: %s may only be removed.", d->name[i]);
			return 2;
		}
		if (a == 1 && !d->value[i]) {
			say("refused: %s may not be removed", d->name[i]);
			if (!check) co_log("U-Boot page change refused: %s may not be removed.", d->name[i]);
			return 2;
		}
	}
	if (!co_env_readable()) return check ? (say("refused: the U-Boot environment cannot be read"), 2)
					     : refuse("the U-Boot environment cannot be read");
	if (base) {
		char cur[9];
		cu_base_hash(&g_cur, cur);
		if (!str_eq(cur, base)) return refuse("the environment changed since the page read it (base mismatch)");
	}
	/* the values that change; a batch that changes nothing is rc 1 before anything else is judged */
	struct cu_diff ch = { 0 };
	for (u32 i = 0; i < d->n; i++) {
		const char *cv = co_env_peek(d->name[i]);
		if (d->value[i] ? !str_eq(cv, d->value[i]) : cv != NULL) {
			ch.name[ch.n] = d->name[i];
			ch.value[ch.n++] = d->value[i];
		}
	}
	if (!ch.n) {
		say("nothing");
		return 1;
	}
	struct cu_facts f;
	int idx[2];
	facts_load(&f, idx);
	struct cu_overlay ov;
	struct cu_env nw;
	cu_overlay_init(&nw, &ov, &g_cur, &ch);
	static struct cu_findings fs;
	cu_validate(&g_cur, &nw, &f, &fs);
	if (check) {
		/* `uboot_check` — the same rules, nothing written, every finding of caution or worse printed;
		 * rc 2 = refused (as uboot_set would), 4 = a DANGER finding (the agent API's door `uboot`), 0 = clean */
		bool danger = false;
		for (u32 i = 0; i < fs.n; i++) {
			if (fs.f[i].level < CU_CAUTION) continue;
			say("finding %s %s%s%s", fs.f[i].level == CU_ERROR ? "error" : fs.f[i].level == CU_DANGER ? "danger" : "caution",
			    fs.f[i].code, fs.f[i].arg[0] ? ":" : "", fs.f[i].arg);
			danger |= fs.f[i].level == CU_DANGER;
		}
		if (cu_errors(&fs)) { say("refused: the new values fail validation"); return 2; }
		say(danger ? "danger" : "ok");
		return danger ? 4 : 0;
	}
	if (cu_errors(&fs)) {
		say("refused: the new values fail validation");
		for (u32 i = 0; i < fs.n; i++)
			if (fs.f[i].level == CU_ERROR) say("finding error %s%s%s", fs.f[i].code, fs.f[i].arg[0] ? ":" : "", fs.f[i].arg);
		co_log("U-Boot page change refused: %u validation error(s), first %s%s%s.", cu_errors(&fs), fs.f[0].code,
		       fs.f[0].arg[0] ? ":" : "", fs.f[0].arg);
		return 2;
	}
	/* the undo file: the OLD values of exactly the names written (absent = a bare name) */
	static char ub[BATCH_MAX];
	strbuf sb;
	if (mode == AB_SET) {
		sb_init(&sb, ub, sizeof ub);
		sb_puts(&sb, UNDO_HDR "\n");
		for (u32 i = 0; i < ch.n; i++) {
			const char *ov_ = co_env_peek(ch.name[i]);
			if (ov_) sb_printf(&sb, "%s=%s\n", ch.name[i], ov_);
			else sb_printf(&sb, "%s\n", ch.name[i]);
		}
		if (!sb_ok(&sb)) return refuse("the old values do not fit the undo file");
		for (u32 i = 0; i < ch.n; i++) {
			const char *ov_ = co_env_peek(ch.name[i]);
			for (const char *q = ov_; q && *q; q++)
				if ((u8)*q < 0x20) return refuse("an old value cannot be kept for undo (a control character)");
		}
		mkdir(UNDO_DIR, 0755);
		int w = io_replace_file(UNDO_FILE, ub, sb.len, 0600);
		if (w) {
			say("failed: the undo file cannot be written (error %d)", w);
			co_log("U-Boot page change not written: the undo file cannot be written (error %d).", w);
			return 3;
		}
	}
	/* ONE batch, read back by co_env_set */
	const char *names[CU_MAXCH], *vals[CU_MAXCH];
	for (u32 i = 0; i < ch.n; i++) {
		names[i] = ch.name[i];
		vals[i] = ch.value[i] ? ch.value[i] : "";
	}
	int r = co_env_set(names, vals, ch.n);
	char list[512];
	strbuf ls;
	sb_init(&ls, list, sizeof list);
	for (u32 i = 0; i < ch.n; i++) sb_printf(&ls, "%s%s", i ? ", " : "", ch.name[i]);
	if (r) {
		if (mode == AB_SET) unlink(UNDO_FILE);
		say("failed: the U-Boot environment was not written (error %d)", r);
		co_log("U-Boot page change NOT written (error %d): %s.", r, list);
		return 3;
	}
	say("written %s", list);
	co_log("U-Boot %s written by %s: %s.", undo ? "undo" : "change", mode == AB_INTERNAL ? "config_onu uboot_sf" :
	       mode == AB_DEFAULTS ? "config_onu uboot_defaults" : "the U-Boot page", list);
	return 0;
}

int co_uboot_set(const char *file, const char *base)
{
	static char text[BATCH_MAX + 1];
	struct cu_diff d;
	const char *why = NULL;
	if (!file || !base) return refuse("usage: config_onu uboot_set <file> <base>");
	long n = read_small(file, text, sizeof text);
	if (n < 0) return refuse(n == -EFBIG ? "the change file is too big" : "the change file cannot be read");
	if (cu_parse_batch(text, &d, &why)) return refuse(why);
	if (!d.n) {
		say("nothing");
		return 1;
	}
	return apply_batch(&d, base, AB_SET);
}

/* ---------------------------------------------------------------------------------------------------- clock */
int co_uboot_sf(const char *mode)
{
	int m = str_eq(mode, "fast") ? CU_SF_FAST : str_eq(mode, "fast-only") ? CU_SF_FAST_ONLY : str_eq(mode, "stock") ? CU_SF_STOCK : -1;
	if (m < 0) return refuse("usage: config_onu uboot_sf fast|fast-only|stock");
	if (!co_env_readable()) return refuse("the U-Boot environment cannot be read");
	static char buf[2048];
	struct cu_diff d;
	const char *why = NULL;
	if (cu_sf_compose(&g_cur, m, &d, buf, sizeof buf, &why)) return refuse(why);
	if (!d.n) {
		say("nothing");
		return 1;
	}
	return apply_batch(&d, NULL, AB_INTERNAL);
}

/* what a bootdelay other than the stock "3" is, for the line that says it was kept: its value only when it has the shape
 * cu_validate accepts (an optional '-' and 1-6 digits) — any other bytes never reach the log */
static void bootdelay_kept(char *b, size_t cap)
{
	const char *v = co_env_peek("bootdelay");
	const char *q = v && v[0] == '-' ? v + 1 : v;
	size_t n = 0;
	while (q && q[n] >= '0' && q[n] <= '9') n++;
	if (!v) snprintf(b, cap, "bootdelay unset, U-Boot's built-in value kept");
	else if (n >= 1 && n <= 6 && !q[n]) snprintf(b, cap, "bootdelay=%s kept", v);
	else snprintf(b, cap, "bootdelay malformed, kept");
}

int co_uboot_defaults(const char *mode)
{
	int m = str_eq(mode, "fast") ? CU_SF_FAST : str_eq(mode, "fast-only") ? CU_SF_FAST_ONLY : str_eq(mode, "stock") ? CU_SF_STOCK : -1;
	if (m < 0) return refuse("usage: config_onu uboot_defaults fast|fast-only|stock");
	if (!co_env_readable()) return refuse("the U-Boot environment cannot be read");
	static char buf[2048];
	struct cu_diff d;
	const char *why = NULL;
	if (cu_defaults_compose(&g_cur, m, &d, buf, sizeof buf, &why)) return refuse(why);
	char kept[96] = "";
	if (!str_eq(co_env_peek("bootdelay"), CU_BOOTDELAY_STOCK)) bootdelay_kept(kept, sizeof kept);
	if (!d.n) {
		say("nothing (%s: only the stock " CU_BOOTDELAY_STOCK " becomes " CU_BOOTDELAY_OURS ")", kept);
		return 1;
	}
	if (kept[0]) say("%s: only the stock " CU_BOOTDELAY_STOCK " becomes " CU_BOOTDELAY_OURS, kept);
	return apply_batch(&d, NULL, AB_DEFAULTS);
}

/* `config_onu uboot_check FILE`: what uboot_set would say about FILE, nothing written (no base, no undo file) */
int co_uboot_check(const char *file)
{
	static char text[BATCH_MAX + 1];
	struct cu_diff d;
	const char *why = NULL;
	if (!file) { say("refused: usage: config_onu uboot_check <file>"); return 2; }
	long n = read_small(file, text, sizeof text);
	if (n < 0) { say("refused: %s", n == -EFBIG ? "the change file is too big" : "the change file cannot be read"); return 2; }
	if (cu_parse_batch(text, &d, &why)) { say("refused: %s", why); return 2; }
	if (!d.n) {
		say("nothing");
		return 1;
	}
	return apply_batch(&d, NULL, AB_CHECK);
}

int co_uboot_undo(void)
{
	static char text[BATCH_MAX + 1];
	struct cu_diff d;
	const char *why = NULL;
	long n = read_small(UNDO_FILE, text, sizeof text);
	if (n < 0) {
		say("no undo file");
		return 4;
	}
	if (cu_parse_batch(text, &d, &why)) return refuse(why);
	int r = d.n ? apply_batch(&d, NULL, AB_UNDO) : (say("nothing"), 1);
	if (r == 0 || r == 1) unlink(UNDO_FILE);
	return r;
}
