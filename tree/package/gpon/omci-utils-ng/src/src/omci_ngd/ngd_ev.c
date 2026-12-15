/* SPDX-License-Identifier: GPL-2.0-only */
#include "ngd_ev.h"
#include "ngd.h"
#include "ngd_live.h"                 /* the SLOW ring the Rx-dip rule reads */
#include "str/str.h"
#include "sha256/sha256.h"
#include <string.h>
#include <stdio.h>

u32 ngd_onu_fifo_bytes(u32 mask)
{
	if (!mask) return 0;
	if (mask & 0x1000u) return 0x4000u;
	if (mask & 0x0010u) return 0x2000u;
	if (mask & 0x8000u) return 0x1000u;
	return (mask & (1u << 19)) ? 0x80u : 0x200u;
}

void ngd_ev_init(struct ngd_ev *m)
{
	memset(m, 0, sizeof *m);
}

/* ======================================================================================== neighbours */
void ngd_nb_init(struct ngd_nb *nb, const u8 key[32])
{
	memset(nb, 0, sizeof *nb);
	nb->magic = NGD_NB_MAGIC;
	nb->version = NGD_NB_VERSION;
	nb->size = (u32)sizeof *nb;
	memcpy(nb->key, key, sizeof nb->key);
}

bool ngd_nb_valid(const struct ngd_nb *nb)
{
	return nb->magic == NGD_NB_MAGIC && nb->version == NGD_NB_VERSION && nb->size == (u32)sizeof *nb && nb->n <= NGD_NB_N;
}

static u64 nb_tag(const struct ngd_nb *nb, const u8 sn[8])
{
	struct hmac_sha256 h;
	u8 d[SHA256_LEN];
	u64 t = 0;
	hmac_sha256_init(&h, nb->key, sizeof nb->key);
	hmac_sha256_update(&h, sn, 8);
	hmac_sha256_final(&h, d);
	for (u32 i = 0; i < 8u; i++) t = t << 8 | d[i];
	explicit_bzero(d, sizeof d);
	return t;
}

void ngd_nb_name(struct ngd_nb *nb, const u8 sn[8], char out[8])
{
	u64 t = nb_tag(nb, sn);
	u32 i = 0;
	while (i < nb->n && nb->tag[i] != t) i++;
	if (i == nb->n) {
		if (nb->n >= NGD_NB_N) { memcpy(out, NGD_NB_MORE, sizeof NGD_NB_MORE); return; }
		nb->tag[nb->n++] = t;
	}
	if (i < 26u) {
		out[0] = (char)('A' + i);
		out[1] = 0;
	} else {                                       /* AA..DX: a spreadsheet's column names */
		out[0] = (char)('A' + i / 26u - 1u);
		out[1] = (char)('A' + i % 26u);
		out[2] = 0;
	}
}

/* ======================================================================================== names */
static const char *const ds_names[] = {
	"unknown", "Upstream_Overhead", "Serial_Number_Mask", "Assign_ONU-ID", "Ranging_Time", "Deactivate_ONU-ID",
	"Disable_Serial_Number", "Configure_VP/VC", "Encrypted_Port-ID", "Request_Password", "Assign_Alloc-ID",
	"No_Message", "POPUP", "Request_Key", "Configure_Port-ID", "Physical_Equipment_Error", "Change_Power_Level",
	"PST", "BER_Interval", "Key_Switching_Time", "Extended_Burst_Length", "PON-ID", "Swift_POPUP",
	"Ranging_Adjustment",
};
static const char *const us_names[] = {
	"unknown", "Serial_Number_ONU", "Password", "Dying_Gasp", "No_Message", "Encryption_Key",
	"Physical_Equipment_Error", "PST", "REI", "Acknowledge",
};

const char *ngd_ploam_name(u32 dir, u32 id)
{
	if (dir == NGD_DIR_DS) return id < ARRAY_LEN(ds_names) ? ds_names[id] : "unknown";
	return id < ARRAY_LEN(us_names) ? us_names[id] : "unknown";
}

/* enum optic_statetype (drv_optic_event_interface.h) */
static const char *const opt_states[] = {
	"boot", "init", "config", "table_init", "table_calc", "nomode", "reset", "modechange", "calibrate", "run",
	"measure", "pll_error",
};

const char *ngd_optic_state_name(u32 st)
{
	return st < ARRAY_LEN(opt_states) ? opt_states[st] : "unknown";
}

const char *ngd_alarm_name(u32 source, u32 kind, u32 code)
{
	if (kind == NGD_ALK_TX_FAULT) return "tx_fault";
	if (kind == NGD_ALK_TX_DISABLE) return "tx_disable_pin";
	if (source == NGD_AL_ONU) {
		/* onu_gtc_alarm_set: alarm 0 = GTC_DSSTAT_1_SD (bit 11), alarm 1 = GTC_DSSTAT_1_SF (bit 12) */
		return code == 0 ? "signal_degrade" : code == 1 ? "signal_fail" : "unknown";
	}
	/* the 7.5.1 optic alarm code space: drv_optic_common.h OPTIC_ALARM_* + drv_optic_ll_int.c optic_alarm_table */
	switch (code) {
	case 1: return "tx_p0_intraburst";
	case 3: return "rogue_ont_p0";
	case 5: return "temperature_yellow";
	case 6: return "temperature_red";
	case 7: return "bias_overload";
	case 8: return "tx_current_high";
	case 9: return "tx_current_low";
	case 10: return "rx_power_high";
	case 11: return "rx_power_low";
	case 12: return "loss_of_signal";
	default: return "unknown";
	}
}

static const char *const lk_names[NGD_LK_KINDS] = {
	"link", "lan_port_init", "loop_detect", "gtc_tca", "gpe_tca", "lan_tca", "bridge_tca", "bridge_port_tca",
	"interval_end", "gtc_status",
};

const char *ngd_link_kind_name(u32 kind)
{
	return kind < NGD_LK_KINDS ? lk_names[kind] : "unknown";
}

/* ======================================================================================== rings */
#define PUSH(m, ring, n, N) (&(m)->ring[(m)->n++ % (N)])
#define NEWEST(m, ring, n, N) ((m)->n ? &(m)->ring[((m)->n - 1u) % (N)] : NULL)

