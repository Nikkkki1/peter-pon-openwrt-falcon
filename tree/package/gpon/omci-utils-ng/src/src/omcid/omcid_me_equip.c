/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_equip.h"
#include "omcid_alarm.h"
#include "omcid_pm.h"   /* omcid_pm_sync_reset */
#include "omcid_kb_ids.h"   /* the OLT vendor ids, generated from src/kb/kb.json */
#include "omcid_qos.h"     /* omcid_omcc_isset(ctx): the OMCC bit the MIB's valid mask reads (ONU-G attr 13's getter) */
#include "omcid_oltreq.h"  /* omcid_oltreq_log: the ME 336 capability bound's syslog line */
#include "omcid_config.h"  /* the identity omcid applies */
#include "omcid_persona.h" /* the persona's ME type list and circuit-pack vendor */
#include "omcid_olt.h"     /* the OLT-G row, the kept OLT */
#include "omcid_present.h" /* a test result names the shown id (omcid_present_rsp_out) */
#include "../config_onu/co_pure.h"   /* co_omcc_known: the ONE list of OMCC versions */
#include "base/base.h"
#include <string.h>
#include <errno.h>
#include <unistd.h>

static u8  g_omcc_version = OMCID_OMCC_DEFAULT;
static u32 g_omcc_bit = 0x80u;          /* 0xA0 -> 1 << 7 */
static u8  g_traff_mgmt_opt;
static u32 g_reboot_pending;
static u16 g_set_mask = 0xffffu;

void omcid_omcc_version_set(u8 v)
{
	v = omcid_omcc_version_of(v);
	g_omcc_version = v;
	g_omcc_bit = co_omcc_bit(v);
}
/* the version the module RUNS when told v — the mapping above with no store (the resolve's THE RUN reads it: a
 * value past 255 is handed over as 0, omcid_omcc_set) */
u8 omcid_omcc_version_of(u32 v)
{
	u8 x = v > 0xffu ? 0u : (u8)v;
	return co_omcc_bit(x) ? x : 0x82u;   /* (the default: version 0x82, bit 4) */
}
bool omcid_omcc_known(u32 v)
{
	return co_omcc_known(v);   /* the ONE list (src/config_onu/co_pure.c): config_onu's coherence check reads it too */
}
u8   omcid_omcc_version(void) { return g_omcc_version; }
u8   omcid_omcc_presented_of(int cell, u8 run) { return cell >= 0 ? (u8)cell : run; }
u8   omcid_omcc_presented(void)
{
	const struct omcid_ident *id = omcid_ident_get();
	return omcid_omcc_presented_of(id ? id->omcc : -1, g_omcc_version);
}
bool omcid_omcc_is_a4(u8 v) { return v == 0xA4u || v == 0xB4u; }
bool omcid_omcc_a4(void) { return omcid_omcc_is_a4(g_omcc_version); }
u32  omcid_omcc_bit(void) { return g_omcc_bit; }
bool omcid_omcc_supports(u32 mask) { return (g_omcc_bit & mask) != 0; }
u8   omcid_onu_g_traff_mgmt_latched(void) { return g_traff_mgmt_opt; }

void omcid_equip_state_reset(void)
{
	omcid_equip_api_reset();
	g_traff_mgmt_opt = 0;
	g_reboot_pending = 0;
	g_set_mask = 0xffffu;
}

void omcid_equip_config_reset(void)
{
	omcid_equip_hooks_set(NULL);
	omcid_omcc_version_set(OMCID_OMCC_DEFAULT);
	omcid_onu_g_logical_set(OMCID_ONUG_LOGICAL_DEFAULT);
	omcid_power_saving_set(false);
}

/* =============================================================================== shared helpers */

/* the default validate's per-attribute rule (DATA: the record limits) */
enum { LIM_RANGE = 1, LIM_ENUM, LIM_BF };
struct lim {
	u8  attr;
	u8  kind;
	u32 lo, hi;          /* LIM_RANGE; LIM_BF: hi = the bit mask */
	const u16 *cp;       /* LIM_ENUM */
	u8  ncp;
};

static u32 rd_be(const u8 *p, u8 size)
{
	u32 v = 0;
	for (u8 i = 0; i < size && i < 4; i++)
		v = v << 8 | p[i];
	return v;
}

static const struct me_attr *attr_of(const struct me_class *cls, u8 n)
{
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

static void lim_check(const struct me_class *cls, const struct lim *l, u32 n, const u8 *data, u16 *exec)
{
	for (u32 i = 0; i < n; i++) {
		const struct me_attr *at = attr_of(cls, l[i].attr);
		u32 v;
		bool bad = false;
		if (!at || at->size > 4)
			continue;   /* 8-byte attributes here all have the full [0, 2^64-1] range */
		v = rd_be(data + at->offset, at->size);
		if (l[i].kind == LIM_RANGE)
			bad = v < l[i].lo || v > l[i].hi;
		else if (l[i].kind == LIM_BF)
			bad = (v & ~l[i].hi) != 0;
		else {
			bad = true;
			for (u8 k = 0; k < l[i].ncp; k++)
				if (l[i].cp[k] == v)
					bad = false;
		}
		if (bad)
			*exec |= (u16)(0x8000u >> (l[i].attr - 1));
	}
}

/* the Set wrapper: hand the attribute mask to the update hook (see the file header) */
static enum omci_result equip_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	g_set_mask = req->content_len >= 2 ? get_be16(req->content) : 0;
	r = dp_set(ctx, mib, me, req, rsp);
	g_set_mask = 0xffffu;
	return r;
}

static u16 onu_g_logical_get(u8 *data, u16 mask);
static enum omci_result equip_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp;
	u16 mask, failed = 0;
	if (req->content_len < 2)
		return omci_generic_get(ctx, mib, me, req, rsp);
	mask = get_be16(req->content);
	tmp = *me;
	for (u32 i = omcid_get_read_count(me, mask, req->extended); i > 0; i--)
		if (omcid_equip_volatile_read(ctx, me, tmp.data, 0xFFFFu, false) != OMCI_MR_OK) {
			omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
			omci_rsp_put_be16(rsp, mask);
			return OMCI_MR_PROC_ERR;
		}
	if (me->class_id == 256)
		failed = onu_g_logical_get(tmp.data, mask);
	return omci_generic_get_failed(ctx, mib, &tmp, req, rsp, failed);
}

