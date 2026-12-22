/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_reload.h"
#include "omcid_persona.h"     /* the device in force, by name */
#include "omcid_olt.h"         /* the live MIB goes with the teardown */
#include "omcid_profile.h"     /* the resolved profile's keys (what a change of it moves) */
#include "omcid_alarm.h"       /* omcid_notify_enable: notifications off while the MIB is rebuilt, as at a start */
#include "omcid_mcc.h"         /* omci_mcc_reinit: the multicast core's start-up step of a new process */
#include "omcid_swimage.h"     /* OMCID_SWDL_* */
#include "../common/omng_ident.h"
#include "../config_onu/co_pure.h"
#include "../common/omng_line.h"   /* omng_line_leave, the one leave of the line (step 3) */
#include "str/str.h"
#include <string.h>
#include <stdio.h>

/* ============================================================================================== the plan */
void omcid_rl_add(struct omcid_rl_plan *p, const char *key)
{
	for (u32 i = 0; i < p->n; i++)
		if (str_eq(p->rereg[i], key))
			return;
	if (p->n < OMCID_RL_MAX)
		p->rereg[p->n++] = key;
}

static void live_add(struct omcid_rl_plan *p, const char *key)
{
	for (u32 i = 0; i < p->nlive; i++)
		if (str_eq(p->live[i], key))
			return;
	if (p->nlive < OMCID_RL_LIVE_MAX)
		p->live[p->nlive++] = key;
}

void omcid_rl_refuse(struct omcid_rl_plan *p, const char *key, const char *why)
{
	if (p->nref >= OMCID_RL_REF_MAX)
		return;
	p->ref[p->nref].key = key;
	strlcpy(p->ref[p->nref].why, why, sizeof p->ref[p->nref].why);
	p->nref++;
}

void omcid_rl_reasons(const struct omcid_rl_plan *p, char *out, u32 cap)
{
	strbuf sb;
	sb_init(&sb, out, cap);
	for (u32 i = 0; i < p->n; i++) {
		if (i)
			sb_puts(&sb, ", ");
		sb_puts(&sb, p->rereg[i]);
	}
	if (!p->n)
		sb_puts(&sb, "-");
}

static bool sdiff(const char *a, const char *b) { return !str_eq(a ? a : "", b ? b : ""); }

struct ikey { const char *name; u32 off; };
#define IK(s, f) { s, (u32)__builtin_offsetof(struct omcid_cfg, f) }
/* a value moved and no option of its own changed — a layer under the owner's gave it and THAT layer moved. The
 * option of the profile to name: the base's (the option, or the identity choosing another device), else the custom profile's
 * switches (a held OMCC version its +family.omcc applies), else its base. NULL = no layer's option changed */
static const char *prof_moved(const struct omcid_cfg *a, const struct omcid_cfg *b)
{
	if (sdiff(a->persona_opt, b->persona_opt) ||
	    sdiff(a->prof.base ? a->prof.base->name : NULL, b->prof.base ? b->prof.base->name : NULL))
		return "persona";
	if (sdiff(a->prof_rows[OMNG_PROW_SWITCH], b->prof_rows[OMNG_PROW_SWITCH]))
		return "fact";
	if (sdiff(a->prof_base, b->prof_base))   /* the custom profile's base */
		return "base";
	return NULL;
}
static void why(struct omcid_rl_plan *p, const struct omcid_cfg *a, const struct omcid_cfg *b, const struct ikey *k, u32 n)
{
	bool any = false;
	for (u32 i = 0; i < n; i++)
		if (sdiff((const char *)a + k[i].off, (const char *)b + k[i].off)) {
			omcid_rl_add(p, k[i].name);
			any = true;
		}
	/* the effect moved with no input of its own changing: the layer that gives the value moved, else the first */
	if (!any && n) {
		const char *m = prof_moved(a, b);
		omcid_rl_add(p, m ? m : k[0].name);
	}
}

/* ME 7's flags and cells (7.I.2-6) IN FORCE moved — the cell loop's answer of a against b's, by effect (a
 * custom profile's item, or the model's picture under it) */