static void tl_push(struct ngd_ev *m, u64 now, u32 st, u32 prev, u32 elapsed, bool initial)
{
	struct ngd_ev_tl *e = PUSH(m, tl, tl_n, NGD_EV_TL_N);
	m->dirty = true;                               /* a new ring entry: material */
	memset(e, 0, sizeof *e);
	e->t_ms = now;
	e->state = st;
	e->prev = prev;
	e->elapsed = elapsed;
	e->initial = initial;
	e->pl_seq = m->pl_n;
}

bool ngd_ev_driver_mono(u32 driver_ms, u64 read_ms, u64 *out)
{
	u32 back = (u32)read_ms - (driver_ms + NGD_DRV_MS_SKEW);   /* mod 2^32: how long before the read the stamp was taken */
	if (back > 0xffffffffu - NGD_DRV_MS_SLACK) {             /* a few ms AFTER the read: tick granularity, clamp */
		*out = read_ms;
		return true;
	}
	if ((u64)back > read_ms || back >= 0x80000000u) return false;
	*out = read_ms - back;
	return true;
}

void ngd_ev_seed_state(struct ngd_ev *m, u64 now_ms, u32 curr, u32 prev, u32 elapsed_ms)
{
	tl_push(m, now_ms, curr, prev, elapsed_ms, true);
	m->dirty = true;
}

static struct ngd_ev_gap *gap_open_of(struct ngd_ev *m, u32 dev)
{
	for (u32 k = 0; k < NGD_EV_GAP_N && k < m->gap_n; k++) {
		struct ngd_ev_gap *g = &m->gap[(m->gap_n - 1u - k) % NGD_EV_GAP_N];
		if (g->open && g->dev == dev) return g;
	}
	return NULL;
}

static void gap_push(struct ngd_ev *m, u32 dev, u32 cause, u64 from_ms, u64 to_ms, bool open)
{
	struct ngd_ev_gap *g = PUSH(m, gap, gap_n, NGD_EV_GAP_N);
	memset(g, 0, sizeof *g);
	g->dev = (u8)dev;
	g->cause = (u8)cause;
	g->from_ms = from_ms;
	g->to_ms = open ? 0 : to_ms;
	g->open = open;
	m->dirty = true;
}

void ngd_ev_gap_open(struct ngd_ev *m, u32 dev, u32 cause, u64 from_ms)
{
	if (!gap_open_of(m, dev)) gap_push(m, dev, cause, from_ms, 0, true);
}

void ngd_ev_gap_close(struct ngd_ev *m, u32 dev, u64 to_ms)
{
	struct ngd_ev_gap *g = gap_open_of(m, dev);
	if (!g) return;
	g->open = 0;
	g->to_ms = to_ms < g->from_ms ? g->from_ms : to_ms;
	m->dirty = true;
}

void ngd_ev_gap_add(struct ngd_ev *m, u32 dev, u32 cause, u64 from_ms, u64 to_ms)
{
	if (!gap_open_of(m, dev)) gap_push(m, dev, cause, from_ms, to_ms < from_ms ? from_ms : to_ms, false);
}

static void al_push(struct ngd_ev *m, u64 now, u32 source, u32 kind, u32 code, bool set)
{
	struct ngd_ev_al *e = PUSH(m, al, al_n, NGD_EV_AL_N);
	m->dirty = true;
	memset(e, 0, sizeof *e);
	e->t_ms = now;
	e->source = (u8)source;
	e->kind = (u8)kind;
	e->code = code;
	e->set = set;
}

static struct ngd_ev_lk *lk_push(struct ngd_ev *m, u64 now, u32 kind)
{
	struct ngd_ev_lk *e = PUSH(m, lk, lk_n, NGD_EV_LK_N);
	m->dirty = true;
	memset(e, 0, sizeof *e);
	e->t_ms = now;
	e->kind = (u8)kind;
	return e;
}

/* ======================================================================================== PLOAM */
static void info(char out[NGD_EV_INFO], const char *fmt, ...) ATTR_PRINTF(2, 3);
static void info(char out[NGD_EV_INFO], const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(out, NGD_EV_INFO, fmt, ap);
	va_end(ap);
}

/* PLOAM entry `seq` (its push index) lies within NGD_EV_PL_BEFORE entries before or NGD_EV_PL_AFTER after a state change
 * the timeline still holds (the initial entry is a read, not a change). A change at s: entries s-BEFORE .. s+AFTER-1. */
static bool near_change(const struct ngd_ev *m, u32 seq)
{
	u32 n = m->tl_n < NGD_EV_TL_N ? m->tl_n : NGD_EV_TL_N;
	for (u32 k = 0; k < n; k++) {
		const struct ngd_ev_tl *t = &m->tl[(m->tl_n - 1u - k) % NGD_EV_TL_N];
		if (!t->initial && seq + NGD_EV_PL_BEFORE >= t->pl_seq && seq < t->pl_seq + NGD_EV_PL_AFTER) return true;
	}
	return false;
}

/* Decode one 12-byte PLOAM message (struct ploam_msg: onu_id, msg_id, content[10]; the per-type layouts are
 * drv_onu_ploam_interface.h's struct ploam_dn_* / ploam_up_*). Only DECODED numbers are kept, but for a credential message
 *: its bytes go to cred, the entry is marked secret (ngd_ev.h). The caller zeroes the element afterwards. */
static bool pl_same_decode(const struct ngd_ev_pl *a, const struct ngd_ev_pl *b)
{
	return a->onu_id == b->onu_id && a->has_onu == b->has_onu && a->secret == b->secret && str_eq(a->info, b->info) &&
	       a->ident_kind == b->ident_kind && a->ident_len == b->ident_len && !memcmp(a->ident, b->ident, sizeof a->ident) &&
	       a->cred_kind == b->cred_kind && a->cred_len == b->cred_len && !memcmp(a->cred, b->cred, sizeof a->cred);
}