static void put_result(struct omci_rsp *rsp, u8 result) { omci_rsp_put_u8(rsp, result); }

static enum omci_result uni_walk(struct omci_ctx *ctx, struct mib *mib, u16 class_id, u8 admin, bool cp_filter)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	for (struct me *u = mib_me_next(mib, class_id, NULL); u; u = mib_me_next(mib, class_id, u)) {
		if (admin == 1) {
			if (cp_filter && u->class_id != 98 && u->class_id != 329 && u->class_id != 11)
				continue;
			if (h->uni_lock && h->uni_lock(ctx, u->instance) != 0)
				return OMCI_MR_PROC_ERR;
		} else {
			enum omci_result r = omcid_me_refresh(ctx, mib, u);
			if (r != OMCI_MR_OK)
				return r;
		}
	}
	return OMCI_MR_OK;
}

/* =============================================================================== volatile attributes */
enum omci_result omcid_equip_volatile_read(struct omci_ctx *ctx, const struct me *me, u8 *data, u16 mask, bool upload)
{
	u16 v;
	switch (me->class_id) {
	case 256:   /* ONU-G */
		if ((mask & 0x2000u) && omci_api_onu_g_serial_number_get(ctx, me->instance, data + 18) != 0)
			return OMCI_MR_PROC_ERR;               /* -13 */
		if ((mask & 0x0008u) && omcid_omcc_isset(ctx, 0x200u))
			set_be16(data + 69, 3);
		break;
	case 257:   /* ONU2-G */
		if (mask & 0x4000u)
			data[20] = omcid_omcc_presented();
		if (mask & 0x0040u) {
			u64 us = 0;
			u32 cs = omcid_equip_uptime_us(&us) ? (u32)(us / 10000u) : 0u;
			set_be32(data + 31, cs);
		}
		break;
	case 263:   /* ANI-G */
		if (mask & 0x8000u) {
			u8 sr;
			if (omci_api_ani_g_sr_indication_get(ctx, me->instance, &sr) != 0)
				return OMCI_MR_PROC_ERR;
			data[0] = sr;
		}
		if (mask & 0x0040u) {                      /* upload -> 0 without a driver read */
			v = 0;
			if (!upload && omci_api_ani_g_optical_signal_level_get(ctx, me->instance, &v) != 0)
				return OMCI_MR_PROC_ERR;
			set_be16(data + 11, v);
		}
		if (mask & 0x0008u) {
			v = 0;
			if (omci_api_ani_g_response_time_get(ctx, me->instance, &v) != 0)
				return OMCI_MR_PROC_ERR;
			set_be16(data + 15, v);
		}
		if (mask & 0x0004u) {                      /* upload -> 0 */
			v = 0;
			if (!upload && omci_api_ani_g_tx_optical_level_get(ctx, me->instance, &v) != 0)
				return OMCI_MR_PROC_ERR;
			set_be16(data + 17, v);
		}
		break;
	case 6:
		if ((mask & 0x2000u) && omcid_ident_get() && (omcid_ident_get()->card_laid & (1u << gk_ucell_kind_of(6, 3)))) {
			memcpy(data + 2, omcid_ident_get()->card_val[gk_ucell_kind_of(6, 3)], 8);
			break;
		}
		if ((mask & 0x2000u) && omci_api_onu_g_serial_number_get(ctx, me->instance, data + 2) != 0)
			return OMCI_MR_PROC_ERR;
		break;
	default:
		break;
	}
	return OMCI_MR_OK;
}

static void eeprom_id(u8 *dst, u16 offset, u16 len, const char *dflt, u16 dlen)
{
	if (!omcid_equip_hooks_get()->sfp_ioctl)
		return;
	if (omci_api_sfp_eeprom_get(1, offset, dst, len) != 0)
		memset(dst, 0, len);
	if (dst[0] == 0) {
		memcpy(dst, dflt, dlen);
		memset(dst + dlen, 0, (u32)(len - dlen));
	}
}

static void ident_vendor(u8 *dst)
{
	const struct omcid_ident *id = omcid_ident_get();
	if (id && id->vendor_src == OMCID_ID_CONFIG)
		memcpy(dst, id->vendor, 4);
	else
		eeprom_id(dst, 532, 4, "SPGA", 4);
}

static void ident_equip(u8 *dst)
{
	const struct omcid_ident *id = omcid_ident_get();
	if (id && (id->equip_src == OMCID_ID_CONFIG || id->equip_pad))
		memcpy(dst, id->equip, 20);
	else
		eeprom_id(dst, 512, 20, "SPGMAC", 7);
}

bool omcid_equip_id_now(u32 which, u8 *out)
{
	const struct omcid_ident *id = omcid_ident_get();
	bool cfg = id && (which == 0 ? id->vendor_src == OMCID_ID_CONFIG : (id->equip_src == OMCID_ID_CONFIG || id->equip_pad));
	if (!cfg && !omcid_equip_hooks_get()->sfp_ioctl)
		return false;
	if (which == 0)
		ident_vendor(out);
	else
		ident_equip(out);
	return true;
}

static int env_strncpy(const char *name, u8 *dst, u32 n)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	char buf[256];
	int r;
	u32 i;
	memset(buf, 0, sizeof buf);
	if (omcid_ident_cred_read(name, buf, sizeof buf)) {
		r = 0;
	} else {
		if (!h->env_get)
			return OMCID_ENV_ABSENT;
		r = h->env_get(h->user, name, buf, sizeof buf);
	}
	if (r != 0)
		return r;
	buf[sizeof buf - 1] = 0;
	for (i = 0; i < n && buf[i]; i++)
		dst[i] = (u8)buf[i];
	for (; i < n; i++)
		dst[i] = 0;
	return 0;
}

