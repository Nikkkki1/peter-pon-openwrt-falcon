// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the backup (engine.h engine_backup) — every flash partition of the module to a folder on this computer.
 *
 * WHAT IS READ: the top-level partitions of U-Boot's flash map (mtdparts= on the kernel command line: a partition inside another,
 * such as the T&W boot loader's root file system window or mtdsplit's kernel / rootfs, is part of its parent's file), each by
 * its /dev/mtdN. Each partition is hashed first (md5sum on the module: the manifest's md5), then read ONCE (tr_stream: tee into
 * md5sum, so the module names the md5 of exactly the bytes it sent); the copy must equal that md5 — and, for a partition the
 * firmware does not write while it runs, the one taken a moment before (else it is read again, three times at most).
 * THE FOLDER, in the form the board scripts' PC helpers write (g010sa_pc.sh, pmg3000_pc.sh):
 *   NAME.bin       one per partition, NAME U-Boot's partition name (the running slot under its slot name, image0 / image1)
 *   manifest.txt   in the helpers' form ("[ponfigurator]   NAME  /dev/mtdN  0xOFFSET  SIZE B  md5 …", the "backed up as read,
 *                  never compared again:" line), and which hash the module proved
 *   MD5SUMS        md5sum's form, the files in the map's order
 *   SHA256SUMS     computed on this computer: the vendors' firmwares have no sha256sum
 *   ponfigurator.log  what this run did, step by step — names, sizes and hashes only, never a file's contents
 * ON A BOARD WITH A CONVERSION SCRIPT (the Nokia G-010S-A, the Zyxel PMG3000-D20B on their own layouts) the backup is only ever
 * the script's (backup_helper, from a release; without one it is refused): its `backup` record names the partitions, their
 * files and how each is kept (a partition the firmware writes while it runs "as read": its copy the module's single read, never
 * compared again), each file is the script's `read`, and each copy is uploaded back and proven by the script's `verify-backup`,
 * which is also the proof its `convert` asks for in the same start: one backup for the user and for the conversion.
 * THE COPIES SENT BACK lie in the module's /tmp, its memory: each is removed as it is verified, and the ones a stopped run left
 * are removed by their names, before the first is sent and on every way out (the folder also holds the script's own records).
 */
#include "engine.h"
#include "bar.h"
#include "install.h"
#include "probe.h"
#include "tr.h"
#include "mtd/mtd.h"
#include "sha256/sha256.h"
#include "omng_status.h"
#include "json/json.h"
#include <mbedtls/md5.h>
#include <zlib.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* what the module does alone, with nothing moving (a transfer has no such limit: TR_STILL_MS). Measured on an MA5671A: 16 MB
 * hashed and then read over the network, 15 s with Peter-Pon and 34 s with the vendor's firmware */
#define T_PART 120000u             /* one partition hashed, or compared with its copy */
#define T_FLASH 300000u            /* every partition hashed */
#define T_SMALL 30000u
#define MAXP 32

struct bpart {
	char name[32], mtdname[32];
	unsigned mtd;
	uint64_t off, size;
	bool asread;
	char md5_before[33], md5[33], sha256[65];
	uint32_t crc;
};

struct plan {
	struct bpart p[MAXP];
	unsigned n;
};

static int plan_make(const struct facts *f, const struct probe_view *v, struct plan *pl, char *err, size_t errlen)
{
	struct mtd_row m[MAXP];
	struct mtdparts_part mp[MAXP];
	memset(pl, 0, sizeof *pl);
	u32 nm = f->r[PF_MTD].ok ? mtd_rows(buf_str(&f->r[PF_MTD].out), f->r[PF_MTD].out.n, m, MAXP) : 0;
	size_t vl = 0;
	const char *val = f->r[PF_CMDLINE].ok ? mtdparts_value(buf_str(&f->r[PF_CMDLINE].out), f->r[PF_CMDLINE].out.n, &vl) : NULL;
	int np = val ? mtdparts_parse(val, vl, mp, MAXP) : -1;
	if (!nm || nm > MAXP || np <= 0) {
		snprintf(err, errlen, "the module's flash layout could not be read: nothing was read");
		return RC_REFUSED;
	}
	bool i0 = mtd_row_find(m, nm, "image0") >= 0, i1 = mtd_row_find(m, nm, "image1") >= 0;
	for (int i = 0; i < np; i++) {
		int r = mtd_row_find(m, nm, mp[i].name);
		if (r < 0) {
			snprintf(err, errlen, "the partition %s has no flash partition entry: nothing was read", mp[i].name);
			return RC_REFUSED;
		}
		uint64_t size = mp[i].rest ? m[r].size : mp[i].size;
		bool inside = false;
		for (int k = 0; k < np; k++) {
			uint64_t ks = mp[k].rest ? 0 : mp[k].size;
			if (k != i && ks > size && mp[i].offset >= mp[k].offset && mp[i].offset + size <= mp[k].offset + ks)
				inside = true;
		}
		if (inside)
			continue;
		struct bpart *b = &pl->p[pl->n++];
		snprintf(b->mtdname, sizeof b->mtdname, "%s", mp[i].name);
		snprintf(b->name, sizeof b->name, "%s", mp[i].name);
		if (!strcmp(mp[i].name, "linux") && (i0 != i1))   /* U-Boot renamed the started slot: its file keeps the slot's name */
			snprintf(b->name, sizeof b->name, "%s", i0 ? "image1" : "image0");
		b->mtd = m[r].idx;
		b->off = mp[i].offset;
		b->size = size;
	}
	return RC_OK;
}

/* the copy as it arrives: to the file and through the PC's two hashes */
struct copy {
	FILE *f;
	mbedtls_md5_context md5;
	struct sha256 sha;
	uint32_t crc;
	bool bad;
};

static int copy_sink(void *ctx, const void *p, size_t n)
{
	struct copy *c = ctx;
	if (fwrite(p, 1, n, c->f) != n) {
		c->bad = true;
		return 1;
	}
	mbedtls_md5_update(&c->md5, p, n);
	sha256_update(&c->sha, p, n);
	c->crc = (uint32_t)crc32(c->crc, p, (uInt)n);
	return 0;
}

struct run {
	const struct progress *p;
	FILE *log;
};

__attribute__((format(printf, 2, 3))) static void say_both(struct run *r, const char *fmt, ...)
{
	char line[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	if (r->log)
		fprintf(r->log, "%s\n", line);
	progress_say(r->p, "%s", line);
}

/* a line of the folder's log only: a step the bar names already */
__attribute__((format(printf, 2, 3))) static void log_line(struct run *r, const char *fmt, ...)
{
	va_list ap;
	if (!r->log)
		return;
	va_start(ap, fmt);
	vfprintf(r->log, fmt, ap);
	va_end(ap);
	fputc('\n', r->log);
}

static char *in_folder(const char *folder, const char *name)
{
	struct buf b = { 0 };
	buf_printf(&b, "%s/%s", folder, name);
	return (char *)b.p;
}

/* one partition into its file; 0, -1 the connection is gone, -2 it did not read right (err) */
static int read_part(struct transport *t, struct run *run, const char *folder, struct bpart *b, char *err, size_t errlen)
{
	char dev[32];
	snprintf(dev, sizeof dev, "/dev/mtd%u", b->mtd);
	for (int attempt = 1; attempt <= 3; attempt++) {
		/* the md5 a moment before: the manifest's */
		struct tr_res r;
		char cmd[96];
		snprintf(cmd, sizeof cmd, TR_PATH_SET "md5sum %s", dev);
		bar_measure(BAR_NONE, 0);
		if (tr_run(t, cmd, NULL, 0, T_PART, &r)) {
			tr_res_free(&r);
			snprintf(err, errlen, "the connection was lost while %s was hashed: %s", b->name, t->err);
			return -1;
		}
		int ok = !r.timed_out && r.rc == 0 && strspn(buf_str(&r.out), "0123456789abcdef") >= 32;
		if (ok)
			snprintf(b->md5_before, sizeof b->md5_before, "%.32s", buf_str(&r.out));
		tr_res_free(&r);
		if (!ok) {
			snprintf(err, errlen, "%s could not be hashed on the module", b->name);
			return -2;
		}
		/* the one read */
		char fn[64];
		snprintf(fn, sizeof fn, "%s.bin", b->name);
		char *path = in_folder(folder, fn);
		struct copy c;
		memset(&c, 0, sizeof c);
		c.f = fopen(path, "wb");
		if (!c.f) {
			snprintf(err, errlen, "%s could not be written on this computer", path);
			free(path);
			return -2;
		}
		mbedtls_md5_init(&c.md5);
		mbedtls_md5_starts(&c.md5);
		sha256_init(&c.sha);
		uint64_t got = 0;
		char sent[33];
		bar_measure(BAR_GOT, b->size);
		int k = tr_stream(t, dev, copy_sink, &c, &got, sent);
		bool wrote = fclose(c.f) == 0 && !c.bad;
		uint8_t h[32];
		mbedtls_md5_finish(&c.md5, h);
		hex_of(h, 16, b->md5);
		mbedtls_md5_free(&c.md5);
		sha256_final(&c.sha, h);
		hex_of(h, 32, b->sha256);
		b->crc = c.crc;
		free(path);
		if (k == -1) {
			snprintf(err, errlen, "the connection was lost while %s was read: %s", b->name, t->err);
			return -1;
		}
		if (k || !wrote) {
			snprintf(err, errlen, "%s: %s", b->name, k ? t->err : "the copy could not be written on this computer");
			return -2;
		}
		if (got != b->size || strcmp(b->md5, sent)) {
			snprintf(err, errlen, "%s: the copy (%llu bytes, md5 %s) is not what the module sent (%llu bytes expected, md5 %s)",
				 b->name, (unsigned long long)got, b->md5, (unsigned long long)b->size, sent);
			return -2;
		}
		if (!strcmp(b->md5, b->md5_before))
			return 0;
		say_both(run, "  %s changed between its hash and its read (md5 %s, then %s): read again", b->name, b->md5_before, b->md5);
	}
	snprintf(err, errlen, "%s kept changing while it was read (three reads): the firmware writes it while it runs", b->name);
	return -2;
}

static int write_text(const char *folder, const char *name, const struct buf *b)
{
	char *p = in_folder(folder, name);
	int r = write_file(p, b->p, b->n);
	free(p);
	return r;
}

static int folder_new(const char *folder, char *err, size_t errlen)
{
	if (path_is_dir(folder)) {
		if (!dir_empty(folder)) {
			snprintf(err, errlen, "%s is not empty: give a new backup folder (a backup is never written over another)", folder);
			return RC_REFUSED;
		}
	} else if (make_dir(folder)) {
		snprintf(err, errlen, "the backup folder %s could not be made", folder);
		return RC_FAIL;
	}
	return RC_OK;
}

int engine_backup(const char *address, const char *login, const char *password, const char *folder,
		  const struct progress *p, struct buf *result, char *err, size_t errlen)
{
	int rc = folder_new(folder, err, errlen);
	if (rc)
		return rc;
	struct transport t;
	static struct facts f;
	struct buf pj = { 0 }, pt = { 0 };
	struct probe_view v;
	rc = engine_open(&t, &f, address, login, password, &pj, &pt, &v, err, errlen);
	char script[32] = "";
	if (!rc)
		jv_get_str(jv_at(buf_str(&pj), buf_str(&pj) + pj.n), "verdict.script", script, sizeof script);
	buf_free(&pj);
	buf_free(&pt);
	if (rc)
		return rc;
	if (!strcmp(script, "g010sa.sh") || !strcmp(script, "pmg3000.sh")) {
		/* the board's conversion script owns this backup: its partitions, their names and how each is kept are its records' */
		snprintf(err, errlen, "on this module the backup is made by the release's conversion: give --release RELEASE (the release "
			 "or its unpacked folder). Nothing was read");
		facts_free(&f);
		tr_close(&t);
		return RC_REFUSED;
	}
	rc = backup_on(&t, &f, &v, address, folder, p, result, err, errlen);
	facts_free(&f);
	tr_close(&t);
	return rc;
}

int backup_on(struct transport *t, const struct facts *f, const struct probe_view *vp, const char *address, const char *folder,
	      const struct progress *p, struct buf *result, char *err, size_t errlen)
{
	int rc = folder_new(folder, err, errlen);
	if (rc)
		return rc;
	struct probe_view v = *vp;
	static struct plan pl;
	rc = plan_make(f, &v, &pl, err, errlen);
	if (rc)
		return rc;
	char *lp = in_folder(folder, "ponfigurator.log");
	struct run run = { p, fopen(lp, "w") };
	free(lp);
	uint64_t total = 0;
	for (unsigned i = 0; i < pl.n; i++) {
		char id[48], w[40];
		total += pl.p[i].size;
		snprintf(id, sizeof id, "read:%s", pl.p[i].name);
		img_words(pl.p[i].name, false, w, sizeof w);
		bar_add(id, pl.p[i].size, "Copying %s", w);
	}
	say_both(&run, "backup of the module at %s (board %s) into %s: %u partitions, %llu KiB", address,
		 v.board[0] ? v.board : "unknown", folder, pl.n, (unsigned long long)(total >> 10));
	for (unsigned i = 0; i < pl.n && !rc; i++) {
		struct bpart *b = &pl.p[i];
		char id[48];
		snprintf(id, sizeof id, "read:%s", b->name);
		log_line(&run, "reading %s (%llu KiB)", b->name, (unsigned long long)(b->size >> 10));
		bar_step(id);
		int k = read_part(t, &run, folder, b, err, errlen);
		if (k) {
			rc = RC_FAIL;
			size_t l = strlen(err);
			snprintf(err + l, errlen - l, " — the module was only read, nothing on it changed; this backup folder is not a "
				 "complete backup: run the backup again into a new backup folder");
			break;
		}
		say_both(&run, "  %s: %llu bytes, md5 %s (the module's, of the bytes it sent)", b->name, (unsigned long long)b->size,
			 b->md5);
	}
	if (rc) {
		if (bar_stopping())
			stopped_words(folder, false, err, errlen);
		say_both(&run, "%s%s", bar_stopping() ? "" : "STOPPED: ", err);
		if (run.log)
			fclose(run.log);
		return rc;
	}

	/* the sums and the manifest, in the helpers' forms */
	struct buf md5s = { 0 }, shas = { 0 }, man = { 0 };
	const char *w = PONF_NAME;
	buf_printf(&man, "[%s] this module's flash (%llu MiB), one file per partition:\n", w, (unsigned long long)(total >> 20));
	for (unsigned i = 0; i < pl.n; i++) {
		struct bpart *b = &pl.p[i];
		char dev[32];
		snprintf(dev, sizeof dev, "/dev/mtd%u", b->mtd);
		buf_printf(&man, "[%s]   %-10s %-11s 0x%07llx %8llu B  md5 %s\n", w, b->name, dev, (unsigned long long)b->off,
			   (unsigned long long)b->size, b->md5_before);
		buf_printf(&md5s, "%s  %s.bin\n", b->md5, b->name);
		buf_printf(&shas, "%s  %s.bin\n", b->sha256, b->name);
	}
	buf_printf(&man, "[%s] backed up as read, never compared again: \n", w);
	buf_printf(&man, "[%s] written by " PONF_NAME " " PONF_VERSION ": each NAME.bin is the module's ONE read of its partition, "
		       "and its md5 in MD5SUMS is the one the module computed over the bytes it sent (md5sum on the module); the md5 "
		       "above is the module's a moment before the read. SHA256SUMS was computed on this computer: the vendors' "
		       "firmwares have no sha256sum.\n", w);
	if (write_text(folder, "manifest.txt", &man) || write_text(folder, "MD5SUMS", &md5s) || write_text(folder, "SHA256SUMS", &shas)) {
		snprintf(err, errlen, "the checksum files could not be written in %s (the copies are there; run the backup again into a "
			 "new backup folder)", folder);
		rc = RC_FAIL;
	}
	if (!rc) {
		say_both(&run, "DONE: %u files in %s, each the module's own read verified by its md5; MD5SUMS, SHA256SUMS and "
			 "manifest.txt beside them.", pl.n, folder);
		say_both(&run, "This backup folder holds the module's identity (serial, passwords, MAC) and its laser calibration: keep a second copy on "
		 "another drive, and never share it.");
	}
	if (run.log)
		fclose(run.log);

	/* the document */
	static char doc[16384];
	strbuf sb;
	sb_init(&sb, doc, sizeof doc);
	sb_puts(&sb, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"backup\",\"folder\":");
	omng_json_str(&sb, folder);
	sb_puts(&sb, ",\"board\":");
	omng_json_str(&sb, v.board);
	sb_puts(&sb, ",\"layout\":");
	omng_json_str(&sb, v.layout);
	sb_puts(&sb, ",\"form\":");
	omng_json_str(&sb, w);
	sb_puts(&sb, ",\"hash_on_module\":\"md5\",\"files\":[");
	for (unsigned i = 0; i < pl.n; i++) {
		struct bpart *b = &pl.p[i];
		char fn[64];
		snprintf(fn, sizeof fn, "%s.bin", b->name);
		sb_puts(&sb, i ? ",{\"file\":" : "{\"file\":");
		omng_json_str(&sb, fn);
		sb_puts(&sb, ",\"partition\":");
		omng_json_str(&sb, b->mtdname);
		sb_printf(&sb, ",\"mtd\":%u,\"offset\":%llu,\"size\":%llu,\"md5\":\"%s\",\"sha256\":\"%s\",\"kept\":\"%s\"}", b->mtd,
			  (unsigned long long)b->off, (unsigned long long)b->size, b->md5, b->sha256, "exact");
	}
	sb_puts(&sb, "]}\n");
	buf_reset(result);
	buf_add(result, doc, sb_ok(&sb) ? sb.len : 0);
	buf_free(&md5s);
	buf_free(&shas);
	buf_free(&man);
	return rc;
}

/* ---------------------------------------------------------------------------------------------------- the helpers' protocol */
/* the last record of TYPE among the script's --machine lines in text (stdout, or stderr for read), copied into out ("" when none) */
static bool rec_find(const char *text, const char *type, struct buf *out)
{
	char want[40];
	snprintf(want, sizeof want, "@pp {\"type\":\"%s\"", type);
	buf_reset(out);
	for (const char *l = text; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
		if (strncmp(l, want, strlen(want)))
			continue;
		const char *e = strchr(l, '\n');
		buf_reset(out);
		buf_add(out, l + 4, e ? (size_t)(e - l) - 4 : strlen(l) - 4);
	}
	return out->n > 0;
}

static struct jv rec_jv(const struct buf *b)
{
	return jv_at(buf_str(b), buf_str(b) + b->n);
}

/* a refusal's reason from the script's records in text, "" when none */
static void refused_reason(const char *text, char *out, size_t cap)
{
	struct buf r = { 0 };
	out[0] = 0;
	if (rec_find(text, "refused", &r))
		jv_get_str(rec_jv(&r), "reason", out, (u32)cap);
	buf_free(&r);
}

/* why a step of the release's script did not end well: the reason its refusal record states; without one, that it did not finish,
 * or its exit code and what it printed as an error */
static void step_reason(const struct tr_res *r, char *out, size_t cap)
{
	char e[300];
	refused_reason(buf_str(&r->out), out, cap);
	if (out[0])
		return;
	tr_err_text(r, e, sizeof e);
	if (r->timed_out)
		snprintf(out, cap, "it did not finish in time");
	else if (r->rc)
		snprintf(out, cap, "it ended with code %d%s%s", r->rc, e[0] ? ": " : "", e);
}

/* this program's own copies on the module, by their names: whatever is there of them is removed, nothing else of the folder */
static void uploads_clear(struct transport *t, const char *upload, const struct bpart *p, unsigned n)
{
	struct buf cmd = { 0 };
	buf_adds(&cmd, TR_PATH_SET "rm -f");
	for (unsigned i = 0; i < n; i++)
		buf_printf(&cmd, " '%s/%s.bin'", upload, p[i].name);
	tr_clean(t, buf_str(&cmd));
	buf_free(&cmd);
}

static int send_file(struct transport *t, const char *local, const char *remote, char *err, size_t errlen)
{
	struct buf b = { 0 };
	if (read_file(local, &b, (size_t)64 << 20)) {
		snprintf(err, errlen, "%s could not be read on this computer", local);
		return -2;
	}
	bar_measure(BAR_SENT, b.n);
	int k = tr_send(t, b.p, b.n, remote);
	bar_measure(BAR_NONE, 0);
	buf_wipe(&b);
	if (k)
		snprintf(err, errlen, "%s", t->err);
	return k;
}

/* a name the script gives a partition, usable as a file name here and as an argument there */
static bool name_ok(const char *s)
{
	if (!s[0] || strlen(s) > 24)
		return false;
	for (const char *c = s; *c; c++)
		if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-'))
			return false;
	return true;
}

int backup_helper(struct transport *t, const char *script, const struct buf *text, const char *folder, const struct progress *p,
		  struct buf *result, char *err, size_t errlen)
{
	int rc = folder_new(folder, err, errlen);
	if (rc)
		return rc;
	char me[32];
	snprintf(me, sizeof me, "%.*s", (int)strcspn(script, "."), script);    /* the manifest's prefix: the script's name */
	char *lp = in_folder(folder, "ponfigurator.log");
	struct run run = { p, fopen(lp, "w") };
	free(lp);
	char remote[64], cmd[256], upload[128] = "";
	snprintf(remote, sizeof remote, "/tmp/%s", script);
	say_both(&run, "backup into %s by the release's own backup steps", folder);
	struct tr_res r;
	static struct bpart parts[MAXP];
	static char crc32_of[MAXP][32];
	memset(parts, 0, sizeof parts);
	memset(crc32_of, 0, sizeof crc32_of);
	unsigned n = 0, ncrc = 0;
	bool sent_back = false;
	struct buf man = { 0 }, md5s = { 0 }, shas = { 0 }, rec = { 0 };
	bar_prepare("Reading what the flash holds");
	if (tr_send(t, text->p, text->n, remote)) {
		snprintf(err, errlen, "the release's backup steps could not be sent to the module: %s", t->err);
		rc = RC_FAIL;
		goto out;
	}
	/* 1. the script's backup: its lines are manifest.txt (as the helper keeps it); its backup record is what is read, in its
	 *    order — each partition's name (the file's), device, md5 a moment before, how it is kept; where the copies go back */
	snprintf(cmd, sizeof cmd, TR_PATH_SET "sh %s backup --machine", remote);
	if (tr_run(t, cmd, NULL, 0, T_FLASH, &r)) {
		snprintf(err, errlen, "the connection was lost: %s", t->err);
		tr_res_free(&r);
		rc = RC_FAIL;
		goto out;
	}
	if (r.timed_out || r.rc) {
		char why[600];
		step_reason(&r, why, sizeof why);
		snprintf(err, errlen, "the release's %s: %s — nothing was read",
			 r.rc == 2 && !r.timed_out ? "conversion refused the backup" : "backup steps stopped", why);
		rc = r.rc == 2 ? RC_REFUSED : RC_FAIL;
		tr_res_free(&r);
		goto out;
	}
	for (const char *l = buf_str(&r.out); *l;) {
		const char *e = strchr(l, '\n');
		size_t ln = e ? (size_t)(e - l) + 1 : strlen(l);
		if (strncmp(l, "@pp ", 4))
			buf_add(&man, l, ln);
		l += ln;
	}
	struct jv list, x;
	struct jit it;
	if (!rec_find(buf_str(&r.out), "backup", &rec) || !jv_get(rec_jv(&rec), "partitions", &list) || !jit_start(list, &it) ||
	    !jv_get_str(rec_jv(&rec), "upload", upload, sizeof upload) || upload[0] != '/' ||
	    upload[strspn(upload, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/._-")]) {
		snprintf(err, errlen, "the release is too old for this program (the oldest release it installs is " PONF_FIRST_RELEASE
			 ") — nothing was read");
		rc = RC_REFUSED;
		tr_res_free(&r);
		goto out;
	}
	tr_res_free(&r);
	while (n < MAXP && jit_next(&it, NULL, &x)) {
		struct bpart *b = &parts[n];
		char keep[16] = "";
		jv_get_str(x, "name", b->name, sizeof b->name);
		jv_get_str(x, "md5", b->md5_before, sizeof b->md5_before);
		jv_get_str(x, "keep", keep, sizeof keep);
		b->off = (uint64_t)jv_get_s64(x, "offset", 0);
		b->size = (uint64_t)jv_get_s64(x, "bytes", 0);
		b->asread = !strcmp(keep, "as_read");
		if (!name_ok(b->name) || strlen(b->md5_before) != 32 || (!b->asread && strcmp(keep, "exact")) || !b->size) {
			snprintf(err, errlen, "the release's backup names a partition this program cannot take (%.40s) — nothing was read",
				 b->name);
			rc = RC_FAIL;
			goto out;
		}
		n++;
	}
	if (!n) {
		snprintf(err, errlen, "the release's backup names no partition — nothing was read");
		rc = RC_FAIL;
		goto out;
	}
	if (jv_get(rec_jv(&rec), "crc32", &list) && jit_start(list, &it))
		while (ncrc < MAXP && jit_next(&it, NULL, &x))
			if (jv_str(x, crc32_of[ncrc], sizeof crc32_of[0]))
				ncrc++;
	for (unsigned pass = 0; pass < 2; pass++)
		for (unsigned i = 0; i < n; i++) {
			char id[48], w[40];
			snprintf(id, sizeof id, "%s:%s", pass ? "check" : "read", parts[i].name);
			img_words(parts[i].name, false, w, sizeof w);
			bar_add(id, parts[i].size, pass ? "Checking the copy of %s" : "Copying %s", w);
		}
	/* 2. each partition: the script's ONE read, its read record the md5 of exactly the bytes it sent (on stderr, beside its
	 *    own line: the data stream stays the partition's bytes) */
	for (unsigned i = 0; i < n && !rc; i++) {
		struct bpart *b = &parts[i];
		char fn[64], id[48];
		snprintf(id, sizeof id, "read:%s", b->name);
		log_line(&run, "reading %s", b->name);
		bar_step(id);
		snprintf(fn, sizeof fn, "%s.bin", b->name);
		char *path = in_folder(folder, fn);
		struct copy c;
		memset(&c, 0, sizeof c);
		c.f = fopen(path, "wb");
		free(path);
		if (!c.f) {
			snprintf(err, errlen, "%s could not be written on this computer", fn);
			rc = RC_FAIL;
			break;
		}
		mbedtls_md5_init(&c.md5);
		mbedtls_md5_starts(&c.md5);
		sha256_init(&c.sha);
		snprintf(cmd, sizeof cmd, TR_PATH_SET "sh %s read %s --machine", remote, b->name);
		bar_measure(BAR_GOT, b->size);
		int k = tr_run_sink(t, cmd, NULL, 0, 0, TR_STILL_MS, copy_sink, &c, &r);
		bool wrote = fclose(c.f) == 0 && !c.bad;
		uint8_t h[32];
		mbedtls_md5_finish(&c.md5, h);
		hex_of(h, 16, b->md5);
		mbedtls_md5_free(&c.md5);
		sha256_final(&c.sha, h);
		hex_of(h, 32, b->sha256);
		b->crc = c.crc;
		char sent[40] = "", rname[40] = "";
		s64 sbytes = -1;
		if (rec_find(buf_str(&r.err), "read", &rec)) {
			jv_get_str(rec_jv(&rec), "md5", sent, sizeof sent);
			jv_get_str(rec_jv(&rec), "name", rname, sizeof rname);
			sbytes = jv_get_s64(rec_jv(&rec), "bytes", -1);
		}
		bool ok = !k && !r.timed_out && r.rc == 0 && wrote && !strcmp(rname, b->name) && sbytes == (s64)b->size;
		tr_res_free(&r);
		if (k) {
			snprintf(err, errlen, "the connection was lost while %s was read: %s", b->name, t->err);
			rc = RC_FAIL;
		} else if (!ok || strcmp(b->md5, sent)) {
			snprintf(err, errlen, "%s: the copy (md5 %s) is not what the module sent (md5 %s)", b->name, b->md5, sent[0] ? sent : "?");
			rc = RC_FAIL;
		} else if (!b->asread && strcmp(b->md5, b->md5_before)) {
			snprintf(err, errlen, "%s: the copy (md5 %s) is not what the module read a moment ago (md5 %s)", b->name, b->md5,
				 b->md5_before);
			rc = RC_FAIL;
		} else
			say_both(&run, "  %s: md5 %s (the module's, of the bytes it sent)%s", b->name, b->md5,
				 b->asread ? "; kept as read (the firmware writes it while it runs)" : "");
	}
	/* 3. the script's own proof: each copy uploaded back to the folder its record names and compared with the flash
	 *    (verify-backup: its end record says verified, with the partition's name) */
	if (!rc) {
		snprintf(cmd, sizeof cmd, TR_PATH_SET "mkdir -p '%s'", upload);
		tr_run(t, cmd, NULL, 0, T_SMALL, &r);
		tr_res_free(&r);
		uploads_clear(t, upload, parts, n);
		sent_back = true;
	}
	for (unsigned i = 0; i < n && !rc; i++) {
		struct bpart *b = &parts[i];
		char fn[64], up[200], id[48];
		snprintf(fn, sizeof fn, "%s.bin", b->name);
		snprintf(up, sizeof up, "%s/%s.bin", upload, b->name);
		snprintf(id, sizeof id, "check:%s", b->name);
		log_line(&run, "checking %s on the module (sent back and compared)", b->name);
		bar_step(id);
		char *path = in_folder(folder, fn);
		int k = send_file(t, path, up, err, errlen);
		free(path);
		if (k) {
			char w[700];
			snprintf(w, sizeof w, "%s", err);
			snprintf(err, errlen, "the copy of %s could not be checked: %s", b->name, w);
			rc = RC_FAIL;
			break;
		}
		snprintf(cmd, sizeof cmd, TR_PATH_SET "sh %s verify-backup %s --machine", remote, b->name);
		if (tr_run(t, cmd, NULL, 0, T_PART, &r)) {
			snprintf(err, errlen, "the connection was lost while %s was checked: %s", b->name, t->err);
			rc = RC_FAIL;
		} else {
			char outcome[16] = "", vname[40] = "", why[600];
			struct jv vl, v0;
			struct jit vi;
			if (rec_find(buf_str(&r.out), "end", &rec)) {
				jv_get_str(rec_jv(&rec), "outcome", outcome, sizeof outcome);
				if (jv_get(rec_jv(&rec), "verified", &vl) && jit_start(vl, &vi) && jit_next(&vi, NULL, &v0))
					jv_str(v0, vname, sizeof vname);
			}
			if (r.timed_out || r.rc || strcmp(outcome, "verified") || strcmp(vname, b->name)) {
				step_reason(&r, why, sizeof why);
				snprintf(err, errlen, "%s: the module does not say the copy equals its flash%s%s", b->name, why[0] ? ": " : "", why);
				rc = RC_FAIL;
			}
		}
		tr_res_free(&r);
	}
	if (rc) {
		size_t l = strlen(err);
		snprintf(err + l, errlen - l, " — the module was only read; this backup folder is not a complete backup: run the backup again "
			 "into a new backup folder");
		if (bar_stopping())
			stopped_words(folder, false, err, errlen);
		say_both(&run, "%s%s", bar_stopping() ? "" : "STOPPED: ", err);
		goto out;
	}
	for (unsigned i = 0; i < n; i++) {
		buf_printf(&md5s, "%s  %s.bin\n", parts[i].md5, parts[i].name);
		buf_printf(&shas, "%s  %s.bin\n", parts[i].sha256, parts[i].name);
	}
	/* the CRC32 lines the script's lines ask the PC to add to manifest.txt (its record's crc32: the serial recovery's) */
	for (unsigned k = 0; k < ncrc; k++)
		for (unsigned i = 0; i < n; i++)
			if (!strcmp(parts[i].name, crc32_of[k]))
				buf_printf(&man, "%s.bin CRC32 %08x\n", parts[i].name, parts[i].crc);
	if (write_text(folder, "manifest.txt", &man) || write_text(folder, "MD5SUMS", &md5s) || write_text(folder, "SHA256SUMS", &shas)) {
		snprintf(err, errlen, "the checksum files could not be written in %s", folder);
		rc = RC_FAIL;
		goto out;
	}
	say_both(&run, "DONE: %u files in %s, each the module's own read and checked again by the module (the check the conversion "
		 "needs, until the module restarts); MD5SUMS, SHA256SUMS and manifest.txt beside them.", n, folder);
	say_both(&run, "This backup folder holds the module's identity (serial, passwords, MAC) and its laser calibration: keep a second copy on "
		 "another drive, and never share it.");
	buf_reset(result);
	buf_printf(result, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"backup\",\"folder\":");
	{
		char fq[2200];
		strbuf sb;
		sb_init(&sb, fq, sizeof fq);
		omng_json_str(&sb, folder);
		buf_add(result, fq, sb_ok(&sb) ? sb.len : 0);
	}
	buf_printf(result, ",\"form\":\"%s\",\"hash_on_module\":\"md5\",\"proof\":\"%s verify-backup\",\"files\":[", me, script);
	for (unsigned i = 0; i < n; i++)
		buf_printf(result, "%s{\"file\":\"%s.bin\",\"md5\":\"%s\",\"sha256\":\"%s\",\"kept\":\"%s\"}", i ? "," : "", parts[i].name,
			   parts[i].md5, parts[i].sha256, parts[i].asread ? "as_read" : "exact");
	buf_adds(result, "]}\n");
out:
	if (rc && bar_stopping())
		stopped_words(folder, false, err, errlen);
	if (sent_back)
		uploads_clear(t, upload, parts, n);
	if (run.log)
		fclose(run.log);
	buf_free(&man);
	buf_free(&md5s);
	buf_free(&shas);
	buf_free(&rec);
	return rc;
}
