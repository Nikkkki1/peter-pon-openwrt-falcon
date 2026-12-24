// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the install's choices and the steps after the script (install.h: THE CHOICES, THE SWITCH alone).
 *
 * WHAT IS OFFERED comes from the detect document's install_choices (verdict.c: two slots and a known running one) — the page and
 * the console offer nothing else, and a choice asked for that the module does not offer is refused before anything is written.
 * THE STEPS AFTER THE SCRIPT are the firmware's own functions, each named here as its pages use it, each answering in a document:
 *   the settings archive   (OLDER THAN R708, install.h) OpenWrt's `sysupgrade -b FILE` (made from the image that runs) and
 *                          `sysupgrade -r FILE` (restored in the new image after its first start), then a restart (`reboot`) that applies it; proven by a
 *                          second archive of the new image: every member of the first is in it, and the identity values' states
 *                          (set / not set, never a value) are those of the image the settings came from
 *   the copy               `ubus call luci.gpon flash_copy_plan '{"settings":true}'` (its job: idle, or refused with each
 *                          reason), `flash_copy_start '{"confirm":"copy","settings":true}'`, then `flash_job_status` until it
 *                          finishes: the running image with its settings into the other one (omng flash_map copy), which it
 *                          marks bootable only after the read-back; which image starts is not changed by it
 *   the switch             `ubus call luci.gpon slot` (current, other, committed, other_ok) and `slot_switch
 *                          '{"confirm":"switch"}'` (the other image starts next; {ok, committed} or {ok, error})
 *   the pages' language    the module's own package manager (lang.c), last: the only step that may fail without ending the run as
 *                          a failed one
 * Nothing here writes a flash region or a boot setting itself. A step that cannot start ends the run there; the message says
 * what is installed and what is not.
 */
#include "install.h"
#include "bar.h"
#include "probe.h"
#include "json/json.h"
#include "omng_status.h"
#include <zlib.h>
#include <stdlib.h>
#include <string.h>

#define T_STEP 120000u              /* one of the firmware's calls */
#define T_COPY_S 1500u              /* the firmware's copy of an image: its job polled at most this long */
#define REMOTE_ARCHIVE "/tmp/ponfigurator-settings.tar.gz"
#define REMOTE_CHECK "/tmp/ponfigurator-check.tar.gz"
#define SWITCH_BACK "ubus call luci.gpon slot_switch '{\"confirm\":\"switch\"}'"

static struct jv jd(const struct buf *b)
{
	return jv_at(buf_str(b), buf_str(b) + b->n);
}

static void gs(const struct buf *b, const char *path, char *out, size_t cap)
{
	out[0] = 0;
	if (b->n)
		jv_get_str(jd(b), path, out, (u32)cap);
}

static void js(struct buf *out, const char *s)
{
	u32 cap = (u32)strlen(s) * 6 + 8;
	char *e = xmalloc(cap);
	strbuf sb;
	sb_init(&sb, e, cap);
	omng_json_str(&sb, s);
	if (sb_ok(&sb))
		buf_add(out, e, sb.len);
	else
		buf_adds(out, "null");
	free(e);
}

static bool in_list(struct jv arr, const char *s)
{
	struct jit it;
	struct jv v;
	char x[32];
	if (!jit_start(arr, &it))
		return false;
	while (jit_next(&it, NULL, &v))
		if (jv_str(v, x, sizeof x) && !strcmp(x, s))
			return true;
	return false;
}

/* a slot's name as the plan says it: "image 1", "ImageA", "the firmware slot" (one slot) */
static void slot_words(const char *name, char *out, size_t cap)
{
	if (!strncmp(name, "image", 5) && name[5] && !name[6])
		snprintf(out, cap, "image %c", name[5]);
	else if (!strcmp(name, "linux"))
		snprintf(out, cap, "the firmware image");
	else
		snprintf(out, cap, "%s", name);
}

static void holds_words(struct jv img, char *out, size_t cap)
{
	char h[16] = "", rel[32] = "";
	jv_get_str(img, "holds", h, sizeof h);
	jv_get_str(img, "release", rel, sizeof rel);
	if (!strcmp(h, "peterpon"))
		snprintf(out, cap, "Peter-Pon %s", rel[0] ? rel : "(its release not named)");
	else if (!strcmp(h, "other"))
		snprintf(out, cap, "the vendor's firmware or a community build");
	else if (!strcmp(h, "none"))
		snprintf(out, cap, "no firmware image");
	else
		snprintf(out, cap, "something this program could not read");
}

/* ---------------------------------------------------------------------------------------------------- the choices */
int seq_choose(struct inst *in, const struct install_opts *o, char *err, size_t errlen)
{
	struct jv d = jd(&in->probe), imgs, x, wl, sl;
	struct jit it;
	in->where[0] = in->start[0] = 0;
	in->carry = false;
	if (jv_get(d, "slots.images", &imgs) && jit_start(imgs, &it))
		while (jit_next(&it, NULL, &x)) {
			bool runs = false;
			struct jv r;
			char name[16] = "";
			jv_get_str(x, "name", name, sizeof name);
			if (jv_get(x, "runs", &r))
				jv_bool(r, &runs);
			if (runs) {
				snprintf(in->run_slot, sizeof in->run_slot, "%s", name);
				holds_words(x, in->run_holds, sizeof in->run_holds);
			} else {
				snprintf(in->other_slot, sizeof in->other_slot, "%s", name);
				holds_words(x, in->other_holds, sizeof in->other_holds);
			}
		}
	bool have = jv_get(d, "install_choices.where", &wl) && jv_count(wl) > 0;
	if (!have) {
		if ((o->where && *o->where) || (o->start && *o->start)) {
			snprintf(err, errlen, "this module has one way to install (%s): --where and --start are not offered here. Nothing was "
				 "written", !strcmp(in->situation, "upgrade") || !strcmp(in->situation, "free_slot") ? "a single firmware image"
				 : "its conversion");
			return RC_REFUSED;
		}
		return RC_OK;
	}
	char first[16] = "";
	if (jit_start(wl, &it) && jit_next(&it, NULL, &x))
		jv_str(x, first, sizeof first);
	const char *w = o->where && *o->where ? o->where : first;
	if (!in_list(wl, w)) {
		snprintf(err, errlen, "--where %s is not offered on this module (it offers: %s). Nothing was written", w,
			 !strcmp(in->situation, "upgrade") ? "inplace, other, both" : "other, both");
		return RC_REFUSED;
	}
	snprintf(in->where, sizeof in->where, "%s", w);
	const char *s = o->start && *o->start ? o->start : NULL;
	if (s && strcmp(in->where, "other")) {
		snprintf(err, errlen, "--start chooses between the newly written image and the image that ran: use it with --where other. "
			 "Nothing was written");
		return RC_REFUSED;
	}
	if (!strcmp(in->where, "other")) {
		s = s ? s : "new";
		if (!jv_get(d, "install_choices.start", &sl) || !in_list(sl, s)) {
			snprintf(err, errlen, "--start %s is not offered on this module (new or keep). Nothing was written", s);
			return RC_REFUSED;
		}
		snprintf(in->start, sizeof in->start, "%s", s);
		bool c = false;
		if (jv_get(d, "install_choices.carry", &x))
			jv_bool(x, &c);
		in->carry = c && !o->no_carry;
	}
	return RC_OK;
}