static void ploam(struct ngd_ev *m, u64 now, u32 dir, const u8 *p)
{
	u32 id = p[1];
	const u8 *c = p + 2;                           /* content[0..9] = message bytes 3..12 in G.984.3 numbering */
	bool cred = dir == NGD_DIR_US && (id == 2u || id == 5u);   /* Password, Encryption_Key */
	struct ngd_ev_pl n;
	memset(&n, 0, sizeof n);
	n.t_ms = n.last_ms = now;
	n.count = 1;
	n.dir = (u8)dir;
	n.id = (u8)id;
	n.secret = cred;
	n.onu_id = p[0];
	n.has_onu = 1;
	if (cred && id == 2u) {                        /* password[10] */
		n.cred_kind = NGD_CRED_PASSWORD;
		n.cred_len = 10;
		memcpy(n.cred, c, 10);
	} else if (cred) {                             /* key_index, fragment_index, key[8] */
		n.cred_kind = NGD_CRED_KEY;
		n.cred_len = 8;
		memcpy(n.cred, c + 2, 8);
		info(n.info, "key_index=%u fragment=%u", c[0], c[1]);
	} else if (dir == NGD_DIR_DS) {
		switch (id) {
		case 0x01:                             /* guard, t1, t2, t3 pattern, delimiter[3], flags, eqd[2] */
			info(n.info, "guard=%u t1=%u t2=%u flags=0x%02x preeq=%u", c[0], c[1], c[2], c[7], get_be16(c + 8));
			break;
		case 0x02:                             /* valid bits, serial number[8] */
			info(n.info, "valid_bits=%u", c[0]);
			n.ident_kind = NGD_IDENT_SN; n.ident_len = 8; memcpy(n.ident, c + 1, 8);
			break;
		case 0x03:                             /* assigned ONU-ID, serial number[8] (the ONU-ID dropped below unless ours) */
			info(n.info, "assign=%u", c[0]);
			n.ident_kind = NGD_IDENT_SN; n.ident_len = 8; memcpy(n.ident, c + 1, 8);
			break;
		case 0x04:                             /* path, delay[4] (bits) */
			info(n.info, "path=%u eqd=%u", c[0], get_be32(c + 1));
			break;
		case 0x06:                             /* ctrl, serial number[8] (only for the one-ONU forms) */
			info(n.info, "ctrl=%s", c[0] == 0xffu ? "disable_one" : c[0] == 0x0fu ? "enable_all" :
			     c[0] == 0xf0u ? "disable_all" : c[0] == 0x00u ? "enable_one" : "other");
			if (c[0] == 0xffu || c[0] == 0x00u) {
				n.ident_kind = NGD_IDENT_SN; n.ident_len = 8; memcpy(n.ident, c + 1, 8);
			}
			break;
		case 0x07:
			info(n.info, "ctrl=%u", c[0]);
			break;
		case 0x08:                             /* ctrl, port_id[2]: abcdefgh ijkl0000 */
		case 0x0e:
			info(n.info, "port=%u %s=%u", get_be16(c + 1) >> 4, id == 0x08 ? "encrypt" : "enable", c[0] & 1u);
			break;
		case 0x0a:
			info(n.info, "alloc=%u type=%u", get_be16(c) >> 4, c[2]);
			break;
		case 0x10:
			info(n.info, "ctrl=%s", (c[0] & 3u) == 2u ? "increase" : (c[0] & 3u) == 1u ? "decrease" : "none");
			break;
		case 0x11:
			info(n.info, "line=%u k1=0x%02x k2=0x%02x", c[0], c[1], c[2]);
			break;
		case 0x12:
			info(n.info, "interval=%u", get_be32(c));
			break;
		case 0x13:
			info(n.info, "superframe=%u", get_be32(c) & 0x3fffffffu);
			break;
		case 0x14:
			info(n.info, "t3_preranged=%u t3_ranged=%u", c[0], c[1]);
			break;
		case 0x15:                             /* type, id[7], olt_tx_power[2] */
			info(n.info, "type=0x%02x tx_power=%u", c[0], get_be16(c + 8));
			n.ident_kind = NGD_IDENT_TEXT; n.ident_len = 7; memcpy(n.ident, c + 1, 7);
			break;
		case 0x17:                             /* direction flag (bit 1 = subtract), delay[4] */
			info(n.info, "%s=%u", (c[0] & 2u) ? "minus" : "plus", get_be32(c + 1));
			break;
		default:
			break;
		}
	} else {
		switch (id) {
		case 0x01:                             /* vendor_id[4], vendor_sn[4], random_delay[2] */
			info(n.info, "gem=%u power=%u", (c[9] >> 2) & 1u, c[9] & 3u);
			n.ident_kind = NGD_IDENT_SN; n.ident_len = 8; memcpy(n.ident, c, 8);
			memcpy(m->own_sn, c, 8);    /* our own: the reference for the downstream ones */
			n.has_maker = 1;            /* its maker code for the drop record */
			memcpy(n.maker, c, 4);
			m->has_own_sn = true;
			break;
		case 0x07:
			info(n.info, "line=%u k1=0x%02x k2=0x%02x", c[0], c[1], c[2]);
			break;
		case 0x08:                             /* err_count[4], seq */
			info(n.info, "errors=%u seq=%u", get_be32(c), c[4] & 0x0fu);
			break;
		case 0x09:                             /* dm_id, dm_byte[9] (the acknowledged message: only its type kept) */
			info(n.info, "ack=%s", ngd_ploam_name(NGD_DIR_DS, c[0]));
			break;
		default:
			break;
		}
	}
	if (dir == NGD_DIR_DS && n.ident_kind == NGD_IDENT_SN) {
		bool own = m->has_own_sn && memcmp(n.ident, m->own_sn, 8) == 0;
		char nb[8] = "";
		n.has_maker = 1;
		memcpy(n.maker, n.ident, 4);
		if (!own) {
			ngd_nb_name(&m->nb, n.ident, nb);
			if (id == 0x03u) n.info[0] = 0;    /* the neighbour's ONU-ID */
		}
		u32 l = (u32)strlen(n.info);
		snprintf(n.info + l, NGD_EV_INFO - l, "%starget=%s%s%s", l ? " " : "", own ? "self" : m->has_own_sn ? "other" : "unknown",
		         own ? "" : " neighbour=", own ? "" : nb);
		if (!own) {
			explicit_bzero(n.ident, sizeof n.ident);
			n.ident_kind = NGD_IDENT_NONE;
			n.ident_len = 0;
		}
	}
	bool chat = (n.dir == NGD_DIR_DS && (n.id == 0x01u || n.id == 0x14u || n.id == 0x12u)) || (n.dir == NGD_DIR_US && n.id == 0x08u);
	for (u32 k = 0; chat && k < NGD_EV_PL_CHAT && k < m->pl_n && k < NGD_EV_PL_N; k++) {
		struct ngd_ev_pl *o = &m->pl[(m->pl_n - 1u - k) % NGD_EV_PL_N];
		if (o->dir != n.dir || o->id != n.id || o->count == 0xffffffffu) continue;
		if (n.id != 0x08u && (o->onu_id != n.onu_id || !str_eq(o->info, n.info))) break;   /* changed: a new entry */
		u64 t0 = o->t_ms;
		u32 cnt = o->count + 1u;
		if (!pl_same_decode(o, &n) && n.id != 0x08u) m->dirty = true;   /* (REI's error count is a counter) */
		*o = n;
		o->t_ms = t0;
		o->count = cnt;
		return;
	}
	struct ngd_ev_pl *e = NEWEST(m, pl, pl_n, NGD_EV_PL_N);
	bool sn_msg = n.dir == NGD_DIR_DS && (n.id == 0x02u || n.id == 0x03u || n.id == 0x06u);
	if (e && e->dir == n.dir && e->id == n.id && e->count < 0xffffffffu &&
	    (!sn_msg || (str_eq(e->info, n.info) && e->has_maker == n.has_maker && !memcmp(e->maker, n.maker, 4)))) {
		u64 t0 = e->t_ms;
		u32 cnt = e->count + 1u;
		if (!pl_same_decode(e, &n) && !(n.dir == NGD_DIR_US && n.id == 0x08u)) m->dirty = true;   /* a new decode: material */
		*e = n;
		e->t_ms = t0;
		e->count = cnt;
		return;
	}
	if (m->pl_n >= NGD_EV_PL_N && near_change(m, m->pl_n - NGD_EV_PL_N))
		*PUSH(m, plk, plk_n, NGD_EV_PLK_N) = m->pl[m->pl_n % NGD_EV_PL_N];
	*PUSH(m, pl, pl_n, NGD_EV_PL_N) = n;
	m->dirty = true;                               /* a new entry: material */
}

