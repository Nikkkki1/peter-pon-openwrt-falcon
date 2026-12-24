// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the install step (install.h).
 */
#include "install.h"
#include "bar.h"
#include "about.h"
#include "probe.h"
#include "json/json.h"
#include "omng_status.h"
#include <stdlib.h>
#include <string.h>

#define T_SMALL 60000u
#define T_DRY 300000u              /* a dry run reads the image and the partitions' hashes (6 s on an MA5671A) */
#define T_RUN 1800000u             /* a run: the flash written and read back; the script itself waits 15 minutes for one write */

void install_free(struct inst *in)
{
	if (in->open)
		tr_close(&in->t);
	if (in->rel_open)
		release_close(&in->rel);
	if (in->password) {
		volatile char *v = in->password;
		for (size_t i = 0; v[i]; i++)
			v[i] = 0;
		free(in->password);
	}
	buf_free(&in->probe);
	buf_free(&in->backup);
	buf_free(&in->facts);
	buf_free(&in->plan);
	buf_free(&in->refused);
	buf_free(&in->end);
	buf_free(&in->steps);
	buf_free(&in->text);
	buf_free(&in->members);
	buf_free(&in->switch_slot);
	memset(in, 0, sizeof *in);
}

/* ---------------------------------------------------------------------------------------------------- the records */
struct recs {
	struct inst *in;
	const struct progress *p;
	struct buf line;
	unsigned n;
	bool over;                  /* the records are steps_over's */
	bool counted;               /* the running firmware says how far its write is */
};

static struct jv jdoc(const struct buf *b)
{
	return jv_at(buf_str(b), buf_str(b) + b->n);
}

/* the text of a plan step's id ("" when the plan names none) */
static void step_text(const struct inst *in, const char *id, char *out, size_t cap)
{
	out[0] = 0;
	struct jv steps, s;
	struct jit it;
	if (!in->plan.n || !jv_get(jdoc(&in->plan), "steps", &steps) || !jit_start(steps, &it))
		return;
	while (jit_next(&it, NULL, &s)) {
		char sid[64] = "";
		jv_get_str(s, "id", sid, sizeof sid);
		if (!strcmp(sid, id)) {
			jv_get_str(s, "text", out, (u32)cap);
			return;
		}
	}
}

static void rec_one(struct recs *r, const char *l, size_t n)
{
	if (n < 5 || strncmp(l, "@pp {", 5))
		return;                    /* a line for a person at the module: never read here */
	struct jv d = jv_at(l + 4, l + n);
	char type[16] = "";
	if (!jv_get_str(d, "type", type, sizeof type))
		return;
	r->n++;
	struct inst *in = r->in;
	struct buf *dst = !strcmp(type, "facts") ? &in->facts : !strcmp(type, "plan") ? &in->plan
			: !strcmp(type, "refused") ? &in->refused : !strcmp(type, "end") ? &in->end : NULL;
	if (dst) {
		buf_reset(dst);
		buf_add(dst, l + 4, n - 4);
		return;
	}
	if (!strcmp(type, "progress")) {
		if (!r->counted)
			bar_measure(BAR_COUNTED, 100);
		r->counted = true;
		bar_count((uint64_t)jv_get_s64(d, "percent", 0));
		return;
	}
	if (strcmp(type, "step"))
		return;
	char id[64] = "", state[16] = "", text[300];
	jv_get_str(d, "id", id, sizeof id);
	jv_get_str(d, "state", state, sizeof state);
	snprintf(in->last_step, sizeof in->last_step, "%s %s", id, state);
	if (!strcmp(id, "handover") && !strcmp(state, "done") && !r->over) {
		/* handed over: the module now does what the step says, and it is over when it has (steps_over) */
		bar_done(id);
		return;
	}
	buf_adds(&in->steps, in->steps.n ? "," : "");
	buf_add(&in->steps, l + 4, n - 4);
	struct buf one = { 0 };
	buf_add(&one, l + 4, n - 4);
	progress_event(r->p, "step", buf_str(&one));
	buf_free(&one);
	/* the step in its plan's words, and how it stands (the record's id and state are in --json); its start is the bar's to say */
	if (!strcmp(state, "start")) {
		bar_step(id);
		return;
	}
	if (!strcmp(state, "done"))
		bar_done(id);
	step_text(in, id, text, sizeof text);
	if (!text[0])
		return;                                     /* a check made before the plan: no words, no line (as on the pages) */
	progress_say(r->p, "  %s — %s", text, state);
}

static int rec_sink(void *ctx, const void *p, size_t n)
{
	struct recs *r = ctx;
	const char *c = p;
	for (size_t i = 0; i < n; i++) {
		if (c[i] == '\n') {
			rec_one(r, buf_str(&r->line), r->line.n);
			buf_reset(&r->line);
		} else
			buf_add(&r->line, c + i, 1);
	}
	return 0;
}

static void rec_flush(struct recs *r)
{
	if (r->line.n)
		rec_one(r, buf_str(&r->line), r->line.n);
	buf_free(&r->line);
}

/* the script's steps that only began (what they start goes on after the script: a restart, a hand-over, the firmware's copy) are
 * over now: said with the record the script could not give. Never before the module has shown it */
static void steps_over(struct inst *in, const struct progress *p)
{
	struct buf all = { 0 };
	struct jv v, w;
	struct jit it, jt;
	buf_printf(&all, "[%s]", buf_str(&in->steps));
	struct recs r = { in, p, { 0 }, 0, true, false };
	if (jit_start(jdoc(&all), &it))
		while (jit_next(&it, NULL, &v)) {
			char id[64] = "", id2[64], last[16] = "", line[160];
			jv_get_str(v, "id", id, sizeof id);
			if (jit_start(jdoc(&all), &jt))
				while (jit_next(&jt, NULL, &w))
					if (jv_get_str(w, "id", id2, sizeof id2) && !strcmp(id, id2))
						jv_get_str(w, "state", last, sizeof last);
			if (strcmp(last, "start"))
				continue;
			int n = snprintf(line, sizeof line, "@pp {\"type\":\"step\",\"id\":\"%s\",\"state\":\"done\"}", id);
			rec_one(&r, line, (size_t)n);
		}
	buf_free(&all);
}

static void get_str(const struct buf *b, const char *path, char *out, size_t cap)
{
	out[0] = 0;
	if (b->n)
		jv_get_str(jdoc(b), path, out, (u32)cap);
}

/* a member as JSON text (null when absent) */
static void put_member(struct buf *out, const struct buf *b, const char *path)
{
	struct jv v;
	if (b->n && jv_get(jdoc(b), path, &v))
		buf_add(out, v.p, v.n);
	else
		buf_adds(out, "null");
}

static void put_raw(struct buf *out, const struct buf *b)
{
	if (b->n)
		buf_add(out, b->p, b->n);
	else
		buf_adds(out, "null");
}

static void put_str(struct buf *out, const char *s)
{
	char tmp[4096];
	strbuf sb;
	sb_init(&sb, tmp, sizeof tmp);
	omng_json_str(&sb, s ? s : "");
	buf_add(out, tmp, sb_ok(&sb) ? sb.len : 0);
}