/* ---------------------------------------------------------------------------------------------------- the plan's words */
/* THE WRITES, IN THIS ORDER: one line per write, in the order the run makes them, each naming what that image holds when the line
 * runs — the settings archive taken, the script's regions (its own plan's order), the restart it ends with, then the steps after
 * it (the settings restored, the firmware's copy, the firmware's switch). The steps after the script carry the same line as
 * their run step's label (the plan's sequence). */
#define NWRITES 24
struct pw {
	char writes[NWRITES][700];
	unsigned nw;
	char settings[600];
	char way_back[400];         /* what the way back can no longer bring back ("" nothing), said after it */
	char way_back_first[400];   /* the same, said before the command (both images from another firmware) */
	char then[4][2][700];       /* [i][0] id, [i][1] its line among the writes */
	unsigned nthen;
	unsigned switch_step;       /* the image switch's number among the writes (1-based), 0 none */
};

/* a size as the pages say it: "256 KB", "7.3 MB" */
static void size_words(s64 bytes, char *out, size_t cap)
{
	if (bytes < 0) {
		snprintf(out, cap, "its size not said");
		return;
	}
	if (bytes >= 1048576) {
		s64 t = (bytes * 10 + 524288) / 1048576;
		if (t % 10)
			snprintf(out, cap, "%lld.%lld MB", (long long)(t / 10), (long long)(t % 10));
		else
			snprintf(out, cap, "%lld MB", (long long)(t / 10));
	} else {
		s64 k = (bytes + 512) / 1024;
		snprintf(out, cap, "%lld KB", (long long)(k < 1 ? 1 : k));
	}
}

/* "Image 1 (holds nothing valid)" · "Image 0 (now the vendor's firmware or a community build, with its settings)" — the image
 * named at the start of a line, with what it holds when that line runs */
static void image_head(const char *slot, const char *holds, bool settings_kept, char *out, size_t cap)
{
	char w[24];
	slot_words(slot, w, sizeof w);
	if (w[0] >= 'a' && w[0] <= 'z')
		w[0] = (char)(w[0] - 'a' + 'A');
	if (!holds[0])
		snprintf(out, cap, "%s", w);
	else if (!strcmp(holds, "no firmware image"))
		snprintf(out, cap, "%s (holds no firmware image)", w);
	else if (settings_kept)                     /* (the line's end says the settings are kept) */
		snprintf(out, cap, "%s (now %s)", w, holds);
	else
		snprintf(out, cap, "%s (now %s, with its settings)", w, holds);
}

/* was the region found written already (the script's plan: write false, or its step W:/P:<region> done) */
static bool region_done(const struct inst *in, struct jv f, const char *region)
{
	struct jv x, steps, v;
	struct jit it;
	bool w = true;
	if (jv_get(f, "write", &x) && jv_bool(x, &w) && !w)
		return true;
	if (!jv_get(jd(&in->plan), "steps", &steps) || !jit_start(steps, &it))
		return false;
	while (jit_next(&it, NULL, &v)) {
		char id[80] = "";
		bool done = false;
		jv_get_str(v, "id", id, sizeof id);
		if (jv_get(v, "done", &x))
			jv_bool(x, &done);
		if (done && (id[0] == 'W' || id[0] == 'P') && id[1] == ':' && !strcmp(id + 2, region))
			return true;
	}
	return false;
}

static bool is_slot(const char *name)
{
	return (!strncmp(name, "image", 5) && name[5] && !name[6]) || !strcmp(name, "ImageA") || !strcmp(name, "ImageB");
}

/* WHAT THE PLAN IS, from the script's dry run: its copy mode (the release that runs, into the other image, by the firmware's own
 * copy with the settings, nothing restarted), then the image that starts next. --start (the choice where the module offers it) is
 * made true by the firmware's image switch after the script, as its own listed step, whenever the script leaves the other image
 * to start next: "keep" after an install into the other image, "new" after the copy (which changes nothing of that) */
void seq_resolve(struct inst *in)
{
	char mode[16] = "", nb[16] = "";
	gs(&in->plan, "mode", mode, sizeof mode);
	gs(&in->plan, "next_boot.name", nb, sizeof nb);
	in->copy = !strcmp(mode, "copy");
	if (in->copy)
		in->carry = false;                  /* the copy writes the settings with the image: nothing to carry */
	const char *want = !strcmp(in->start, "keep") ? in->run_slot : !strcmp(in->start, "new") ? in->other_slot : "";
	in->switch_to[0] = in->back_switch[0] = 0;
	if (want[0] && is_slot(nb) && strcmp(want, nb))
		snprintf(in->switch_to, sizeof in->switch_to, "%s", want);
	snprintf(in->next_slot, sizeof in->next_slot, "%s", in->switch_to[0] ? in->switch_to : nb);
	if (in->copy && in->switch_to[0])
		snprintf(in->back_switch, sizeof in->back_switch, "%s", in->run_slot);
	in->back_none[0] = 0;
	if (((in->copy || in->stays) && !in->switch_to[0]) || (in->switch_to[0] && !strcmp(in->switch_to, in->run_slot)))
		snprintf(in->back_none, sizeof in->back_none, "%s", in->run_slot);
}

/* the language the installation ends with: the one chosen, else the one the module's settings name and the release carries. It goes
 * into the firmware that runs then, so it needs the new release to start in this run */
int seq_language(struct inst *in, const struct install_opts *o, char *err, size_t errlen)
{
	char now[12], by[16];
	const char *want = o->lang && *o->lang ? o->lang : NULL;
	gs(&in->probe, "firmware.pages_language", now, sizeof now);
	in->lang[0] = 0;
	in->lang_set = want != NULL;
	if (want && !strcmp(want, "none"))
		snprintf(in->lang, sizeof in->lang, "%s", now[0] ? PAGES_ENGLISH : "");
	else if (want && !lang_offered(&in->rel, want)) {
		snprintf(err, errlen, "Peter-Pon %s has no language '%s'. Nothing was written", in->rel.label, want);
		return RC_REFUSED;
	} else
		snprintf(in->lang, sizeof in->lang, "%s", want ? want : lang_offered(&in->rel, now) ? now : "");
	gs(&in->plan, "restart", by, sizeof by);
	in->lang_later = in->lang[0] && strcmp(by, "script") && strcmp(by, "user");
	return RC_OK;
}