/* =============================================================================== ONU-G (256) */
void omcid_onu_g_init(struct mib *mib, struct me *me)
{
	const struct omcid_ident *id = omcid_ident_get();
	(void)mib;
	ident_vendor(me->data + 0);
	g_traff_mgmt_opt = me->data[26];
	if (id && id->tm >= 0)
		me->data[26] = (u8)id->tm;
	if (!(id && id->tm_owner) && omcid_persona_tm_presented() >= 0)
		me->data[26] = (u8)omcid_persona_tm_presented();
	if (id && id->version_set)                 /* the configured version (the transform stage's bytes) */
		memcpy(me->data + 4, id->version, 14);
	if (omcid_omcc_supports(0x300u)) {
		(void)env_strncpy("omci_loid", me->data + 32, 24);
		(void)env_strncpy("omci_lpwd", me->data + 56, 12);
	}
}

static bool g_onug_logical = OMCID_ONUG_LOGICAL_DEFAULT;
void omcid_onu_g_logical_set(bool on) { g_onug_logical = on; }
bool omcid_onu_g_logical_any_omcc(void) { return g_onug_logical; }

static u16 onu_g_logical_get(u8 *data, u16 mask)
{
	static const struct { u16 bit; u8 off, len; const char *name; } A[2] = {
		{ 0x0040u, 32, 24, "omci_loid" }, { 0x0020u, 56, 12, "omci_lpwd" } };
	u16 failed = 0;
	if (!g_onug_logical || omcid_omcc_supports(0x300u))
		return 0;
	for (u32 i = 0; i < 2; i++)
		if (mask & A[i].bit) {
			int r = env_strncpy(A[i].name, data + A[i].off, A[i].len);
			if (r != 0 && r != OMCID_ENV_ABSENT)
				failed |= A[i].bit;
		}
	return failed;
}

void omcid_onu_g_logical_readout(const struct me *me, u8 *data)
{
	if (me && me->class_id == 256)
		(void)onu_g_logical_get(data, 0x0060u);   /* a failed read leaves the ME's bytes (the OLT's Get answers it 9) */
}

static const u16 cp_onu_g_tm[] = { 0, 1, 2 };
static const u16 cp_onu_g_cred[] = { 0, 1, 2, 3, 4 };
static const struct lim lim_onu_g[] = {
	{ 4, LIM_ENUM, 0, 0, cp_onu_g_tm, 3 },
	{ 5, LIM_RANGE, 0, 0, NULL, 0 },
	{ 6, LIM_RANGE, 0, 1, NULL, 0 },
	{ 7, LIM_RANGE, 0, 1, NULL, 0 },
	{ 8, LIM_RANGE, 0, 1, NULL, 0 },
	{ 9, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 12, LIM_ENUM, 0, 0, cp_onu_g_cred, 5 },
};

enum omci_result omcid_onu_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	(void)mib;
	lim_check(me->cls, lim_onu_g, ARRAY_LEN(lim_onu_g), data, exec_mask);
	if (data[26] >= 2 && !omcid_omcc_supports(0x3fcu))
		*exec_mask |= 0x1000u;
	return OMCI_MR_OK;
}

enum omci_result omcid_onu_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (g_set_mask & 0x0200u) {
		u8 admin = me->data[29];
		enum omci_result r;
		if (omcid_me_hold(mib, me, admin == 1 ? 0x0200u : 0) & 0x0200u)
			admin = 0;   /* the template's lock: stored, not driven */
		r = uni_walk(ctx, mib, 11, admin, false);
		if (r != OMCI_MR_OK)
			return r;
	}
	if (omci_api_onu_g_update(ctx, me->instance, me->data[28], g_traff_mgmt_opt) != 0)
		return OMCI_MR_PROC_ERR;
	return OMCI_MR_OK;
}

enum omci_result omcid_onu_g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_set(ctx, mib, me, req, rsp);
}

enum omci_result omcid_onu_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_get(ctx, mib, me, req, rsp);
}

static enum omci_result equip_test(struct me *me, const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	bool any = me->class_id == 263 && omcid_persona_quirk(OMCID_PQ_ANIG_TEST_ANY);
	if (req->content_len < 1 || (req->content[0] != OMCID_TEST_SELF && !any)) {
		put_result(rsp, (u8)OMCI_MR_PARAM_ERR);
		return OMCI_MR_PARAM_ERR;
	}
	if (!h->test_defer || h->test_defer(h->user, 1000u, me->class_id, me->instance, req->tci, req->dev_id) != 0) {
		put_result(rsp, (u8)OMCI_MR_PROC_ERR);
		return OMCI_MR_PROC_ERR;
	}
	put_result(rsp, (u8)OMCI_MR_OK);
	return OMCI_MR_OK;
}

enum omci_result omcid_onu_g_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)mib;
	return equip_test(me, req, rsp);
}

enum omci_result omcid_onu_g_sync_time(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				       const struct omci_msg *req, struct omci_rsp *rsp)
{
	int rc;
	(void)me; (void)req;
	omcid_pm_sync_reset(ctx, mib);
	rc = omci_api_sync_time(ctx);
	put_result(rsp, rc ? (u8)OMCI_MR_PROC_ERR : (u8)OMCI_MR_OK);
	return OMCI_MR_OK;
}

enum omci_result omcid_reboot(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	int rc;
	(void)ctx; (void)mib; (void)me; (void)req;
	if (g_reboot_pending) {
		put_result(rsp, (u8)OMCI_MR_DEVICE_BUSY);
		return OMCI_MR_OK;
	}
	g_reboot_pending++;
	rc = h->reboot ? h->reboot(h->user, 10000u) : OMCI_API_ERROR;
	put_result(rsp, rc ? (u8)OMCI_MR_PROC_ERR : (u8)OMCI_MR_OK);
	return OMCI_MR_OK;
}

