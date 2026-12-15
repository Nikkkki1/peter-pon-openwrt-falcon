/* SPDX-License-Identifier: GPL-2.0-only */
#include "ue.h"
#include "omng_envguard.h"
#include "omng_flashbad.h"
#include "omng_mac_home.h"   /* THE host MAC */
#include "co_goi.h"
#include "co_pure.h"
#include "ucf/ucf.h"
#include "arena/arena.h"
#include "uenv/uenv.h"
#include "sfp_img.h"
#include "omng_board.h"
#include "gpon_keys.h"   /* gk_flag, THE flag truth rule */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>

/* ============================================================================================== the unit */
const char *ue_vote_name(int v)
{
	return v == UE_V_MATCH ? "match" : v == UE_V_DIFFER ? "differ" : "unknown";
}

void ue_unit_decide(struct ue_unit *u, int calibration, int chip, int factory_serial)
{
	u->calibration = calibration;
	u->chip = chip;
	u->factory_serial = factory_serial;
	if (calibration == UE_V_MATCH) u->same = true, u->basis = "calibration";
	else if (chip == UE_V_MATCH) u->same = true, u->basis = "chip";
	else if (calibration == UE_V_UNKNOWN && chip == UE_V_UNKNOWN && factory_serial == UE_V_MATCH)
		u->same = true, u->basis = "factory_serial";
	else u->same = false, u->basis = calibration == UE_V_DIFFER || chip == UE_V_DIFFER || factory_serial == UE_V_DIFFER
						 ? (calibration == UE_V_DIFFER ? "calibration" : chip == UE_V_DIFFER ? "chip" : "factory_serial")
						 : "none";
	int m = 0, d = 0;
	const int v[3] = { calibration, chip, factory_serial };
	for (int i = 0; i < 3; i++) m += v[i] == UE_V_MATCH, d += v[i] == UE_V_DIFFER;
	u->conflict = m && d;
}

/* the `uci export` form of a goi_config UCI file (NULL when it does not parse); malloc'ed */
static char *norm_uci(const char *text, u32 len)
{
	u32 acap = 64 * 1024 + 8 * len, ocap = 2 * len + 4096;
	void *am = malloc(acap);
	char *out = malloc(ocap);
	char *r = NULL;
	if (!am || !out) goto done;
	struct arena a;
	arena_init(&a, am, acap);
	ucf_pkg p;
	strbuf sb;
	if (ucf_init(&p, &a, "goi_config") || ucf_parse(&p, text, len)) goto done;
	sb_init(&sb, out, ocap);
	if (ucf_export(&p, &sb) || !sb_ok(&sb)) goto done;
	r = out;
	out = NULL;
done:
	free(am);
	free(out);
	return r;
}

/* the env value's etc/config/goi_config member, normalised */
static char *norm_goi_value(const char *v)
{
	if (!v) return NULL;
	struct co_goi *g = malloc(sizeof *g);
	char *r = NULL, wb[160];
	strbuf why;
	if (!g) return NULL;
	sb_init(&why, wb, sizeof wb);
	if (!co_goi_unpack(g, v, &why)) {
		const struct co_goi_member *m = co_goi_find(g, CO_GOI_REQUIRED);
		if (m) r = norm_uci((const char *)m->data, m->size);
	}
	explicit_bzero(g, sizeof *g);
	free(g);
	return r;
}

int ue_calib_vote(const char *env_goi, const char *target_file, u32 target_len, const char *snap_goi, const char *arch_file,
		  u32 arch_len)
{
	char *t = norm_goi_value(env_goi);
	if (!t && target_file) t = norm_uci(target_file, target_len);
	char *s = norm_goi_value(snap_goi);
	if (!s && arch_file) s = norm_uci(arch_file, arch_len);
	int v = (!t || !s) ? UE_V_UNKNOWN : str_eq(t, s) ? UE_V_MATCH : UE_V_DIFFER;
	free(t);
	free(s);
	return v;
}

int ue_gserial_vote(const char *a, const char *b)
{
	if (!a || !b || !a[0] || !b[0]) return UE_V_UNKNOWN;
	return strcasecmp(a, b) ? UE_V_DIFFER : UE_V_MATCH;
}

/* ============================================================================================== the rows */
const char *ue_act_name(u8 a)
{
	return a == UE_A_SET ? "set" : a == UE_A_DELETE ? "delete" : a == UE_A_SKIP ? "skip" : "keep";
}

const struct ue_row *ue_plan_find(const struct ue_plan *p, const char *name)
{
	for (u32 i = 0; i < p->n; i++)
		if (str_eq(p->r[i].name, name)) return &p->r[i];
	return NULL;
}

/* an identity row of THIS module's own archive — only with its snapshot (the backup's env): a value SET only as that env
 * held it (nSerial also to a factory-form serial: a backup with no serial at all), a credential DELETED only where that env held
 * none (sv NULL), nSerial never deleted, the A2 image SET (its identity fields the backup's own image's) */
static bool own_identity_ok(const struct ue_row *r, const struct ue_snap *snap, const char *sv, const char *v)
{
	char fs[13];
	if (!snap) return false;
	if (str_eq(r->name, "sfp_a2_info")) return r->act == UE_A_SET;
	if (r->act == UE_A_SET)
		return (sv && str_eq(v, sv)) || (str_eq(r->name, "nSerial") && ue_factory_serial(v, fs) && str_eq(fs, v));
	return !sv && !str_eq(r->name, "nSerial");
}