/* the connection lost before the script wrote anything, on a module that runs another firmware: what usually cuts it there */
#define LOST_BEFORE "The connection was lost before anything was written. A module on the vendor's firmware restarts by itself " \
	"every few minutes while no fibre is connected: wait until it answers again and run the installation again."

/* ---------------------------------------------------------------------------------------------------- the plan, in words */
static void short_val(struct jv v, char *out, size_t cap)
{
	char s[1200];
	if (jv_is_null(v) || !v.n)
		snprintf(out, cap, "(unset)");
	else if (jv_str(v, s, sizeof s))
		snprintf(out, cap, "%.*s%s", 70, s, strlen(s) > 70 ? "…" : "");
	else
		snprintf(out, cap, "%.*s", (int)(v.n < 70 ? v.n : 70), v.p);
}

void img_words(const char *slot, bool capital, char *out, size_t cap)
{
	if (!strncmp(slot, "image", 5) && slot[5] && !slot[6])
		snprintf(out, cap, "%cmage %c", capital ? 'I' : 'i', slot[5]);
	else
		snprintf(out, cap, "%s", slot);
}

static void plan_words(struct inst *in)
{
	struct buf *t = &in->text;
	buf_reset(t);
	struct jv pl = jdoc(&in->plan), a, v;
	struct jit it;
	char mode[32] = "", s[600];
	get_str(&in->plan, "mode", mode, sizeof mode);
	buf_adds(t, "The plan of the installation:\n");
	if (in->experimental)
		buf_printf(t, "  ⚠ the installation calls itself experimental: \"%s\"%s%s%s%s%s\n", in->experimental_text,
			   in->untested[0] ? "\n    " : "", in->untested, in->untested[0] ? " Tell us how it went: " : "",
			   in->untested[0] ? in->untested_link : "", in->untested[0] ? "." : "");
	if (in->offered_is[0])
		buf_printf(t, "  Peter-Pon %s runs now; the release offered, %s, is %s\n", in->running_rev, in->rel.label,
			   !strcmp(in->offered_is, "same") ? (in->copy ? "the SAME release (the firmware copies the running one into the "
			   "other image)" : "the SAME release (it will be installed again)")
			   : !strcmp(in->offered_is, "older") ? "OLDER than the one running" : "newer");
	if (jv_get(pl, "steps", &a) && jit_start(a, &it)) {
		buf_adds(t, "  its stages, in order:\n");
		while (jit_next(&it, NULL, &v)) {
			bool done = false;
			struct jv x;
			if (jv_get(v, "done", &x))
				jv_bool(x, &done);
			jv_get_str(v, "text", s, sizeof s);
			buf_printf(t, "    %s%s\n", s, done ? " (found done already: skipped)" : "");
		}
	}
	/* what is written, in order: seq_plan_text (one line per write, the steps after the script among them) */
	if (jv_get(pl, "boot_settings", &a) && jit_start(a, &it)) {
		buf_adds(t, "  boot settings, in order:\n");
		bool any = false;
		while (jit_next(&it, NULL, &v)) {
			char key[64] = "", now[100], to[100];
			struct jv x;
			jv_get_str(v, "key", key, sizeof key);
			short_val(jv_get(v, "now", &x) ? x : (struct jv){ 0 }, now, sizeof now);
			short_val(jv_get(v, "to", &x) ? x : (struct jv){ 0 }, to, sizeof to);
			buf_printf(t, "    %s: %s -> %s\n", key, now, to);
			any = true;
		}
		/* then the program's own image switch (after the script's writes, as it happens) */
		char sn[2], st[2];
		unsigned step;
		if (seq_switch_setting(in, sn, st, &step)) {
			buf_printf(t, "    committed_image: %s -> %s (by the image switch, step %u)\n", sn, st, step);
			any = true;
		}
		if (!any)
			buf_adds(t, "    none\n");
	}
	if (jv_get(pl, "runtime", &a) && jit_start(a, &it))
		while (jit_next(&it, NULL, &v))
			if (jv_str(v, s, sizeof s))
				buf_printf(t, "  until the next restart: %s\n", s);
	char nb[64] = "", addr[64] = "";
	snprintf(nb, sizeof nb, "%s", in->next_slot);   /* (seq_resolve: the script's, or the one the switch after it makes start) */
	get_str(&in->plan, "address", addr, sizeof addr);
	buf_printf(t, "  starts next: %s\n", !nb[0] ? "not stated" : !strcmp(nb, "linux") ? "the new firmware"
		   : !strncmp(nb, "image", 5) && nb[5] && !nb[6] ? (nb[5] == '0' ? "image 0" : "image 1") : nb);
	if (!strcmp(in->restart_by, "script") || !strcmp(in->restart_by, "user"))
		buf_adds(t, "  the restart: the module restarts by itself after the write\n");
	else
		buf_adds(t, "  the restart: the module is not restarted. Restart it when you want that image to start.\n");
	if (in->backup.n)
		buf_adds(t, "  made first: the backup (read only), as above\n");
	else if (in->backup_required)
		buf_adds(t, "  before it: a backup of every partition (required here: --backup BACKUP_FOLDER)\n");
	buf_printf(t, "  the module answers afterwards at: %s\n", addr[0] ? addr : "the address it has now");
	bool undo = false;
	if (in->back_switch[0]) {
		/* the copy, then the switch: the way back is the switch again */
		buf_printf(t, "  the way back: the image switch again — " PONF_NAME " start %s %s\n", in->address, in->back_switch);
		undo = true;
	} else if (in->back_none[0]) {
		/* the copy kept, or the switch back after --start keep: the image that runs still starts next (the script's own
		 * command would do nothing then) */
		char rw[24];
		img_words(in->back_none, false, rw, sizeof rw);
		buf_printf(t, "  the way back: none needed: %s still starts next\n", rw);
		undo = true;
	} else {
		buf_adds(t, "  the way back (on the module, over SSH):");
		if (jv_get(pl, "undo", &a) && jit_start(a, &it))
			while (jit_next(&it, NULL, &v))
				if (jv_str(v, s, sizeof s)) {
					buf_printf(t, "\n    %s", s);
					undo = true;
				}
		buf_adds(t, undo ? "\n" : !strcmp(mode, "upgrade") ? " none: this image is overwritten in place\n"
			 : " the script names none\n");
	}
	seq_plan_text(in, t);
}

/* ---------------------------------------------------------------------------------------------------- the plan */
static int run_records(struct inst *in, const char *cmd, unsigned limit, const struct progress *p, struct tr_res *r, bool *lost)
{
	struct recs rc = { in, p, { 0 }, 0, false, false };
	buf_reset(&in->facts);
	buf_reset(&in->refused);
	buf_reset(&in->end);
	int k = tr_run_sink(&in->t, cmd, NULL, 0, limit, 0, rec_sink, &rc, r);
	rec_flush(&rc);
	*lost = k != 0;
	return (int)rc.n;
}

static int refusal(struct inst *in, char *err, size_t errlen)
{
	char reason[1200], command[400];
	get_str(&in->refused, "reason", reason, sizeof reason);
	get_str(&in->refused, "command", command, sizeof command);
	/* (the pages have that choice beside the refusal) */
	const char *here = in->own_write && strstr(reason, "over the running version") ? " (here: --where inplace)" : "";
	snprintf(err, errlen, "The installation was refused: %s%s%s%s (nothing was written)", reason, here,
		 command[0] ? " — on the module, over SSH: " : "", command);
	return RC_REFUSED;
}