static void plan_words_of(const struct inst *in, struct pw *w)
{
	memset(w, 0, sizeof *w);
	char run[24], oth[24], head[400];
	slot_words(in->run_slot[0] ? in->run_slot : "linux", run, sizeof run);
	slot_words(in->other_slot[0] ? in->other_slot : "linux", oth, sizeof oth);
	const char *label = in->rel.label;
	bool fs = !strcmp(in->situation, "free_slot"), up = !strcmp(in->situation, "upgrade");
	bool both = !strcmp(in->where, "both");
	if (!strcmp(in->situation, "switch"))
		return;
#define W(...) (w->nw < NWRITES ? (void)snprintf(w->writes[w->nw++], sizeof w->writes[0], __VA_ARGS__) : (void)0)
#define THEN(id) do { snprintf(w->then[w->nthen][0], sizeof w->then[0][0], "%s", id); \
		      snprintf(w->then[w->nthen++][1], sizeof w->then[0][1], "%s", w->writes[w->nw - 1]); } while (0)
	/* OLDER THAN R708. The settings archive: taken before any write (while the plan is made; a dry run names it only) */
	if (in->carry) {
		unsigned n = 0;
		for (const char *c = buf_str(&in->members); *c; c++)
			n += *c == '\n';
		char cnt[32] = "";
		if (in->archive[0])
			snprintf(cnt, sizeof cnt, " (%u files)", n);
		W("Save %s's settings%s into the backup folder", run, cnt);
	}
	/* the script's regions, in its plan's order */
	struct jv fl, f;
	struct jit it;
	if (jv_get(jd(&in->plan), "flash", &fl) && jit_start(fl, &it))
		while (jit_next(&it, NULL, &f)) {
			char region[64] = "", by[32] = "", from[200] = "", what[260], how[120], sz[32];
			jv_get_str(f, "region", region, sizeof region);
			jv_get_str(f, "by", by, sizeof by);
			jv_get_str(f, "from", from, sizeof from);
			size_words(jv_get_s64(f, "bytes", -1), sz, sizeof sz);
			bool done = region_done(in, f, region);
			if (done && is_slot(region))
				image_head(region, "", false, head, sizeof head);    /* what it held is what the script wrote already */
			else if (in->run_slot[0] && !strcmp(region, in->run_slot))
				image_head(region, in->run_holds, up, head, sizeof head);
			else if (in->other_slot[0] && !strcmp(region, in->other_slot))
				image_head(region, in->other_holds, false, head, sizeof head);
			else
				snprintf(head, sizeof head, "Partition %s", region);
			snprintf(what, sizeof what, "%s", !from[0] ? "the new firmware" : from[0] == '/' ? "its copy from the backup" : from);
			if (in->copy) {
				snprintf(what, sizeof what, "the firmware's own copy of %s (%s) and its settings", run, in->run_holds);
				snprintf(how, sizeof how, "read back before it is marked bootable");
			} else if (in->own_write)
				snprintf(how, sizeof how, "%sread back before it is marked bootable; the module works on meanwhile",
					 in->keeps ? "with this image's settings, " : "");
			else if (!strcmp(by, "mtd"))
				snprintf(how, sizeof how, "read back after writing");
			else if (!strcmp(by, "sysupgrade"))
				snprintf(how, sizeof how, "keeps the existing settings");
			else if (!strcmp(by, "the RAM stage"))
				snprintf(how, sizeof how, "read back after writing");
			else
				snprintf(how, sizeof how, "by %s", by);
			W("%s — %s, %s, %s%s", head, what, sz, how, done ? " — it holds this already: not written again" : "");
		}
	/* the restart the script ends with (its own, or the command it leaves to this program) */
	char nb[64] = "", nbw[40] = "", from_slot[64] = "";
	gs(&in->plan, "next_boot.name", nb, sizeof nb);
	if (is_slot(nb)) {
		slot_words(nb, nbw, sizeof nbw);
		snprintf(from_slot, sizeof from_slot, " from %s", nbw);
	}
	if (!strcmp(in->restart_by, "script") || !strcmp(in->restart_by, "user"))  /* (by the script, or by this program after it) */
		W("The module restarts into Peter-Pon %s%s%s", label, from_slot, in->keeps ? ", with the settings of that moment" : "");
	/* the steps after the script, in the order the run makes them */
	if (in->carry) {                            /* OLDER THAN R708 */
		W("Restore the saved settings into %s, then restart", oth);
		THEN("settings");
	}
	if (both) {
		const char *to = fs ? in->run_slot : in->other_slot, *holds = fs ? in->run_holds : in->other_holds;
		image_head(to, holds, false, head, sizeof head);
		W("%s — the firmware's own copy of %s and its settings; read back before it is marked bootable", head, fs ? oth : run);
		THEN("copy");
		/* the way back for both images: on another firmware, the durable truth first (the command after it starts the firmware
		   that runs now only until the copy); on Peter-Pon (no command: the upgrade is in place) what the copy replaces */
		if (fs && strcmp(holds, "no firmware image"))
			snprintf(w->way_back_first, sizeof w->way_back_first, "Both images end up holding Peter-Pon. Once step %u has started, "
				 "going back to the firmware that runs now means restoring it from the backup folder. Only if the run stops before "
				 "step %u does this still start it:", w->nw, w->nw);
		else if (strcmp(holds, "no firmware image"))
			snprintf(w->way_back, sizeof w->way_back, "after the copy, what %s holds now (%s) exists only in the backup folder%s; the "
				 "way back above holds until the copy", fs ? run : oth, holds, in->folder[0] ? "" : " — and no backup folder was given");
	}
	if (in->switch_to[0]) {
		char to[24];
		slot_words(in->switch_to, to, sizeof to);
		/* (what runs until then: the image the script started — the other one, unless the copy restarted nothing) */
		W("Switch active image — %s starts on the next restart; %s runs until then", to, in->copy ? run : oth);
		THEN("switch");
		w->switch_step = w->nw;
	}
	if (in->lang[0] && !in->lang_later) {
		if (!strcmp(in->lang, PAGES_ENGLISH))
			W("Set the module's pages to English");
		else
			W("Add %s to the module's pages", lang_name(in->lang));
		THEN("language");
	}
	if ((in->copy || in->own_write) && strcmp(in->other_holds, "no firmware image"))
		snprintf(w->way_back, sizeof w->way_back, "%s replaces what %s holds now (%s): afterwards it exists only in the "
			 "backup folder%s", in->copy ? "the copy" : "the new firmware", oth, in->other_holds,
			 in->folder[0] ? "" : " — and no backup folder was given");
	/* the settings, in one sentence */
	if (fs || !up)
		snprintf(w->settings, sizeof w->settings, "Peter-Pon starts with its own defaults and this module's factory identity%s",
			 both ? "; the firmware's copy carries them into the other image" : "");
	else if (in->copy)
		snprintf(w->settings, sizeof w->settings, "this image's settings go with the copy: the firmware's own copy writes them "
			 "into %s with the firmware", oth);
	else if (in->keeps)
		snprintf(w->settings, sizeof w->settings, "this image's settings go along into %s%s", oth, in->stays ? "; the module's "
			 "Flash page can start it later with the settings of that moment" : "");
	else if (!strcmp(in->where, "other"))
		snprintf(w->settings, sizeof w->settings, in->carry ? "this image's settings are carried into the new one (OpenWrt's "
			 "settings archive, kept in the backup folder)" : "the new image starts with Peter-Pon's own defaults and this module's "
			 "factory identity; %s keeps its own", run);
	else
		snprintf(w->settings, sizeof w->settings, "The existing settings are kept%s", both ? ", and copied into the other image" : "");
	if (in->lang_later && strcmp(in->lang, PAGES_ENGLISH))
		snprintf(w->settings + strlen(w->settings), sizeof w->settings - strlen(w->settings), ". %s can be added to its pages "
			 "once it runs: " PONF_NAME " language %s RELEASE %s", lang_name(in->lang), in->address, in->lang);