/* =============================================================================== ONU2-G (257) */
void omcid_onu2_g_init(struct mib *mib, struct me *me)
{
	const struct omcid_ident *id = omcid_ident_get();
	(void)mib;
	ident_equip(me->data + 0);
	/* the cells in force over the text's filler — attribute 2 the OMCC version presented (a Get rewrites it the same
	 * way: below), attribute 3 the vendor product code; none in force = what the MIB holds */
	if (id && id->omcc >= 0)
		me->data[20] = omcid_omcc_presented();
	if (id && id->product >= 0)
		set_be16(me->data + 21, (u16)id->product);
}

void omcid_onu2_g_shutdown(struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_onu2_g_destroy(NULL, me->instance);
}

static const u16 cp_one[] = { 1 };
static const struct lim lim_onu2_g[] = {
	{ 3, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 4, LIM_ENUM, 0, 0, cp_one, 1 },
	{ 5, LIM_ENUM, 0, 0, cp_one, 1 },
	{ 6, LIM_RANGE, 0, 0xfff, NULL, 0 },
	{ 7, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 8, LIM_ENUM, 0, 0, cp_one, 1 },
	{ 9, LIM_RANGE, 0, 0xfff, NULL, 0 },
	{ 11, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 12, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 13, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 14, LIM_RANGE, 0, 0xffff, NULL, 0 },
};

enum omci_result omcid_onu2_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	(void)mib;
	lim_check(me->cls, lim_onu2_g, ARRAY_LEN(lim_onu2_g), data, exec_mask);
	return OMCI_MR_OK;
}

enum omci_result omcid_onu2_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	return omci_api_onu2_g_update(ctx, me->instance, me->data[24], me->data[37], OMCID_PQ_SCALE_OWN) ?
	       OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

enum omci_result omcid_onu2_g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_set(ctx, mib, me, req, rsp);
}

enum omci_result omcid_onu2_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_get(ctx, mib, me, req, rsp);
}

/* =============================================================================== 5 Cardholder */
static const struct me_attr cardholder_attrs[] = {   /* the model's class 5 */
	{ 1, 1, 0, 1, 0, "Actual plug-in unit type" },
	{ 2, 1, 1, 1, 1, "Expected plug-in unit type" },
	{ 3, 1, 2, 1, 0, "Expected port count" },
	{ 4, 20, 3, 1, 0, "Expected equipment id" },
	{ 5, 20, 23, 1, 0, "Actual equipment id" },
	{ 6, 1, 43, 1, 0, "Protection profile pointer" },
	{ 7, 1, 44, 1, 1, "Invoke protection switch" },
	{ 8, 1, 45, 1, 1, "ARC" },
	{ 9, 1, 46, 1, 1, "ARC interval" },
};
static const u16 cp_plugin[] = { 0, 22, 23, 24, 47, 48, 243, 244, 245, 246, 247, 248, 249, 32, 35, 37 };
static const u16 cp_protsw[] = { 0, 1, 2, 3 };
static const struct lim lim_cardholder[] = {
	{ 1, LIM_ENUM, 0, 0, cp_plugin, 16 },
	{ 2, LIM_ENUM, 0, 0, cp_plugin, 16 },
	{ 3, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 7, LIM_ENUM, 0, 0, cp_protsw, 4 },
	{ 8, LIM_RANGE, 0, 1, NULL, 0 },
	{ 9, LIM_RANGE, 0, 0xff, NULL, 0 },
};
static enum omci_result cardholder_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib;
	lim_check(me->cls, lim_cardholder, ARRAY_LEN(lim_cardholder), data, exec);
	return OMCI_MR_OK;
}
static const struct me_class me_cardholder = {
	.class_id = 5, .name = "Cardholder",
	.attrs = cardholder_attrs, .nattr = (u8)ARRAY_LEN(cardholder_attrs), .data_size = 47,
	.validate = cardholder_validate,
	.actions = { [OMCI_ACT_GET] = omci_generic_get, [OMCI_ACT_SET] = dp_set },
};

/* =============================================================================== 6 Circuit pack */
static const struct me_attr circuit_pack_attrs[] = {   /* the model's class 6 */
	{ 1, 1, 0, 1, 0, "Type" },
	{ 2, 1, 1, 1, 0, "Number of ports" },
	{ 3, 8, 2, 1, 0, "Serial number" },
	{ 4, 14, 10, 1, 0, "Version" },
	{ 5, 4, 24, 1, 0, "Vendor id" },
	{ 6, 1, 28, 1, 1, "Administrative state" },
	{ 7, 1, 29, 1, 0, "Operational state" },
	{ 8, 1, 30, 1, 1, "Bridged or IP ind" },
	{ 9, 20, 31, 1, 0, "Equipment id" },
	{ 10, 1, 51, 1, 1, "Card configuration" },
	{ 11, 1, 52, 1, 0, "Total T-CONT buffer number" },
	{ 12, 1, 53, 1, 0, "Total priority queue number" },
	{ 13, 1, 54, 1, 0, "Total traffic scheduler number" },
	{ 14, 4, 55, 1, 1, "Power shed override" },
};
static const u16 cp_cp_type[] = { 22, 23, 24, 47, 48, 243, 244, 245, 246, 247, 248, 249, 32, 35, 37 };
static const u16 cp_cp_bip[] = { 0, 1, 2 };
static const struct lim lim_circuit_pack[] = {
	{ 1, LIM_ENUM, 0, 0, cp_cp_type, 15 },
	{ 2, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 6, LIM_RANGE, 0, 1, NULL, 0 },
	{ 7, LIM_RANGE, 0, 2, NULL, 0 },
	{ 8, LIM_ENUM, 0, 0, cp_cp_bip, 3 },
	{ 10, LIM_RANGE, 0, 2, NULL, 0 },
	{ 11, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 12, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 13, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 14, LIM_RANGE, 0, 0xffffffffu, NULL, 0 },
};
static enum omci_result circuit_pack_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib;
	lim_check(me->cls, lim_circuit_pack, ARRAY_LEN(lim_circuit_pack), data, exec);
	return OMCI_MR_OK;
}
/* init: the vendor id (attr 5, @24) from the EEPROM, as ONU-G's */
static void circuit_pack_init(struct mib *mib, struct me *me)
{
	const struct omcid_ident *id = omcid_ident_get();
	(void)mib;
	if (!omcid_persona_quirk(OMCID_PQ_CP_VENDOR_FROM_MIB))   /* the persona's OEM keeps the template's */
		ident_vendor(me->data + 24);
	(void)omcid_card_lay(id, 6, me->cls, me->data);
}
static enum omci_result circuit_pack_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 admin, type;
	u16 cls;
	if (!(g_set_mask & 0x0400u))
		return OMCI_MR_OK;
	admin = me->data[28];
	if (omcid_me_hold(mib, me, admin == 1 ? 0x0400u : 0) & 0x0400u)
		admin = 0;   /* the template's lock: stored, not driven */
	type = me->data[0];
	if (type == 22 || type == 23 || type == 47)
		cls = 11;
	else if (type == 48)
		cls = 329;
	else
		return OMCI_MR_OK;
	return uni_walk(ctx, mib, cls, admin, true);
}
static enum omci_result circuit_pack_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					 const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_get(ctx, mib, me, req, rsp);
}
static enum omci_result circuit_pack_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	return mib_me_init_patched(ctx, mib, me, init_data, circuit_pack_init);
}
static const struct me_class me_circuit_pack = {
	.class_id = 6, .name = "Circuit pack",
	.attrs = circuit_pack_attrs, .nattr = (u8)ARRAY_LEN(circuit_pack_attrs), .data_size = 59,
	.init = circuit_pack_init, .validate = circuit_pack_validate, .update = circuit_pack_update,
	.init_ex = circuit_pack_init_ex,
	.actions = { [OMCI_ACT_GET] = circuit_pack_get, [OMCI_ACT_SET] = equip_set, [OMCI_ACT_REBOOT] = omcid_reboot },
};