static int too_old(const struct inst *in, const char *why, char *err, size_t errlen)
{
	(void)why;                                  /* (which record field it lacks: not a person's business) */
	snprintf(err, errlen, "Peter-Pon %s is older than " PONF_FIRST_RELEASE ", the oldest release this program installs. Nothing "
		 "was written", in->rel.label);
	return RC_REFUSED;
}

/* the record fields this program reads, as the scripts' header tables give them since PONF_FIRST_RELEASE: "" when the facts (and
 * the plan, when there is one) carry them all, else the first one missing */
static void records_missing(const struct inst *in, char *what, size_t cap)
{
	what[0] = 0;
	struct jv d = jdoc(&in->facts), x;
	bool b;
	s64 k;
	if (!in->facts.n) {
		snprintf(what, cap, "no facts record");
		return;
	}
	if (!jv_get(d, "experimental", &x) || !jv_bool(x, &b))
		snprintf(what, cap, "facts.experimental");
	else if (!jv_get(d, "running_slot", &x) || !(jv_is_null(x) || jv_is(x, '{')))
		snprintf(what, cap, "facts.running_slot {id, name}");
	else if (!jv_get(d, "backup.complete", &x) || !jv_bool(x, &b) || !jv_get(d, "backup.required", &x) || !jv_s64(x, &k))
		snprintf(what, cap, "facts.backup {required, verified, complete}");
	if (what[0] || !in->plan.n)
		return;
	char r[16] = "", c[200] = "";
	get_str(&in->plan, "restart", r, sizeof r);
	get_str(&in->plan, "restart_command", c, sizeof c);
	struct jv steps, s;
	struct jit it;
	if (strcmp(r, "script") && strcmp(r, "user") && strcmp(r, "none"))
		snprintf(what, cap, "plan.restart (script · user · none)");
	else if (!strcmp(r, "user") && !c[0])
		snprintf(what, cap, "plan.restart_command");
	else if (!jv_get(jdoc(&in->plan), "steps", &steps) || !jit_start(steps, &it))
		snprintf(what, cap, "plan.steps");
	else
		while (jit_next(&it, NULL, &s))
			if (!jv_get(s, "done", &x) || !jv_bool(x, &b)) {
				snprintf(what, cap, "plan.steps[].done");
				break;
			}
}

/* a release label's order: rNNN and a suffix ("" when it is not one) */
static bool rev_parse(const char *s, long *n, const char **suffix)
{
	if (!s || s[0] != 'r' || s[1] < '0' || s[1] > '9')
		return false;
	char *e;
	*n = strtol(s + 1, &e, 10);
	*suffix = e;
	return true;
}

/* the release offered against the one running: same | older | newer, "" when either is not a release label */
static const char *rev_compare(const char *running, const char *offered)
{
	long a, b;
	const char *sa, *sb;
	if (!rev_parse(running, &a, &sa) || !rev_parse(offered, &b, &sb))
		return "";
	int c = a != b ? (b > a ? 1 : -1) : strcmp(sb, sa) > 0 ? 1 : strcmp(sb, sa) < 0 ? -1 : 0;
	return c > 0 ? "newer" : c < 0 ? "older" : "same";
}

/* the helper boards' backup as the script's facts state it (a status run): complete or not */
/* a status or a dry run that ended before its end: its records so far prove nothing (nothing was written) */
static int cut_short(const struct tr_res *r, const char *what, char *err, size_t errlen)
{
	char e[300];
	tr_err_text(r, e, sizeof e);
	if (r->timed_out)
		snprintf(err, errlen, "%s did not finish in time (nothing was written)", what);
	else
		snprintf(err, errlen, "%s ended with code %d before it was complete%s%s (nothing was written)", what, r->rc, e[0] ? ": " : "", e);
	return RC_FAIL;
}

static int helper_status(struct inst *in, const char *remote, const struct progress *p, bool *complete, char *err, size_t errlen)
{
	char cmd[128], what[120];
	struct tr_res r;
	bool lost;
	snprintf(cmd, sizeof cmd, TR_PATH_SET "sh %s status --machine", remote);
	int nrec = run_records(in, cmd, T_DRY, p, &r, &lost);
	bool well = !r.timed_out && r.rc == 0;
	if (!well)
		cut_short(&r, "reading the installation's status", err, errlen);
	tr_res_free(&r);
	if (lost) {
		snprintf(err, errlen, "the connection was lost while the installation's status was read: %s (nothing was written)", in->t.err);
		return RC_FAIL;
	}
	if (!nrec) {
		snprintf(what, sizeof what, "%s printed no machine records (--machine)", in->script);
		return too_old(in, what, err, errlen);
	}
	if (in->refused.n)
		return refusal(in, err, errlen);
	records_missing(in, what, sizeof what);
	if (what[0]) {
		char why[200];
		snprintf(why, sizeof why, "%s's records lack %s", in->script, what);
		return too_old(in, why, err, errlen);
	}
	if (!well)
		return RC_FAIL;
	struct jv x;
	*complete = false;
	if (jv_get(jdoc(&in->facts), "backup.complete", &x))
		jv_bool(x, complete);
	return RC_OK;
}


/* the module's firmware and the release's install.sh both write the other image themselves (OLDER THAN R708: false) */
static bool from_r708(const struct inst *in)
{
	long a, b;
	const char *s;
	return rev_parse(in->revision, &a, &s) && a >= 708 && rev_parse(in->rel.label, &b, &s) && b >= 708;
}

/* OLDER THAN R708 */
static int carry_needs_folder(char *err, size_t errlen)
{
	snprintf(err, errlen, "this image's settings are carried through the backup folder: give --backup BACKUP_FOLDER (a new or "
		 "empty folder; the saved settings hold this module's identity: keep the folder, and do not share it), or --no-carry. "
		 "Nothing was written");
	return RC_REFUSED;
}

/* the steps of the plan's making that come after a backup (which puts its own before them): how much each moves is its share */
static void plan_bar(const struct inst *in, const struct install_opts *o, bool backup_checked)
{
	char w[24];
	if (backup_checked)
		bar_after("ready", 65536, "Checking that the backup is complete");
	bar_after("image", in->rel.image_size, "Sending Peter-Pon to the module's memory");
	bar_after("dry", 262144, "Making the plan");
	img_words(in->run_slot, false, w, sizeof w);
	if (in->carry && !o->dry_run)
		bar_after("carry", 65536, "Saving the settings of %s", w);
}