/* ======================================================================================== ONU elements */
static const s16 onu_len[NGD_ONU_EV_IDS] = {
	[NGD_ONU_EV_HARDWARE] = -2, [NGD_ONU_EV_PLOAM_DS] = 12, [NGD_ONU_EV_PLOAM_US] = 12, [NGD_ONU_EV_STATE] = 12,
	[NGD_ONU_EV_OMCI_RX] = -2, [NGD_ONU_EV_GTC_TCA] = 0, [NGD_ONU_EV_GPE_TCA] = 2, [NGD_ONU_EV_LAN_TCA] = 1,
	[NGD_ONU_EV_GTC_STATUS] = 44, [NGD_ONU_EV_SCE_BP] = -2, [NGD_ONU_EV_BWMAP] = -2, [NGD_ONU_EV_OMCI_TX] = -2,
	[NGD_ONU_EV_IOCTL_TRACE] = -2, [NGD_ONU_EV_LINK] = 20, [NGD_ONU_EV_15MIN] = 0, [NGD_ONU_EV_EXCEPTION] = -1,
	[NGD_ONU_EV_BRIDGE_TCA] = 2, [NGD_ONU_EV_BRIDGE_PORT_TCA] = 2, [NGD_ONU_EV_ALARM] = 8, [NGD_ONU_EV_TOD] = -2,
	[NGD_ONU_EV_LAN_PORT_INIT] = 8, [NGD_ONU_EV_LOOP] = 1,
};

bool ngd_ev_onu(struct ngd_ev *m, u64 now, u8 *el, u32 len, bool overflow)
{
	struct ngd_ev_dev *d = &m->onu;
	u32 id, plen;
	const u8 *p;
	d->events++;
	if (overflow) {
		d->overflow_reads++;
		if (!d->last_overflow) d->overflows++;
	}
	d->last_overflow = overflow;
	m->lazy = true;                                /* the counters moved; the cases below mark what is MATERIAL */
	if (overflow) m->dirty = true;
	if (!el || len < 8u) { d->malformed++; return true; }
	id = get_be32(el);
	plen = get_be32(el + 4);
	p = el + 8;
	if (plen != len - 8u) { d->malformed++; goto wipe; }
	if (id >= NGD_ONU_EV_IDS || onu_len[id] == -2) { d->unknown++; goto wipe; }
	if (onu_len[id] >= 0 && plen != (u32)onu_len[id]) { d->malformed++; goto wipe; }
	d->by_id[id]++;
	switch (id) {
	case NGD_ONU_EV_PLOAM_DS:
	case NGD_ONU_EV_PLOAM_US:
		ploam(m, now, id == NGD_ONU_EV_PLOAM_DS ? NGD_DIR_DS : NGD_DIR_US, p);
		break;
	case NGD_ONU_EV_STATE:                         /* struct ploam_state_data_get {curr, previous, elapsed_msec} */
		tl_push(m, now, get_be32(p), get_be32(p + 4), get_be32(p + 8), false);
		break;
	case NGD_ONU_EV_ALARM:                         /* {alarm_id, set} (onu_gtc_alarm_set) */
		al_push(m, now, NGD_AL_ONU, NGD_ALK_ALARM, get_be32(p), get_be32(p + 4) != 0);
		break;
	case NGD_ONU_EV_LINK: {                        /* struct onu_link_state {port, old, new, speed, duplex} */
		struct ngd_ev_lk *e = lk_push(m, now, NGD_LK_LINK);
		e->port = get_be32(p); e->old = get_be32(p + 4); e->nw = get_be32(p + 8); e->speed = get_be32(p + 12); e->duplex = get_be32(p + 16);
		e->has = NGD_LK_HAS_PORT | NGD_LK_HAS_OLDNEW | NGD_LK_HAS_SPEED;
		break;
	}
	case NGD_ONU_EV_LAN_PORT_INIT: {               /* {pport, flag}: 1 = OFF -> on, 0 = on -> OFF */
		struct ngd_ev_lk *e = lk_push(m, now, NGD_LK_LAN_PORT_INIT);
		e->port = get_be32(p); e->nw = get_be32(p + 4);
		e->has = NGD_LK_HAS_PORT | NGD_LK_HAS_NEW;
		break;
	}
	case NGD_ONU_EV_LOOP:
	case NGD_ONU_EV_LAN_TCA: {                     /* one byte: the logical LAN port */
		struct ngd_ev_lk *e = lk_push(m, now, id == NGD_ONU_EV_LOOP ? NGD_LK_LOOP : NGD_LK_LAN_TCA);
		e->port = p[0];
		e->has = NGD_LK_HAS_PORT;
		break;
	}
	case NGD_ONU_EV_GPE_TCA:
	case NGD_ONU_EV_BRIDGE_TCA:
	case NGD_ONU_EV_BRIDGE_PORT_TCA: {             /* u16 index (GEM port index / bridge / bridge port) */
		struct ngd_ev_lk *e = lk_push(m, now, id == NGD_ONU_EV_GPE_TCA ? NGD_LK_GPE_TCA :
					      id == NGD_ONU_EV_BRIDGE_TCA ? NGD_LK_BRIDGE_TCA : NGD_LK_BRIDGE_PORT_TCA);
		e->index = get_be16(p);
		e->has = NGD_LK_HAS_INDEX;
		break;
	}
	case NGD_ONU_EV_GTC_TCA:
		lk_push(m, now, NGD_LK_GTC_TCA);
		break;
	case NGD_ONU_EV_15MIN:
		lk_push(m, now, NGD_LK_15MIN);
		break;
	case NGD_ONU_EV_GTC_STATUS: {                  /* struct gtc_status, 11 u32 */
		struct ngd_ev_lk *e = lk_push(m, now, NGD_LK_GTC_STATUS);
		for (u32 i = 0; i < 11u; i++) m->gtc.w[i] = get_be32(p + 4u * i);
		m->gtc.t_ms = now;
		m->gtc.valid = true;
		e->nw = m->gtc.w[6] != 0;              /* ds_physical_equipment_error */
		e->has = NGD_LK_HAS_NEW;
		break;
	}
	default:                                       /* 15: counted in by_id only */
		break;
	}
wipe:
	/* the FIFO element's copy of an upstream PLOAM Password / Encryption_Key does not outlive this call (the caller wipes
	 * every element as well; this one is the unit-tested guarantee): the ring entry's `cred` is the only copy kept */
	if (len >= 8u + 12u && get_be32(el) == NGD_ONU_EV_PLOAM_US && (el[9] == 2u || el[9] == 5u))
		explicit_bzero(el + 8, len - 8u);
	return true;
}