/* =============================================================================== 131 OLT-G */
static const struct me_attr olt_g_attrs[] = {   /* the model's class 131 */
	{ 1, 4, 0, 1, 1, "OLT vendor id" },
	{ 2, 20, 4, 1, 1, "Equipment id" },
	{ 3, 14, 24, 1, 1, "Version" },
	{ 4, 14, 38, 1, 1, "Time of day information" },
};
static void olt_g_init(struct mib *mib, struct me *me)
{
	(void)mib;
	memset(me->data + 0, ' ', 4);
	memset(me->data + 4, ' ', 20);
	memset(me->data + 24, ' ', 14);
}

static int olt_type_store(const char *value)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	char buf[256];
	int r = OMCID_ENV_ABSENT;
	memset(buf, 0, sizeof buf);
	if (h->olt_type_get)
		r = h->olt_type_get(h->user, buf, sizeof buf);
	if (r != 0 && r != OMCID_ENV_ABSENT)
		return r;
	buf[sizeof buf - 1] = 0;
	if (r == 0 && strcmp(buf, value) == 0)
		return 0;
	return h->olt_type_set ? h->olt_type_set(h->user, value) : 0;
}

void omcid_equip_olt_type(const struct omcid_olt_id *id, bool vendor_in_write)
{
	static const char *const olt_types[3] = { "0", "1", "2" };
	const u8 *v = vendor_in_write || id->known ? id->vendor : (const u8 *)"\0\0\0\0";
	if (strncmp((const char *)v, KB_VENDOR_ALCL, 4) == 0) {
		if (strncmp((const char *)id->version, "              ", 14) != 0) {
			u16 t = get_be16(id->version + 4);
			if (t >= 3)
				t = 0;
			(void)olt_type_store(olt_types[t]);
		}
	} else if (strncmp((const char *)v, "    ", 4) != 0) {
		(void)olt_type_store("0");
	}
}

static enum omci_result olt_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	struct omcid_olt_id id;
	omcid_olt_named(mib, &id, NULL);
	omcid_equip_olt_type(&id, (g_set_mask & 0x8000u) != 0);
	omcid_olt_set(mib);   /* the kept OLT and its mode (nothing without a persona stating modes) */
	if (omcid_omcc_supports(0x3fcu)) {
		const u8 *t = d + 38;
		if (omci_api_olt_g_update(ctx, me->instance, get_be32(t), get_be16(t + 4), get_be32(t + 6),
					  get_be32(t + 10)) != 0)
			return OMCI_MR_PROC_ERR;
	}
	return OMCI_MR_OK;
}
static const struct me_class me_olt_g = {
	.class_id = 131, .name = "OLT-G",
	.attrs = olt_g_attrs, .nattr = (u8)ARRAY_LEN(olt_g_attrs), .data_size = 52,
	.init = olt_g_init, .update = olt_g_update,     /* record: validate 0 (none) */
	.actions = { [OMCI_ACT_GET] = omci_generic_get, [OMCI_ACT_SET] = equip_set },
};

/* =============================================================================== 133 ONU power shedding */
static const struct me_attr power_shedding_attrs[] = {   /* the model's class 133 */
	{ 1, 2, 0, 1, 1, "Restore power timer reset interval" },
	{ 2, 2, 2, 1, 1, "Data class shedding interval" },
	{ 3, 2, 4, 1, 1, "Voice class shedding interval" },
	{ 4, 2, 6, 1, 1, "Video overlay class shedding interval" },
	{ 5, 2, 8, 1, 1, "Video return class shedding interval" },
	{ 6, 2, 10, 1, 1, "DSL class shedding interval" },
	{ 7, 2, 12, 1, 1, "ATM class shedding interval" },
	{ 8, 2, 14, 1, 1, "CES class shedding interval" },
	{ 9, 2, 16, 1, 1, "Frame class shedding interval" },
	{ 10, 2, 18, 1, 1, "SDH/SONET class shedding interval" },
	{ 11, 2, 20, 1, 0, "Shedding status" },
};
static const struct lim lim_power_shedding[] = {
	{ 1, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 2, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 3, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 4, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 5, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 6, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 7, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 8, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 9, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 10, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 11, LIM_BF, 0, 0xff80u, NULL, 0 },
};
static enum omci_result power_shedding_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib;
	lim_check(me->cls, lim_power_shedding, ARRAY_LEN(lim_power_shedding), data, exec);
	return OMCI_MR_OK;
}
static const struct me_class me_power_shedding = {
	.class_id = 133, .name = "ONU power shedding",
	.attrs = power_shedding_attrs, .nattr = (u8)ARRAY_LEN(power_shedding_attrs), .data_size = 22,
	.validate = power_shedding_validate,
	.actions = { [OMCI_ACT_GET] = omci_generic_get, [OMCI_ACT_SET] = dp_set },
};