#undef THEN
#undef W
}

void seq_plan_json(const struct inst *in, struct buf *doc)
{
	struct pw w;
	plan_words_of(in, &w);
	buf_adds(doc, ",\"choice\":{\"where\":");
	if (in->where[0])
		js(doc, in->where);
	else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"start\":");
	if (in->start[0])
		js(doc, in->start);
	else
		buf_adds(doc, "null");
	buf_printf(doc, ",\"carry\":%s},\"copy\":%s,\"next_boot\":", in->carry || in->keeps ? "true" : "false", in->copy ? "true" : "false");
	if (in->next_slot[0])
		js(doc, in->next_slot);
	else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"switch_to\":");
	if (in->switch_to[0])
		js(doc, in->switch_to);
	else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"back_none\":");
	if (in->back_none[0])
		js(doc, in->back_none);
	else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"back_switch\":");
	if (in->back_switch[0])
		js(doc, in->back_switch);
	else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"images\":{\"running\":");
	if (in->run_slot[0])
		js(doc, in->run_slot);
	else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"other\":");
	if (in->other_slot[0])
		js(doc, in->other_slot);
	else
		buf_adds(doc, "null");
	buf_adds(doc, "},\"writes\":[");
	for (unsigned i = 0; i < w.nw; i++) {
		if (i)
			buf_adds(doc, ",");
		js(doc, w.writes[i]);
	}
	buf_adds(doc, "],\"settings\":");
	if (w.settings[0])
		js(doc, w.settings);
	else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"way_back_note\":");
	if (w.way_back[0])
		js(doc, w.way_back);
	else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"way_back_first\":");
	if (w.way_back_first[0])
		js(doc, w.way_back_first);
	else
		buf_adds(doc, "null");
	/* the boot settings the program's own steps write after the script's (the image switch), in the order they happen */
	char sn[2], st[2];
	unsigned step;
	buf_adds(doc, ",\"boot_settings_after\":[");
	if (seq_switch_setting(in, sn, st, &step))
		buf_printf(doc, "{\"key\":\"committed_image\",\"now\":\"%s\",\"to\":\"%s\",\"by\":\"switch\",\"step\":%u}", sn, st, step);
	buf_adds(doc, "]");
	buf_adds(doc, ",\"settings_archive\":");
	if (in->archive[0]) {
		unsigned n = 0;
		for (const char *c = buf_str(&in->members); *c; c++)
			n += *c == '\n';
		const char *base = strrchr(in->archive, '/');
		buf_adds(doc, "{\"file\":");
		js(doc, base ? base + 1 : in->archive);
		buf_printf(doc, ",\"members\":%u}", n);
	} else
		buf_adds(doc, "null");
	buf_adds(doc, ",\"sequence\":[");
	for (unsigned i = 0; i < w.nthen; i++) {
		buf_adds(doc, i ? ",{\"id\":" : "{\"id\":");
		js(doc, w.then[i][0]);
		buf_adds(doc, ",\"text\":");
		js(doc, w.then[i][1]);
		buf_adds(doc, "}");
	}
	buf_adds(doc, "]");
}

/* the boot setting the program's own image switch writes after the script (the firmware's slot_switch sets committed_image):
 * from the image the script leaves to start next to the one the switch makes start; false when the plan has no switch */
bool seq_switch_setting(const struct inst *in, char *now, char *to, unsigned *step)
{
	struct pw w;
	char nb[16] = "";
	if (!in->switch_to[0])
		return false;
	plan_words_of(in, &w);
	gs(&in->plan, "next_boot.name", nb, sizeof nb);
	snprintf(now, 2, "%c", is_slot(nb) && !strncmp(nb, "image", 5) ? nb[5] : '?');
	snprintf(to, 2, "%c", in->switch_to[5]);
	*step = w.switch_step;
	return w.switch_step > 0;
}

void seq_plan_text(const struct inst *in, struct buf *t)
{
	struct pw w;
	plan_words_of(in, &w);
	buf_adds(t, "  what will be done, in this order:\n");
	for (unsigned i = 0; i < w.nw; i++)
		buf_printf(t, "    %u. %s.\n", i + 1, w.writes[i]);
	if (!w.nw)
		buf_adds(t, "    nothing\n");
	if (w.settings[0])
		buf_printf(t, "  settings: %s\n", w.settings);
	if (w.way_back_first[0])
		buf_printf(t, "  the way back: %s the command above\n", w.way_back_first);
	if (w.way_back[0])
		buf_printf(t, "  the way back: %s\n", w.way_back);
}

/* ---------------------------------------------------------------------------------------------------- the settings archive */
/* OLDER THAN R708: all of this section */
static u64 octal(const char *p, size_t n)
{
	u64 v = 0;
	for (size_t i = 0; i < n && p[i] >= '0' && p[i] <= '7'; i++)
		v = v * 8 + (u64)(p[i] - '0');
	return v;
}