bool ue_write_ok(const struct ue_row *r, const struct ue_unit *u, const struct ue_snap *snap, bool present_now)
{
	if (r->act != UE_A_SET && r->act != UE_A_DELETE) return false;
	if (r->act == UE_A_SET && (!r->value || !r->value[0])) return false;      /* an empty value is a delete */
	/* the arming of the envguard's exception (nPassword's delete) in a restore — an identity row on ANOTHER
	 * module's archive — and a credential's delete on THIS module's archive whose snapshot holds none of it */
	bool foreign_id = !u->same && r->cls == UE_C_IDENTITY;
	const char *sv = snap && r->cls == UE_C_IDENTITY ? ue_snap_get(snap, r->name) : NULL;
	if (sv && !sv[0]) sv = NULL;                                                /* an empty value is no value */
	bool own_lacks = u->same && snap && r->cls == UE_C_IDENTITY && r->act == UE_A_DELETE && !sv;
	const char *v = r->act == UE_A_SET ? r->value : "";
	if (omng_env_refuse_delete_reset(r->name, v, present_now, foreign_id || own_lacks)) return false;
	if (ue_class_of(r->name) != r->cls) return false;                           /* a row may not lie about its name */
	switch (r->cls) {
	case UE_C_LCT: case UE_C_ANCHOR: case UE_C_SETTING: case UE_C_UBOOT_USER:
		return true;
	case UE_C_CONSOLE:
		return str_eq(r->name, "asc0");
	case UE_C_FACTORY:
		if (!u->same || r->act != UE_A_SET) return false;
		return str_eq(r->name, "ethaddr") || !present_now;
	case UE_C_IDENTITY: {
		/* another module's archive only: nSerial SET to a factory-form serial (never deleted), the A2 image SET (its identity
		 * fields reset), the credentials the backup lacks DELETED — never another module's credential written into the env */
		char fs[13];
		if (!foreign_id) return own_identity_ok(r, snap, sv, v);
		if (str_eq(r->name, "nSerial")) return r->act == UE_A_SET && ue_factory_serial(v, fs) && str_eq(fs, v);
		if (str_eq(r->name, "sfp_a2_info")) return r->act == UE_A_SET;
		return r->act == UE_A_DELETE;                                       /* nPassword, omci_loid, omci_lpwd */
	}
	default:
		return false;                                                       /* boot, runtime, … never */
	}
}

struct ctx {
	const struct ue_in *in;
	struct ue_plan *p;
	const struct omng_board_row *board;  /* this unit's board row (omng_board.h: the console rule, its off value) */
	int err;
};

static const char *cur(const struct ctx *c, const char *n) { return ue_env_get(c->in->env, c->in->envlen, n); }
static const char *snapv(const struct ctx *c, const char *n) { return c->in->snap ? ue_snap_get(c->in->snap, n) : NULL; }
static const char *uci(const struct ctx *c, const char *k) { return c->in->uci ? c->in->uci(c->in->uci_ctx, k) : NULL; }
/* omng_cfg_get over the restored configuration (u = const struct ctx *): the MAC resolver's reader */
static long ue_cfg(void *u, const char *path, char *out, unsigned cap)
{
	const char *v = uci((const struct ctx *)u, path);
	if (!v || !cap) return -1;
	strlcpy(out, v, cap);
	return (long)strlen(out);
}

static struct ue_row *row(struct ctx *c, const char *name, u8 act, const char *value, const char *reason)
{
	struct ue_plan *p = c->p;
	for (u32 i = 0; i < p->n; i++)
		if (str_eq(p->r[i].name, name)) {                                   /* a name decided twice: the later pass wins */
			p->r[i] = (struct ue_row){ name, ue_class_of(name), act, value, reason };
			return &p->r[i];
		}
	if (p->n == UE_ROWS_MAX) {
		c->err = -1;
		return NULL;
	}
	p->r[p->n] = (struct ue_row){ name, ue_class_of(name), act, value, reason };
	return &p->r[p->n++];
}

/* want NULL = the variable should not exist */
static void set_or_keep(struct ctx *c, const char *name, const char *want, const char *reason)
{
	const char *now = cur(c, name);
	if (!want || !want[0]) row(c, name, now ? UE_A_DELETE : UE_A_KEEP, NULL, reason);
	else row(c, name, str_eq(now, want) ? UE_A_KEEP : UE_A_SET, want, reason);
}

static void conflict(struct ctx *c, const char *name)
{
	struct ue_plan *p = c->p;
	for (u32 i = 0; i < p->conflicts && i < ARRAY_LEN(p->conflict_names); i++)
		if (str_eq(p->conflict_names[i], name)) return;
	if (p->conflicts < ARRAY_LEN(p->conflict_names)) p->conflict_names[p->conflicts] = name;
	p->conflicts++;
}

/* ---------------------------------------------------------------------------------------------- lct */
static void pass_lct(struct ctx *c, bool has_network)
{
	struct ue_plan *p = c->p;
	static const char *const nm[3] = { "ipaddr", "netmask", "gatewayip" };
	if (!c->in->addip) {
		/* this slot does not take its address from the env: the configuration is what it runs on (lct.sh leaves it), the
		 * env's values are the other slot's — restored as the archive's module had them, or left alone */
		for (int i = 0; i < 3; i++) {
			if (c->in->snap) set_or_keep(c, nm[i], snapv(c, nm[i]), "from_snapshot");
			else if (cur(c, nm[i])) row(c, nm[i], UE_A_SKIP, NULL, "no_snapshot");
		}
		return;
	}
	if (!has_network) {
		for (int i = 0; i < 3; i++)
			if (snapv(c, nm[i]) || cur(c, nm[i])) row(c, nm[i], UE_A_SKIP, NULL, "not_in_archive");
		return;
	}
	const char *ip = uci(c, "network.lct.ipaddr"), *mask = uci(c, "network.lct.netmask"), *gw = uci(c, "network.lct.gateway");
	if (ip && co_lct_addr(ip, mask, p->lct[0], sizeof p->lct[0], p->lct[1], sizeof p->lct[1])) {
		set_or_keep(c, "ipaddr", p->lct[0], "from_config");
		if (p->lct[1][0]) set_or_keep(c, "netmask", p->lct[1], "from_config");
		else row(c, "netmask", UE_A_KEEP, NULL, "mask_unknown");
	} else {
		row(c, "ipaddr", UE_A_SKIP, NULL, ip && ip[0] ? "address_invalid" : "address_absent");
		row(c, "netmask", UE_A_SKIP, NULL, ip && ip[0] ? "address_invalid" : "address_absent");
	}
	/* only a usable host of the LCT subnet; one that is not is what lct.sh drops at the next boot,
	 * so it is restored as NO gateway (as config_onu's apply_lct_net does); a value that is not even an IPv4 address is
	 * skipped as before */
	int gwv = co_lct_gw(ip ? ip : "", mask ? mask : "", gw, p->lct[2], sizeof p->lct[2]);
	if (!gw || !gw[0]) {
		const char *og = cur(c, "gatewayip") ? cur(c, "gatewayip") : snapv(c, "gatewayip");
		char tmp[16];
		int ogv = og ? co_lct_gw(ip ? ip : "", mask ? mask : "", og, tmp, sizeof tmp) : CO_GW_OK;
		set_or_keep(c, "gatewayip", NULL, ogv != CO_GW_OK && ogv != CO_GW_NOT_IPV4 ? "gateway_unusable" : "from_config");
	}
	else if (gwv == CO_GW_OK && co_lct_ip4(gw, strlen(gw), 255, p->lct[2], sizeof p->lct[2]))
		set_or_keep(c, "gatewayip", p->lct[2], "from_config");
	else if (gwv != CO_GW_OK && gwv != CO_GW_NOT_IPV4) set_or_keep(c, "gatewayip", NULL, "gateway_unusable");
	else row(c, "gatewayip", UE_A_SKIP, NULL, "gateway_invalid");
	/* the snapshot said otherwise: the configuration wins (it is what the source module ran; lct.sh made them equal at its
	 * boot on a slot with addip) — noted */
	for (int i = 0; i < 3; i++) {
		const struct ue_row *r = ue_plan_find(p, nm[i]);
		const char *sv = snapv(c, nm[i]);
		if (!r || r->act == UE_A_SKIP || !c->in->snap) continue;
		const char *res = r->act == UE_A_SET ? r->value : r->act == UE_A_DELETE ? NULL : cur(c, nm[i]);
		if (!str_eq(sv, res)) conflict(c, nm[i]);
	}
}