static int plan_inner(struct inst *in, const char *address, const char *login, const char *password, const struct install_opts *o,
		      const struct progress *p, struct buf *doc, char *err, size_t errlen)
{
	memset(in, 0, sizeof *in);
	snprintf(in->address, sizeof in->address, "%s", address);
	snprintf(in->login, sizeof in->login, "%s", login);
	in->password = xstrdup(password ? password : "");

	/* the release, proven */
	progress_say(p, "opening the release %s", o->release);
	int rc = release_open(o->release, &in->rel, err, errlen);
	in->rel_open = true;
	if (rc)
		return rc;
	struct buf tmp = { 0 };
	int k = release_get(&in->rel, "install.sh", &tmp, err, errlen);
	buf_free(&tmp);
	if (k == REL_UNLISTED)
		return too_old(in, "its SHA256SUMS does not list its scripts, and they print no machine records (--machine)", err, errlen);
	progress_say(p, "  release %s, its firmware image verified by its checksums", in->rel.label);

	/* the probe */
	bar_prepare("Reading the module");
	static struct facts f;
	struct buf text = { 0 };
	struct probe_view v;
	rc = engine_open(&in->t, &f, address, login, password, &in->probe, &text, &v, err, errlen);
	buf_free(&text);
	if (rc)
		return rc;
	in->open = true;
	inst_boot_id(in);
	snprintf(in->running, sizeof in->running, "%s", v.running);
	snprintf(in->revision, sizeof in->revision, "%s", v.revision);
	snprintf(in->board, sizeof in->board, "%s", v.board);
	char script[32] = "", why[600] = "";
	get_str(&in->probe, "verdict.script", script, sizeof script);
	get_str(&in->probe, "verdict.why", why, sizeof why);
	if (!strcmp(v.verdict, "peterpon")) {
		snprintf(in->situation, sizeof in->situation, "upgrade");
		snprintf(in->script, sizeof in->script, "install.sh");
	} else if (!strcmp(v.verdict, "supported") && script[0]) {
		snprintf(in->script, sizeof in->script, "%s", script);
		snprintf(in->situation, sizeof in->situation, "%s", !strcmp(script, "install.sh") ? "free_slot"
			 : !strcmp(script, "g010sa.sh") ? "g010sa" : "pmg3000");
	} else {
		snprintf(err, errlen, "this program installs nothing on this module: %s (nothing was written)", why);
		facts_free(&f);
		return RC_REFUSED;
	}
	char bname[64] = "";
	const char *bn = board_display_name(v.board);
	if (bn)
		snprintf(bname, sizeof bname, "%s", bn);
	else
		get_str(&in->probe, "board.name", bname, sizeof bname);
	in->other_fw = strcmp(v.family, "peterpon") != 0;
	progress_say(p, "  the module: %s, %s", bname[0] ? bname : "a board this program does not name",
		     in->other_fw ? "the vendor's firmware or a community build runs" : "Peter-Pon runs");
	bool helper = !strcmp(in->situation, "g010sa") || !strcmp(in->situation, "pmg3000");
	/* where it goes, what starts after, whether the settings are carried: only what this module offers */
	snprintf(in->folder, sizeof in->folder, "%s", o->backup ? o->backup : "");
	if ((rc = seq_choose(in, o, err, errlen))) {
		facts_free(&f);
		return rc;
	}
	if (!in->other_fw && !strcmp(in->where, "other") && from_r708(in)) {
		in->own_write = true;
		in->keeps = in->carry;
		in->stays = !strcmp(in->start, "keep");
		in->carry = false;
	}
	/* (OLDER THAN R708: the release that runs, into the other image, may be the script's copy, which carries the settings itself:
	 * its dry run says, and the folder is asked for after it) */
	bool same_rel = !in->other_fw && !strcmp(rev_compare(v.revision, in->rel.label), "same");
	if (in->carry && !o->backup && !o->dry_run && !same_rel) {
		facts_free(&f);
		return carry_needs_folder(err, errlen);
	}
	if (!strcmp(in->situation, "free_slot") && !o->backup && !o->dry_run) {
		snprintf(err, errlen, "a backup comes first on this module: give --backup BACKUP_FOLDER (a new or empty folder on this "
			 "computer). "
			 "It is the only copy of this module's laser calibration and identity, and the way back to its firmware. "
			 "Nothing was written");
		facts_free(&f);
		return RC_REFUSED;
	}

	/* the script, proven, onto the module */
	struct buf stext = { 0 };
	if ((k = release_get(&in->rel, in->script, &stext, err, errlen))) {
		facts_free(&f);
		return k == REL_BROKEN ? RC_FAIL : RC_REFUSED;
	}
	char remote[64];
	snprintf(remote, sizeof remote, "/tmp/%s", in->script);
	if (tr_send(&in->t, stext.p, stext.n, remote)) {
		snprintf(err, errlen, "the installation could not be sent to the module: %s (nothing was written)", in->t.err);
		buf_free(&stext);
		facts_free(&f);
		return RC_FAIL;
	}

	/* the backup */
	struct tr_res r;
	bool lost;
	if (helper) {
		/* the backup the script needs, as its facts state it (facts.backup) */
		bool complete = false;
		if ((rc = helper_status(in, remote, p, &complete, err, errlen))) {
			buf_free(&stext);
			facts_free(&f);
			return rc;
		}
		if (!complete) {
			if (!o->backup) {
				snprintf(err, errlen, "a backup comes first, and the conversion verifies it on the module before it converts: give "
					 "--backup BACKUP_FOLDER (a new or empty folder on this computer). It is the only copy of this module's "
					 "calibration and identity, and the way back to its firmware. Nothing was written");
				buf_free(&stext);
				facts_free(&f);
				return RC_REFUSED;
			}
			plan_bar(in, o, true);
			rc = backup_helper(&in->t, in->script, &stext, o->backup, p, &in->backup, err, errlen);
			/* the script's own word that its convert has what it needs now */
			if (!rc)
				bar_step("ready");
			if (!rc && !(rc = helper_status(in, remote, p, &complete, err, errlen)) && !complete) {
				s64 need = jv_get_s64(jdoc(&in->facts), "backup.required", -1);
				struct jv ver;
				unsigned nv = jv_get(jdoc(&in->facts), "backup.verified", &ver) ? jv_count(ver) : 0;
				snprintf(err, errlen, "the backup is in %s, but the conversion does not count it complete (%u of %lld copies "
					 "verified on the module). Nothing was written to the flash", o->backup, nv, (long long)need);
				rc = RC_FAIL;
			}
		} else {
			plan_bar(in, o, false);
			progress_say(p, "  the backup is complete (every copy verified since the module started, or recorded by the "
				     "conversion) — no new backup is needed");
		}
	} else {
		plan_bar(in, o, false);
		if (o->backup && !o->dry_run)
			rc = backup_on(&in->t, &f, &v, address, o->backup, p, &in->backup, err, errlen);
	}
	/* a dry run reads nothing more than the plan needs: the free-slot and upgrade backups are made before the real run */
	in->backup_required = !strcmp(in->situation, "free_slot");
	buf_free(&stext);
	facts_free(&f);
	if (rc)
		return rc;

	/* the image, proven, onto the module */
	struct buf img = { 0 };
	if ((k = release_get(&in->rel, in->rel.image, &img, err, errlen)))
		return k == REL_BROKEN ? RC_FAIL : RC_REFUSED;
	snprintf(in->image_remote, sizeof in->image_remote, "/tmp/%s", in->rel.image);
	bar_step("image");
	bar_measure(BAR_SENT, img.n);
	k = tr_send(&in->t, img.p, img.n, in->image_remote);
	buf_free(&img);
	if (k) {
		snprintf(err, errlen, "the firmware image could not be sent: %s (nothing was written to the flash)", in->t.err);
		return RC_FAIL;
	}

	/* the script's dry run: its plan */
	if (!strcmp(in->situation, "upgrade") && strcmp(in->where, "other"))
		snprintf(in->command, sizeof in->command, "sh %s %s", remote, in->image_remote);
	else if (in->own_write)                     /* (the plan names what the other image holds: confirming it is the yes) */
		snprintf(in->command, sizeof in->command, "sh %s %s --free-slot --replace-other%s%s", remote, in->image_remote,
			 in->keeps ? "" : " --no-settings", in->stays ? " --no-start" : "");
	else if (!strcmp(in->situation, "upgrade"))
		snprintf(in->command, sizeof in->command, "sh %s %s --free-slot", remote, in->image_remote);
	else if (!strcmp(in->situation, "free_slot"))
		snprintf(in->command, sizeof in->command, "sh %s %s --free-slot", remote, in->image_remote);
	else
		snprintf(in->command, sizeof in->command, "sh %s convert %s", remote, in->image_remote);
	char cmd[800];
	snprintf(cmd, sizeof cmd, TR_PATH_SET "%s --dry-run --machine", in->command);
	bar_step("dry");
	buf_reset(&in->plan);
	int nrec = run_records(in, cmd, T_DRY, p, &r, &lost);
	bool well = !r.timed_out && r.rc == 0 && in->end.n;
	char short_of[500] = "";
	if (!well)
		cut_short(&r, "the installation's dry run", short_of, sizeof short_of);
	tr_res_free(&r);
	if (lost) {
		snprintf(err, errlen, "the connection was lost during the dry run: %s (nothing was written)", in->t.err);
		return RC_FAIL;
	}
	char what[200];
	if (!nrec) {
		snprintf(what, sizeof what, "%s printed no machine records (--machine)", in->script);
		return too_old(in, what, err, errlen);
	}
	if (in->refused.n)
		return refusal(in, err, errlen);
	records_missing(in, what, sizeof what);
	if (what[0]) {
		char msg[300];
		snprintf(msg, sizeof msg, "%s's records lack %s", in->script, what);
		return too_old(in, msg, err, errlen);
	}
	if (!in->plan.n) {
		char head[400] = "", now[400] = "";
		get_str(&in->end, "heading", head, sizeof head);
		get_str(&in->end, "now", now, sizeof now);
		snprintf(err, errlen, "the installation gave no plan: %s%s%s (nothing was written)", head, now[0] ? "; " : "", now);
		return RC_REFUSED;
	}
	if (!well) {
		/* a plan was printed, and the run that would check it to its end did not get there */
		snprintf(err, errlen, "%s", short_of);
		return RC_FAIL;
	}
	/* what the plan IS (the script's copy carries the settings itself), the image that starts next, the switch after it */
	seq_resolve(in);
	if ((rc = seq_language(in, o, err, errlen)))
		return rc;
	if (!in->carry)
		bar_drop("carry");
	if (in->carry && !o->backup && !o->dry_run)
		return carry_needs_folder(err, errlen);
	/* this image's settings, carried: OpenWrt's own archive of them, into the backup folder (still before any write; a dry run
	 * takes none) */
	if (in->carry && !o->dry_run && (rc = seq_settings_save(in, p, err, errlen)))
		return rc;
	/* who restarts, what the script says of itself, and the revisions: the records' */
	struct jv x;
	get_str(&in->plan, "restart", in->restart_by, sizeof in->restart_by);
	get_str(&in->plan, "restart_command", in->restart_cmd, sizeof in->restart_cmd);
	in->experimental = false;
	if (jv_get(jdoc(&in->facts), "experimental", &x))
		jv_bool(x, &in->experimental);
	get_str(&in->facts, "experimental_text", in->experimental_text, sizeof in->experimental_text);
	bool ours = false;
	if (jv_get(jdoc(&in->facts), "ours", &x))
		jv_bool(x, &ours);
	if (ours)
		get_str(&in->facts, "release", in->running_rev, sizeof in->running_rev);
	snprintf(in->offered_is, sizeof in->offered_is, "%s", in->running_rev[0] ? rev_compare(in->running_rev, in->rel.label) : "");
	/* a board not yet run on as a real unit (tested.h): the plan says so once */
	char bid[16] = "";
	get_str(&in->probe, "board.id", bid, sizeof bid);
	tested_board_note(bid, in->untested, sizeof in->untested, &in->untested_link);
	plan_words(in);

	/* the document */
	buf_reset(doc);
	buf_adds(doc, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"install-plan\",\"situation\":");
	put_str(doc, in->situation);
	buf_adds(doc, ",\"script\":");
	put_str(doc, in->script);
	buf_adds(doc, ",\"command\":");
	put_str(doc, in->command);
	buf_adds(doc, ",\"release\":{\"label\":");
	put_str(doc, in->rel.label);
	buf_adds(doc, ",\"image\":");
	put_str(doc, in->rel.image);
	buf_adds(doc, "},\"probe\":{\"verdict\":");
	put_member(doc, &in->probe, "verdict");
	buf_adds(doc, ",\"board\":");
	put_member(doc, &in->probe, "board");
	buf_adds(doc, ",\"firmware\":");
	put_member(doc, &in->probe, "firmware");
	buf_adds(doc, ",\"slots\":");
	put_member(doc, &in->probe, "slots");
	buf_adds(doc, "},\"backup\":");
	put_raw(doc, &in->backup);
	while (doc->n && doc->p[doc->n - 1] == '\n')
		doc->n--;
	buf_adds(doc, ",\"untested\":");
	if (in->untested[0]) {
		buf_adds(doc, "{\"text\":");
		put_str(doc, in->untested);
		buf_adds(doc, ",\"link\":");
		put_str(doc, in->untested_link);
		buf_adds(doc, "}");
	} else
		buf_adds(doc, "null");
	buf_printf(doc, ",\"experimental\":%s,\"experimental_text\":", in->experimental ? "true" : "false");
	if (in->experimental_text[0])
		put_str(doc, in->experimental_text);
	else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"restart\":{\"by\":");
	put_str(doc, in->restart_by);
	buf_adds(doc, ",\"command\":");
	if (!strcmp(in->restart_by, "user"))
		put_str(doc, in->restart_cmd);
	else
		buf_adds(doc, "null");
	buf_printf(doc, ",\"by_program\":%s},\"revisions\":{\"running\":", !strcmp(in->restart_by, "user") ? "true" : "false");
	if (in->running_rev[0])
		put_str(doc, in->running_rev);
	else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"offered\":");
	put_str(doc, in->rel.label);
	buf_adds(doc, ",\"offered_is\":");
	if (in->offered_is[0])
		put_str(doc, in->offered_is);
	else
		buf_adds(doc, "null");
	buf_adds(doc, "}");
	seq_plan_json(in, doc);
	buf_adds(doc, ",\"facts\":");
	put_raw(doc, &in->facts);
	buf_adds(doc, ",\"plan\":");
	put_raw(doc, &in->plan);
	buf_adds(doc, ",\"dry_end\":");
	put_raw(doc, &in->end);
	buf_adds(doc, ",\"text\":");
	put_str(doc, buf_str(&in->text));
	buf_adds(doc, "}\n");
	return RC_OK;
}