/* the member names of a .tar.gz, one per line (the archive's own order): 0, -1 not one */
static int tgz_members(const struct buf *gz, struct buf *names)
{
	z_stream z;
	memset(&z, 0, sizeof z);
	if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK)
		return -1;
	struct buf tar = { 0 };
	static unsigned char chunk[65536];
	z.next_in = gz->p;
	z.avail_in = (uInt)gz->n;
	int zr;
	do {
		z.next_out = chunk;
		z.avail_out = sizeof chunk;
		zr = inflate(&z, Z_NO_FLUSH);
		if (zr != Z_OK && zr != Z_STREAM_END)
			break;
		buf_add(&tar, chunk, sizeof chunk - z.avail_out);
	} while (zr != Z_STREAM_END && tar.n < (64u << 20));
	inflateEnd(&z);
	if (zr != Z_STREAM_END) {
		buf_wipe(&tar);
		return -1;
	}
	buf_reset(names);
	for (size_t off = 0; off + 512 <= tar.n;) {
		const char *h = (const char *)tar.p + off;
		if (!h[0])
			break;
		char name[260];
		if (!memcmp(h + 257, "ustar", 5) && h[345])
			snprintf(name, sizeof name, "%.155s/%.100s", h + 345, h);
		else
			snprintf(name, sizeof name, "%.100s", h);
		u64 size = octal(h + 124, 12);
		if (h[156] != '5' && h[156] != 'x' && h[156] != 'g' && h[156] != 'L')
			buf_printf(names, "%s\n", name);
		off += 512 + (size_t)((size + 511) / 512 * 512);
	}
	buf_wipe(&tar);                             /* the archive holds the identity */
	return 0;
}

int seq_settings_save(struct inst *in, const struct progress *p, char *err, size_t errlen)
{
	struct tr_res r;
	bar_step("carry");
	int k = tr_run(&in->t, TR_PATH_SET "sysupgrade -b " REMOTE_ARCHIVE, NULL, 0, T_STEP, &r);
	bool ok = !k && !r.timed_out && r.rc == 0;
	tr_res_free(&r);
	struct buf a = { 0 };
	if (ok)
		ok = !tr_fetch(&in->t, REMOTE_ARCHIVE, &a);
	tr_clean(&in->t, TR_PATH_SET "rm -f " REMOTE_ARCHIVE);
	if (!ok || tgz_members(&a, &in->members) || !in->members.n) {   /* (an archive of nothing is no saved settings) */
		buf_wipe(&a);
		snprintf(err, errlen, "this image's settings could not be saved: nothing was written to the flash. Without them: --no-carry");
		return RC_FAIL;
	}
#ifdef _WIN32
	const char sep = '\\';
#else
	const char sep = '/';
#endif
	snprintf(in->archive, sizeof in->archive, "%s%csettings-%s.tar.gz", in->folder, sep, in->run_slot);
	struct buf tmp = { 0 };
	bool exists = read_file(in->archive, &tmp, 1) != -1;
	buf_free(&tmp);
	if (exists || write_file(in->archive, a.p, a.n)) {
		buf_wipe(&a);
		snprintf(err, errlen, "the saved settings could not be written to %s (or a file of that name is there): nothing was "
			 "written to the flash", in->archive);
		in->archive[0] = 0;
		return RC_FAIL;
	}
	buf_wipe(&a);
	unsigned n = 0;
	for (const char *c = buf_str(&in->members); *c; c++)
		n += *c == '\n';
	progress_say(p, "  %u files of settings saved in %s (they hold this module's identity: keep the backup folder, and do not "
		     "share it)", n, in->archive);
	return RC_OK;
}

/* ---------------------------------------------------------------------------------------------------- after the script */
static void ev(const struct progress *p, const char *id, const char *state)
{
	char j[160];
	snprintf(j, sizeof j, "{\"type\":\"step\",\"id\":\"then:%s\",\"state\":\"%s\"}", id, state);
	progress_event(p, "step", j);
}

static void later_add(struct buf *later, const char *id, const char *state, const char *text)
{
	if (later->n)
		buf_adds(later, ",");
	buf_printf(later, "{\"id\":\"%s\",\"state\":\"%s\",\"text\":", id, state);
	js(later, text);
	buf_adds(later, "}");
}

/* `ubus call luci.gpon METHOD [ARGS]` -> its answer (JSON) in out: 0, -1 it did not answer with one */
static int ubus(struct inst *in, const char *method, const char *args, struct buf *out)
{
	char cmd[400];
	snprintf(cmd, sizeof cmd, TR_PATH_SET "ubus call luci.gpon %s%s%s%s", method, args ? " '" : "", args ? args : "", args ? "'" : "");
	struct tr_res r;
	int k = tr_run(&in->t, cmd, NULL, 0, T_STEP, &r);
	bool ok = !k && !r.timed_out && r.rc == 0 && r.out.n && jv_is(jv_at(buf_str(&r.out), buf_str(&r.out) + r.out.n), '{');
	buf_reset(out);
	if (ok)
		buf_add(out, r.out.p, r.out.n);
	tr_res_free(&r);
	return ok ? 0 : -1;
}

/* the reasons of a refused job (flash_map's refused: [{code, text}]) joined */
static void reasons(struct jv job, char *out, size_t cap)
{
	struct jv rf, x;
	struct jit it;
	out[0] = 0;
	if (!jv_get(job, "refused", &rf) || !jit_start(rf, &it))
		return;
	while (jit_next(&it, NULL, &x)) {
		char t[300] = "";
		char code[32] = "";
		jv_get_str(x, "text", t, sizeof t);
		jv_get_str(x, "code", code, sizeof code);
		if (!strcmp(code, "busy"))
			snprintf(t, sizeof t, "another flash task holds the images. Wait for it to finish on the module, then run the "
				 "installation again");
		snprintf(out + strlen(out), cap - strlen(out), "%s%s", out[0] ? "; " : "", t);
	}
}

/* what stands where now, said when a later step stops the run */
static void standing(const struct inst *in, const char *running_now, char *out, size_t cap)
{
	char run[24], oth[24];
	slot_words(in->run_slot, run, sizeof run);
	slot_words(in->other_slot, oth, sizeof oth);
	snprintf(out, cap, "Installed: Peter-Pon %s runs from %s. Not done: the steps after this one.", in->rel.label, running_now);
}

