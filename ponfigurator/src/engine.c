// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the engine's calls (engine.h).
 */
#include "engine.h"
#include "bar.h"
#include "probe.h"
#include "tr.h"
#include "json/json.h"
#include <stdarg.h>
#include <string.h>

void progress_say(const struct progress *p, const char *fmt, ...)
{
	char line[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	if (p && p->fn)
		p->fn(p->ctx, line);
}

void progress_event(const struct progress *p, const char *kind, const char *json)
{
	if (p && p->event)
		p->event(p->ctx, kind, json);
}

void stopped_words(const char *folder, bool complete, char *err, size_t errlen)
{
	bool made = folder && path_is_dir(folder) && !dir_empty(folder);
	snprintf(err, errlen, "Stopped. Nothing was written to the module's flash.%s%s%s", made ? complete ? " The backup in " :
		 " The backup folder " : "", made ? folder : "", !made ? "" : complete ? " is complete." : " is not a complete backup: give a "
		 "new folder next time.");
}

static void view_of(const struct buf *json, struct probe_view *v)
{
	memset(v, 0, sizeof *v);
	struct jv d = jv_at(buf_str(json), buf_str(json) + json->n);
	jv_get_str(d, "verdict.verdict", v->verdict, sizeof v->verdict);
	jv_get_str(d, "board.id", v->board, sizeof v->board);
	jv_get_str(d, "board.verdict", v->board_verdict, sizeof v->board_verdict);
	jv_get_str(d, "slots.layout", v->layout, sizeof v->layout);
	jv_get_str(d, "slots.running", v->running, sizeof v->running);
	jv_get_str(d, "firmware.family", v->family, sizeof v->family);
	jv_get_str(d, "firmware.revision", v->revision, sizeof v->revision);
}

int engine_open(struct transport *t, struct facts *f, const char *address, const char *login, const char *password,
		struct buf *json, struct buf *text, struct probe_view *v, char *err, size_t errlen)
{
	if (tr_open(t, address, login, password, ENGINE_TIMEOUT_MS)) {
		snprintf(err, errlen, "could not reach the module: %s (nothing was written)", t->err);
		tr_close(t);
		return RC_FAIL;
	}
	memset(f, 0, sizeof *f);
	f->address = address;
	f->transport = t->kind;
	f->login = !strcmp(t->kind, "sim") ? NULL : login;
	f->host_key_type = t->host_key_type;
	f->host_key_sha256 = t->host_key_sha256;
	if (probe_gather(t, f)) {
		snprintf(err, errlen, "the connection to the module was lost while it was being read: %s (nothing was written: the "
			 "probe only reads)", t->err);
		if (bar_stopping())
			stopped_words(NULL, false, err, errlen);
		tr_close(t);
		facts_free(f);
		return RC_FAIL;
	}
	probe_eval(f, NULL, json, text);
	if (v)
		view_of(json, v);
	return RC_OK;
}

int engine_detect(const char *address, const char *login, const char *password, struct buf *json, struct buf *text,
		  char *err, size_t errlen)
{
	struct transport t;
	static struct facts f;
	int rc = engine_open(&t, &f, address, login, password, json, text, NULL, err, errlen);
	if (rc)
		return rc;
	tr_close(&t);
	facts_free(&f);
	return RC_OK;
}