/* =============================================================================== 263 ANI-G */
static const struct me_attr ani_g_attrs[] = {   /* the model's class 263 */
	{ 1, 1, 0, 1, 0, "SR indication" },
	{ 2, 2, 1, 1, 0, "Total T-CONT number" },
	{ 3, 2, 3, 1, 1, "GEM block length" },
	{ 4, 1, 5, 1, 0, "Piggyback DBA reporting" },
	{ 5, 1, 6, 1, 0, "Deprecated" },
	{ 6, 1, 7, 1, 1, "Signal fail threshold" },
	{ 7, 1, 8, 1, 1, "Signal degrade threshold" },
	{ 8, 1, 9, 1, 1, "ARC" },
	{ 9, 1, 10, 1, 1, "ARC interval" },
	{ 10, 2, 11, 1, 0, "Optical signal level" },
	{ 11, 1, 13, 1, 1, "Lower optical threshold" },
	{ 12, 1, 14, 1, 1, "Upper optical threshold" },
	{ 13, 2, 15, 1, 0, "ONU response time" },
	{ 14, 2, 17, 1, 0, "Transmit optical level" },
	{ 15, 1, 19, 1, 1, "Lower transmit power threshold" },
	{ 16, 1, 20, 1, 1, "Upper transmit power threshold" },
};
static const u16 cp_piggyback[] = { 0, 1, 2, 3, 4 };
static const struct lim lim_ani_g[] = {
	{ 2, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 3, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 4, LIM_ENUM, 0, 0, cp_piggyback, 5 },
	{ 5, LIM_RANGE, 0, 0, NULL, 0 },
	{ 6, LIM_RANGE, 3, 8, NULL, 0 },
	{ 7, LIM_RANGE, 4, 10, NULL, 0 },
	{ 8, LIM_RANGE, 0, 1, NULL, 0 },
	{ 9, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 11, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 12, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 15, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 16, LIM_RANGE, 0, 0xff, NULL, 0 },
};
/* validate: the default validate, then piggyback DBA reporting (attr 4, @5) of 2 or 3 is invalid WHEN the OMCC
 * version is in 0x3fc (the opposite sense of ONU-G's traffic-option rule — both as the vendor's daemon has them). */
static enum omci_result ani_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib;
	lim_check(me->cls, lim_ani_g, ARRAY_LEN(lim_ani_g), data, exec);
	if ((u8)(data[5] - 2u) <= 1u && omcid_omcc_supports(0x3fcu))
		*exec |= 0x1000u;
	return OMCI_MR_OK;
}
static enum omci_result ani_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	(void)mib;
	if (omci_api_ani_g_update(ctx, me->instance, get_be16(d + 3), d[7], d[8], d[13], d[14], d[19], d[20]) != 0)
		return OMCI_MR_PROC_ERR;
	if (g_set_mask & 0x0180u)
		return omcid_arc_interval_set(ctx, me, d[10]) < 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
	return OMCI_MR_OK;
}
static enum omci_result ani_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_get(ctx, mib, me, req, rsp);
}
static enum omci_result ani_g_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)mib;
	return equip_test(me, req, rsp);
}
/* init: template + the 60-B internal data (test thread, ARC context attrs 8/9); shutdown: ani_g_destroy
 * (debug only) + thread stop — no driver call: no hooks needed. */
static const struct me_class me_ani_g = {
	.class_id = 263, .name = "ANI-G",
	.attrs = ani_g_attrs, .nattr = (u8)ARRAY_LEN(ani_g_attrs), .data_size = 21,
	.validate = ani_g_validate, .update = ani_g_update,
	.actions = { [OMCI_ACT_GET] = ani_g_get, [OMCI_ACT_SET] = equip_set, [OMCID_MT_TEST] = ani_g_test },
};

/* =============================================================================== 336 ONU dynamic power management control */
static const struct me_attr dyn_pwr_attrs[] = {   /* the model's class 336 */
	{ 1, 1, 0, 1, 0, "Power reduction management capability" },
	{ 2, 1, 1, 1, 1, "Power reduction management mode" },
	{ 3, 2, 2, 1, 0, "Itransinit" },
	{ 4, 2, 4, 1, 0, "Itxinit" },
	{ 5, 4, 6, 1, 1, "Maximum sleep interval" },
	{ 6, 4, 10, 1, 1, "Minimum aware interval" },
	{ 7, 2, 14, 1, 1, "Minimum active held interval" },
	{ 8, 8, 16, 1, 1, "Maximum sleep interval extension" },
};
static const u16 cp_pwr_mode[] = { 0, 1, 2 };
static const struct lim lim_dyn_pwr[] = {
	{ 1, LIM_BF, 0, 0x3, NULL, 0 },
	{ 2, LIM_ENUM, 0, 0, cp_pwr_mode, 3 },
	{ 3, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 4, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 5, LIM_RANGE, 0, 0xffffffffu, NULL, 0 },
	{ 6, LIM_RANGE, 0, 0xffffffffu, NULL, 0 },
	{ 7, LIM_RANGE, 0, 0xffff, NULL, 0 },
};
static enum omci_result dyn_pwr_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib;
	lim_check(me->cls, lim_dyn_pwr, ARRAY_LEN(lim_dyn_pwr), data, exec);
	return OMCI_MR_OK;
}
static void dyn_pwr_init(struct mib *mib, struct me *me)
{
	(void)mib;
	me->data[0] = 0x3;
}
bool omcid_dyn_pwr_later(void) { return omcid_layout_now(336) == 2u; }
static void dyn_pwr_cap_bound(struct mib *mib, struct me *me)
{
	u8 allowed = omcid_dyn_pwr_later() ? 0x7u : 0x3u;
	(void)mib;
	if (me->data[0] & (u8)~allowed) {
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] ME 336: Power Reduction Management Capability is set as 0x%02X, but "
				 "selected OMCC version supports only 0x%02X", me->data[0], allowed);
		me->data[0] &= allowed;
	}
}
static enum omci_result dyn_pwr_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	return mib_me_init_patched(ctx, mib, me, init_data, dyn_pwr_cap_bound);
}
static bool g_ps_olt;   /* false = never */
void omcid_power_saving_set(bool follow_olt) { g_ps_olt = follow_olt; }
bool omcid_power_saving_olt(void) { return g_ps_olt; }