static bool me7_moved(const struct omcid_profile *a, const struct omcid_profile *b)
{
	static const char *const ROW[] = { "sw_committed_0", "sw_active_0", "sw_valid_0", "sw_product_0", "sw_hash_0",
					   "sw_committed_1", "sw_active_1", "sw_valid_1", "sw_product_1", "sw_hash_1" };
	for (u32 i = 0; i < ARRAY_LEN(ROW); i++) {
		struct omcid_cell ta, tb;
		const struct omcid_cell *x = omcid_prof_cell_val(a, omcid_prof_row(ROW[i]), &ta);
		const struct omcid_cell *y = omcid_prof_cell_val(b, omcid_prof_row(ROW[i]), &tb);
		if (!x != !y || (x && (x->len != y->len || memcmp(x->bytes, y->bytes, x->len))))
			return true;
	}
	return false;
}

static u32 omcc_shown(int presented, u8 run)
{
	return presented >= 0 ? (u32)presented : run;
}

static bool unit_moved(const struct omcid_ident *x, const struct omcid_ident *y)
{
	if (x->unit_n != y->unit_n)
		return true;
	for (u32 i = 0; i < x->unit_n; i++) {
		const struct gk_ucell *u = &x->unit[i];
		bool same = false;
		for (u32 j = 0; j < y->unit_n && !same; j++)
			same = y->unit[j].cls == u->cls && y->unit[j].inst == u->inst && y->unit[j].attr == u->attr &&
			       !memcmp(y->unit[j].b, u->b, sizeof u->b);
		if (!same)
			return true;
	}
	return false;
}

static void ident_plan(struct omcid_rl_plan *p, const struct omcid_cfg *a, const struct omcid_cfg *b)
{
	static const struct ikey K_VEN[] = { IK("vendor_id", vendor_id) };
	static const struct ikey K_EQ[] = { IK("equipment_id", equipment_id) };
	static const struct ikey K_VER[] = { IK("ont_version", ont_version) };
	/* the TM option is the custom profile's cell 256.4 (`list cell`), and the padding the model's */
	static const struct ikey K_TM[] = { IK("cell", prof_cell) };
	static const struct ikey K_ME6[] = { IK("policy", prof_rows[OMNG_PROW_POLICY]), IK("ont_version", ont_version),
					     IK("vendor_id", vendor_id), IK("equipment_id", equipment_id) };
	static const struct ikey K_SW[] = { IK("omcid_version", omcid_version), IK("omcid_version2", omcid_version2) };
	/* the cells only a custom profile (or the model) states — ONU2-G's product code, ME 7's flags and cells */
	static const struct ikey K_CELL[] = { IK("cell", prof_cell) };
	const struct omcid_ident *x = &a->id, *y = &b->id;
	bool ven, eq;
	ven = x->vendor_src != y->vendor_src ||
	      (y->vendor_src == OMCID_ID_CONFIG && memcmp(x->vendor, y->vendor, sizeof x->vendor));
	eq = x->equip_src != y->equip_src || x->equip_pad != y->equip_pad ||
	     ((y->equip_src == OMCID_ID_CONFIG || y->equip_pad) && memcmp(x->equip, y->equip, sizeof x->equip));
	if (ven)
		why(p, a, b, K_VEN, ARRAY_LEN(K_VEN));
	if (eq)
		why(p, a, b, K_EQ, ARRAY_LEN(K_EQ));
	if (x->version_set != y->version_set || (y->version_set && memcmp(x->version, y->version, sizeof x->version)))
		why(p, a, b, K_VER, ARRAY_LEN(K_VER));
	if (x->tm != y->tm)
		why(p, a, b, K_TM, ARRAY_LEN(K_TM));
	if (x->product != y->product || me7_moved(&a->prof, &b->prof))
		why(p, a, b, K_CELL, ARRAY_LEN(K_CELL));
	if (omcc_shown(x->omcc, a->prof.omcc_run) != omcc_shown(y->omcc, b->prof.omcc_run)) {
		/* the OMCC version a layer of the profile presents (ONU2-G attr 2; R3): the owner's option coming or
		 * going, else the layer that moved */
		const char *m = a->omcc_src != b->omcc_src ? NULL : prof_moved(a, b);
		if (a->omcc_src == OMCID_SRC_LINE || b->omcc_src == OMCID_SRC_LINE)
			m = (a->learn != b->learn || !str_eq(a->learn_v, b->learn_v)) ? "omcc_learned" : "omcc_learned_for";
		omcid_rl_add(p, m ? m : "omcc_version");
	}
	if (memcmp(x->card_src, y->card_src, sizeof x->card_src) || x->card_laid != y->card_laid ||
	    memcmp(x->card_val, y->card_val, sizeof x->card_val))
		why(p, a, b, K_ME6, ARRAY_LEN(K_ME6));
	for (u32 i = 0; i < 2; i++)
		if (x->sw_set[i] != y->sw_set[i] || (y->sw_set[i] && memcmp(x->sw[i], y->sw[i], sizeof x->sw[i]))) {
			why(p, a, b, K_SW, ARRAY_LEN(K_SW));
			break;
		}
	if (unit_moved(x, y))
		omcid_rl_add(p, "unit_cell");
}