/* OLDER THAN R708 */
static int step_settings(struct inst *in, const char *addr, const struct progress *p, struct buf *later, struct buf *after,
			 char *err, size_t errlen)
{
	char oth[24], now_words[200];
	slot_words(in->other_slot, oth, sizeof oth);
	ev(p, "settings", "start");
	bar_phase(BAR_WRITING);
	bar_step("settings");
	struct buf a = { 0 }, chk = { 0 }, names = { 0 };
	struct tr_res r;
	const char *why = NULL;
	if (read_file(in->archive, &a, (size_t)16 << 20))
		why = "the saved settings could not be read on this computer";
	else if (tr_send(&in->t, a.p, a.n, REMOTE_ARCHIVE))
		why = "the saved settings could not be sent to the module";
	buf_wipe(&a);
	if (!why) {
		int k = tr_run(&in->t, TR_PATH_SET "sysupgrade -r " REMOTE_ARCHIVE "; r=$?; rm -f " REMOTE_ARCHIVE "; exit $r", NULL, 0, T_STEP, &r);
		if (k || r.timed_out || r.rc != 0)
			why = "the module could not restore the saved settings";
		tr_res_free(&r);
	}
	if (why) {
		ev(p, "settings", "failed");
		standing(in, oth, now_words, sizeof now_words);
		snprintf(err, errlen, "%s. %s Peter-Pon runs there with its own defaults; the saved settings were not restored (they are "
			 "in %s).", why, now_words, in->archive);
		later_add(later, "settings", "failed", why);
		return RC_FAIL;
	}
	bar_step("settings:wait");
	bar_phase(BAR_RESTARTING);
	tr_run(&in->t, TR_PATH_SET "(trap '' HUP; sleep 2; reboot) </dev/null >/dev/null 2>&1 &", NULL, 0, T_STEP, &r);
	tr_res_free(&r);
	bool empty_pw = false;
	if (inst_wait(in, addr, !strcmp(in->board, "sps") ? BAR_USUAL_RESTART_S : 0, p, after, &empty_pw)) {
		ev(p, "settings", "failed");
		snprintf(err, errlen, "the settings were restored in %s and the module restarted, but it did not answer at %s within %u s. "
			 "To check it: " PONF_NAME " detect %s", oth, addr, INSTALL_WAIT_S, addr);
		later_add(later, "settings", "failed", "the module did not come back after the restart that applies the settings");
		return RC_FAIL;
	}
	bar_phase(BAR_NO_PHASE);
	bar_step("settings:check");
	/* the proof: a second archive holds every member of the first; the identity values' states are the image's they came from */
	int k = tr_run(&in->t, TR_PATH_SET "sysupgrade -b " REMOTE_CHECK, NULL, 0, T_STEP, &r);
	bool ok = !k && !r.timed_out && r.rc == 0;
	tr_res_free(&r);
	if (ok)
		ok = !tr_fetch(&in->t, REMOTE_CHECK, &chk) && !tgz_members(&chk, &names);
	tr_run(&in->t, TR_PATH_SET "rm -f " REMOTE_CHECK, NULL, 0, T_STEP, &r);
	tr_res_free(&r);
	buf_wipe(&chk);
	unsigned want = 0, have = 0;
	for (const char *l = buf_str(&in->members); *l;) {
		const char *e = strchr(l, '\n');
		size_t n = e ? (size_t)(e - l) : strlen(l);
		char m[300];
		snprintf(m, sizeof m, "%.*s\n", (int)n, l);
		want++;
		if (ok && strstr(buf_str(&names), m))
			have++;
		l += n + (e ? 1 : 0);
	}
	buf_free(&names);
	static const char *const ID[] = { "serial", "ploam_password", "loid", "loid_password", "mac" };
	unsigned same = 0;
	for (size_t i = 0; i < sizeof ID / sizeof ID[0]; i++) {
		char path[64], b4[8] = "", af[8] = "";
		struct jv x;
		snprintf(path, sizeof path, "identity.%s.present", ID[i]);
		if (jv_get(jd(&in->probe), path, &x))
			snprintf(b4, sizeof b4, "%.*s", (int)(x.n < 7 ? x.n : 7), x.p);
		if (jv_get(jd(after), path, &x))
			snprintf(af, sizeof af, "%.*s", (int)(x.n < 7 ? x.n : 7), x.p);
		same += (!strcmp(b4, "true") || !strcmp(b4, "false")) && !strcmp(b4, af);   /* (not read on both sides: no match shown) */
	}
	char text[300];
	snprintf(text, sizeof text, "%u of %u files of settings arrived in %s; the identity values' states (set / not set) %s", have,
		 want, oth, same == sizeof ID / sizeof ID[0] ? "match the image they came from" : "do NOT match the image they came from");
	progress_say(p, "  %s", text);
	if (!ok || have != want || same != sizeof ID / sizeof ID[0]) {
		ev(p, "settings", "failed");
		snprintf(err, errlen, "Peter-Pon %s runs from %s, but this image's settings did not all arrive: %s. The saved settings are "
			 "in %s; the set-up can put the values in again.", in->rel.label, oth, text, in->archive);
		later_add(later, "settings", "failed", text);
		return RC_FAIL;
	}
	ev(p, "settings", "done");
	later_add(later, "settings", "done", text);
	return RC_OK;
}