/* true while an OLT's Set of ME 336 runs (dyn_pwr_set): the update says its one line only then - the MIB build's template
 * image goes through the same update and is no Set of the OLT's */
static bool g_dp_in_set;
/* me->flags of an ME 336 whose mode an OLT's Set has stored (a Set that reached the driver): what a switch to `olt` hands on.
 * A new ME (a MIB build or reset) starts without it */
#define DYN_PWR_F_OLT_SET 0x00400000u

static enum omci_result dyn_pwr_hand(struct omci_ctx *ctx, struct me *me, bool later)
{
	const u8 *d = me->data;
	u8 mode = g_ps_olt ? d[1] : 0u;   /* power-saving:the rule */
	int rc;
	if ((u8)(~d[0] & d[1]))
		return OMCI_MR_PARAM_ERR;
	if (later)
		rc = omci_api_onu_dyn_pwr_mngmt_ctrl_update(ctx, me->instance, mode, get_be32(d + 6), get_be32(d + 10),
							    get_be32(d + 14), get_be16(d + 18), get_be32(d + 20), get_be32(d + 24));
	else
		rc = omci_api_onu_dyn_pwr_mngmt_ctrl_update(ctx, me->instance, mode, get_be32(d + 6), 0, get_be32(d + 10),
							    get_be16(d + 14), get_be32(d + 16), get_be32(d + 20));
	if (rc != 0)
		return OMCI_MR_PROC_ERR;
	if (g_dp_in_set) {
		me->flags |= DYN_PWR_F_OLT_SET;
		if (g_ps_olt)
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] The OLT set power saving (mode %u): handed to the driver "
					 "(gpon.onu.power_saving is 'olt')", (unsigned)d[1]);
		else
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] The OLT set power saving (mode %u): kept and answered, not used "
					 "(gpon.onu.power_saving is 'never')", (unsigned)d[1]);
	}
	return OMCI_MR_OK;
}
static enum omci_result dyn_pwr_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	return dyn_pwr_hand(ctx, me, false);
}
static enum omci_result dyn_pwr_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				    struct omci_rsp *rsp)
{
	enum omci_result r;
	g_dp_in_set = true;
	r = dp_set(ctx, mib, me, req, rsp);
	g_dp_in_set = false;
	return r;
}
static const struct me_class me_dyn_pwr = {
	.class_id = 336, .name = "ONU dynamic power management control",
	.attrs = dyn_pwr_attrs, .nattr = (u8)ARRAY_LEN(dyn_pwr_attrs), .data_size = 24,
	.init = dyn_pwr_init, .init_ex = dyn_pwr_init_ex, .validate = dyn_pwr_validate, .update = dyn_pwr_update,
	.actions = { [OMCI_ACT_GET] = omci_generic_get, [OMCI_ACT_SET] = dyn_pwr_set },
};

static const struct me_attr dyn_pwr_a4_attrs[] = {   /* DATA: the later G.988 layout (omcid819_later.json "a4") */
	{ 1, 1, 0, 1, 0, "Power reduction management capability" },
	{ 2, 1, 1, 1, 1, "Power reduction management mode" },
	{ 3, 2, 2, 1, 0, "Itransinit" },
	{ 4, 2, 4, 1, 0, "Itxinit" },
	{ 5, 4, 6, 1, 1, "Maximum sleep interval" },
	{ 6, 4, 10, 1, 1, "Maximum receiver-off interval" },
	{ 7, 4, 14, 1, 1, "Minimum aware interval" },
	{ 8, 2, 18, 1, 1, "Minimum active held interval" },
	{ 9, 8, 20, 1, 1, "Maximum sleep interval extension" },
	{ 10, 1, 28, 1, 0, "EPON capability extension" },
	{ 11, 1, 29, 1, 1, "EPON setup extension" },
	{ 12, 4, 30, 1, 1, "Missing consecutive bursts threshold" },
};
static enum omci_result dyn_pwr_a4_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	return dyn_pwr_hand(ctx, me, true);
}
static const struct me_class me_dyn_pwr_a4 = {
	.class_id = 336, .name = "ONU dynamic power management control",
	.attrs = dyn_pwr_a4_attrs, .nattr = (u8)ARRAY_LEN(dyn_pwr_a4_attrs), .data_size = 34,
	.init = dyn_pwr_init, .init_ex = dyn_pwr_init_ex, .update = dyn_pwr_a4_update,
	.actions = { [OMCI_ACT_GET] = omci_generic_get, [OMCI_ACT_SET] = dyn_pwr_set },
};

/* A SWITCH OF THE OPTION APPLIES WHEN IT IS SAVED, not at the OLT's next Set. The daemon calls this whenever a configuration comes
 * into force; it does something only when the value changes:
 *   to never (from olt, or the option removed) - every ME 336 hands the driver mode 0 now, once, with the intervals it holds;
 *   to olt - every ME 336 whose mode an OLT's Set stored hands that mode on now; one the OLT never set hands nothing.
 * The stored ME 336 values are never changed: the OLT still reads back what it wrote. One line per ME told. Each ME goes
 * through its own layout's update (a model's class built on a layout keeps that layout's update); an ME of a class of the
 * model's own, or one a template keeps inactive, is left alone */