static bool tmpl_moved(const struct omcid_cfg *a, const struct omcid_opts *ao, const struct omcid_cfg *b,
		       const struct omcid_opts *bo)
{
	const struct omcid_persona *x = a->prof.base, *y = b->prof.base;
	if (!sdiff(ao->mib_path, bo->mib_path))
		return false;
	return !(a->prof.shape_device && b->prof.shape_device && x && y && x->mib && y->mib &&
		 x->mib_len == y->mib_len && !memcmp(x->mib, y->mib, x->mib_len) && ao->mib_path && bo->mib_path &&
		 str_eq(ao->mib_path, a->tmpl) && str_eq(bo->mib_path, b->tmpl));
}

u32 omcid_rl_swdl_mode(const struct omcid_cfg *c)
{
	return str_eq(c->olt_fw_download, "refuse") ? OMCID_SWDL_REFUSE : OMCID_SWDL_PRETEND;
}

void omcid_rl_plan(struct omcid_rl_plan *p, const struct omcid_cfg *a, const struct omcid_opts *ao,
		   const struct omcid_cfg *b, const struct omcid_opts *bo)
{
	const struct omcid_mib_xform *xa = &a->xf, *xb = &b->xf;
	memset(p, 0, sizeof *p);
	p->dbg_level = -1;
	p->swdl_mode = omcid_rl_swdl_mode(b);

	/* the MIB template and its structural transforms (omcid.sh Phase 1 / 7b.2 decisions, omcid_config.c): by EFFECT — a
	 * key whose change moves nothing (uni_type under an explicit mib_file) re-registers nothing */
	{
		bool tmpl = tmpl_moved(a, ao, b, bo), prx = xa->prx126 != xb->prx126, slot = xa->slot != xb->slot;
		u32 n0 = p->n;
		if (tmpl) {
			if (sdiff(a->mib_uci, b->mib_uci))
				omcid_rl_add(p, "mib_file");
			if (sdiff(a->uni_type, b->uni_type))
				omcid_rl_add(p, "uni_type");
		}
		if (prx || slot) {
			if (sdiff(a->uni_type, b->uni_type))
				omcid_rl_add(p, "uni_type");
			if (sdiff(a->veip_layout, b->veip_layout))
				omcid_rl_add(p, "veip_layout");
		}
		if (slot && sdiff(a->pon_slot, b->pon_slot))
			omcid_rl_add(p, "pon_slot");
		if ((tmpl || prx || slot) && p->n == n0)   /* the effect moved with no key of its own changing: the base gave it */
			omcid_rl_add(p, sdiff(a->persona_opt, b->persona_opt) || sdiff(a->prof.rereg_key, b->prof.rereg_key) ? "persona" :
				     "mib_file");
		/* the IP host config data instances added (omcid_config.h "ip_hosts"), by effect — 1, unset
		 * and an ignored text all add none */
		if (xa->ip_hosts != xb->ip_hosts)
			omcid_rl_add(p, "ip_hosts");
	}
	ident_plan(p, a, b);
	if (a->from_uci && b->from_uci) {
		static const struct { const char *name; u32 off; } K[] = {
			IK("persona", persona_opt), IK("base", prof_base), IK("cell", prof_cell),
			IK("class", prof_rows[OMNG_PROW_CLASS]), IK("attr", prof_rows[OMNG_PROW_ATTR]),
			IK("policy", prof_rows[OMNG_PROW_POLICY]), IK("fact", prof_rows[OMNG_PROW_SWITCH]),
		};
		static const struct { const char *name; enum omng_prow_kind kind; } ROWS[] = {
			{ "class", OMNG_PROW_CLASS }, { "attr", OMNG_PROW_ATTR }, { "answer", OMNG_PROW_ANSWER },
			{ "policy", OMNG_PROW_POLICY }, { "fact", OMNG_PROW_SWITCH },
		};
		const struct omcid_profile *pa = &a->prof, *pb = &b->prof;
		if (sdiff(pa->rereg_key, pb->rereg_key)) {
			bool named = false;   /* (not the plan's count: a name a value's move already gave is not added twice) */
			for (u32 i = 0; i < ARRAY_LEN(K); i++)
				if (sdiff((const char *)a + K[i].off, (const char *)b + K[i].off)) {
					omcid_rl_add(p, K[i].name);
					named = true;
				}
			if (!named)
				omcid_rl_add(p, "persona");
		}
		if (sdiff(pa->answer_key, pb->answer_key))
			live_add(p, sdiff(a->prof_rows[OMNG_PROW_ANSWER], b->prof_rows[OMNG_PROW_ANSWER]) ? "answer" : "persona");
		/* the custom profile's label is the pages' name for it (persona.base.profile.label) — LIVE:
		 * the OLT never reads it, the status shows the new one at once */
		if (sdiff(a->prof_label, b->prof_label))
			live_add(p, "label");
		if (pa->dying_gasp != pb->dying_gasp)
			live_add(p, sdiff(a->prof_rows[OMNG_PROW_POLICY], b->prof_rows[OMNG_PROW_POLICY]) ? "policy" : "persona");
		/* a NEW text the profile refuses is answered as refused, naming it and what runs instead (the start's rule: it never
		 * costs another value) */
		if (pb->base_bad && (!pa->base_bad || sdiff(a->persona_opt, b->persona_opt) || sdiff(a->prof_base, b->prof_base))) {
			char why[160];
			if (pb->base_why == OMCID_BB_SECTION)
				snprintf(why, sizeof why, "there is no custom profile %s: the identity chooses the model", b->persona_opt);
			else if (pb->base_why == OMCID_BB_PROFILE_BASE)
				snprintf(why, sizeof why, "it is not auto, generic or a device of the persona library: the identity chooses "
					 "the model");
			else
				snprintf(why, sizeof why, "it is not a device of the persona library: the identity chooses the device");
			omcid_rl_refuse(p, pb->base_why == OMCID_BB_PROFILE_BASE ? "base" : "persona", why);
		}
		/* the custom profile's cells, as a row option's items */
		if (sdiff(a->prof_cell, b->prof_cell) && (pb->cells.over || pb->cells.n)) {
			u32 bad = pb->cells.over ? 1u : 0u;
			for (u32 i = 0; i < pb->cells.n; i++)
				bad += pb->cells.state[i] == OMCID_CS_REFUSED;
			if (bad) {
				char why[160];
				snprintf(why, sizeof why, "%u of its items %s refused (the status names each): the other items apply",
					 (unsigned)bad, bad == 1u ? "is" : "are");
				omcid_rl_refuse(p, "cell", why);
			}
		}
		for (u32 k = 0; k < ARRAY_LEN(ROWS); k++) {
			const struct omcid_prof_rows *l = &pb->rows[ROWS[k].kind];
			u32 bad = 0;
			if (!sdiff(a->prof_rows[ROWS[k].kind], b->prof_rows[ROWS[k].kind]))
				continue;
			for (u32 i = 0; i < l->n; i++)
				bad += l->state[i] == OMCID_CS_REFUSED;
			if (bad || l->over) {
				char why[160];
				snprintf(why, sizeof why, "%u of its rows %s refused (the status names each): the other rows apply",
					 (unsigned)(bad + (l->over ? 1u : 0u)), bad + (l->over ? 1u : 0u) == 1u ? "is" : "are");
				omcid_rl_refuse(p, ROWS[k].name, why);
			}
		}
	}
	/* the OMCC version omcid runs; -i / -g as parsed (the values omcid runs with) */
	/* a NEW text the registry refuses is answered as refused, naming it and what runs instead (omcid_config.c omcc_bad:
	 * the start's rule — the default) */
	if (b->omcc_bad && (!a->omcc_bad || !str_eq(a->omcc_raw, b->omcc_raw))) {
		char why[160];
		snprintf(why, sizeof why, "it is not an OMCC version omcid knows: ignored, as if empty (" CO_OMCC_STOCK_ELSE ")");
		omcid_rl_refuse(p, "omcc_version", why);
	}
	if (b->mib_gone && (!a->mib_gone || sdiff(a->mib_uci, b->mib_uci)))
		omcid_rl_refuse(p, "mib_file", OMCID_MIB_GONE_WHY);
	if (a->prof.omcc_run != b->prof.omcc_run)
		omcid_rl_add(p, (a->omcc_src == OMCID_SRC_LINE || b->omcc_src == OMCID_SRC_LINE) ? "omcc_learned" : "omcc_version");
	if (ao->iop_mask != bo->iop_mask) {   /* (R3: the base's mask, where the custom profile's item gives none) */
		const char *m = sdiff(a->prof_rows[OMNG_PROW_POLICY], b->prof_rows[OMNG_PROW_POLICY]) ? NULL : prof_moved(a, b);
		omcid_rl_add(p, m ? m : "policy");
	}
	if (ao->lct_port != bo->lct_port)
		omcid_rl_add(p, "network.lct.device");
	if (b->from_uci && omcid_swimage_mode() != omcid_rl_swdl_mode(b)) {
		omcid_rl_add(p, "olt_fw_download");
		p->swdl = true;
	}
	/* the local intent is LIVE — the daemon hands the configuration in force to omcid_svc_intent_set
	 * after every reload, which recompiles at once; named here so the reload's answer says what it applied */
	if (sdiff(a->uvlan, b->uvlan))
		live_add(p, "uvlan");
	if (sdiff(a->tvlan, b->tvlan))
		live_add(p, "tvlan");
	if (sdiff(a->mgmt_vlan, b->mgmt_vlan))
		live_add(p, "mgmt_vlan");
	if (sdiff(a->mc_vlan, b->mc_vlan))
		live_add(p, "mc_vlan");
	if (sdiff(a->learn_was, b->learn_was))
		live_add(p, "omcc_learned_was");
	if (sdiff(a->olt_fw_version, b->olt_fw_version))
		live_add(p, "olt_fw_version");      /* the TV's delivery, recompiled at once like the three above */
	/* power saving, by effect: the daemon tells the driver at once (omcid_power_saving_apply) — nothing the OLT reads, so no
	 * re-registration;
	 * a new text the validator refuses is answered as refused (never runs) */
	if (b->ps_bad && (!a->ps_bad || !str_eq(a->ps_raw, b->ps_raw)))
		omcid_rl_refuse(p, "power_saving", "it is neither never nor olt: the module stays awake (never)");
	if (a->ps_olt != b->ps_olt)
		live_add(p, "power_saving");

	if (b->dbg_bad && (!a->dbg_bad || !str_eq(a->dbg_raw, b->dbg_raw))) {
		char why[96];
		snprintf(why, sizeof why, "it is not a level 0-%d: omcid uses level %d", OMCID_LOG_LEVEL_MAX, OMCID_LOG_LEVEL_DEFAULT);
		omcid_rl_refuse(p, "omci_log_level", why);
		if (ao->dbg_level != bo->dbg_level && bo->dbg_level >= 0)
			p->dbg_level = bo->dbg_level;
	} else if (ao->dbg_level != bo->dbg_level && bo->dbg_level >= 0 && bo->dbg_level <= OMCID_LOG_LEVEL_MAX) {
		p->dbg_level = bo->dbg_level;
		live_add(p, "omci_log_level");
	}
	if (sdiff(ao->log_path, bo->log_path)) {
		p->log_reopen = true;
		live_add(p, "omci_log_to_console");
	}
}