int install_plan(struct inst *in, const char *address, const char *login, const char *password, const struct install_opts *o,
		 const struct progress *p, struct buf *doc, char *err, size_t errlen)
{
	if (o->switch_to) {
		/* the switch alone: no release, no script — the firmware's own slot switch */
		memset(in, 0, sizeof *in);
		snprintf(in->address, sizeof in->address, "%s", address);
		snprintf(in->login, sizeof in->login, "%s", login);
		in->password = xstrdup(password ? password : "");
		in->switch_only = true;
	}
	int rc = o->switch_to ? seq_switch_plan(in, o->switch_to, p, doc, err, errlen)
			      : plan_inner(in, address, login, password, o, p, doc, err, errlen);
	if (bar_stopping()) {
		rc = RC_FAIL;                               /* (also when it had just been made) */
		buf_reset(doc);
		buf_reset(&in->refused);
		stopped_words(o->backup, in->backup.n > 0, err, errlen);
	}
	if (rc || o->dry_run)
		inst_unsend(in);
	if (rc == RC_FAIL && in->open && in->t.lost && in->other_fw)
		snprintf(err, errlen, "%s%s", in->t.still ? "Nothing moved for a minute. " : "", LOST_BEFORE);
	if (rc == RC_REFUSED && in->refused.n) {
		/* the script's own refusal, as its record states it: the page shows its sentence and its one command */
		buf_reset(doc);
		buf_adds(doc, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"install-plan\",\"situation\":");
		put_str(doc, in->situation);
		buf_adds(doc, ",\"script\":");
		put_str(doc, in->script);
		buf_adds(doc, ",\"refused\":");
		put_raw(doc, &in->refused);
		buf_adds(doc, "}\n");
	}
	return rc;
}