/* ======================================================================================== optic elements */
static const s8 opt_len[NGD_OPT_EV_IDS] = { 0, 4, 4, 0, 8, 4, -2, 4, 4 };

bool ngd_ev_optic(struct ngd_ev *m, u64 now, const u8 *el, u32 len)
{
	struct ngd_ev_dev *d = &m->opt;
	u32 id, plen;
	const u8 *p;
	d->events++;
	if (!el || len < 8u) { d->malformed++; m->lazy = true; return true; }
	id = get_be32(el);
	plen = get_be32(el + 4);
	p = el + 8;
	if (plen != len - 8u) { d->malformed++; m->lazy = true; return true; }
	if (id >= NGD_OPT_EV_IDS || opt_len[id] == -2) { d->unknown++; m->lazy = true; return true; }
	if (plen != (u32)opt_len[id]) { d->malformed++; m->lazy = true; return true; }
	d->by_id[id]++;
	if (id == NGD_OPT_EV_SERVO) {
		m->servo_ticks++;
		m->servo_last_ms = now;
		if (m->servo_active) return false;     /* ~18 a second if a driver cloned it: never a reason to write */
		m->servo_active = true;
		m->dirty = true;
		return true;
	}
	m->lazy = true;                                /* the counters moved; the cases below mark what is MATERIAL */
	switch (id) {
	case NGD_OPT_EV_STATE: {
		struct ngd_ev_os *e = PUSH(m, os, os_n, NGD_EV_OS_N);
		m->dirty = true;
		e->t_ms = now;
		e->state = get_be32(p);
		m->opt_state = e->state;
		m->opt_state_ms = now;
		m->has_opt_state = true;
		m->opt_state_seeded = false;
		ngd_ev_tick(m, now);                   /* leaving / entering RUN moves the derived servo */
		break;
	}
	case NGD_OPT_EV_ALARM:                         /* {code, val}: val 1 = set, 0 = clear */
		al_push(m, now, NGD_AL_OPTIC, NGD_ALK_ALARM, get_be32(p), get_be32(p + 4) != 0);
		break;
	case NGD_OPT_EV_TIMESTAMP:                     /* the laser age counter, s */
		m->laser_age_s = get_be32(p);
		m->has_laser_age = true;
		m->dirty = true;
		break;
	case NGD_OPT_EV_TX_DISABLE:                    /* the TX_DISABLE pin level sampled in the hard IRQ */
		m->tx_disable = get_be32(p);
		m->has_tx_disable = true;
		al_push(m, now, NGD_AL_OPTIC, NGD_ALK_TX_DISABLE, NGD_OPT_EV_TX_DISABLE, m->tx_disable != 0);
		break;
	case NGD_OPT_EV_TX_FAULT:                      /* 1 = fault asserted (pin released), 0 = cleared */
		m->tx_fault = get_be32(p);
		m->has_tx_fault = true;
		al_push(m, now, NGD_AL_OPTIC, NGD_ALK_TX_FAULT, NGD_OPT_EV_TX_FAULT, m->tx_fault != 0);
		break;
	default:                                       /* 0 exit, 2 table request: counted */
		break;
	}
	return true;
}

static bool servo_derived(const struct ngd_ev *m)
{
	return m->has_opt_state && m->opt_state == NGD_OPT_STATE_RUN && m->has_opt_mode && m->opt_mode == NGD_OPT_MODE_BOSA &&
	       m->has_loop_mode && m->loop_mode >= 1u && m->loop_mode <= 3u;
}

void ngd_ev_seed_optic(struct ngd_ev *m, u64 now, const struct ngd_opt_seed *s)
{
	m->has_seed = true;
	m->seed_ms = now;
	m->seed_err = s->err;
	if (s->ext_ok && s->ext[3] < 32u) {            /* optic_state_get's element 0 = the last optic_state_set */
		m->opt_state = s->ext[3];
		m->opt_state_ms = now;
		m->has_opt_state = true;
		m->opt_state_seeded = true;
		m->opt_mode = s->ext[0x1a];
		m->has_opt_mode = true;
	}
	if (s->age_ok) {
		m->laser_age_s = get_be32(s->age);
		m->has_laser_age = true;
	}
	if (s->loop_ok) {
		m->loop_mode = get_be32(s->loop);
		m->has_loop_mode = true;
	}
	if (s->pin_ok) {
		m->pin_tx_disable = get_be32(s->pin);
		m->pin_tx_fault = get_be32(s->pin + 4);
		m->has_pins = true;
	}
	m->dirty = true;
	ngd_ev_tick(m, now);
}