/* ---------------------------------------------------------------------------------------------- console */
static void pass_console(struct ctx *c, bool has_gpon)
{
	bool want_on;
	const char *why;
	const char *uasc = has_gpon ? uci(c, "gpon.onu.asc") : NULL;
	if (c->in->snap) {
		want_on = omng_board_console_on(c->board, snapv(c, "asc0"));
		why = "from_snapshot";
		if (has_gpon && gk_flag("gpon.onu.asc", uasc) != want_on) conflict(c, "asc0");
	} else if (has_gpon) {
		want_on = gk_flag("gpon.onu.asc", uasc);
		why = "from_config";
	} else {
		if (cur(c, "asc0")) row(c, "asc0", UE_A_SKIP, NULL, "not_in_archive");
		return;
	}
	const char *now = cur(c, "asc0");
	bool now_on = omng_board_console_on(c->board, now);
	if (want_on == now_on) row(c, "asc0", UE_A_KEEP, NULL, why);
	else if (want_on) row(c, "asc0", UE_A_SET, "0", why);
	else row(c, "asc0", UE_A_SET, c->board->asc0_off, why);
	if (snapv(c, "asc")) row(c, "asc", UE_A_SKIP, NULL, "no_reader");
}

/* ---------------------------------------------------------------------------------------------- snapshot-sourced */
static const char *const SETTINGS[] = { "olt_type", "sgmii_mode", "bertEnable", "gDtiaGentEnable", "is1PPS_mode", "isTod_init",
					"sfp_i2c_addr_eeprom_0", "sfp_i2c_addr_eeprom_1" };
static const char *const ANCHORS[] = { "nOntVersion", "nOmcidVersion" };
/* the settings whose configuration mirror exists: the env value wins at start (falcon.sh) — a disagreement is noted */
static const char *const MIRROR[][2] = { { "olt_type", "gpon.default.olt_type" } };
static const char *const NO_READER[] = { "mib_file", "omci_iop_mask" };

static void pass_snapshot_rows(struct ctx *c, bool has_gpon)
{
	for (u32 i = 0; i < ARRAY_LEN(NO_READER); i++)
		if (snapv(c, NO_READER[i]) || cur(c, NO_READER[i]))
			row(c, NO_READER[i], UE_A_SKIP, NULL, "no_reader");
	for (u32 k = 0; k < 2; k++) {
		const char *const *list = k ? SETTINGS : ANCHORS;
		u32 n = k ? ARRAY_LEN(SETTINGS) : ARRAY_LEN(ANCHORS);
		for (u32 i = 0; i < n; i++) {
			if (!c->in->snap) {
				if (cur(c, list[i])) row(c, list[i], UE_A_SKIP, NULL, "no_snapshot");
				continue;
			}
			set_or_keep(c, list[i], snapv(c, list[i]), "from_snapshot");
		}
	}
	if (!c->in->snap || !has_gpon) return;
	for (u32 i = 0; i < ARRAY_LEN(MIRROR); i++) {
		const char *sv = snapv(c, MIRROR[i][0]), *uv = uci(c, MIRROR[i][1]);
		if (sv && uv && uv[0] && !str_eq(sv, uv)) conflict(c, MIRROR[i][0]);
	}
}

/* ---------------------------------------------------------------------------------------------- the U-Boot page's rows */
static const char *env_get_cu(const void *ctx, const char *n)
{
	const struct ue_in *in = ctx;
	return ue_env_get(in->env, in->envlen, n);
}

static const char *snap_get_cu(const void *ctx, const char *n)
{
	return ue_snap_get(ctx, n);
}

static void pass_uboot(struct ctx *c)
{
	struct ue_plan *p = c->p;
	static const char *const nm[4] = { "bootdelay", "baudrate", "flashargs", "addmisc" };
	if (!c->in->snap) {
		for (int i = 0; i < 4; i++)
			if (cur(c, nm[i])) row(c, nm[i], UE_A_SKIP, NULL, "no_snapshot");
		return;
	}
	for (int i = 0; i < 2; i++) {
		const char *sv = snapv(c, nm[i]);
		if (sv) set_or_keep(c, nm[i], sv, "from_snapshot");
		else if (cur(c, nm[i])) row(c, nm[i], UE_A_KEEP, NULL, "absent_kept");
	}
	struct cu_env ce = { env_get_cu, c->in }, se = { snap_get_cu, c->in->snap };
	struct cu_parsed pc, ps;
	cu_parse(&ce, &pc);
	cu_parse(&se, &ps);
	struct cu_draft d;
	memset(&d, 0, sizeof d);
	d.addip[0] = d.addip[1] = -1;
	d.has_flash = pc.flash_ok && ps.flash_ok;
	d.flash = ps.flash;
	d.has_misc = pc.misc_ok && ps.misc_ok;
	d.misc = ps.misc;
	if (cu_compose(&ce, &d, &p->uboot_diff, p->uboot_buf, sizeof p->uboot_buf)) {
		row(c, "flashargs", UE_A_SKIP, NULL, "uboot_too_long");
		row(c, "addmisc", UE_A_SKIP, NULL, "uboot_too_long");
		return;
	}
	for (int i = 2; i < 4; i++) {
		bool ok = i == 2 ? d.has_flash : d.has_misc;
		if (!snapv(c, nm[i]) && !cur(c, nm[i])) continue;
		if (!ok) {
			row(c, nm[i], UE_A_SKIP, NULL, "custom_script");
			continue;
		}
		const char *v = NULL;
		for (u32 k = 0; k < p->uboot_diff.n; k++)
			if (str_eq(p->uboot_diff.name[k], nm[i])) v = p->uboot_diff.value[k];
		row(c, nm[i], v ? UE_A_SET : UE_A_KEEP, v, "from_snapshot_tokens");
	}
}