static int step_copy(struct inst *in, const char *now_runs, const char *target, const struct progress *p, struct buf *later,
		     char *err, size_t errlen)
{
	char from[24], to[24], why[700], standing_w[300];
	slot_words(now_runs, from, sizeof from);
	slot_words(target, to, sizeof to);
	snprintf(standing_w, sizeof standing_w, "Peter-Pon %s runs from %s; %s is unchanged (it holds %s)", in->rel.label, from, to,
		 !strcmp(target, in->run_slot) ? in->run_holds : in->other_holds);
	ev(p, "copy", "start");
	bar_phase(BAR_WRITING);
	bar_step("copy");
	struct buf d = { 0 };
	struct jv job;
	char state[16] = "";
	if (ubus(in, "flash_copy_plan", "{\"settings\":true}", &d) || !jv_get(jd(&d), "flash_map.job", &job)) {
		snprintf(why, sizeof why, "the firmware gave no plan for its copy");
		goto fail;
	}
	jv_get_str(job, "state", state, sizeof state);
	if (strcmp(state, "idle")) {
		char rs[500];
		reasons(job, rs, sizeof rs);
		snprintf(why, sizeof why, "the firmware refuses its copy: %s", rs[0] ? rs : state);
		goto fail;
	}
	if (ubus(in, "flash_copy_start", "{\"confirm\":\"copy\",\"settings\":true}", &d) || !jv_get(jd(&d), "flash_map.job", &job)) {
		snprintf(why, sizeof why, "the firmware did not start its copy");
		goto fail;
	}
	jv_get_str(job, "state", state, sizeof state);
	if (!strcmp(state, "refused")) {
		char rs[500];
		reasons(job, rs, sizeof rs);
		snprintf(why, sizeof why, "the firmware refuses its copy: %s", rs[0] ? rs : state);
		goto fail;
	}
	uint64_t dl = now_ms() + T_COPY_S * 1000u;
	bool counted = false;
	for (;;) {
		char st[16] = "", js_state[16] = "", jerr[300] = "";
		if (ubus(in, "flash_job_status", NULL, &d)) {
			snprintf(why, sizeof why, "the firmware's copy could not be followed");
			goto fail;
		}
		gs(&d, "state", st, sizeof st);
		gs(&d, "doc.flash_map.job.state", js_state, sizeof js_state);
		gs(&d, "doc.flash_map.job.error", jerr, sizeof jerr);
		/* (a firmware older than r708 says no percentage) */
		s64 pc = jv_get_s64(jd(&d), "doc.flash_map.job.percent", -1);
		if (pc >= 0) {
			if (!counted)
				bar_measure(BAR_COUNTED, 100);
			counted = true;
			bar_count((uint64_t)pc);
		}
		if (!strcmp(st, "finished") && !strcmp(js_state, "done"))
			break;
		if (!strcmp(st, "finished") || !strcmp(st, "died") || !strcmp(st, "none")) {
			snprintf(why, sizeof why, "the firmware's copy did not finish (%s%s%s): %s is marked not bootable", js_state[0] ? js_state : st,
				 jerr[0] ? ": " : "", jerr, to);
			goto fail;
		}
		if (now_ms() > dl) {
			snprintf(why, sizeof why, "the firmware's copy did not finish within %u s", T_COPY_S);
			goto fail;
		}
		sleep_ms(3000);
	}
	buf_free(&d);
	ev(p, "copy", "done");
	char text[200];
	snprintf(text, sizeof text, "%s now holds a copy of %s, with its settings, read back by the firmware", to, from);
	progress_say(p, "  %s", text);
	later_add(later, "copy", "done", text);
	return RC_OK;
fail:
	buf_free(&d);
	ev(p, "copy", "failed");
	snprintf(err, errlen, "%s. %s; the steps after this one were not made.", why, standing_w);
	later_add(later, "copy", "failed", why);
	return RC_FAIL;
}

static int step_switch(struct inst *in, const char *target, const struct progress *p, struct buf *later, char *err,
		       size_t errlen)
{
	char to[24], committed[16] = "", e[300] = "";
	slot_words(target, to, sizeof to);
	ev(p, "switch", "start");
	bar_phase(BAR_WRITING);
	bar_step("switch");
	struct buf d = { 0 };
	bool okb = false;
	struct jv x;
	if (!ubus(in, "slot_switch", "{\"confirm\":\"switch\"}", &d)) {
		if (jv_get(jd(&d), "ok", &x))
			jv_bool(x, &okb);
		gs(&d, "committed", committed, sizeof committed);
		gs(&d, "error", e, sizeof e);
	} else
		snprintf(e, sizeof e, "it gave no answer");
	buf_free(&d);
	if (!okb || strcmp(committed, target)) {
		ev(p, "switch", "failed");
		snprintf(err, errlen, "the image switch did not take: %s. Peter-Pon %s is installed and runs; it also starts next.",
			 e[0] ? e : "another image starts next", in->rel.label);
		later_add(later, "switch", "failed", e);
		return RC_FAIL;
	}
	ev(p, "switch", "done");
	char text[160];
	snprintf(text, sizeof text, "%s starts at the next restart", to);
	later_add(later, "switch", "done", text);
	return RC_OK;
}

/* never the run's failure: what was not done is said, with the way to do it by hand */
static void step_language(struct inst *in, const struct progress *p, struct buf *later)
{
	char text[1200];
	ev(p, "language", "start");
	bar_phase(BAR_WRITING);
	bar_step("language");
	bool ok = !lang_add(&in->t, &in->rel, in->lang, in->lang_set, text, sizeof text);
	ev(p, "language", ok ? "done" : "failed");
	progress_say(p, "  %s", text);
	later_add(later, "language", ok ? "done" : "failed", text);
}

void seq_bar(const struct inst *in)
{
	char run[24], oth[24], to[24];
	slot_words(in->run_slot, run, sizeof run);
	slot_words(in->other_slot, oth, sizeof oth);
	if (in->carry) {                            /* OLDER THAN R708 */
		bar_add("settings", 1, "Restoring the saved settings into %s", oth);
		bar_add("settings:wait", 1, "The module restarts so that the settings apply");
		bar_add("settings:check", 1, "Checking the restored settings");
	}
	if (!strcmp(in->where, "both")) {
		bool up = !strcmp(in->situation, "upgrade");
		bar_add("copy", 1, "Copying %s into %s", up ? run : oth, up ? oth : run);
	}
	if (in->switch_to[0] || in->switch_only) {
		slot_words(in->switch_only ? in->other_slot : in->switch_to, to, sizeof to);
		bar_add("switch", 1, "Making %s start next", to);
	}
	if (in->lang[0] && !in->lang_later)
		bar_add("language", 1, "Setting the language of the module's pages");
}

int seq_after(struct inst *in, const char *addr, const struct progress *p, struct buf *later, struct buf *after, char *err,
	      size_t errlen)
{
	bool up = !strcmp(in->situation, "upgrade");
	/* after the script: the free-slot install runs the new image from the other slot; the upgrade, the same one */
	const char *runs_now = in->copy || (up && strcmp(in->where, "other")) ? in->run_slot : in->other_slot;
	const char *first = runs_now == in->run_slot ? in->other_slot : in->run_slot;
	int rc = RC_OK;
	if (in->carry)                              /* OLDER THAN R708 */
		rc = step_settings(in, addr, p, later, after, err, errlen);
	if (!rc && !strcmp(in->where, "both"))
		rc = step_copy(in, runs_now, first, p, later, err, errlen);
	if (!rc && in->switch_to[0])
		rc = step_switch(in, in->switch_to, p, later, err, errlen);
	if (!rc && in->lang[0] && !in->lang_later)
		step_language(in, p, later);
	return rc;
}

