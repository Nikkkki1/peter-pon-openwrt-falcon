/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_soe.c — the upstream grant scheme's starting point: the record, the precedence, the keeper (omng_soe.h). PURE tier. */
#include "omng_soe.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

const char *const omng_soe_src_word[OMNG_SOE_SRC__N] = { "auto", "owner", "hint", "maker_default" };

static bool maker_ok(const char *m)
{
	if (!m || strlen(m) != 4)
		return false;
	for (u32 i = 0; i < 4; i++)
		if (m[i] < 0x21 || m[i] > 0x7e)
			return false;
	return true;
}

bool omng_soe_rec_parse(const char *text, struct omng_soe_rec *r)
{
	char maker[8], hint[4], dflt[4];
	unsigned long when;
	memset(r, 0, sizeof *r);
	r->hint = r->dflt = -1;
	if (!text || sscanf(text, "soe1 %7s %3s %3s %lu", maker, hint, dflt, &when) != 4 || !maker_ok(maker) || hint[1] || dflt[1])
		return false;
	if (hint[0] != '0' && hint[0] != '1' && hint[0] != '-')
		return false;
	if (dflt[0] != '0' && dflt[0] != '1' && dflt[0] != '-' && dflt[0] != 'x')
		return false;
	memcpy(r->maker, maker, 5);
	r->hint = hint[0] == '-' ? -1 : (s8)(hint[0] - '0');
	r->dflt = dflt[0] == '-' ? -1 : dflt[0] == 'x' ? 2 : (s8)(dflt[0] - '0');
	r->when = (u32)when;
	r->have = true;
	return true;
}

u32 omng_soe_rec_format(const struct omng_soe_rec *r, char *out, u32 cap)
{
	int n;
	if (!r || !r->have || !maker_ok(r->maker) || !cap)
		return 0;
	n = snprintf(out, cap, "soe1 %s %c %c %u\n", r->maker, r->hint < 0 ? '-' : (char)('0' + r->hint),
		     r->dflt < 0 ? '-' : r->dflt == 2 ? 'x' : (char)('0' + r->dflt), (unsigned)r->when);
	return n > 0 && (u32)n < cap ? (u32)n : 0;
}

static const char *flag_words(s8 f) { return f == 1 ? "with the header offset (grants counted from the start of the frame)" :
					      "without an offset"; }

void omng_soe_choose(const char *owner, bool learn, const struct omng_soe_rec *rec, const char *kept, struct omng_soe_choice *c)
{
	bool same;
	memset(c, 0, sizeof *c);
	c->start = -1;
	snprintf(c->mode, sizeof c->mode, "auto");
	if (owner && owner[0]) {
		c->src = OMNG_SOE_SRC_OWNER;
		snprintf(c->mode, sizeof c->mode, "%s", owner);
		snprintf(c->why, sizeof c->why, "the owner's setting (%s)", owner);
		return;
	}
	if (!learn) {
		c->src = OMNG_SOE_SRC_AUTO;
		snprintf(c->why, sizeof c->why, "learning is switched off: automatic from the module's start");
		return;
	}
	/* the record speaks for its maker: the kept OLT's (when one is held) must be that maker */
	same = rec && rec->have && (!kept || !kept[0] || !strcmp(kept, rec->maker));
	if (same && (rec->hint == 0 || rec->hint == 1)) {
		c->src = OMNG_SOE_SRC_HINT;
		c->start = rec->hint;
		snprintf(c->why, sizeof c->why, "what worked last with this %s OLT: started %s, then automatic", rec->maker,
			 flag_words(rec->hint));
		return;
	}
	if (same && (rec->dflt == 0 || rec->dflt == 1)) {
		c->src = OMNG_SOE_SRC_MAKER;
		c->start = rec->dflt;
		snprintf(c->why, sizeof c->why, "the usual scheme of %s OLTs: started %s, then automatic", rec->maker,
			 flag_words(rec->dflt));
		return;
	}
	c->src = OMNG_SOE_SRC_AUTO;
	snprintf(c->why, sizeof c->why, "%s: automatic from the module's start",
		 !rec || !rec->have ? "nothing learned yet" : !same ? "the record is of another OLT maker" :
		 "nothing learned for this OLT");
}

void omng_soe_keep_init(struct omng_soe_keep *k, u8 boot_src)
{
	memset(k, 0, sizeof *k);
	k->boot_src = boot_src;
}

static bool driver_decides(const char *mode) { return !strcmp(mode, "auto") || !strcmp(mode, "off"); }