/* ---------------------------------------------------------------------------------------------- factory / identity */
static const char *const FACTORY_SNAP[] = { "goi_config", "goi_calibrated", "sfp_a0_low_128", "gSerial", "tx_fault_pin",
					    "temp_slope", "temp_offset", "serial#", "flash_bad" };

static void pass_factory(struct ctx *c, bool has_network)
{
	struct ue_plan *p = c->p;
	const struct ue_unit *u = &c->in->unit;
	/* ethaddr: the restored host MAC on the same module (config_onu apply_host_mac's rule) */
	if (!u->same) {
		if (snapv(c, "ethaddr") || cur(c, "ethaddr")) row(c, "ethaddr", UE_A_SKIP, NULL, "other_module_kept");
	} else {
		struct omng_mac_pick hp;
		char nd[OMNG_MAC_NETDEV_MAX + 8];
		omng_mac_iface_netdev(has_network ? ue_cfg : NULL, (void *)c, "host", nd, sizeof nd);
		omng_mac_pick(has_network ? ue_cfg : NULL, (void *)c, "host", nd[0] ? nd : "host", NULL, 0, &hp);
		if (omng_mac_configured(&hp)) {
			char now[32] = "";
			omng_mac_fmt(hp.mac, p->eth, true);
			const char *cv = cur(c, "ethaddr");
			if (cv) strlcpy(now, cv, sizeof now);
			co_upper(now);
			row(c, "ethaddr", str_eq(now, p->eth) ? UE_A_KEEP : UE_A_SET, p->eth, "from_config");
		} else if (!cur(c, "ethaddr") && snapv(c, "ethaddr") && u->chip == UE_V_MATCH) {
			row(c, "ethaddr", UE_A_SET, snapv(c, "ethaddr"), "installed_missing");
		} else if (cur(c, "ethaddr") || snapv(c, "ethaddr")) {
			row(c, "ethaddr", UE_A_KEEP, NULL, "own_kept");
		}
	}
	for (u32 i = 0; i < ARRAY_LEN(FACTORY_SNAP); i++) {
		const char *n = FACTORY_SNAP[i], *sv = snapv(c, n);
		if (!sv) continue;
		if (!u->same) row(c, n, UE_A_SKIP, NULL, "other_module_kept");
		else if (cur(c, n)) row(c, n, UE_A_KEEP, NULL, "own_kept");
		else if (u->chip != UE_V_MATCH) row(c, n, UE_A_SKIP, NULL, "missing_unproven");
		else if (str_eq(n, "goi_config")) {
			/* the calibration goes back only as an archive that unpacks (config_onu's own parser) */
			struct co_goi *g = malloc(sizeof *g);
			char wb[120];
			strbuf why;
			sb_init(&why, wb, sizeof wb);
			bool ok = g && !co_goi_unpack(g, sv, &why);
			if (g) explicit_bzero(g, sizeof *g);
			free(g);
			row(c, n, ok ? UE_A_SET : UE_A_SKIP, ok ? sv : NULL, ok ? "installed_missing" : "calibration_invalid");
		} else row(c, n, UE_A_SET, sv, "installed_missing");
	}
}

static const char *const IDENTITY[] = { "nSerial", "nPassword", "omci_loid", "omci_lpwd", "sfp_a2_info" };

/* ANOTHER module's archive brings EXACTLY its GPON identity — never a mix with this module's. The backup's identity is
 * what the restored configuration holds (unit_env.c edit_identity has copied into it the credentials the other module held only
 * in its env); config_onu init applies it at the next start. What this module still holds and the backup has NOT is removed here,
 * with the reset's own machinery: env nPassword (the envguard's one exception, armed by ue_write_ok for this case only),
 * the LOID pair, and the stored A2 image's identity fields (ue_a2_reset: sfp_i2c's codec must reproduce the image exactly, else
 * the restore is refused — p->id_refused); nSerial is never deleted: a backup with none takes this module's factory serial
 * (gSerial), as the reset does. Only when the archive carries /etc/config/gpon (without it there is no identity to restore). */
struct cred { const char *env, *opt; };
static const struct cred CREDS[] = { { "nPassword", "gpon.onu.ploam_password" }, { "omci_loid", "gpon.onu.omci_loid" },
				     { "omci_lpwd", "gpon.onu.omci_lpwd" } };

static bool backup_has(struct ctx *c, const char *opt)
{
	const char *v = uci(c, opt);
	if (!v || !v[0]) return false;
	if (!str_eq(opt, "gpon.onu.ploam_password")) return true;
	char f[16] = "";
	const char *fv = uci(c, "gpon.onu.ploam_password_fmt");
	if (fv) strlcpy(f, fv, sizeof f);
	u8 b[CO_PLOAM_LEN];
	bool set = co_ploam_bytes(f, v, b) != CO_PW_EMPTY;    /* config_onu cred_is_set's rule: an invalid value is "set" */
	explicit_bzero(b, sizeof b);
	return set;
}