bool ngd_ev_tick(struct ngd_ev *m, u64 now)
{
	bool active = m->opt.subscribed &&
		      (servo_derived(m) || (m->servo_ticks && now - m->servo_last_ms < NGD_EV_SERVO_ACTIVE_MS));
	if (active == m->servo_active) return false;
	m->servo_active = active;
	m->dirty = true;
	return true;
}

/* ======================================================================================== the Rx dip */
bool ngd_ev_rx_dip(struct ngd_ev *m, const struct ngd_live_ring *R, u32 c_rx, u32 c_state)
{
	u64 sum = 0, t_now, last_out = 0;
	u32 cnt = 0, cur = 0;
	bool have_out = false, cur_ok = false;
	if (!R || !R->t || !R->v || R->n < 2u || c_rx >= R->ncol || c_state >= R->ncol) return false;
	t_now = R->t[ngd_live_slot(R, R->n - 1u)];
	if (t_now == NGD_LIVE_T_TORN) return false;
	for (u32 k = 0; k < R->n; k++) {               /* oldest first: "after the newest sample that was not in service" */
		u32 s = ngd_live_slot(R, k);
		u64 t = R->t[s];
		const s32 *v = R->v + (size_t)s * R->ncol;
		s32 rx = v[c_rx], st = v[c_state];
		bool settled;
		if (t == NGD_LIVE_T_TORN || t > t_now) continue;   /* a torn record (a daemon killed mid-write): not a sample */
		if (st != 5 || rx == NGD_LIVE_NULL || rx <= 0) {
			last_out = t;
			have_out = true;
			continue;
		}
		settled = !have_out || t - last_out >= NGD_DIP_SETTLE_MS;
		if (k == R->n - 1u) {                      /* the reading judged */
			cur_ok = settled;
			cur = (u32)rx;
		} else if (settled && t_now - t <= NGD_DIP_WINDOW_MS) {
			sum += (u32)rx;
			cnt++;
		}
	}
	if (!cur_ok || cnt < NGD_DIP_MIN_SAMPLES) return false;
	{
		u64 mean = sum / cnt;
		const struct ngd_ev_dip *prev = NEWEST(m, dip, dip_n, NGD_DIP_N);
		struct ngd_ev_dip *e;
		if ((u64)cur * 10000u >= mean * NGD_DIP_RATIO_X10000) return false;
		if (prev && t_now - prev->t_ms < NGD_DIP_GAP_MS) return false;
		e = PUSH(m, dip, dip_n, NGD_DIP_N);
		memset(e, 0, sizeof *e);
		e->t_ms = t_now;
		e->rx_nw = cur;
		e->mean_nw = (u32)mean;
		e->samples = cnt;
		m->dirty = true;                           /* a new ring entry: material */
		return true;
	}
}

/* ======================================================================================== events.json */
static void key(strbuf *sb, const char *k, bool comma)
{
	if (comma) sb_putc(sb, ',');
	omng_json_key(sb, k);
}

static void ku(strbuf *sb, const char *k, u32 v) { key(sb, k, true); sb_putu(sb, v); }
static void ku64(strbuf *sb, const char *k, u64 v, bool comma) { key(sb, k, comma); sb_putu64(sb, v); }
static void kb(strbuf *sb, const char *k, bool v) { key(sb, k, true); omng_json_bool(sb, v); }
static void ks(strbuf *sb, const char *k, const char *v) { key(sb, k, true); omng_json_str(sb, v); }
static void kun(strbuf *sb, const char *k, bool has, u32 v)
{
	key(sb, k, true);
	if (has) sb_putu(sb, v);
	else sb_puts(sb, "null");
}
static void ku64n(strbuf *sb, const char *k, bool has, u64 v)
{
	key(sb, k, true);
	if (has) sb_putu64(sb, v);
	else sb_puts(sb, "null");
}

static void dev_common(strbuf *sb, const struct ngd_ev_dev *d, u32 nids)
{
	sb_puts(sb, "{\"subscribed\":");
	omng_json_bool(sb, d->subscribed);
	key(sb, "error", true);
	if (d->has_error) sb_printf(sb, "%d", (int)d->error);
	else sb_puts(sb, "null");
	ku64n(sb, "since_ms", d->subscribed, d->since_ms);
	ku(sb, "events", d->events);
	ku(sb, "malformed", d->malformed);
	ku(sb, "unknown", d->unknown);
	key(sb, "by_id", true);
	sb_putc(sb, '[');
	for (u32 i = 0; i < nids; i++) sb_printf(sb, i ? ",%u" : "%u", d->by_id[i]);
	sb_putc(sb, ']');
}

/* ring iteration, newest first: k = 0 .. min(n, N)-1 -> index (n-1-k) % N */
#define RING_FOR(m, n, N, k, idx) for (u32 k = 0, idx; k < ((m)->n < (N) ? (m)->n : (N)) && ((idx = ((m)->n - 1u - k) % (N)), 1); k++)

static void credential(strbuf *sb, const struct ngd_ev_pl *e)
{
	char txt[4u * NGD_EV_CRED + 1u], hx[2u * NGD_EV_CRED + 1u];
	u32 n = e->cred_len <= NGD_EV_CRED ? e->cred_len : NGD_EV_CRED;
	key(sb, "credential", true);
	if (!e->secret || e->cred_kind == NGD_CRED_NONE) {
		sb_puts(sb, "null");
		return;
	}
	for (u32 i = 0; i < n; i++) snprintf(hx + 2u * i, 3, "%02x", e->cred[i]);
	hx[2u * n] = 0;
	txt[ngd_attr_text(e->cred, n, txt)] = 0;
	sb_putc(sb, '{');
	key(sb, "secret", false);
	sb_puts(sb, "true");
	ks(sb, "kind", e->cred_kind == NGD_CRED_PASSWORD ? "password" : "key");
	ks(sb, "hex", hx);
	ks(sb, "text", txt);
	sb_putc(sb, '}');
}