/* ============================================================================================== credentials */
static long cuci(const struct omcid_cfg_io *io, const char *path, char *out, u32 cap)
{
	out[0] = 0;
	if (!io || !io->uci_get)
		return -1;
	long r = io->uci_get(io->user, path, out, cap);
	if (r < 0)
		out[0] = 0;
	return r;
}

static int cenv(const struct omcid_cfg_io *io, const char *name, char *out, u32 cap)
{
	out[0] = 0;
	if (!io || !io->env_get || io->env_get(io->user, name, out, cap) != 0) {
		out[0] = 0;
		return -1;
	}
	out[cap - 1] = 0;
	return 0;
}

static bool drv_get(struct omci_ctx *ctx, u8 sn[8], u8 pw[10])
{
	return omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GTC_SN_GET, sn, 8) == 0 &&
	       omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GTC_PW_GET, pw, 10) == 0;
}

void omcid_cred_wipe(struct omcid_cred *c)
{
	explicit_bzero(c->snb, sizeof c->snb);
	explicit_bzero(c->pwb, sizeof c->pwb);
}

void omcid_cred_plan(struct omci_ctx *ctx, const struct omcid_cfg_io *io, struct omcid_cred *c)
{
	static char v[256], fmt[64];
	char sn[CO_SN_TEXT_LEN];
	u8 dsn[8], dpw[10];
	bool asked = c->asked;
	memset(c, 0, sizeof *c);
	c->asked = asked;
	if (!asked)
		return;
	if (!drv_get(ctx, dsn, dpw)) {
		c->outcome = OMCID_CRED_NO_DRIVER;
		return;
	}
	bool sncut = cuci(io, "gpon.onu.nSerial", v, sizeof v) >= (long)sizeof v - 1;
	co_trim(v);                                  /* as config_onu reads it (co_uci_get) */
	if (!sncut && co_sn_config(v, sn) == CO_ID_SET)
		strlcpy(v, sn, sizeof v);
	else
		(void)cenv(io, "nSerial", v, sizeof v);
	c->sn_form = co_sn_boot_wire(v, c->snb) == 0;
	c->sn = c->sn_form && memcmp(c->snb, dsn, 8) != 0;
	(void)cuci(io, "gpon.onu.ploam_password_fmt", fmt, sizeof fmt);
	co_trim(fmt);
	{
		static char raw[256], words[CO_PW_WORDS_LEN];
		u8 b[CO_PLOAM_LEN];
		bool cut = cuci(io, "gpon.onu.ploam_password", raw, sizeof raw) >= (long)sizeof raw - 1;
		bool cfg = !cut && co_pw_config(fmt, raw, words, sizeof words, b) == CO_ID_SET;   /* RAW: a space is a character */
		if (cfg)
			strlcpy(v, words, sizeof v);
		else if (cenv(io, "nPassword", v, sizeof v) != 0 || !v[0])
			strlcpy(v, CO_PW_VENDOR_DEFAULT_WORDS, sizeof v);
		explicit_bzero(raw, sizeof raw);
		explicit_bzero(words, sizeof words);
		explicit_bzero(b, sizeof b);
	}
	c->pw_form = co_pw_boot_bytes(v, c->pwb) == 0;
	c->pw = c->pw_form && memcmp(c->pwb, dpw, 10) != 0;
	explicit_bzero(v, sizeof v);
	explicit_bzero(dsn, sizeof dsn);
	explicit_bzero(dpw, sizeof dpw);
	if (!c->sn && !c->pw) {
		c->outcome = OMCID_CRED_SAME;
		return;
	}
	{
		u32 st[3] = { 0, 0, 0 };
		if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_PLOAM_STATE_GET, st, sizeof st) != 0)
			c->outcome = OMCID_CRED_NO_STATE;
		else if (st[0] == 7)
			c->outcome = OMCID_CRED_O7;          /* forced out of O7 the transmitter stays off */
	}
	if (c->outcome != OMCID_CRED_NONE)
		c->sn = c->pw = false;
}