static void pass_identity_foreign(struct ctx *c)
{
	struct ue_plan *p = c->p;
	bool factory = false;
	if (backup_has(c, "gpon.onu.nSerial")) {
		if (cur(c, "nSerial")) row(c, "nSerial", UE_A_KEEP, NULL, "identity_next_start");
	} else if (ue_factory_serial(cur(c, "gSerial"), p->rs_serial)) {
		set_or_keep(c, "nSerial", p->rs_serial, "factory_serial");
		factory = true;
	} else if (cur(c, "nSerial")) {
		row(c, "nSerial", UE_A_KEEP, NULL, "no_factory_serial");
	}
	for (u32 i = 0; i < ARRAY_LEN(CREDS); i++) {
		if (!cur(c, CREDS[i].env)) continue;
		if (backup_has(c, CREDS[i].opt)) row(c, CREDS[i].env, UE_A_KEEP, NULL, "identity_next_start");
		else row(c, CREDS[i].env, UE_A_DELETE, NULL, "backup_lacks");
	}
	const char *a2 = cur(c, "sfp_a2_info");
	if (a2) {
		const char *why = NULL;
		if (ue_a2_reset(a2, factory ? p->rs_serial : NULL, UE_RESET_A2_AUTH_MODE, p->rs_a2, sizeof p->rs_a2, &why)) {
			row(c, "sfp_a2_info", UE_A_SKIP, NULL, why);
			p->id_refused = why;
		} else {
			row(c, "sfp_a2_info", str_eq(p->rs_a2, a2) ? UE_A_KEEP : UE_A_SET, p->rs_a2, "identity_fields_reset");
		}
	}
}

static void pass_identity_own(struct ctx *c)
{
	struct ue_plan *p = c->p;
	char *fs = p->rs_serial;
	bool factory = false;
	const char *ss = snapv(c, "nSerial");
	if (backup_has(c, "gpon.onu.nSerial")) {
		if (cur(c, "nSerial")) row(c, "nSerial", UE_A_KEEP, NULL, "identity_next_start");
	} else if (ss && ss[0]) {
		set_or_keep(c, "nSerial", ss, "from_snapshot");
	} else if (ue_factory_serial(cur(c, "gSerial"), fs)) {
		set_or_keep(c, "nSerial", fs, "factory_serial");
		factory = true;
	} else if (cur(c, "nSerial")) {
		row(c, "nSerial", UE_A_KEEP, NULL, "no_factory_serial");
	}
	for (u32 i = 0; i < ARRAY_LEN(CREDS); i++) {
		const char *e = CREDS[i].env, *sv = snapv(c, e);
		if (backup_has(c, CREDS[i].opt)) {
			if (cur(c, e)) row(c, e, UE_A_KEEP, NULL, "identity_next_start");
		} else if (sv && sv[0]) {
			set_or_keep(c, e, sv, "from_snapshot");
		} else if (cur(c, e)) {
			row(c, e, UE_A_DELETE, NULL, "backup_lacks");
		}
	}
	const char *a2 = cur(c, "sfp_a2_info"), *sa2 = snapv(c, "sfp_a2_info");
	if (!a2) {
		/* this env lost its stored image: the backup's goes back only as the factory class does (the chip proven) */
		if (sa2) row(c, "sfp_a2_info", c->in->unit.chip == UE_V_MATCH ? UE_A_SET : UE_A_SKIP,
			     c->in->unit.chip == UE_V_MATCH ? sa2 : NULL,
			     c->in->unit.chip == UE_V_MATCH ? "installed_missing" : "missing_unproven");
		return;
	}
	const char *w = NULL;
	bool changed = false;
	int r = sa2 ? ue_a2_identity_from(a2, sa2, p->rs_a2, sizeof p->rs_a2, &changed, &w)
		    : ue_a2_reset(a2, factory ? fs : NULL, UE_RESET_A2_AUTH_MODE, p->rs_a2, sizeof p->rs_a2, &w);
	if (r) {
		row(c, "sfp_a2_info", UE_A_SKIP, NULL, w);
		p->id_refused = w;
		return;
	}
	if (!sa2) changed = strcmp(p->rs_a2, a2) != 0;
	row(c, "sfp_a2_info", changed ? UE_A_SET : UE_A_KEEP, changed ? p->rs_a2 : NULL,
	    sa2 ? "identity_from_backup" : "identity_fields_reset");
}

static void pass_identity(struct ctx *c, bool has_gpon)
{
	const struct ue_unit *u = &c->in->unit;
	if (!u->same && has_gpon) {
		pass_identity_foreign(c);
		return;
	}
	if (has_gpon && c->in->snap) {
		pass_identity_own(c);
		return;
	}
	for (u32 i = 0; i < ARRAY_LEN(IDENTITY); i++) {
		const char *n = IDENTITY[i];
		if (!snapv(c, n)) continue;
		if (str_eq(n, "sfp_a2_info")) row(c, n, u->same ? UE_A_KEEP : UE_A_SKIP, NULL, u->same ? "own_kept" : "other_module_kept");
		else row(c, n, UE_A_KEEP, NULL, "identity_next_start");
	}
}

static const char *class_reason(u8 cls)
{
	switch (cls) {
	case UE_C_BOOT: return "boot_state";
	case UE_C_UBOOT_INFO: return "uboot_script";
	case UE_C_RUNTIME: return "runtime";
	case UE_C_LEFTOVER: return "leftover";
	default: return "unknown";
	}
}

/* ---------------------------------------------------------------------------------------------- the batch + validation */
struct bview { const struct ue_in *in; const struct ue_plan *p; };
static const char *batch_get(const void *ctx, const char *n)
{
	const struct bview *b = ctx;
	for (u32 i = 0; i < b->p->nb; i++)
		if (str_eq(b->p->bn[i], n)) return b->p->bv[i][0] ? b->p->bv[i] : NULL;
	return ue_env_get(b->in->env, b->in->envlen, n);
}

static void build_batch(struct ue_plan *p)
{
	p->nb = 0;
	for (u32 i = 0; i < p->n; i++) {
		const struct ue_row *r = &p->r[i];
		if (r->act != UE_A_SET && r->act != UE_A_DELETE) continue;
		p->bn[p->nb] = r->name;
		p->bv[p->nb++] = r->act == UE_A_SET ? r->value : "";
	}
}

static bool has_finding(const struct cu_findings *f, const struct cu_finding *x)
{
	for (u32 i = 0; i < f->n; i++)
		if (f->f[i].level == x->level && str_eq(f->f[i].code, x->code) && str_eq(f->f[i].arg, x->arg)) return true;
	return false;
}