/* ---------------------------------------------------------------------------------------------------- the switch alone */
int seq_switch_plan(struct inst *in, const char *image, const struct progress *p, struct buf *doc, char *err, size_t errlen)
{
	static struct facts f;
	struct buf text = { 0 };
	struct probe_view v;
	snprintf(in->situation, sizeof in->situation, "switch");
	int rc = engine_open(&in->t, &f, in->address, in->login, in->password, &in->probe, &text, &v, err, errlen);
	buf_free(&text);
	facts_free(&f);
	if (rc)
		return rc;
	in->open = true;
	inst_boot_id(in);
	if (strcmp(v.verdict, "peterpon")) {
		snprintf(err, errlen, "the image that starts is chosen here on a module that runs Peter-Pon (its own image switch); this "
			 "one does not. Nothing was written");
		return RC_REFUSED;
	}
	if (ubus(in, "slot", NULL, &in->switch_slot)) {
		snprintf(err, errlen, "the firmware gave no image state. Nothing was written");
		return RC_FAIL;
	}
	char cur[16] = "", oth[16] = "", com[16] = "", reason[200] = "", name[64] = "";
	struct jv d = jd(&in->switch_slot), x;
	bool single = false, ok = false;
	gs(&in->switch_slot, "current", cur, sizeof cur);
	gs(&in->switch_slot, "other", oth, sizeof oth);
	gs(&in->switch_slot, "committed", com, sizeof com);
	gs(&in->switch_slot, "other_reason", reason, sizeof reason);
	gs(&in->switch_slot, "other_name", name, sizeof name);
	/* an image's header name as a person reads it: "Peter-Pon rNNN" (the release; the build's own words after it are dropped) */
	if (!strncmp(name, "Peter-Pon r", 11))
		name[10 + strcspn(name + 10, " ")] = 0;
	if (jv_get(d, "single", &x))
		jv_bool(x, &single);
	if (jv_get(d, "other_ok", &x))
		jv_bool(x, &ok);
	snprintf(in->run_slot, sizeof in->run_slot, "%s", cur);
	snprintf(in->other_slot, sizeof in->other_slot, "%s", oth);
	char tw[24], cw[24];
	slot_words(image, tw, sizeof tw);
	slot_words(cur, cw, sizeof cw);
	if (single || !oth[0]) {
		snprintf(err, errlen, "this module has a single firmware image: nothing to choose. Nothing was written");
		return RC_REFUSED;
	}
	if (!strcmp(com, image)) {
		snprintf(err, errlen, "%s starts already at the next restart: nothing to change. Nothing was written", tw);
		return RC_REFUSED;
	}
	if (strcmp(image, oth)) {
		snprintf(err, errlen, "the switch makes the other image (%s) start next; %s runs now. Nothing was written", oth, cw);
		return RC_REFUSED;
	}
	if (!ok) {
		snprintf(err, errlen, "%s is not an image the firmware would start (%s). Nothing was written", tw, reason[0] ? reason : "not bootable");
		return RC_REFUSED;
	}
	buf_reset(&in->plan);
	buf_printf(&in->plan, "{\"type\":\"plan\",\"mode\":\"switch\",\"dry_run\":false,\"steps\":[{\"id\":\"switch\",\"text\":");
	char t[200];
	snprintf(t, sizeof t, "Switch active image — %s starts next", tw);
	js(&in->plan, t);
	buf_printf(&in->plan, ",\"done\":false}],\"flash\":[],\"boot_settings\":[{\"key\":\"committed_image\",\"now\":");
	js(&in->plan, com[0] ? com + 5 : "");
	buf_adds(&in->plan, ",\"to\":");
	js(&in->plan, image + 5);
	buf_adds(&in->plan, "}],\"runtime\":[],\"next_boot\":{\"id\":");
	buf_printf(&in->plan, "%c,\"name\":", image[5]);
	js(&in->plan, image);
	buf_adds(&in->plan, "},\"restart\":\"none\",\"restart_command\":null,\"address\":null,\"undo\":[");
	js(&in->plan, SWITCH_BACK);
	buf_adds(&in->plan, "]}");
	buf_reset(&in->text);
	buf_printf(&in->text, "The plan of the image switch:\n  %s starts at the next restart; %s runs until then (%s holds %s). "
		   "The module is not restarted, and no flash region is written.\n  the way back: " PONF_NAME " start %s %s\n", tw, cw, tw,
		   name[0] ? name : "an image the firmware starts", in->address, cur);
	buf_reset(doc);
	buf_adds(doc, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"install-plan\",\"situation\":\"switch\",\"script\":null,"
		 "\"release\":null,\"backup\":null,\"experimental\":false,\"experimental_text\":null,\"restart\":{\"by\":\"none\","
		 "\"command\":null,\"by_program\":false},\"revisions\":{\"running\":null,\"offered\":null,\"offered_is\":null},"
		 "\"slot\":");
	buf_add(doc, in->switch_slot.p, in->switch_slot.n);
	while (doc->n && doc->p[doc->n - 1] == '\n')
		doc->n--;
	char line[300];
	snprintf(line, sizeof line, "Switch active image — %s starts on the next restart; %s runs until then", tw, cw);
	buf_adds(doc, ",\"choice\":null,\"writes\":[");
	js(doc, line);
	buf_adds(doc, "],\"settings\":\"each image keeps its own; the one that starts brings its own\","
		 "\"settings_archive\":null,\"sequence\":[],\"plan\":");
	buf_add(doc, in->plan.p, in->plan.n);
	buf_adds(doc, ",\"text\":");
	js(doc, buf_str(&in->text));
	buf_adds(doc, "}\n");
	(void)p;
	return RC_OK;
}

int seq_switch_run(struct inst *in, const struct progress *p, struct buf *doc, char *err, size_t errlen)
{
	struct buf later = { 0 };
	buf_reset(&in->steps);
	int rc = step_switch(in, in->other_slot, p, &later, err, errlen);
	buf_printf(&in->steps, "{\"type\":\"step\",\"id\":\"switch\",\"state\":\"%s\"}", rc ? "failed" : "done");
	buf_reset(doc);
	buf_adds(doc, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"install\",\"situation\":\"switch\",\"script\":null,\"steps\":[");
	buf_add(doc, in->steps.p, in->steps.n);
	buf_printf(doc, "],\"last_step\":\"switch %s\",\"end\":{\"type\":\"end\",\"rc\":%d},\"refused\":null,\"lost\":false,"
		   "\"restart\":{\"expected\":false,\"by_program\":false,\"waited\":false,\"address\":", rc ? "failed" : "done", rc ? 1 : 0);
	js(doc, in->address);
	buf_printf(doc, ",\"limit_s\":%u,\"reachable\":true,\"empty_password\":false},\"now\":null,\"undo\":[", INSTALL_WAIT_S);
	js(doc, SWITCH_BACK);
	buf_adds(doc, "],\"later\":[");
	buf_add(doc, later.p, later.n);
	buf_adds(doc, "],\"error\":");
	if (rc)
		js(doc, err);
	else
		buf_adds(doc, "null");
	buf_adds(doc, "}\n");
	buf_free(&later);
	return rc;
}