/* ---------------------------------------------------------------------------------------------------- the run */
void inst_boot_id(struct inst *in)
{
	struct tr_res r;
	int k = tr_run(&in->t, "cat /proc/sys/kernel/random/boot_id 2>/dev/null", NULL, 0, T_SMALL, &r);
	in->boot_id[0] = 0;
	if (!k && !r.timed_out && r.rc == 0)
		snprintf(in->boot_id, sizeof in->boot_id, "%.*s", (int)strcspn(buf_str(&r.out), "\r\n"), buf_str(&r.out));
	tr_res_free(&r);
}

static void moved_to(const char *old, const char *host, char *out, size_t cap)
{
	if (!strncmp(old, "sim:", 4) || !host || !host[0]) {
		snprintf(out, cap, "%s", old);
		return;
	}
	const char *c = strrchr(old, ':');
	if (c && old[0] != '[' && strchr(old, ':') == c)
		snprintf(out, cap, "%s%s", host, c);
	else
		snprintf(out, cap, "%s", host);
}

void inst_unsend(struct inst *in)
{
	if (!in->open || !in->image_remote[0])
		return;
	char *q = sh_quote(in->image_remote);
	struct buf cmd = { 0 };
	buf_printf(&cmd, TR_PATH_SET "rm -f %s", q);
	free(q);
	tr_clean(&in->t, buf_str(&cmd));
	buf_free(&cmd);
}

/* what the module does in a step of the script, while it does it (the plan's own words say what is done once it ended) */
static void step_words(const char *id, const char *text, char *out, size_t cap)
{
	static const struct { const char *id, *words; } STEP[] = {
		{ "watchdog", "Switching off the restart without fibre" }, { "write_env", "Writing the boot settings" },
		{ "check_env", "Checking the boot settings" }, { "handover", "Starting the upgrade" },
		{ "copy", "The firmware copies itself, with its settings" }, { "M", "Recording the checked backup" },
		{ "U", "Stopping the vendor firmware's logger" }, { "E", "Writing the boot settings" },
		{ "W1", "Writing the first part of Peter-Pon" }, { "W23", "Starting the rest from the module's memory" },
	};
	for (size_t i = 0; i < sizeof STEP / sizeof STEP[0]; i++)
		if (!strcmp(id, STEP[i].id)) {
			snprintf(out, cap, "%s", STEP[i].words);
			return;
		}
	if (!strncmp(id, "W:", 2)) {
		char w[40];
		img_words(id + 2, false, w, sizeof w);
		snprintf(out, cap, "Writing %s%s", strncmp(w, "image ", 6) ? "partition " : "", w);
		return;
	}
	snprintf(out, cap, "%.*s", (int)(strlen(text) - (text[0] && text[strlen(text) - 1] == '.')), text);
}

/* the module is still writing when the connection ends with the script: the upgrade in place, the Zyxel's conversion */
static bool writes_by_itself(const struct inst *in)
{
	return (!strcmp(in->situation, "upgrade") && !strcmp(in->restart_by, "script") && strcmp(in->where, "other")) ||
	       !strcmp(in->situation, "pmg3000");
}

void install_bar(const struct inst *in)
{
	struct jv steps, s, x;
	struct jit it;
	bar_start(BAR_WRITING, "Starting the installation");
	if (in->switch_only) {
		seq_bar(in);
		return;
	}
	bar_add("check", 1, "Checking the module once more");
	if (jv_get(jdoc(&in->plan), "steps", &steps) && jit_start(steps, &it))
		while (jit_next(&it, NULL, &s)) {
			char id[64] = "", text[300] = "", w[160];
			bool done = false;
			jv_get_str(s, "id", id, sizeof id);
			jv_get_str(s, "text", text, sizeof text);
			if (jv_get(s, "done", &x))
				jv_bool(x, &done);
			if (done || !strcmp(id, "restart"))  /* (found done: skipped · the restart: the wait for the module, below) */
				continue;
			if (!strcmp(id, "write_slot")) {
				char to[24];
				img_words(in->other_slot, false, to, sizeof to);
				snprintf(w, sizeof w, "Writing %s", to[0] ? to : "the image");
			} else
				step_words(id, text, w, sizeof w);
			bar_add(id, 1, "%s", w);
		}
	if (!strcmp(in->restart_by, "user") || !strcmp(in->restart_by, "script")) {
		char addr[64] = "", at[400];
		get_str(&in->plan, "address", addr, sizeof addr);
		moved_to(in->address, addr, at, sizeof at);
		bool sim = !strncmp(at, "sim:", 4);
		bar_add("wait", 1, "%s%s%s", writes_by_itself(in) ? "The module writes and restarts by itself" : "The module restarts",
			sim ? "" : ": waiting for it at ", sim ? "" : at);
	}
	bar_add("look", 1, "Reading what the module runs now");
	seq_bar(in);
	bar_step("check");
}

int inst_wait(struct inst *in, const char *addr, unsigned usual_s, const struct progress *p, struct buf *after, bool *empty_pw)
{
	char before[sizeof in->boot_id];
	bool still = false;
	snprintf(before, sizeof before, "%s", in->boot_id);
	struct buf atext = { 0 };
	tr_close(&in->t);
	in->open = false;
	progress_say(p, "waiting for the module at %s (at most %u s)", addr, INSTALL_WAIT_S);
	bar_wait(INSTALL_WAIT_S, usual_s);
	uint64_t dl = now_ms() + INSTALL_WAIT_S * 1000u;
	sleep_ms(5000);
	static struct facts f;
	char e2[600];
	int rc = -1;
	*empty_pw = false;
	while (now_ms() < dl) {
		buf_reset(after);
		/* the login it had; a module that now runs a fresh Peter-Pon has root with no password yet */
		bool same = !engine_open(&in->t, &f, addr, in->login, in->password, after, &atext, NULL, e2, sizeof e2);
		if (same || (!strcmp(in->login, "root") && in->password[0] &&
			     !engine_open(&in->t, &f, addr, "root", "", after, &atext, NULL, e2, sizeof e2))) {
			facts_free(&f);
			inst_boot_id(in);
			/* (no answer to the question is no new start either: the old one may be going down) */
			if (!before[0] || (in->boot_id[0] && strcmp(before, in->boot_id))) {
				*empty_pw = !same;
				in->open = true;
				rc = 0;
				break;
			}
			tr_close(&in->t);                 /* the start before the restart still answers */
			if (!still)
				progress_say(p, "  the module has not restarted yet");
			still = true;
		}
		sleep_ms(5000);
	}
	buf_free(&atext);
	return rc;
}