/* the U-Boot validator over the env the batch leaves: an ERROR the batch introduces refuses the four U-Boot page rows */
static void validate_uboot(struct ctx *c)
{
	struct ue_plan *p = c->p;
	static struct cu_findings before, after;
	struct cu_facts nofacts;
	const struct cu_facts *f = c->in->facts;
	if (!f) {
		memset(&nofacts, 0, sizeof nofacts);
		nofacts.identical = -1;
		f = &nofacts;
	}
	struct cu_env old = { env_get_cu, c->in };
	struct bview bv = { c->in, p };
	struct cu_env nw = { batch_get, &bv };
	cu_validate(&old, &old, f, &before);
	cu_validate(&old, &nw, f, &after);
	for (u32 i = 0; i < after.n; i++) {
		const struct cu_finding *x = &after.f[i];
		if (x->level != CU_ERROR || has_finding(&before, x)) continue;
		snprintf(p->uboot_refused, sizeof p->uboot_refused, "%s%s%s", x->code, x->arg[0] ? ":" : "", x->arg);
		for (u32 k = 0; k < p->n; k++)
			if (p->r[k].cls == UE_C_UBOOT_USER && (p->r[k].act == UE_A_SET || p->r[k].act == UE_A_DELETE)) {
				p->r[k].act = UE_A_SKIP;
				p->r[k].value = NULL;
				p->r[k].reason = "uboot_invalid";
			}
		build_batch(p);
		return;
	}
}

int ue_plan_restore(const struct ue_in *in, struct ue_plan *p)
{
	struct ctx c = { in, p, omng_board_default(), 0 };
	memset(p, 0, sizeof *p);
	const char *ver = ue_env_get(in->env, in->envlen, "ver");
	/* the board fact's env tier (omng_board.h: `ver` holds a board row's exact U-Boot release) — config_onu's co_board() */
	const struct omng_board_row *brd = omng_board_match(NULL, NULL, 0, ver, NULL);
	if (brd) c.board = brd;
	bool has_network = in->uci && in->uci(in->uci_ctx, "network") != NULL;
	bool has_gpon = in->uci && in->uci(in->uci_ctx, "gpon") != NULL;
	pass_lct(&c, has_network);
	pass_console(&c, has_gpon);
	pass_snapshot_rows(&c, has_gpon);
	pass_uboot(&c);
	pass_factory(&c, has_network);
	pass_identity(&c, has_gpon);
	/* every other snapshot variable: listed, never written */
	if (in->snap)
		for (u32 i = 0; i < in->snap->n; i++)
			if (!ue_plan_find(p, in->snap->v[i].name)) {
				u8 cls = ue_class_of(in->snap->v[i].name);
				row(&c, in->snap->v[i].name, UE_A_SKIP, NULL, class_reason(cls));
			}
	if (c.err) return -1;
	build_batch(p);
	validate_uboot(&c);
	return 0;
}

/* ============================================================================================== the reset
 * The batch and the writer's rule: ue.h "the reset". */
bool ue_factory_serial(const char *g, char out[13])
{
	static const char hx[] = "0123456789ABCDEF";
	if (!g || strlen(g) != 12) return false;
	for (u32 i = 0; i < 12; i++) {
		char c = g[i];
		if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
		if (i < 4) {
			if (c <= 0x20 || c >= 0x7f) return false;
		} else if (!strchr(hx, c) || !c) {
			return false;
		}
		out[i] = c;
	}
	out[12] = 0;
	return true;
}

int ue_a2_reset(const char *cur, const char *serial, u8 auth_mode, char *out, u32 cap, const char **why)
{
	static const char hdr[] = "begin-base64 644 ";
	static u8 img[SFP_IMG];
	static char again[SFP_ENC_MAX], name[64];
	*why = NULL;
	if (!cur || strncmp(cur, hdr, sizeof hdr - 1)) { *why = "a2_not_base64"; return -1; }
	const char *n0 = cur + sizeof hdr - 1, *n1 = strchr(n0, ' ');
	if (!n1 || n1 == n0 || (u32)(n1 - n0) >= sizeof name) { *why = "a2_no_name"; return -1; }
	memcpy(name, n0, (size_t)(n1 - n0));
	name[n1 - n0] = 0;
	u32 dec = 0;
	memset(img, 0, sizeof img);
	/* (stock's lenient decoder counts the end mark's padding: its own 640-byte text decodes as 641 — sfp_img.h) */
	if (sfp_decode(cur, img, &dec) || dec < SFP_IMG) { *why = "a2_not_decodable"; return -1; }
	/* the codec must reproduce the stored text EXACTLY before anything is changed in it: then the only bytes that differ in
	 * what is written are the fields reset below */
	if (!sfp_encode(again, sizeof again, name, img, SFP_IMG) || strcmp(again, cur)) { *why = "a2_not_canonical"; return -1; }
	/* the identity fields (sfp_img.c sfp_fields: 6 equipment id, 7 vendor id, 9 LOID, 10 LOID password, 11 PLOAM password —
	 * 11 lies inside 9) and the auth mode */
	for (u32 k = 6; k <= 11; k++) {
		if (k == 8) continue;
		const struct sfp_field *f = &sfp_fields[k];
		memset(img + f->off, 0, f->len);
	}
	img[232] = auth_mode;
	if (serial) sfp_sn_bytes(img + sfp_fields[8].off, serial);
	if (!sfp_encode(out, cap, name, img, SFP_IMG)) { *why = "a2_too_long"; return -1; }
	explicit_bzero(img, sizeof img);
	explicit_bzero(again, sizeof again);
	return 0;
}

/* ITS identity fields from `from` — sfp_img.c sfp_fields 6 equipment id, 7 vendor id, 8 serial, 9 LOID, 10 LOID password
 * (11, the PLOAM password, lies inside 9) — and the auth-mode byte A2[232]; every other byte stays cur's */