static void ident(strbuf *sb, const struct ngd_ev_pl *e)
{
	char txt[4u * NGD_EV_IDENT + 1u + 8u];
	key(sb, "ident", true);
	if (e->ident_kind == NGD_IDENT_SN) {
		u32 n = ngd_attr_text(e->ident, 4, txt);   /* vendor id as text, then the vendor serial as 8 hex digits */
		snprintf(txt + n, sizeof txt - n, "%02X%02X%02X%02X", e->ident[4], e->ident[5], e->ident[6], e->ident[7]);
		omng_json_str(sb, txt);
	} else if (e->ident_kind == NGD_IDENT_TEXT) {
		ngd_attr_text(e->ident, e->ident_len <= NGD_EV_IDENT ? e->ident_len : NGD_EV_IDENT, txt);
		omng_json_str(sb, txt);
	} else {
		sb_puts(sb, "null");
	}
}

static u32 lost(u32 n, u32 cap) { return n > cap ? n - cap : 0; }

static void ploam_json(strbuf *sb, const struct ngd_ev_pl *e)
{
	sb_putc(sb, '{');
	ku64(sb, "mono_ms", e->t_ms, false);
	ku64(sb, "last_ms", e->last_ms, true);
	ku(sb, "count", e->count);
	ks(sb, "dir", e->dir == NGD_DIR_DS ? "ds" : "us");
	ku(sb, "id", e->id);
	ks(sb, "name", ngd_ploam_name(e->dir, e->id));
	kun(sb, "onu_id", e->has_onu, e->onu_id);
	kb(sb, "secret", e->secret);
	ks(sb, "info", e->info);
	ident(sb, e);
	credential(sb, e);
	sb_putc(sb, '}');
}