void omcid_cred_set(struct omci_ctx *ctx, struct omcid_cred *c, u8 how)
{
	bool ok = true;
	u8 sn[8], pw[10];
	if (c->sn)
		ok = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GTC_SN_SET, c->snb, 8) == 0 && ok;
	if (c->pw)
		ok = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GTC_PW_SET, c->pwb, 10) == 0 && ok;
	/* verify the EFFECT, not the return code */
	if (!drv_get(ctx, sn, pw) || (c->sn && memcmp(sn, c->snb, 8)) || (c->pw && memcmp(pw, c->pwb, 10)))
		ok = false;
	explicit_bzero(sn, sizeof sn);
	explicit_bzero(pw, sizeof pw);
	c->outcome = ok ? how : OMCID_CRED_FAILED;
}

static bool cred_pending(const struct omcid_cred *c) { return c && c->asked && (c->sn || c->pw); }

const char *omcid_cred_word(const struct omcid_cred *c)
{
	if (!c || !c->asked)
		return "not_asked";
	switch (c->outcome) {
	case OMCID_CRED_SAME: return (c->sn_form && c->pw_form) ? "same" : "not_live:form";
	case OMCID_CRED_SET: return "set";
	case OMCID_CRED_SET_LINE_OFF: return "set_line_off";
	case OMCID_CRED_NOT_OFF: return "not_live:line_not_off";
	case OMCID_CRED_FAILED: return "failed";
	case OMCID_CRED_O7: return "not_live:o7";
	case OMCID_CRED_NO_STATE: return "not_live:no_state";
	case OMCID_CRED_NO_LINE: return "not_live:no_line";
	case OMCID_CRED_NO_DRIVER: return "not_live:no_driver";
	default: return "not_live:not_reached";
	}
}