bool omng_soe_keep_step(struct omng_soe_keep *k, const struct omng_soe_obs *obs, s8 maker_dflt, u32 now_s, u32 wall,
			struct omng_soe_rec *rec)
{
	bool changed = false, known = obs && maker_ok(obs->olt);
	if (!obs || !obs->valid)
		return false;
	/* (i) / first contact: the record speaks for the OLT the module serves now — another maker's hint is deleted */
	if (known && (!rec->have || strcmp(rec->maker, obs->olt))) {
		memset(rec, 0, sizeof *rec);
		rec->have = true;
		memcpy(rec->maker, obs->olt, 5);
		rec->hint = -1;
		rec->dflt = maker_dflt;
		rec->when = wall;
		changed = true;
	} else if (known && rec->dflt != 2 && rec->dflt != maker_dflt) {
		rec->dflt = maker_dflt;   /* (the family's statement changed: the library's, never a lock either) */
		rec->when = wall;
		changed = true;
	}
	/* learn / (ii): the driver's own decision moved the flag — the hint follows it */
	if (k->init && obs->flag != k->prev_flag && driver_decides(obs->mode) && known && rec->hint != obs->flag) {
		rec->hint = obs->flag;
		rec->when = wall;
		changed = true;
	}
	/* (iii): a starting flag of ours, grants refused minute after minute, no change of the flag */
	if (k->init && obs->flag != k->prev_flag) {
		k->climb = 0;
		k->win_start = now_s;
		k->win_lost = obs->lost;
	}
	if (!k->init) {
		k->win_start = now_s;
		k->win_lost = obs->lost;
	} else if (now_s - k->win_start >= 60u) {
		k->climb = obs->lost > k->win_lost ? (u8)(k->climb + 1u) : 0u;
		k->win_start = now_s;
		k->win_lost = obs->lost;
	}
	if (!k->dropped && k->climb >= OMNG_SOE_DROP_MIN && driver_decides(obs->mode) && rec->have &&
	    (k->boot_src == OMNG_SOE_SRC_HINT || k->boot_src == OMNG_SOE_SRC_MAKER)) {
		k->dropped = true;
		if (k->boot_src == OMNG_SOE_SRC_HINT && rec->hint >= 0) {
			rec->hint = -1;
			changed = true;
		}
		if (k->boot_src == OMNG_SOE_SRC_MAKER && rec->dflt != 2) {
			rec->dflt = 2;
			changed = true;
		}
		if (changed)
			rec->when = wall;
	}
	k->prev_flag = obs->flag;
	k->init = true;
	return changed;
}

void omng_soe_parse_alarm(const char *text, struct omng_soe_obs *obs)
{
	const char *p;
	int seen = 0;
	obs->valid = false;
	if (!text)
		return;
	if ((p = strstr(text, "\nstart_offset_enable=")) != NULL || !strncmp(text, "start_offset_enable=", 20)) {
		p = p ? p + 1 : text;
		obs->flag = (s8)(strtoul(p + 20, NULL, 10) ? 1 : 0);
		seen |= 1;
	}
	if ((p = strstr(text, "\nstart_offset_mode=")) != NULL) {
		u32 i = 0;
		p += 19;
		while (i + 1 < sizeof obs->mode && p[i] && p[i] != '\n') {
			obs->mode[i] = p[i];
			i++;
		}
		obs->mode[i] = 0;
		seen |= 2;
	}
	if ((p = strstr(text, "\nallocations_lost=")) != NULL) {
		obs->lost = strtoull(p + 18, NULL, 10);
		seen |= 4;
	}
	obs->valid = seen == 7;
}

int omng_soe_apply_start(const struct omng_soe_io *io, const char *param, const char *alarm, s8 start, u32 wait_ms, char *why,
			 u32 cap)
{
	static char text[8192];
	struct omng_soe_obs o;
	bool took = false;
	if (!io->write(io->u, param, start ? "header" : "zero")) {
		snprintf(why, cap, "mod_onu refused '%s'", start ? "header" : "zero");
		return -1;
	}
	for (u32 t = 0; t <= wait_ms && !took; t += 100u) {
		memset(&o, 0, sizeof o);
		if (io->read(io->u, alarm, text, sizeof text)) {
			omng_soe_parse_alarm(text, &o);
			took = o.valid && o.flag == start;
		}
		if (!took && t < wait_ms)
			io->sleep_ms(io->u, 100u);
	}
	if (!io->write(io->u, param, "auto")) {
		snprintf(why, cap, "mod_onu refused 'auto' after the starting flag (%s)", took ? "it took" : "it did not show");
		return -1;
	}
	snprintf(why, cap, took ? "the starting flag took; automatic from here" :
		 "the starting flag did not show within %u ms; automatic from here", (unsigned)wait_ms);
	return took ? 1 : 0;
}

static int hexd(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

bool omng_soe_kept_maker(const char *line, char out[5])
{
	out[0] = 0;
	if (!line || strlen(line) < 38 || line[36] != ' ')
		return false;
	for (u32 i = 0; i < 4; i++) {
		int h = hexd(line[2 * i]), l = hexd(line[2 * i + 1]);
		if (h < 0 || l < 0)
			return false;
		out[i] = (char)(h << 4 | l);
	}
	out[4] = 0;
	return maker_ok(out);
}