void ngd_ev_json_body(strbuf *sb, const struct ngd_ev *m, const char *version, s32 pid)
{
	omng_env_open(sb, NGD_EV_TOOL, version, pid);
	sb_puts(sb, ",\"" NGD_EV_TOOL "\":{\"onu\":");
	dev_common(sb, &m->onu, NGD_ONU_EV_IDS);
	kun(sb, "mask", m->onu.subscribed, m->onu.mask);
	kun(sb, "fifo_bytes", m->onu.subscribed, ngd_onu_fifo_bytes(m->onu.mask));
	ku(sb, "overflows", m->onu.overflows);
	ku(sb, "overflow_reads", m->onu.overflow_reads);
	sb_puts(sb, "},\"optic\":");
	dev_common(sb, &m->opt, NGD_OPT_EV_IDS);
	kun(sb, "fifo_bytes", m->opt.subscribed, NGD_OPT_FIFO_BYTES);
	ku(sb, "servo_ticks", m->servo_ticks);
	kb(sb, "servo_active", m->servo_active);
	kun(sb, "state", m->has_opt_state, m->opt_state);
	key(sb, "state_name", true);
	if (m->has_opt_state) omng_json_str(sb, ngd_optic_state_name(m->opt_state));
	else sb_puts(sb, "null");
	ku64n(sb, "state_ms", m->has_opt_state, m->opt_state_ms);
	kun(sb, "laser_age_s", m->has_laser_age, m->laser_age_s);
	key(sb, "tx_fault", true);
	if (m->has_tx_fault) omng_json_bool(sb, m->tx_fault != 0); else sb_puts(sb, "null");
	kun(sb, "tx_disable_pin", m->has_tx_disable, m->tx_disable);
	/* where state came from, and the seed's own fields */
	key(sb, "state_source", true);
	if (m->has_opt_state) omng_json_str(sb, m->opt_state_seeded ? "getter" : "event"); else sb_puts(sb, "null");
	kun(sb, "mode", m->has_opt_mode, m->opt_mode);
	kun(sb, "loop_mode", m->has_loop_mode, m->loop_mode);
	key(sb, "tx_disable_wired", true);
	if (m->has_pins) omng_json_bool(sb, m->pin_tx_disable != 0xffu); else sb_puts(sb, "null");
	key(sb, "tx_fault_wired", true);
	if (m->has_pins) omng_json_bool(sb, m->pin_tx_fault != 0xffu); else sb_puts(sb, "null");
	ku64n(sb, "seed_ms", m->has_seed, m->seed_ms);
	key(sb, "seed_error", true);
	if (m->has_seed && m->seed_err) sb_printf(sb, "%d", (int)m->seed_err); else sb_puts(sb, "null");
	sb_puts(sb, "},\"guard\":{\"running\":");
	omng_json_bool(sb, m->guard_running);
	ku(sb, "starts", m->guard_starts);
	ku(sb, "suspends", m->suspends);
	ku64(sb, "suspended_ms", m->suspended_ms, true);
	ku(sb, "overflow_trips", m->ovf_trips);
	kb(sb, "blocked", m->ovf_blocked);
	sb_puts(sb, "},\"daemon\":{");
	key(sb, "wakes", false);
	sb_putu(sb, m->dmn.wakes);
	{
		static const char *const dn[NGD_DOC_N] = { "ngd", "events" };
		for (u32 w = 0; w < 2; w++) {
			key(sb, w ? "writes" : "renders", true);
			sb_putc(sb, '{');
			for (u32 i = 0; i < NGD_DOC_N; i++) {
				key(sb, dn[i], i != 0);
				sb_putu(sb, w ? m->dmn.writes[i] : m->dmn.renders[i]);
			}
			sb_putc(sb, '}');
		}
	}
	ku(sb, "wake_last_ms", m->dmn.wake_last_ms);
	ku(sb, "wake_max_ms", m->dmn.wake_max_ms);
	key(sb, "wake_max_phase", true);
	if (m->dmn.wake_max_phase) omng_json_str(sb, m->dmn.wake_max_phase); else sb_puts(sb, "null");
	ku(sb, "wake_max_phase_ms", m->dmn.wake_max_phase_ms);
	ku64n(sb, "wake_max_at_ms", m->dmn.wake_max_phase != NULL, m->dmn.wake_max_at_ms);
	ku(sb, "wake_slow", m->dmn.wake_slow);
	/* the PLOAM state as the newest timeline entry says */
	sb_puts(sb, "},\"ploam_state\":");
	{
		const struct ngd_ev_tl *t = NEWEST(m, tl, tl_n, NGD_EV_TL_N);
		sb_puts(sb, "{\"current\":");
		if (t) sb_putu(sb, t->state); else sb_puts(sb, "null");
		kun(sb, "previous", t != NULL, t ? t->prev : 0);
		ku64n(sb, "since_ms", t != NULL, t ? t->t_ms : 0);
		sb_putc(sb, '}');
	}
	sb_puts(sb, ",\"gtc\":");
	if (!m->gtc.valid) {
		sb_puts(sb, "null");
	} else {                                           /* struct gtc_status, word by word */
		const u32 *w = m->gtc.w;
		sb_putc(sb, '{');
		ku64(sb, "mono_ms", m->gtc.t_ms, false);
		kb(sb, "ds_fec", w[0] != 0);
		kb(sb, "us_fec", w[1] != 0);
		ku(sb, "ploam_waiting", w[2]);
		ku(sb, "ploam_overflow", w[3]);
		ku(sb, "ds_state", w[4]);
		ku(sb, "ds_sf_state", w[5]);
		kb(sb, "pee", w[6] != 0);
		ku(sb, "onu_id", w[7]);
		ku(sb, "ds_delay", w[8]);
		ku(sb, "response_time", w[9]);
		kb(sb, "start_offset", w[10] != 0);
		sb_putc(sb, '}');
	}
	sb_puts(sb, ",\"timeline\":[");
	RING_FOR(m, tl_n, NGD_EV_TL_N, k, i) {
		const struct ngd_ev_tl *e = &m->tl[i];
		if (k) sb_putc(sb, ',');
		sb_putc(sb, '{');
		ku64(sb, "mono_ms", e->t_ms, false);
		ku(sb, "state", e->state);
		ku(sb, "previous", e->prev);
		ku(sb, "elapsed_ms", e->elapsed);        /* the same value as driver_ms (the older name; both are written) */
		ks(sb, "source", e->initial ? "initial" : "event");
		ku(sb, "driver_ms", e->elapsed);
		{
			u64 dm = 0;
			bool ok = ngd_ev_driver_mono(e->elapsed, e->t_ms, &dm);
			ku64n(sb, "driver_mono_ms", ok, dm);
		}
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"ploam\":[");
	RING_FOR(m, pl_n, NGD_EV_PL_N, k, i) {
		if (k) sb_putc(sb, ',');
		ploam_json(sb, &m->pl[i]);
	}
	sb_puts(sb, "],\"ploam_kept\":[");
	RING_FOR(m, plk_n, NGD_EV_PLK_N, k, i) {
		if (k) sb_putc(sb, ',');
		ploam_json(sb, &m->plk[i]);
	}
	sb_puts(sb, "],\"alarms\":[");
	RING_FOR(m, al_n, NGD_EV_AL_N, k, i) {
		const struct ngd_ev_al *e = &m->al[i];
		if (k) sb_putc(sb, ',');
		sb_putc(sb, '{');
		ku64(sb, "mono_ms", e->t_ms, false);
		ks(sb, "source", e->source == NGD_AL_ONU ? "onu" : "optic");
		ks(sb, "kind", e->kind == NGD_ALK_ALARM ? "alarm" : e->kind == NGD_ALK_TX_FAULT ? "tx_fault" : "tx_disable_pin");
		ku(sb, "code", e->code);
		ks(sb, "name", ngd_alarm_name(e->source, e->kind, e->code));
		kb(sb, "set", e->set);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"link\":[");
	RING_FOR(m, lk_n, NGD_EV_LK_N, k, i) {
		const struct ngd_ev_lk *e = &m->lk[i];
		if (k) sb_putc(sb, ',');
		sb_putc(sb, '{');
		ku64(sb, "mono_ms", e->t_ms, false);
		ks(sb, "kind", ngd_link_kind_name(e->kind));
		kun(sb, "port", e->has & NGD_LK_HAS_PORT, e->port);
		kun(sb, "index", e->has & NGD_LK_HAS_INDEX, e->index);
		kun(sb, "old", e->has & NGD_LK_HAS_OLDNEW, e->old);
		kun(sb, "new", e->has & (NGD_LK_HAS_OLDNEW | NGD_LK_HAS_NEW), e->nw);
		kun(sb, "speed", e->has & NGD_LK_HAS_SPEED, e->speed);
		kun(sb, "duplex", e->has & NGD_LK_HAS_SPEED, e->duplex);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"optic_states\":[");
	RING_FOR(m, os_n, NGD_EV_OS_N, k, i) {
		const struct ngd_ev_os *e = &m->os[i];
		if (k) sb_putc(sb, ',');
		sb_putc(sb, '{');
		ku64(sb, "mono_ms", e->t_ms, false);
		ku(sb, "state", e->state);
		ks(sb, "name", ngd_optic_state_name(e->state));
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"gaps\":[");             /* the windows a device's events were not read, newest first */
	RING_FOR(m, gap_n, NGD_EV_GAP_N, k, i) {
		static const char *const cause[] = { "overflow", "stall", "unsubscribed" };
		const struct ngd_ev_gap *g = &m->gap[i];
		if (k) sb_putc(sb, ',');
		sb_putc(sb, '{');
		key(sb, "device", false);
		omng_json_str(sb, g->dev == 0 ? "onu" : "optic");
		key(sb, "cause", true);
		omng_json_str(sb, g->cause < ARRAY_LEN(cause) ? cause[g->cause] : "unknown");
		ku64(sb, "from_ms", g->from_ms, true);
		ku64n(sb, "to_ms", !g->open, g->to_ms);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"rx_dips\":[");          /* the received light more than 1.5 dB under its mean, newest first */
	RING_FOR(m, dip_n, NGD_DIP_N, k, i) {
		const struct ngd_ev_dip *e = &m->dip[i];
		if (k) sb_putc(sb, ',');
		sb_putc(sb, '{');
		ku64(sb, "mono_ms", e->t_ms, false);
		ku(sb, "rx_nw", e->rx_nw);
		ku(sb, "mean_nw", e->mean_nw);
		ku(sb, "samples", e->samples);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"lost\":{");
	key(sb, "timeline", false); sb_putu(sb, lost(m->tl_n, NGD_EV_TL_N));
	ku(sb, "ploam", lost(m->pl_n, NGD_EV_PL_N));
	ku(sb, "alarms", lost(m->al_n, NGD_EV_AL_N));
	ku(sb, "link", lost(m->lk_n, NGD_EV_LK_N));
	ku(sb, "optic_states", lost(m->os_n, NGD_EV_OS_N));
	ku(sb, "ploam_kept", lost(m->plk_n, NGD_EV_PLK_N));
	ku(sb, "gaps", lost(m->gap_n, NGD_EV_GAP_N));
	ku(sb, "rx_dips", lost(m->dip_n, NGD_DIP_N));
	sb_puts(sb, "}}");
}