void omcid_power_saving_apply(struct omci_ctx *ctx, struct mib *mib, bool follow_olt)
{
	bool was = g_ps_olt;
	g_ps_olt = follow_olt;
	if (was == follow_olt || !mib)
		return;
	for (struct me *me = mib_me_next(mib, 336, NULL); me; me = mib_me_next(mib, 336, me)) {
		bool later;
		if (!me->cls || (me->flags & OMCI_ME_F_INACTIVE) || (follow_olt && !(me->flags & DYN_PWR_F_OLT_SET)))
			continue;
		if (me->cls->update == dyn_pwr_a4_update)
			later = true;
		else if (me->cls->update == dyn_pwr_update)
			later = false;
		else
			continue;
		if (dyn_pwr_hand(ctx, me, later) != OMCI_MR_OK)
			continue;
		if (follow_olt)
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] Power saving switched to 'olt': the OLT's mode %u is handed to the "
					 "driver now", (unsigned)me->data[1]);
		else
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] Power saving switched to 'never': the driver is told to stay awake now");
	}
}

const struct me_class *omcid_class_variant_at(const struct me_class *cls, u8 n)
{
	if (n == 2u)
		return cls == &me_dyn_pwr ? &me_dyn_pwr_a4 : NULL;
	return n == 1u ? cls : NULL;
}

const struct me_class *omcid_class_variant(const struct me_class *cls)
{
	return (cls == &me_dyn_pwr && omcid_dyn_pwr_later()) ? &me_dyn_pwr_a4 : cls;
}

/* =============================================================================== Test result frames */
int omcid_equip_test_result(struct omci_ctx *ctx, u16 class_id, u16 instance, u16 tci, u8 dev_id, u8 *buf, u32 cap)
{
	struct omci_rsp r;
	u32 len = 0;
	memset(&r, 0, sizeof r);
	r.tci = tci;
	r.mt = (u8)OMCID_MT_TEST_RESULT;   /* 27, no AR/AK */
	r.dev_id = dev_id;
	r.class_id = class_id;
	r.instance = instance;
	r.extended = dev_id == OMCI_DEV_EXTENDED;
	if (class_id == 256) {
		/* instance forced 0; content {0, 2} ("not completed" — as 4.5.0) */
		r.instance = 0;
		omci_rsp_put_u8(&r, 0);
		omci_rsp_put_u8(&r, 2);
	} else if (class_id == 263) {
		/* {1, voltage} {3, rx} {5, tx} {9, bias} {12, temperature}, each value BE16, 0 when its read fails */
		static const u8 type[5] = { 1, 3, 5, 9, 12 };
		int (*const get[5])(struct omci_ctx *, u16, u16 *) = {
			omci_api_ani_g_test_voltage_get, omci_api_ani_g_test_rx_power_get, omci_api_ani_g_test_tx_power_get,
			omci_api_ani_g_test_bias_get, omci_api_ani_g_test_temperature_get,
		};
		const struct omcid_persona_reading *xr;
		u32 nx = omcid_persona_readings(&xr);
		for (u32 i = 0; i < 5; i++) {
			u16 v = 0;
			if (get[i](ctx, instance, &v) != 0)
				v = 0;
			omci_rsp_put_u8(&r, type[i]);
			omci_rsp_put_be16(&r, v);
		}
		for (u32 i = 0; i < nx; i++) {
			omci_rsp_put_u8(&r, xr[i].type);
			omci_rsp_put_be16(&r, xr[i].value);
		}
	} else {
		return -EINVAL;
	}
	omcid_present_rsp_out(ctx ? ctx->mib : NULL, &r);
	if (omci_rsp_finalize(&r, buf, cap, &len) != 0)
		return -ENOBUFS;
	return (int)len;
}

/* =============================================================================== 287 table contents (not registered) */

u32 omcid_selfdesc_me_type_table(struct mib *mib, u8 *buf, u32 cap)
{
	u32 n = omcid_persona_me_types(buf, cap);   /* the persona's OEM list (omcid_persona.h), else ours */
	if (n)
		return n;
	for (u32 i = 0; i < omcid_vendor_class_order_n; i++) {
		u16 id = omcid_vendor_class_order[i];
		bool dup = false;
		for (u32 j = 0; j < i; j++)
			if (omcid_vendor_class_order[j] == id)
				dup = true;
		if (dup || !mib_class_lookup(mib, id) || n + 2 > cap)
			continue;
		set_be16(buf + n, id);
		n += 2;
	}
	for (u32 c = 0; c < mib->nclass; c++) {
		bool known = false;
		for (u32 i = 0; i < omcid_vendor_class_order_n; i++)
			if (omcid_vendor_class_order[i] == mib->classes[c].class_id)
				known = true;
		if (!known && n + 2 <= cap) {
			set_be16(buf + n, mib->classes[c].class_id);
			n += 2;
		}
	}
	return n;
}

u32 omcid_selfdesc_msg_type_table(u8 *buf, u32 cap)
{
	static const u8 mt[22] = { 4, 6, 8, 9, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28 };
	u32 n = cap < sizeof mt ? cap : (u32)sizeof mt;
	memcpy(buf, mt, n);
	return n;
}

/* =============================================================================== registration */
static const struct me_class *const equip_classes[] = {
	&me_cardholder, &me_circuit_pack, &me_olt_g, &me_power_shedding, &me_ani_g, &me_dyn_pwr,
};

static void equip_reset(struct omci_ctx *ctx)
{
	if (!ctx) {
		omcid_equip_state_reset();
		return;
	}
	(void)omci_api_onu2_g_destroy(ctx, 0);
}

static const struct omcid_group equip_group = {
	"equip", equip_classes, (u32)ARRAY_LEN(equip_classes), NULL, 0, equip_reset
};
OMCID_GROUP(equip_group);