void omcid_cred_line(const struct omcid_cred *c, char *out, u32 cap)
{
	const char *what = c->sn && c->pw ? "GPON serial and PLOAM password" : c->sn ? "GPON serial" : "PLOAM password";
	static const char rec[] = " The credential check keeps this boot's starting values, so the next boot reports the change.";
	strbuf sb;
	sb_init(&sb, out, cap);
	if (!c->asked)
		return;
	switch (c->outcome) {
	case OMCID_CRED_SET:
		sb_printf(&sb, "[omcid] %s applied live inside the re-registration (the PON line off): the ONU registers with the "
			     "OLT with the saved value.%s", what, rec);
		break;
	case OMCID_CRED_SET_LINE_OFF:
		sb_printf(&sb, "[omcid] %s set in the driver; the PON line is not enabled, so the ONU uses the saved value when "
			     "it is switched on.%s", what, rec);
		break;
	case OMCID_CRED_FAILED:
		sb_printf(&sb, "[omcid] %s: applying the saved value live FAILED (the driver does not hold it after the set); "
			     "the next boot applies it.", what);
		break;
	case OMCID_CRED_NOT_OFF:
		sb_printf(&sb, "[omcid] %s not applied live: the PON line could not be switched off (the value would change "
			     "inside the current registration); the next boot applies it.", what);
		break;
	case OMCID_CRED_O7:
		sb_puts(&sb, "[omcid] GPON serial / PLOAM password not applied live: the ONU is in O7 (its transmitter stopped "
			   "by the OLT or the emergency-stop setting), which a forced re-registration would leave with the laser "
			   "off; the next boot applies them.");
		break;
	case OMCID_CRED_NO_STATE:
		sb_puts(&sb, "[omcid] GPON serial / PLOAM password not applied live: the PLOAM state cannot be read; the next "
			   "boot applies them.");
		break;
	case OMCID_CRED_NO_LINE:
		sb_puts(&sb, "[omcid] GPON serial / PLOAM password not applied live: the PON line's state cannot be read; the "
			   "next boot applies them.");
		break;
	case OMCID_CRED_NO_DRIVER:
		sb_puts(&sb, "[omcid] GPON serial / PLOAM password not applied live: the GPON driver does not answer; the next "
			   "boot applies them.");
		break;
	case OMCID_CRED_SAME:
		break;
	default:
		sb_printf(&sb, "[omcid] %s not applied live: the re-registration did not reach the line switch; the next boot "
			     "applies it.", what);
		break;
	}
	if (c->outcome != OMCID_CRED_NO_DRIVER && c->outcome != OMCID_CRED_NONE) {
		if (!c->sn_form)
			sb_printf(&sb, "%sGPON serial not applied live: the value the next boot registers is not 4 characters + 8 "
				     "hex digits (the form sfp_i2c -g writes); the next boot applies it.", sb.len ? " " : "[omcid] ");
		if (!c->pw_form)
			sb_printf(&sb, "%sPLOAM password not applied live: the value the next boot hands the driver is not ten "
				     "0xHH bytes after seven one-word ploam options (onu.sh's `onu gtccs`); the next boot applies it as "
				     "before.", sb.len ? " " : "[omcid] ");
	}
}