int install_run(struct inst *in, const struct progress *p, struct buf *doc, char *err, size_t errlen)
{
	if (in->switch_only)
		return seq_switch_run(in, p, doc, err, errlen);
	char cmd[800];
	snprintf(cmd, sizeof cmd, TR_PATH_SET "%s --machine", in->command);
	progress_say(p, "running the installation");
	buf_reset(&in->steps);
	in->last_step[0] = 0;
	struct tr_res r;
	bool lost;
	run_records(in, cmd, T_RUN, p, &r, &lost);
	int run_rc = r.rc;                          /* (the script's copy hands over to the firmware's engine: its exit code) */
	tr_res_free(&r);
	char undo[1200] = "";
	struct jv a, v;
	struct jit it;
	if (jv_get(jdoc(&in->plan), "undo", &a) && jit_start(a, &it))
		while (jit_next(&it, NULL, &v)) {
			char s[400];
			if (jv_str(v, s, sizeof s))
				snprintf(undo + strlen(undo), sizeof undo - strlen(undo), "%s%s", undo[0] ? "; " : "", s);
		}
	char rcs[16] = "", now[800] = "", next[800] = "", back[800] = "", heading[400] = "",
	     error[800] = "";
	if (in->end.n) {
		struct jv x;
		if (jv_get(jdoc(&in->end), "rc", &x))
			snprintf(rcs, sizeof rcs, "%.*s", (int)(x.n < 15 ? x.n : 15), x.p);
		get_str(&in->end, "now", now, sizeof now);
		get_str(&in->end, "next", next, sizeof next);
		get_str(&in->end, "back", back, sizeof back);
		get_str(&in->end, "heading", heading, sizeof heading);
		get_str(&in->end, "error", error, sizeof error);
	}
	int rc = RC_OK;
	bool restart = false, waited = false, reachable = false, by_us = false, empty_pw = false;
	struct buf after = { 0 }, atext = { 0 }, later = { 0 };
	char newaddr[300] = "";
	if (!in->end.n && !in->last_step[0] && in->other_fw) {
		snprintf(err, errlen, "%s", LOST_BEFORE);
		rc = RC_FAIL;
		goto doc;
	}
	if (!in->end.n) {
		/* lost before the end record: what the script guarantees at that point is its plan's undo */
		char ls[300] = "";
		if (in->last_step[0]) {
			char lid[64];
			snprintf(lid, sizeof lid, "%.*s", (int)strcspn(in->last_step, " "), in->last_step);
			step_text(in, lid, ls, sizeof ls);
		}
		snprintf(err, errlen, "The connection to the module was lost during the installation. Last step reported: %s. The module "
			 "may still finish or stop by itself; this program writes nothing more. Do not power off the module. When it "
			 "answers again, check it: " PONF_NAME " detect %s (then run this installation again: its plan says what is left). "
			 "The way back the plan names (on the module, over SSH): %s", ls[0] ? ls : "none", in->address,
			 undo[0] ? undo : "none named");
		rc = RC_FAIL;
		goto doc;
	}
	if (in->refused.n) {
		rc = refusal(in, err, errlen);
		goto doc;
	}
	/* (no code: the script handed its place to the firmware's copy, whose own code is looked at below) */
	if (strcmp(rcs, "0") && !(in->copy && !strcmp(rcs, "null"))) {
		snprintf(err, errlen, "The installation stopped: %s%s%s.\nNow: %s\nNext: %s%s%s", heading, error[0] ? " — " : "",
			 error, now, next, back[0] ? "\nThe way back (on the module, over SSH): " : "", back);
		rc = RC_FAIL;
		goto doc;
	}
	if (in->copy && run_rc != 0) {
		char ow[24], rw[24];
		img_words(in->other_slot, false, ow, sizeof ow);
		img_words(in->run_slot, true, rw, sizeof rw);
		snprintf(err, errlen, "The firmware's copy into %s did not finish (its exit code %d): %s is not marked bootable. %s runs and "
			 "starts next, as before.", ow, run_rc, ow, rw);
		rc = RC_FAIL;
		goto doc;
	}
	if (in->copy)
		steps_over(in, p);
	/* the restart the plan names: the script's own, or the command it leaves to the user (run here, detached: the connection
	 * drops with it) */
	by_us = !strcmp(in->restart_by, "user");
	restart = by_us || !strcmp(in->restart_by, "script");
	if (by_us) {
		progress_say(p, "restarting the module, as the confirmed plan says");
		char rcmd[400];
		snprintf(rcmd, sizeof rcmd, TR_PATH_SET "(trap '' HUP; sleep 2; %s) </dev/null >/dev/null 2>&1 &", in->restart_cmd);
		tr_run(&in->t, rcmd, NULL, 0, T_SMALL, &r);
		tr_res_free(&r);
	}
	if (restart) {
		char addr[64] = "";
		get_str(&in->plan, "address", addr, sizeof addr);
		moved_to(in->address, addr, newaddr, sizeof newaddr);
		waited = true;
		bool itself = writes_by_itself(in);
		bar_step("wait");
		bar_phase(itself ? BAR_WRITING : BAR_RESTARTING);
		reachable = !inst_wait(in, newaddr, itself && !strcmp(in->board, "sps") ? BAR_USUAL_UPGRADE_S : 0, p, &after, &empty_pw);
		if (!reachable) {
			snprintf(err, errlen, "The installation ended (%s). The module did not answer at %s within %u s.\nNow: %s\nNext: %s "
				 "To check it: " PONF_NAME " detect %s%s%s", heading[0] ? heading : "done", newaddr, INSTALL_WAIT_S, now,
				 next, newaddr, back[0] ? "\nThe way back (on the module, over SSH): " : "", back);
			rc = RC_FAIL;
			goto doc;
		}
	} else {
		static struct facts f;
		char e2[600];
		bar_phase(BAR_NO_PHASE);
		bar_step("look");
		tr_close(&in->t);
		in->open = false;
		if (!engine_open(&in->t, &f, in->address, in->login, in->password, &after, &atext, NULL, e2, sizeof e2)) {
			in->open = true;
			reachable = true;
			facts_free(&f);
		} else {
			snprintf(err, errlen, "The installation ended (%s), but the module did not answer afterwards: %s. The steps after it were "
				 "not made.\nNow: %s\nNext: %s\nTo check it: " PONF_NAME " detect %s", heading[0] ? heading : "done", e2, now, next,
				 in->address);
			rc = RC_FAIL;
			goto doc;
		}
	}
	bar_phase(BAR_NO_PHASE);
	bar_step("look");
	if (reachable) {
		char fam[16] = "", rev[32] = "", slot[16] = "";
		get_str(&after, "firmware.family", fam, sizeof fam);
		get_str(&after, "firmware.revision", rev, sizeof rev);
		get_str(&after, "slots.running", slot, sizeof slot);
		/* every situation installs Peter-Pon: a module that answers with anything else did not start what the script set */
		const char *runs = in->stays ? in->revision : in->rel.label;
		if (strcmp(fam, "peterpon") || strcmp(rev, runs)) {
			snprintf(err, errlen, "The installation ended (%s), but the module answers running %s %s from %s, not Peter-Pon %s."
				 "\nNow: %s\nNext: %s%s%s\nTo check it: " PONF_NAME " detect %s", heading[0] ? heading : "done",
				 !strcmp(fam, "peterpon") ? "Peter-Pon" : !strcmp(fam, "vendor_sdk") ? "the vendor's firmware or a community build"
				 : !strcmp(fam, "openwrt") ? "a community OpenWrt build" : "a firmware this program does not know", rev,
				 slot[0] ? slot : "?", runs, now, next, back[0] ? "\nThe way back (on the module, over SSH): " : "", back,
				 newaddr[0] ? newaddr : in->address);
			rc = RC_FAIL;
			goto doc;
		}
		steps_over(in, p);
		char sw[24];
		img_words(slot[0] ? slot : "?", false, sw, sizeof sw);
		if (in->copy) {
			char ow[24], rw[24];
			img_words(in->other_slot, true, ow, sizeof ow);
			img_words(in->run_slot, false, rw, sizeof rw);
			progress_say(p, "  %s now holds the firmware's own copy of %s, with its settings, read back", ow, rw);
		}
		if (in->stays) {
			char ow[24];
			img_words(in->other_slot, true, ow, sizeof ow);
			progress_say(p, "  %s now holds Peter-Pon %s%s, read back", ow, in->rel.label, in->keeps ? ", with this image's settings" : "");
		}
		progress_say(p, "now: %s %s runs from %s", !strcmp(fam, "peterpon") ? "Peter-Pon" : fam, rev, sw);
		/* the steps the plan states after the script: the settings carried, the firmware's copy, the slot switch */
		rc = seq_after(in, newaddr[0] ? newaddr : in->address, p, &later, &after, err, errlen);
		/* backed up: a backup made by this run, or one the script counts complete and requires (as the page says it) */
		struct jv fb;
		bool complete = false;
		bool backed = (in->backup.n && jv_is(jdoc(&in->backup), '{')) ||
			      (jv_get(jdoc(&in->facts), "backup.complete", &fb) && jv_bool(fb, &complete) && complete &&
			       jv_get_s64(jdoc(&in->facts), "backup.required", 0) > 0);
		if (!rc && !strcmp(in->where, "both"))
			/* the copy made both images the same release: no way back on the module, only the backup */
			progress_say(p, "Both images hold Peter-Pon %s. The firmware that ran before %s.", in->rel.label,
				     backed ? "is in the backup folder" : "was not backed up");
		else if (!rc && in->back_none[0]) {
			/* the switch back took (or nothing was switched): the image that ran still starts next */
			char rw[24];
			img_words(in->back_none, false, rw, sizeof rw);
			progress_say(p, "the way back: none needed: %s still starts next", rw);
		} else if (back[0])
			/* (a step after the script failed — the switch back among them: the script's own command is what is true now) */
			progress_say(p, "the way back (on the module, over SSH): %s", back);
		progress_say(p, "next: set it up — " PONF_NAME " setup %s", newaddr[0] ? newaddr : in->address);
	}
doc:
	buf_reset(doc);
	buf_adds(doc, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"install\",\"situation\":");
	put_str(doc, in->situation);
	buf_adds(doc, ",\"script\":");
	put_str(doc, in->script);
	buf_adds(doc, ",\"steps\":[");
	buf_add(doc, in->steps.p, in->steps.n);
	buf_adds(doc, "],\"last_step\":");
	put_str(doc, in->last_step);
	buf_adds(doc, ",\"end\":");
	put_raw(doc, &in->end);
	buf_adds(doc, ",\"refused\":");
	put_raw(doc, &in->refused);
	buf_printf(doc, ",\"lost_before_writing\":%s", !in->end.n && !in->last_step[0] && in->other_fw ? "true" : "false");
	buf_printf(doc, ",\"lost\":%s,\"restart\":{\"expected\":%s,\"by_program\":%s,\"waited\":%s,\"address\":", in->end.n ? "false" : "true",
		   restart ? "true" : "false", by_us ? "true" : "false", waited ? "true" : "false");
	put_str(doc, newaddr[0] ? newaddr : in->address);
	/* empty_password: the module answered only to root with no password (a fresh Peter-Pon: the set-up logs in so) */
	buf_printf(doc, ",\"limit_s\":%u,\"reachable\":%s,\"empty_password\":%s},\"now\":", INSTALL_WAIT_S,
		   reachable ? "true" : "false", empty_pw ? "true" : "false");
	if (reachable) {
		buf_adds(doc, "{\"verdict\":");
		put_member(doc, &after, "verdict");
		buf_adds(doc, ",\"firmware\":");
		put_member(doc, &after, "firmware");
		buf_adds(doc, ",\"slots\":");
		put_member(doc, &after, "slots");
		buf_adds(doc, "}");
	} else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"undo\":");
	put_member(doc, &in->plan, "undo");
	/* the steps after the script, as they went: [{id, state, text}] */
	buf_adds(doc, ",\"later\":[");
	buf_add(doc, later.p, later.n);
	buf_adds(doc, "],\"error\":");
	if (rc)
		put_str(doc, err);
	else
		buf_adds(doc, "null");
	buf_adds(doc, "}\n");
	buf_free(&after);
	buf_free(&atext);
	buf_free(&later);
	return rc;
}