int ue_a2_identity_from(const char *cur, const char *from, char *out, u32 cap, bool *changed, const char **why)
{
	static const char hdr[] = "begin-base64 644 ";
	static u8 img[SFP_IMG], bimg[SFP_IMG], want[SFP_IMG];
	static char again[SFP_ENC_MAX], name[64];
	int rc = -1;
	u32 dec = 0;
	*why = NULL;
	*changed = false;
	memset(bimg, 0, sizeof bimg);
	memset(img, 0, sizeof img);
	if (!from || sfp_decode(from, bimg, &dec) || dec < SFP_IMG) { *why = "a2_backup_not_decodable"; goto out; }
	dec = 0;
	if (!cur || sfp_decode(cur, img, &dec) || dec < SFP_IMG) { *why = "a2_not_decodable"; goto out; }
	memcpy(want, img, sizeof want);
	if (!sfp_a2_identity_copy(want, bimg)) {                  /* already the backup's: nothing to write (sfp_img.c's ONE list) */
		if (strlcpy(out, cur, cap) >= cap) { *why = "a2_too_long"; goto out; }
		rc = 0;
		goto out;
	}
	/* an edit: the codec must give this env's text back first, so the only bytes that differ in what is written are the fields */
	if (strncmp(cur, hdr, sizeof hdr - 1)) { *why = "a2_not_base64"; goto out; }
	const char *n0 = cur + sizeof hdr - 1, *n1 = strchr(n0, ' ');
	if (!n1 || n1 == n0 || (u32)(n1 - n0) >= sizeof name) { *why = "a2_no_name"; goto out; }
	memcpy(name, n0, (size_t)(n1 - n0));
	name[n1 - n0] = 0;
	if (!sfp_encode(again, sizeof again, name, img, SFP_IMG) || !str_eq(again, cur)) { *why = "a2_not_canonical"; goto out; }
	if (!sfp_encode(out, cap, name, want, SFP_IMG)) { *why = "a2_too_long"; goto out; }
	*changed = true;
	rc = 0;
out:
	explicit_bzero(img, sizeof img);
	explicit_bzero(bimg, sizeof bimg);
	explicit_bzero(want, sizeof want);
	explicit_bzero(again, sizeof again);
	return rc;
}

bool ue_marker_parse(const char *v, int *slot, int *stage)
{
	if (!v || (v[0] != '0' && v[0] != '1')) return false;
	*slot = v[0] - '0';
	if (!v[1]) { *stage = 1; return true; }
	if (v[1] == ':' && v[2] == '2' && !v[3]) { *stage = 2; return true; }
	return false;
}

/* the ip= value U-Boot's addip builds from the env the reset leaves, field by field */
int ue_reset_boot_ip(const char *ip, const char *const was[UE_BIP_N], const char *const now[UE_BIP_N], char *out, u32 cap)
{
	static const u8 pos[UE_BIP_N] = { 0, 2, 3 };              /* client-ip, gw-ip, netmask in the kernel's ip= order */
	if (!cap) return -1;
	out[0] = 0;
	if (!ip || !ip[0]) return 0;
	u32 o = 0, i = 0;
	for (const char *s = ip;; i++) {
		if (i == 16) { out[0] = 0; return -1; }
		const char *c = strchr(s, ':');
		u32 l = c ? (u32)(c - s) : (u32)strlen(s);
		const char *v = s;
		for (u32 j = 0; j < UE_BIP_N; j++) {
			const char *w = was[j] ? was[j] : "";
			if (pos[j] == i && strlen(w) == l && !memcmp(s, w, l)) {
				v = now[j] ? now[j] : "";
				l = (u32)strlen(v);
			}
		}
		if (o + (i ? 1 : 0) + l + 1 > cap) { out[0] = 0; return -1; }
		if (i) out[o++] = ':';
		memcpy(out + o, v, l);
		o += l;
		out[o] = 0;
		if (!c) break;
		s = c + 1;
	}
	if (str_eq(out, ip)) { out[0] = 0; return 0; }
	return 1;
}

/* a row name copied into the plan's pool (the env's names are not NUL-terminated at '='); NULL when the pool is full */
static const char *pool_name(struct ue_plan *p, const char *nm)
{
	u32 n = (u32)strlen(nm) + 1;
	if (p->rs_pool_n + n > sizeof p->rs_pool) return NULL;
	char *d = p->rs_pool + p->rs_pool_n;
	memcpy(d, nm, n);
	p->rs_pool_n += n;
	return d;
}

/* the variables the reset deletes by name (identity) — every other delete is by class */
static const char *const RESET_DELETE_ID[] = { "nPassword", "omci_loid", "omci_lpwd" };