/* ============================================================================================== the re-registration */
static int line_get(struct omci_ctx *ctx)
{
	u32 le = 0;
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_ONU_LINE_ENABLE_GET, &le, 4) != 0)
		return -1;
	return le == 1 ? 1 : 0;   /* omci_api_start's own test (le == 1) */
}

static bool line_set(struct omci_ctx *ctx, u32 on)
{
	return omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_ONU_LINE_ENABLE_SET, &on, 4) == 0;
}

static u64 rr_now(const struct omcid_rr_ops *o) { return o && o->now_ms ? o->now_ms(o->user) : 0; }
static void rr_sleep(const struct omcid_rr_ops *o, u32 ms) { if (o && o->sleep_ms && ms) o->sleep_ms(o->user, ms); }

static int rr_line_ioctl(void *u, u32 req, void *buf, u32 len)
{
	return omci_api_issue_fd(u, OMCID_FD_ONU, req, buf, len);
}

void omcid_rereg_run(struct omci_ctx *ctx, struct omcid_cred *cred, const struct omcid_rr_ops *ops, struct omcid_rr_res *r)
{
	u64 t0 = rr_now(ops), toff = 0;
	bool notify = omcid_notify_enabled();
	memset(r, 0, sizeof *r);
	/* 1: the line read */
	r->line = (s8)line_get(ctx);
	r->up = true;
	omcid_notify_enable(false);
	if (ops && ops->teardown)
		ops->teardown(ops->user);
	if (r->line == 1) {
		const struct omng_line_ops lo = { rr_line_ioctl, NULL, ctx };
		struct omng_line_res lr;
		(void)omng_line_leave(&lo, OMNG_LINE_REREGISTER, false, &lr);
		toff = rr_now(ops);           /* the line went off: step 6's gap counts from here */
		r->dg = lr.dg;
		r->down = lr.line_asked && lr.line_off;
		if (!r->down)
			r->up = line_get(ctx) == 1;   /* never switched off: whatever it reads is what it is */
	}
	/* 4: the old session's queued OMCI frames — the driver FIFO's (the daemon's drain) and the core queue's (`pe 0`) */
	r->dropped = omcid_core_session_drop();
	if (ops && ops->drain)
		ops->drain(ops->user);
	/* 5: the credentials, inside the line-off window only (never inside a registration) */
	if (cred_pending(cred)) {
		if (r->line == 1 && !r->down)
			cred->outcome = OMCID_CRED_NOT_OFF;
		else if (r->line < 0)
			cred->outcome = OMCID_CRED_NO_LINE;
		else
			omcid_cred_set(ctx, cred, r->line == 1 ? OMCID_CRED_SET : OMCID_CRED_SET_LINE_OFF);
	}
	/* 6: the line back on, OMCID_REREG_GAP_MS after it went off at the earliest; one retry */
	if (r->down) {
		u64 now = rr_now(ops);
		if (now - toff < OMCID_REREG_GAP_MS)
			rr_sleep(ops, (u32)(OMCID_REREG_GAP_MS - (now - toff)));
		r->up = line_set(ctx, 1) && line_get(ctx) == 1;
		if (!r->up) {
			r->retried = true;
			rr_sleep(ops, OMCID_REREG_GAP_MS);
			r->up = line_set(ctx, 1) && line_get(ctx) == 1;
		}
	}
	r->build_rc = ops && ops->build ? ops->build(ops->user) : 0;
	if (r->build_rc == 0) {
		r->start_rc = omci_api_start(ctx);
		if (r->start_rc == 0)
			(void)omci_mcc_reinit(ctx);
	}
	omcid_notify_enable(notify);
	r->took_ms = (u32)(rr_now(ops) - t0);
}

const char *omcid_rr_line_word(const struct omcid_rr_res *r)
{
	if (r->line < 0)
		return "unknown";
	if (r->line == 0)
		return "not_enabled";
	if (!r->down)
		return "not_off";
	return r->up ? "cycled" : "failed";
}

void omcid_rereg_teardown(struct omci_ctx *ctx, struct mib *m)
{
	mib_lock(m);
	(void)mib_destroy_ex(ctx, m);
	mib_unlock(m);
	omcid_persona_mib_unbind();   /* the next configuration's base takes over at the build */
	omcid_olt_unbind();           /* the row reads blank until the new MIB is built */
}

int omcid_rereg_build(struct omci_ctx *ctx, struct mib *m, void (*apply)(struct omci_ctx *ctx, void *user), void *user)
{
	int rc, init;
	/* a new process's omci_api state (omci_ctx_open memsets the whole ctx; only this part is per-session — the fds, the
	 * driver seams and the run-time options stay) */
	memset(&ctx->api, 0, sizeof ctx->api);
	if (apply)
		apply(ctx, user);
	/* the start-up's driver reads and the event start (omci_init -> omci_api_init) */
	init = omci_api_init_seq(ctx);
	rc = mib_init_ex(ctx, m);
	return rc ? rc : init;
}