int engine_backup_release(const char *address, const char *login, const char *password, const char *folder,
			  const char *release, const struct progress *p, struct buf *result, char *err, size_t errlen)
{
	static struct release rel;
	int rc = release_open(release, &rel, err, errlen);
	if (rc) {
		release_close(&rel);
		return rc;
	}
	struct transport t;
	static struct facts f;
	struct buf pj = { 0 }, pt = { 0 };
	struct probe_view v;
	rc = engine_open(&t, &f, address, login, password, &pj, &pt, &v, err, errlen);
	if (!rc) {
		char script[32] = "";
		get_str(&pj, "verdict.script", script, sizeof script);
		if (!strcmp(v.verdict, "supported") && (!strcmp(script, "g010sa.sh") || !strcmp(script, "pmg3000.sh"))) {
			struct buf text = { 0 };
			int k = release_get(&rel, script, &text, err, errlen);
			rc = k == REL_OK ? backup_helper(&t, script, &text, folder, p, result, err, errlen) : k == REL_BROKEN ? RC_FAIL : RC_REFUSED;
			buf_free(&text);
		} else
			rc = backup_on(&t, &f, &v, address, folder, p, result, err, errlen);
		tr_close(&t);
		facts_free(&f);
	}
	buf_free(&pj);
	buf_free(&pt);
	release_close(&rel);
	return rc;
}