int ue_plan_reset(const struct ue_reset_in *in, struct ue_plan *p, struct ue_reset_out *o)
{
	struct ue_in fake;
	memset(&fake, 0, sizeof fake);
	fake.env = in->env;
	fake.envlen = in->envlen;
	struct ctx c = { &fake, p, omng_board_default(), 0 };
	memset(p, 0, sizeof *p);
	o->serial = "none";
	o->a2 = "absent";
	o->refused = NULL;
	/* the calibration: present and unpacking (config_onu's own parser), or nothing is done */
	const char *goi = cur(&c, "goi_config");
	if (!goi) o->refused = "calibration_missing";
	else {
		struct co_goi *g = malloc(sizeof *g);
		char wb[120];
		strbuf why;
		sb_init(&why, wb, sizeof wb);
		bool ok = g && !co_goi_unpack(g, goi, &why);
		if (g) explicit_bzero(g, sizeof *g);
		free(g);
		if (!ok) o->refused = "calibration_invalid";
	}
	/* the serial */
	char fs[13];
	const char *nsn = cur(&c, "nSerial");
	if (ue_factory_serial(cur(&c, "gSerial"), fs)) {
		strlcpy(p->rs_serial, fs, sizeof p->rs_serial);
		row(&c, "nSerial", str_eq(nsn, p->rs_serial) ? UE_A_KEEP : UE_A_SET, p->rs_serial, "factory_serial");
		o->serial = "factory";
	} else if (nsn) {
		row(&c, "nSerial", UE_A_KEEP, NULL, "no_factory_serial");
		o->serial = "kept";
	}
	/* the EEPROM image's identity fields */
	const char *a2 = cur(&c, "sfp_a2_info");
	if (a2) {
		const char *why = NULL;
		if (ue_a2_reset(a2, o->serial[0] == 'f' ? p->rs_serial : NULL, UE_RESET_A2_AUTH_MODE, p->rs_a2, sizeof p->rs_a2, &why)) {
			row(&c, "sfp_a2_info", UE_A_SKIP, NULL, why);
			o->a2 = "invalid";
			if (!o->refused) o->refused = "a2_invalid";
		} else if (str_eq(p->rs_a2, a2)) {
			row(&c, "sfp_a2_info", UE_A_KEEP, NULL, "identity_fields_reset");
			o->a2 = "unchanged";
		} else {
			row(&c, "sfp_a2_info", UE_A_SET, p->rs_a2, "identity_fields_reset");
			o->a2 = "reset";
		}
	}
	for (u32 i = 0; i < ARRAY_LEN(RESET_DELETE_ID); i++)
		if (cur(&c, RESET_DELETE_ID[i])) row(&c, RESET_DELETE_ID[i], UE_A_DELETE, NULL, "credential");
	/* the LCT address: the default, written even where the env has none (U-Boot hands it to an addip slot) */
	set_or_keep(&c, "ipaddr", UE_LCT_DEFAULT_ADDR, "lct_default");
	set_or_keep(&c, "netmask", UE_LCT_DEFAULT_MASK, "lct_default");
	set_or_keep(&c, "gatewayip", NULL, "lct_default");
	/* every other variable, by its class */
	for (const char *e = uenv_next(in->env, in->envlen, NULL); e; e = uenv_next(in->env, in->envlen, e)) {
		const char *eq = strchr(e, '=');
		char nm[128];
		if (!eq || eq == e || eq - e >= (long)sizeof nm) continue;
		memcpy(nm, e, (size_t)(eq - e));
		nm[eq - e] = 0;
		if (str_eq(nm, UE_RESET_MARKER) || ue_plan_find(p, nm)) continue;
		u8 cls = ue_class_of(nm);
		const char *keep = NULL, *del = NULL;
		switch (cls) {
		case UE_C_ANCHOR: del = "anchor"; break;
		case UE_C_SETTING: del = "setting"; break;
		case UE_C_LEFTOVER: del = "leftover"; break;
		case UE_C_RUNTIME: del = "runtime"; break;
		case UE_C_IDENTITY: keep = "identity_kept"; break;          /* none left: every identity name has a row above */
		case UE_C_FACTORY: keep = "factory"; break;
		case UE_C_BOOT: keep = "boot_state"; break;
		case UE_C_UBOOT_INFO: keep = "uboot_script"; break;
		case UE_C_UBOOT_USER: keep = "boot_setting"; break;
		case UE_C_CONSOLE: keep = "console"; break;
		default: keep = "unknown_kept"; break;
		}
		const char *stable = pool_name(p, nm);
		if (!stable) { c.err = -1; break; }
		row(&c, stable, del ? UE_A_DELETE : UE_A_KEEP, NULL, del ? del : keep);
	}
	if (in->marker_want) {
		strlcpy(p->rs_marker, in->marker_want, sizeof p->rs_marker);
		set_or_keep(&c, UE_RESET_MARKER, p->rs_marker, "reset_marker");
	}
	if (c.err) return -1;
	build_batch(p);
	return 0;
}

bool ue_reset_write_ok(const struct ue_row *r, const struct ue_rw *w, bool present_now)
{
	if (r->act != UE_A_SET && r->act != UE_A_DELETE) return false;
	if (r->act == UE_A_SET && (r->value == NULL || r->value[0] == 0)) return false;  /* an empty value is a delete */
	if (r->cls != ue_class_of(r->name)) return false;                           /* a row may not lie about its name */
	if (w->running != 0 && w->running != 1) return false;
	bool set = r->act == UE_A_SET;
	const char *v = set ? r->value : "";
	for (int s = 0; s < 2; s++) {
		char nv[24];
		snprintf(nv, sizeof nv, "image%d_is_valid", s);
		if (set && str_eq(r->name, nv) && !str_eq(v, "0") && omng_flash_bad_names(w->flash_bad, s)) return false;
	}
	/* the envguard, with its one exception armed only by a committed reset of the booting slot */
	bool armed = w->mode == UE_RW_RUN && w->marker_committed;
	if (omng_env_refuse_delete_reset(r->name, v, present_now, armed)) return false;
	char want[8];
	if (str_eq(r->name, UE_RESET_MARKER)) {
		switch (w->mode) {
		case UE_RW_MARK:
			snprintf(want, sizeof want, "%d", w->running);
			return set && str_eq(v, want);
		case UE_RW_RUN:
			if (!w->marker_committed) return false;
			snprintf(want, sizeof want, "%d:2", w->running);
			return !set || str_eq(v, want);
		case UE_RW_CANCEL:
			return !set;
		default:
			return false;
		}
	}
	if (w->mode == UE_RW_SLOT) {
		int other = !w->running;
		char n_valid_o[24], n_ver_o[24], n_valid_r[24], run[4];
		snprintf(n_valid_o, sizeof n_valid_o, "image%d_is_valid", other);
		snprintf(n_ver_o, sizeof n_ver_o, "image%d_version", other);
		snprintf(n_valid_r, sizeof n_valid_r, "image%d_is_valid", w->running);
		snprintf(run, sizeof run, "%d", w->running);
		if (str_eq(r->name, n_valid_o)) return set && str_eq(v, "0");
		if (str_eq(r->name, n_ver_o)) return !set;
		if (str_eq(r->name, "committed_image")) return set && str_eq(v, run);
		if (str_eq(r->name, n_valid_r)) return set && str_eq(v, "1");
		return false;
	}
	if (w->mode != UE_RW_RUN || !w->marker_committed) return false;
	switch (r->cls) {
	case UE_C_IDENTITY: {
		char fs[13];
		if (str_eq(r->name, "nSerial")) return set && ue_factory_serial(v, fs) && str_eq(fs, v);
		if (str_eq(r->name, "sfp_a2_info")) return set;
		return !set;                                                    /* nPassword, omci_loid, omci_lpwd */
	}
	case UE_C_LCT:
		if (str_eq(r->name, "ipaddr")) return set && str_eq(v, UE_LCT_DEFAULT_ADDR);
		if (str_eq(r->name, "netmask")) return set && str_eq(v, UE_LCT_DEFAULT_MASK);
		return !set;                                                    /* gatewayip */
	case UE_C_ANCHOR: case UE_C_SETTING: case UE_C_LEFTOVER: case UE_C_RUNTIME:
		return !set;
	default:
		return false;                                                   /* factory, boot, U-Boot, console, unknown: never */
	}
}
