/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_soe.c — the upstream grant scheme's keeper and its status (omcid_soe.h; the rules: common/omng_soe.h) */
#include "omcid_soe.h"
#include "omcid_olt.h"
#include "omcid_persona.h"
#include "sysglue/omcid_rb.h"
#include <string.h>
#include <stdio.h>

#define SOE_ALARM "/proc/driver/onu/gtc_alarm"

static const struct omcid_soe_hooks *g_h;
static struct {
	bool started, learn;
	char owner[16];
	struct omng_soe_choice ch;
	struct omng_soe_rec rec;
	struct omng_soe_keep k;
	u32 last_s, writes;
	bool have_obs;
	struct omng_soe_obs obs;
} g;

void omcid_soe_hooks_set(const struct omcid_soe_hooks *h) { g_h = h; }
u32 omcid_soe_writes(void) { return g.writes; }

static bool rd(const char *path, char *out, u32 cap) { return g_h && g_h->read && g_h->read(g_h->user, path, out, cap); }

void omcid_soe_start(const char *owner, bool learn)
{
	char text[OMNG_SOE_REC_MAX], kline[64], kept[5] = "";
	memset(&g, 0, sizeof g);
	g.started = true;
	g.learn = learn;
	snprintf(g.owner, sizeof g.owner, "%s", owner ? owner : "");
	if (!rd(OMNG_SOE_REC_PATH, text, sizeof text) || !omng_soe_rec_parse(text, &g.rec))
		memset(&g.rec, 0, sizeof g.rec);
	if (rd(OMNG_SOE_KEPT_PATH, kline, sizeof kline))
		(void)omng_soe_kept_maker(kline, kept);
	omng_soe_choose(g.owner, learn, &g.rec, kept, &g.ch);
	omng_soe_keep_init(&g.k, g.ch.src);
}

/* (a starting flag of ours is no longer what runs once the owner has set the scheme: the keeper starts anew, and only a flag we
 * started with is ever dropped) */
void omcid_soe_owner(const char *owner)
{
	bool dropped = g.k.dropped;
	if (!g.started || !strcmp(g.owner, owner))
		return;
	snprintf(g.owner, sizeof g.owner, "%s", owner);
	omng_soe_keep_init(&g.k, owner[0] ? OMNG_SOE_SRC_OWNER : OMNG_SOE_SRC_AUTO);
	g.k.dropped = dropped;
}

void omcid_soe_tick(u32 now_ms)
{
	static char text[8192];
	struct omcid_olt_id id;
	char line[OMNG_SOE_REC_MAX];
	u32 now_s = now_ms / 1000u;
	s8 dflt = -1;
	if (!g.started || !g.learn || g.owner[0] || (g.last_s && now_s == g.last_s))
		return;   /* (the owner's setting or learning off: nothing is learned, the record is left as it is) */
	g.last_s = now_s ? now_s : 1u;
	memset(&g.obs, 0, sizeof g.obs);
	if (!rd(SOE_ALARM, text, sizeof text))
		return;
	omng_soe_parse_alarm(text, &g.obs);
	g.have_obs = g.obs.valid;
	omcid_olt_named(NULL, &id, NULL);
	if (id.known) {
		memcpy(g.obs.olt, id.vendor, 4);
		g.obs.olt[4] = 0;
		dflt = omcid_persona_soe_default(g.obs.olt);
	}
	if (omng_soe_keep_step(&g.k, &g.obs, dflt, now_s, g_h && g_h->wall ? g_h->wall(g_h->user) : 0u, &g.rec) &&
	    omng_soe_rec_format(&g.rec, line, sizeof line) && g_h && g_h->write && g_h->write(g_h->user, OMNG_SOE_REC_PATH, line))
		g.writes++;
}

static void flag_json(const struct omcid_rb_ops *rb, const char *key, s8 v)
{
	if (v == 0 || v == 1)
		rb->u32(rb->u, key, (u32)v);
	else
		rb->null(rb->u, key);
}

void omcid_soe_render(const struct omcid_rb_ops *rb)
{
	rb->table_open(rb->u, "start_offset");
	rb->str(rb->u, "source", omng_soe_src_word[g.started ? g.ch.src : OMNG_SOE_SRC_AUTO]);
	flag_json(rb, "start", g.started ? g.ch.start : -1);
	omcid_rb_kstr(rb, "why", g.started ? g.ch.why : NULL);
	rb->boolean(rb->u, "learn", g.started && g.learn);
	if (g.rec.have) {
		rb->table_open(rb->u, "record");
		rb->str(rb->u, "olt_vendor", g.rec.maker);
		flag_json(rb, "hint", g.rec.hint);
		if (g.rec.dflt == 2)
			rb->str(rb->u, "maker_default", "refused");
		else
			flag_json(rb, "maker_default", g.rec.dflt);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "record");
	}
	rb->boolean(rb->u, "dropped", g.k.dropped);
	rb->table_close(rb->u);
}
