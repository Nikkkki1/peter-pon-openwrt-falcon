/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_pm.h"
#include "omcid_equip.h"   /* omci_api_sync_time (one copy) */
#include "omcid_alarm.h"   /* omcid_notify_extended: the notification-format latch */
#include "omcid_pool.h"     /* the PM contexts past the static part */
#include "omcid_persona.h"
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>

/* ====================================================================================== attribute tables (DATA)
 * src/omcid/me_desc/omcid751_me.json: {number, size} and R/W ('S' = set-by-create -> sbc_mask); offset = cumulative size. */
#define A(n, sz, off, w, nm) { (n), (sz), (off), 1, (w), (nm) }
static const struct me_attr eth_pmhd_attrs[] = {   /* 24 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"),
	A(3, 4, 3, 0, "FCS errors"), A(4, 4, 7, 0, "Excessive collision counter"), A(5, 4, 11, 0, "Late collision counter"),
	A(6, 4, 15, 0, "Frames too long"), A(7, 4, 19, 0, "Buffer overflows on receive"), A(8, 4, 23, 0, "Buffer overflows on transmit"),
	A(9, 4, 27, 0, "Single collision frame counter"), A(10, 4, 31, 0, "Multiple collisions frame counter"), A(11, 4, 35, 0, "SQE counter"),
	A(12, 4, 39, 0, "Deferred transmission counter"), A(13, 4, 43, 0, "Internal MAC transmit error counter"), A(14, 4, 47, 0, "Carrier sense error counter"),
	A(15, 4, 51, 0, "Alignment error counter"), A(16, 4, 55, 0, "Internal MAC receive error counter"),
};
static const struct me_attr eth_pmhd2_attrs[] = {   /* 89 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "PPPoE filtered frame counter"),
};
static const struct me_attr eth_pmhd3_attrs[] = {   /* 296 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"),
	A(3, 4, 3, 0, "Drop events"), A(4, 4, 7, 0, "Octets"), A(5, 4, 11, 0, "Packets"), A(6, 4, 15, 0, "Broadcast packets"),
	A(7, 4, 19, 0, "Multicast packets"), A(8, 4, 23, 0, "Undersize packets"), A(9, 4, 27, 0, "Fragments"),
	A(10, 4, 31, 0, "Jabbers"), A(11, 4, 35, 0, "Packets 64 octets"), A(12, 4, 39, 0, "Packets 65 to 127 octets"),
	A(13, 4, 43, 0, "Packets 128 to 255 octets"), A(14, 4, 47, 0, "Packets 256 to 511 octets"),
	A(15, 4, 51, 0, "Packets 512 to 1023 octets"), A(16, 4, 55, 0, "Packets 1024 to 1518 octets"),
};
static const struct me_attr bridge_pmhd_attrs[] = {   /* 51 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Bridge learning entry discard count"),
};
static const struct me_attr bp_pmhd_attrs[] = {   /* 52 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Forwarded frame counter"),
	A(4, 4, 7, 0, "Delay exceeded discard counter"), A(5, 4, 11, 0, "MTU exceeded discard counter"), A(6, 4, 15, 0, "Received frame counter"),
	A(7, 4, 19, 0, "Received and discarded counter"),
};
static const struct me_attr gem_pmhd_attrs[] = {   /* 267 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Lost packets"),
	A(4, 4, 7, 0, "Misinserted packets"), A(5, 5, 11, 0, "Received packets"), A(6, 5, 16, 0, "Received blocks"),
	A(7, 5, 21, 0, "Transmitted blocks"), A(8, 4, 26, 0, "Impaired blocks"),
};
static const struct me_attr gal_pmhd_attrs[] = {   /* 276 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Discarded frames"),
};
static const struct me_attr fec_pmhd_attrs[] = {   /* 312 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Corrected bytes"),
	A(4, 4, 7, 0, "Corrected code words"), A(5, 4, 11, 0, "Uncorrectable code words"), A(6, 4, 15, 0, "Total code words"),
	A(7, 2, 19, 0, "FEC seconds"),
};
#define EFR_ATTRS(nm3, nm6, nm7, nm8, nm9, nm10) \
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Drop events"), \
	A(4, 4, 7, 0, "Octets"), A(5, 4, 11, 0, "Packets"), A(6, 4, 15, 0, nm6), A(7, 4, 19, 0, nm7), A(8, 4, 23, 0, nm8), \
	A(9, 4, 27, 0, nm9), A(10, 4, 31, 0, nm10), A(11, 4, 35, 0, "Packets 64 octets"), \
	A(12, 4, 39, 0, "Packets 65 to 127 octets"), A(13, 4, 43, 0, "Packets 128 to 255 octets"), \
	A(14, 4, 47, 0, "Packets 256 to 511 octets"), A(15, 4, 51, 0, "Packets 512 to 1023 octets"), \
	A(16, 4, 55, 0, "Packets 1024 to 1518 octets")
static const struct me_attr efr_ds_attrs[] = {   /* 321 */
	EFR_ATTRS("Drop events", "Broadcast packets", "Multicast packets", "CRC errored packets", "Undersize packets",
		  "Oversize packets"),
};
static const struct me_attr efr_us_attrs[] = {   /* 322 */
	EFR_ATTRS("Drop events", "Broadcast packets", "Multicast packets", "CRC errored packets", "Undersize packets",
		  "Oversize packets"),
};
#define EXT_ATTRS(sz) \
	A(1, 1, 0, 0, "Interval end time"), A(2, 16, 1, 1, "Control block"), \
	A(3, sz, 17, 0, "Drop events"), A(4, sz, 17 + (sz), 0, "Octets"), A(5, sz, 17 + 2 * (sz), 0, "Frames"), \
	A(6, sz, 17 + 3 * (sz), 0, "Broadcast frames"), A(7, sz, 17 + 4 * (sz), 0, "Multicast frames"), \
	A(8, sz, 17 + 5 * (sz), 0, "CRC errored frames"), A(9, sz, 17 + 6 * (sz), 0, "Undersize frames"), \
	A(10, sz, 17 + 7 * (sz), 0, "Oversize frames"), A(11, sz, 17 + 8 * (sz), 0, "Frames 64 octets"), \
	A(12, sz, 17 + 9 * (sz), 0, "Frames 65 to 127 octets"), A(13, sz, 17 + 10 * (sz), 0, "Frames 128 to 255 octets"), \
	A(14, sz, 17 + 11 * (sz), 0, "Frames 256 to 511 octets"), A(15, sz, 17 + 12 * (sz), 0, "Frames 512 to 1023 octets"), \
	A(16, sz, 17 + 13 * (sz), 0, "Frames 1024 to 1518 octets")
static const struct me_attr ext_pmhd_attrs[] = { EXT_ATTRS(4) };     /* 334 */
static const struct me_attr ext_pmhd64_attrs[] = { EXT_ATTRS(8) };   /* 425 */
static const struct me_attr ctp_pmhd_attrs[] = {
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Transmitted GEM frames"),
	A(4, 4, 7, 0, "Received GEM frames"), A(5, 8, 11, 0, "Received payload bytes"),
	A(6, 8, 19, 0, "Transmitted payload bytes"), A(7, 4, 27, 0, "Encryption key errors"),
};
static const struct me_attr energy_pmhd_attrs[] = {   /* 343 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Doze time"),
	A(4, 4, 7, 0, "Cyclic sleep time"), A(5, 4, 11, 0, "Energy consumed"),
};
static const struct me_attr iphost_mon_attrs[] = {   /* 135 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "ICMP errors"),
	A(4, 4, 7, 0, "DNS errors"), A(5, 2, 11, 0, "DHCP timeouts"), A(6, 2, 13, 0, "IP address conflict"),
	A(7, 2, 15, 0, "Out of memory"), A(8, 2, 17, 0, "Internal error"),
};
static const struct me_attr thr1_attrs[] = {   /* 273 */
	A(1, 4, 0, 1, "Threshold value 1"), A(2, 4, 4, 1, "Threshold value 2"), A(3, 4, 8, 1, "Threshold value 3"),
	A(4, 4, 12, 1, "Threshold value 4"), A(5, 4, 16, 1, "Threshold value 5"), A(6, 4, 20, 1, "Threshold value 6"),
	A(7, 4, 24, 1, "Threshold value 7"),
};
static const struct me_attr thr2_attrs[] = {   /* 274 */
	A(1, 4, 0, 1, "Threshold value 8"), A(2, 4, 4, 1, "Threshold value 9"), A(3, 4, 8, 1, "Threshold value 10"),
	A(4, 4, 12, 1, "Threshold value 11"), A(5, 4, 16, 1, "Threshold value 12"), A(6, 4, 20, 1, "Threshold value 13"),
	A(7, 4, 24, 1, "Threshold value 14"),
};
#undef A

struct pm_tca { u8 tca, attr, thr; };
static const struct pm_tca tca_ext[] = { { 0, 3, 1 }, { 1, 8, 2 }, { 2, 9, 3 }, { 3, 10, 4 } };
static const struct pm_tca tca_iphost[] = { { 1, 3, 1 }, { 2, 4, 2 }, { 3, 5, 3 }, { 4, 6, 4 }, { 5, 7, 5 }, { 6, 8, 6 } };
/* ============================================================================================ the PM state */
#define PM_SLOTS     128u
#define PM_DATA_MAX  132u   /* the widest PM ME: 425 = 1 + 16 + 14 x 8 = 129 B */
#define PM_THR_NUM    15u
#define PM_BITMAP     28u
struct pm_slot {
	bool used;               /* slots 0 .. nslot-1 (the pool's held flag) */
	u16 cls, inst;
	u8 hist[PM_DATA_MAX];
	u8 abs[PM_DATA_MAX];     /* INTERNAL: the last absolute driver snapshot (pm->interval[2]) */
	u32 thr[PM_THR_NUM];     /* INTERNAL: the thresholds default_me_thr_set copies */
	u8 ctrl[16];
	u8 tca[PM_BITMAP];
};
static struct {
	u8 iet;
	u32 acc_ms;              /* the PM thread's millisecond accumulator */
	u8 ev_cnt;               /* the omci_api interval counter the driver event reports */
	u32 nslot;
	struct pm_slot slot[PM_SLOTS];   /* the static part; slot i of the pool below (pm_slots) */
	omcid_pm_notify_fn notify;
	void *nuser;
	bool ext_fmt;
	omcid_pm_iphost_fn iph;
	void *iuser;
} pm;

/* ------------------------------------------------------------------------------------------------- byte helpers */
static u64 rdn(const u8 *p, u8 n)
{
	u64 v = 0;
	for (u8 i = 0; i < n; i++)
		v = v << 8 | p[i];
	return v;
}
static void wrn(u8 *p, u8 n, u64 v)
{
	for (int i = n - 1; i >= 0; i--) {
		p[i] = (u8)v;
		v >>= 8;
	}
}

static const struct me_attr *attr_of(const struct me_class *cls, u8 n)
{
	if (!cls)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

static bool is_internal(u16 cls) { return cls == PM_CLS_IPHOST_MON || cls == PM_CLS_EXT_PMHD || cls == PM_CLS_EXT_PMHD64; }
static bool is_ext(u16 cls) { return cls == PM_CLS_EXT_PMHD || cls == PM_CLS_EXT_PMHD64; }
static bool is_thr(u16 cls) { return cls == PM_CLS_THR1 || cls == PM_CLS_THR2; }

static struct omcid_pool pm_slots = OMCID_POOL_OVER(pm.slot, struct pm_slot, used, "PM: an ME's context");
static struct pm_slot *slot_at(u32 i) { return omcid_pool_at(&pm_slots, i); }

static struct pm_slot *slot_of(const struct me *me)
{
	for (u32 i = 0; i < pm.nslot; i++)
		if (slot_at(i)->cls == me->class_id && slot_at(i)->inst == me->instance)
			return slot_at(i);
	return NULL;
}

static struct pm_slot *slot_new(const struct me *me)
{
	struct pm_slot *s;
	if (pm.nslot >= omcid_pool_cap(&pm_slots) && omcid_pool_grow(&pm_slots) != 0)
		return NULL;
	s = slot_at(pm.nslot++);
	memset(s, 0, sizeof *s);
	s->used = true;
	s->cls = me->class_id;
	s->inst = me->instance;
	return s;
}

static void slot_free(const struct me *me)
{
	for (u32 i = 0; i < pm.nslot; i++) {
		if (slot_at(i)->cls != me->class_id || slot_at(i)->inst != me->instance)
			continue;
		for (u32 j = i + 1; j < pm.nslot; j++)
			*slot_at(j - 1) = *slot_at(j);
		pm.nslot--;
		slot_at(pm.nslot)->used = false;
		return;
	}
}

static bool fifteen_min(const struct pm_slot *s)
{
	return !s || !is_ext(s->cls) || !(get_be16(s->ctrl + 10) & 1u);
}

/* the Threshold data 1/2 id this ME points at (attribute 2; for 334/425 the first two control-block bytes — the same bytes) */
static u16 thr_id(const struct me *me) { return get_be16(me->data + 1); }

/* ============================================================================================ TCA outbound */
void omcid_pm_set_notify(omcid_pm_notify_fn fn, void *user, bool extended)
{
	pm.notify = fn;
	pm.nuser = user;
	pm.ext_fmt = extended;
}

void omcid_pm_set_iphost_source(omcid_pm_iphost_fn fn, void *user)
{
	pm.iph = fn;
	pm.iuser = user;
}

static const char *line_end(const char *p)
{
	const char *e = strchr(p, '\n');
	return e ? e : p + strlen(p);
}

/* the next blank-separated token of [*p, e): its start and length (0 = none left) */
static u32 next_tok(const char **p, const char *e, const char **tok)
{
	const char *s = *p;
	while (s < e && (*s == ' ' || *s == '\t'))
		s++;
	*tok = s;
	while (s < e && *s != ' ' && *s != '\t')
		s++;
	*p = s;
	return (u32)(s - *tok);
}

int omcid_pm_proc_counter(const char *text, const char *prefix, const char *name, u32 *out)
{
	const char *p = text, *hdr = NULL, *hdr_e = NULL;
	size_t pl = strlen(prefix), nl = strlen(name);
	*out = 0;
	while (p && *p) {
		const char *e = line_end(p), *q, *t;
		u32 n, k = 0, want;
		bool found = false;
		if ((size_t)(e - p) < pl || memcmp(p, prefix, pl) != 0) {
			p = *e ? e + 1 : e;
			continue;
		}
		if (!hdr) {
			hdr = p + pl;
			hdr_e = e;
			p = *e ? e + 1 : e;
			continue;
		}
		for (q = hdr; (n = next_tok(&q, hdr_e, &t)) != 0; k++)
			if (n == nl && memcmp(t, name, nl) == 0) {
				found = true;
				break;
			}
		if (!found)
			return 1;
		want = k;
		q = p + pl;
		for (k = 0; k <= want; k++)
			if ((n = next_tok(&q, e, &t)) == 0)
				return -1;
		{
			u64 v = 0;
			for (u32 i = 0; i < n; i++) {
				if (t[i] < '0' || t[i] > '9')
					return -1;
				v = v * 10u + (u64)(t[i] - '0');
				if (v > 0xffffffffull)
					v = 0xffffffffull;   /* the kernel prints unsigned long: 32 bits here */
			}
			*out = (u32)v;
		}
		return 0;
	}
	return 1;
}

static char iph_text[8192];

int omcid_pm_iphost_proc(u16 iphost_me, u32 out[6], void *user)
{
	const struct omcid_pm_iphost_files *f = user;
	(void)iphost_me;
	memset(out, 0, 6 * sizeof *out);
	if (!f || !f->read)
		return -1;
	if (f->read("/proc/net/snmp", iph_text, sizeof iph_text, f->user) < 0 ||
	    omcid_pm_proc_counter(iph_text, "Icmp:", "InErrors", &out[0]) < 0)
		return -1;
	if (f->read("/proc/net/netstat", iph_text, sizeof iph_text, f->user) < 0 ||
	    omcid_pm_proc_counter(iph_text, "TcpExt:", "TCPAbortOnMemory", &out[4]) < 0)
		return -1;
	return 0;
}

u8 omcid_pm_interval_end_time(void) { return pm.iet; }

int omcid_pm_tca_frame(u8 *buf, u32 cap, bool extended, u16 class_id, u16 instance, const u8 bitmap[PM_BITMAP])
{
	struct omci_rsp r;
	u32 len = 0;
	int rc;
	memset(&r, 0, sizeof r);
	r.tci = 0;
	r.mt = 0x10u;
	r.dev_id = extended ? OMCI_DEV_EXTENDED : OMCI_DEV_BASELINE;
	r.extended = extended;
	r.class_id = class_id;
	r.instance = instance;
	memcpy(r.content, bitmap, PM_BITMAP);
	r.clen = extended ? PM_BITMAP + 1u : OMCI_BASELINE_CONTENT;   /* + seq 0; baseline: 3 zero bytes + seq 0 */
	rc = omci_rsp_finalize(&r, buf, cap, &len);
	return rc != 0 ? rc : (int)len;
}

static int tca_send(struct omci_ctx *ctx, const struct me *me, const u8 bitmap[PM_BITMAP])
{
	u8 f[64];
	int n = omcid_pm_tca_frame(f, sizeof f, pm.ext_fmt || omcid_notify_extended(), me->class_id, me->instance, bitmap);
	if (n < 0)
		return n;
	return pm.notify ? pm.notify(ctx, f, (u32)n, pm.nuser) : 0;
}

static bool bitmap_empty(const u8 *b)
{
	for (u32 i = 0; i < PM_BITMAP; i++)
		if (b[i])
			return false;
	return true;
}

static int tca_set(struct omci_ctx *ctx, struct pm_slot *s, const struct me *me, u8 num, bool active)
{
	u8 bm[PM_BITMAP];
	u8 bit = (u8)(1u << (7u - (num & 7u)));
	bool cur;
	if (num >= PM_BITMAP * 8u)
		return -2;   /* DATA: alarm_set returns -2 (BOUNDS) for an alarm >= 224 */
	cur = (s->tca[num >> 3] & bit) != 0;
	int rc;
	if (cur == active)
		return 0;
	memset(bm, 0, sizeof bm);
	bm[num >> 3] = bit;
	rc = tca_send(ctx, me, bm);
	if (rc != 0)
		return rc;
	if (active)
		s->tca[num >> 3] |= bit;
	else
		s->tca[num >> 3] &= (u8)~bit;
	return 0;
}

#define PM_ERR_DRV (-13)
#define PM_ERR_NOT_FOUND (-11)
#define PM_ERR_INVALID (-14)

static int fetch_gpix(struct omci_ctx *ctx, struct mib *mib, u16 ctp_inst, u32 *gpix)
{
	(void)mib;
	return omci_pm_gemctp_gpix(ctx, ctp_inst, gpix) == 0 ? 0 : PM_ERR_DRV;
}

static int me_attr_u(struct mib *mib, u16 cls, u16 inst, u8 n, u32 *v)
{
	const struct me *m = mib_me_find(mib, cls, inst);
	const struct me_attr *a;
	if (!m)
		return PM_ERR_NOT_FOUND;
	a = attr_of(m->cls, n);
	if (!a)
		return PM_ERR_INVALID;
	*v = (u32)rdn(m->data + a->offset, a->size);
	return 0;
}

static const char *const PMSRC_WORD[OMCID_PMSRC__N] = { NULL, "gem.rx_frames.sum", "gem.tx_frames.sum" };

const char *omcid_pm_source_word(u8 id) { return id < OMCID_PMSRC__N ? PMSRC_WORD[id] : NULL; }

/* each attribute with a source reads the sum over every GEM port network CTP with a GEM port (its map entry; one not mapped yet
 * carries no traffic, as a port that sent MecMgr no indication adds nothing), at its width */
static int persona_fetch(struct omci_ctx *ctx, struct mib *mib, struct me *me, bool curr, u8 *data)
{
	const struct omcid_lib_class *lc = omcid_persona_lib_of(me->cls);
	u64 sum[OMCID_PMSRC__N] = { 0 };
	bool need = false;
	if (!lc || !lc->pm)
		return 0;
	for (u8 n = 1; n <= 16; n++)
		need |= lc->src[n - 1] != OMCID_PMSRC_NONE;
	for (struct me *g = need ? mib_me_next(mib, 268, NULL) : NULL; g; g = mib_me_next(mib, 268, g)) {
		u32 gpix, lost = 0;
		u64 txf = 0, rxf = 0, rxb = 0, txb = 0;
		if (omci_pm_gemctp_gpix(ctx, g->instance, &gpix) != 0)
			continue;
		if (omci_api_gem_port_pmhd_cnt_get(ctx, gpix, false, curr, &txf, &rxf, &rxb, &txb, &lost) != 0)
			return PM_ERR_DRV;
		sum[OMCID_PMSRC_GEM_RXF_SUM] += rxf;
		sum[OMCID_PMSRC_GEM_TXF_SUM] += txf;
	}
	for (u8 n = 3; n <= 16; n++) {
		const struct me_attr *a = attr_of(me->cls, n);
		u8 s = lc->src[n - 1];
		if (a && s)
			wrn(data + a->offset, a->size, sum[s] & (a->size >= 8 ? ~0ull : ((1ull << (8u * a->size)) - 1u)));
	}
	return 0;
}

static int counters_fetch(struct omci_ctx *ctx, struct mib *mib, struct me *me, bool curr, u8 *data, struct pm_slot *s)
{
	u64 o[14];
	u16 id = me->instance;
	int rc = 0;
	switch (me->class_id) {
	case PM_CLS_ETH_PMHD:
	case PM_CLS_ETH_PMHD3:
	case PM_CLS_EFR_DS:
	case PM_CLS_EFR_US:
		rc = me->class_id == PM_CLS_ETH_PMHD ? omci_api_ethernet_pmhd_cnt_get(ctx, id, curr, false, o) :
		     me->class_id == PM_CLS_ETH_PMHD3 ? omci_api_ethernet_pmhd3_cnt_get(ctx, id, curr, false, o) :
		     me->class_id == PM_CLS_EFR_DS ? omci_api_ethernet_ds_pmhd_cnt_get(ctx, id, curr, false, o) :
		     omci_api_ethernet_us_pmhd_cnt_get(ctx, id, curr, false, o);
		if (rc != 0)
			return PM_ERR_DRV;
		for (u32 k = 0; k < 14u; k++)
			set_be32(data + 3 + 4 * k, (u32)o[k]);
		return 0;
	case PM_CLS_ETH_PMHD2:
		if (omci_api_ethernet_pmhd2_cnt_get(ctx, id, curr, false, &o[0]) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, (u32)o[0]);
		return 0;
	case PM_CLS_BRIDGE_PMHD: {
		u32 v = 0;
		if (omci_api_mac_bridge_pmhd_cnt_get(ctx, id, false, curr, &v) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, v);
		return 0;
	}
	case PM_CLS_BP_PMHD: {
		u64 fwd, delay, recv, rdisc, mtu = 0;
		u32 tp_type, tp_ptr;
		if (omci_api_mac_bridge_port_pmhd_cnt_get(ctx, id, curr, false, &fwd, &delay, &recv, &rdisc) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, (u32)fwd);
		set_be32(data + 7, (u32)delay);
		set_be32(data + 15, (u32)recv);
		set_be32(data + 19, (u32)rdisc);
		rc = me_attr_u(mib, 47, id, 3, &tp_type);
		if (rc != 0)
			return rc;
		if (tp_type != 1u) {
			set_be32(data + 11, 0);
			return 0;
		}
		rc = me_attr_u(mib, 47, id, 4, &tp_ptr);
		if (rc != 0)
			return rc;
		if (omci_api_mac_bridge_port_eth_pmhd_mtu_exceeded_discard_cnt_get(ctx, (u16)tp_ptr, curr, false, &mtu) != 0)
			return PM_ERR_DRV;
		set_be32(data + 11, (u32)mtu);
		return 0;
	}
	case PM_CLS_GEM_PMHD: {
		u32 gpix, lost = 0;
		u64 rxf = 0, rxb = 0, txb = 0;
		set_be32(data + 7, 0);
		set_be32(data + 26, 0);
		if (fetch_gpix(ctx, mib, id, &gpix) != 0 ||
		    omci_api_gem_port_pmhd_cnt_get(ctx, gpix, false, curr, NULL, &rxf, &rxb, &txb, &lost) != 0)
			return PM_ERR_DRV;
		wrn(data + 11, 5, rxf);
		wrn(data + 16, 5, rxb);
		wrn(data + 21, 5, txb);
		set_be32(data + 3, lost);
		return 0;
	}
	case PM_CLS_CTP_PMHD: {
		u32 gpix;
		u64 txf, rxf, rxb, txb;
		if (fetch_gpix(ctx, mib, id, &gpix) != 0 ||
		    omci_api_gem_port_pmhd_cnt_get(ctx, gpix, false, curr, &txf, &rxf, &rxb, &txb, NULL) != 0)
			return PM_ERR_DRV;
		wrn(data + 11, 8, rxb);
		wrn(data + 19, 8, txb);
		set_be32(data + 3, (u32)txf);
		set_be32(data + 7, (u32)rxf);
		set_be32(data + 27, 0);
		return 0;
	}
	case PM_CLS_GAL_PMHD:
		if (omci_api_gal_ethernet_pmhd_cnt_get(ctx, id, curr, false, &o[0]) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, (u32)o[0]);
		return 0;
	case PM_CLS_FEC_PMHD: {
		u32 f[4] = { 0, 0, 0, 0 };
		u16 secs = 0;
		rc = omci_api_fec_pmhd_cnt_get(ctx, id, false, curr, f, &secs);
		for (u32 k = 0; k < 4u; k++)
			set_be32(data + 3 + 4 * k, f[k]);
		set_be16(data + 19, secs);
		return rc != 0 ? PM_ERR_DRV : 0;
	}
	case PM_CLS_ENERGY_PMHD:
		if (omci_api_energy_consumption_pmhd_cnt_get(ctx, id, curr, false, &o[0], &o[1]) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, (u32)o[0]);
		set_be32(data + 7, (u32)o[1]);
		return 0;
	case PM_CLS_EXT_PMHD:
	case PM_CLS_EXT_PMHD64: {
		u8 sz = me->class_id == PM_CLS_EXT_PMHD ? 4 : 8;
		u8 dir = (get_be16(s->ctrl + 10) & 2u) ? 2 : 1;
		rc = omci_api_eth_ext_pmhd_total_cnt_get(ctx, get_be16(s->ctrl + 2), get_be16(s->ctrl + 4), dir, o);
		if (rc == PM_EXT_UNAVAILABLE)
			return 0;
		if (rc != 0)
			return PM_ERR_DRV;
		for (u32 k = 0; k < 14u; k++)
			wrn(data + 17 + sz * k, sz, o[k]);
		return 0;
	}
	case PM_CLS_IPHOST_MON: {
		u32 v[6] = { 0, 0, 0, 0, 0, 0 };
		if (!pm.iph || pm.iph(me->instance, v, pm.iuser) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, v[0]);
		set_be32(data + 7, v[1]);
		set_be16(data + 11, (u16)v[2]);
		set_be16(data + 13, (u16)v[3]);
		set_be16(data + 15, (u16)v[4]);
		set_be16(data + 17, (u16)v[5]);
		return 0;
	}
	default:
		return persona_fetch(ctx, mib, me, curr, data);
	}
}

static u64 wrap_max(u64 old)
{
	u32 hi = (u32)(old >> 32), lo = (u32)old;
	if (hi == 0) {
		if (lo < 0x100u)
			return 0xffull;
		if (lo < 0x10000u)
			return 0xffffull;
		if (lo <= 0xffffffu)
			return 0xffffffull;
		return 0xffffffffull;
	}
	if (hi < 0x100u)
		return 0xffffffffffull;
	if (hi < 0x10000u)
		return 0xffffffffffffull;
	if (hi <= 0xffffffu)
		return 0xffffffffffffffull;
	return ~0ull;
}

static u64 size_mask(u8 sz) { return sz >= 8 ? ~0ull : ((1ull << (8u * sz)) - 1u); }

static bool ext_disabled(u16 field, u32 n)
{
	return ((field >> n) & 1u) || ((field >> 14) & 1u);
}

static void tca_check(struct omci_ctx *ctx, struct pm_slot *s, struct me *me)
{
	const struct pm_tca *t = me->class_id == PM_CLS_IPHOST_MON ? tca_iphost : tca_ext;
	u32 n = me->class_id == PM_CLS_IPHOST_MON ? ARRAY_LEN(tca_iphost) : ARRAY_LEN(tca_ext);
	for (u32 i = 0; i < n; i++) {
		const struct me_attr *a = attr_of(me->cls, t[i].attr);
		u64 val;
		u32 thr;
		if (t[i].attr == 0 || t[i].thr < 1u || t[i].thr > 14u || !a)
			continue;
		if (is_ext(me->class_id) && ext_disabled(get_be16(s->ctrl + 8), t[i].thr - 1u))
			continue;
		val = rdn(me->data + a->offset, a->size);
		thr = s->thr[t[i].thr - 1u];
		if (thr == 0u)
			continue;
		if (val > thr)
			(void)tca_set(ctx, s, me, t[i].tca, true);
	}
}

/* INTERNAL: snapshot ABS, fetch the totals into ABS, add the wrap-aware difference to CURR (me->data) saturating at the
 * attribute's width, then the TCA check. end = the interval-end call (OMCI_PM_INTERVAL_END = 4). */
static int internal_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, struct pm_slot *s)
{
	u8 old[PM_DATA_MAX];
	int rc;
	memcpy(old, s->abs, sizeof old);
	rc = counters_fetch(ctx, mib, me, false, s->abs, s);
	if (rc != 0)
		return rc;
	for (u8 n = 3; n <= 16; n++) {
		const struct me_attr *a = attr_of(me->cls, n);
		u64 nv, ov, cv, diff, sum, m;
		if (!a)
			continue;
		if (is_ext(me->class_id) && ext_disabled(get_be16(s->ctrl + 6), n - 3u))
			continue;
		nv = rdn(s->abs + a->offset, a->size);
		ov = rdn(old + a->offset, a->size);
		cv = rdn(me->data + a->offset, a->size);
		if (nv == ov)
			diff = 0;
		else if (nv > ov)
			diff = nv - ov;
		else
			diff = wrap_max(ov) - ov + nv + 1u;
		m = size_mask(a->size);
		sum = cv + diff;
		if (a->size >= 8 ? sum < cv : (sum & m) < (cv & m))
			sum = m;
		wrn(me->data + a->offset, a->size, sum & m);
	}
	tca_check(ctx, s, me);
	return 0;
}

static void internal_sync(struct omci_ctx *ctx, struct mib *mib, struct me *me, struct pm_slot *s)
{
	for (u8 n = 3; n <= 16; n++) {
		const struct me_attr *a = attr_of(me->cls, n);
		if (!a)
			continue;
		wrn(me->data + a->offset, a->size, 0);
		wrn(s->hist + a->offset, a->size, 0);
	}
	(void)counters_fetch(ctx, mib, me, false, s->abs, s);
}

/* ============================================================================================ thresholds */
static int class_thr_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u32 thr[PM_THR_NUM])
{
	u16 id = me->instance;
	u32 gpix;
	int rc = 0;
	struct pm_slot *s = slot_of(me);
	switch (me->class_id) {
	case PM_CLS_ETH_PMHD:   rc = omci_api_ethernet_pmhd_thr_set(ctx, id, thr); break;
	case PM_CLS_ETH_PMHD2:  rc = omci_api_ethernet_pmhd2_thr_set(ctx, id, thr[0]); break;
	case PM_CLS_ETH_PMHD3:  rc = omci_api_ethernet_pmhd3_thr_set(ctx, id, thr); break;
	case PM_CLS_EFR_US:     rc = omci_api_ethernet_us_pmhd_thr_set(ctx, id, thr); break;
	case PM_CLS_BRIDGE_PMHD: rc = omci_api_mac_bridge_pmhd_thr_set(ctx, id, thr[0]); break;
	case PM_CLS_GAL_PMHD:   rc = omci_api_gal_ethernet_pmhd_thr_set(ctx, id, thr[0]); break;
	case PM_CLS_FEC_PMHD:   rc = omci_api_fec_pmhd_thr_set(ctx, id, thr); break;
	case PM_CLS_GEM_PMHD:
		rc = fetch_gpix(ctx, mib, id, &gpix);
		if (rc == 0)
			rc = omci_api_gem_port_pmhd_thr_set(ctx, gpix, 0, thr[2], thr[3], thr[4], thr[0]);
		break;
	case PM_CLS_CTP_PMHD:
		rc = fetch_gpix(ctx, mib, id, &gpix);
		if (rc == 0)
			rc = omci_api_gem_port_pmhd_thr_set(ctx, gpix, thr[0], thr[1], thr[2], thr[3], 0);
		break;
	case PM_CLS_EXT_PMHD:
	case PM_CLS_EXT_PMHD64:
	case PM_CLS_IPHOST_MON:
		if (s)
			memcpy(s->thr, thr, sizeof s->thr);
		break;
	default:   /* 52, 321 (EXTERNAL + default_me_thr_set: dropped), 343 (stub) */
		break;
	}
	return rc != 0 ? PM_ERR_DRV : 0;
}

/* read Threshold data 1/2 instance `id` into thr[] (attribute n of 273 -> thr[n-1], of 274 -> thr[6+n]); a missing one
 * leaves its seven words as `absent`. */
static void thr_collect(struct mib *mib, u16 id, u32 thr[PM_THR_NUM], u32 absent1, u32 absent2)
{
	const struct me *t1 = mib_me_find(mib, PM_CLS_THR1, id), *t2 = mib_me_find(mib, PM_CLS_THR2, id);
	for (u32 i = 0; i < 7u; i++) {
		thr[i] = t1 ? get_be32(t1->data + 4 * i) : absent1;
		thr[7 + i] = t2 ? get_be32(t2->data + 4 * i) : absent2;
	}
	thr[14] = 0;
}

static void pm_thr_apply(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u32 thr[PM_THR_NUM];
	thr_collect(mib, thr_id(me), thr, 0u, 0u);
	(void)class_thr_set(ctx, mib, me, thr);
}

static void pm_default_update_thr(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u32 thr[PM_THR_NUM];
	thr_collect(mib, thr_id(me), thr, 0u, 0xFFFFFFFFu);
	(void)class_thr_set(ctx, mib, me, thr);
}

static const struct me_class *const *pm_classes_list(u32 *n);
static void thr_update_walk(struct omci_ctx *ctx, struct mib *mib, u16 inst)
{
	u32 nc, thr[PM_THR_NUM];
	const struct me_class *const *cl = pm_classes_list(&nc);
	thr_collect(mib, inst, thr, 0u, 0u);
	for (u32 c = 0; c < nc; c++) {
		if (is_thr(cl[c]->class_id))
			continue;
		for (struct me *m = mib_me_next(mib, cl[c]->class_id, NULL); m; m = mib_me_next(mib, cl[c]->class_id, m))
			if (thr_id(m) == inst)
				(void)class_thr_set(ctx, mib, m, thr);
	}
}

static int ext_parent_check(struct mib *mib, const u8 *ctrl)
{
	u16 pc = get_be16(ctrl + 2);
	if (pc != 11 && pc != 46 && pc != 47 && pc != 266 && pc != 281 && pc != 329)
		return PM_ERR_INVALID;
	return mib_me_find(mib, pc, get_be16(ctrl + 4)) ? 0 : PM_ERR_NOT_FOUND;
}

static void ext_ctrl_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, struct pm_slot *s, const u8 *ctrl)
{
	u16 old_dis = get_be16(s->ctrl + 8), newly;
	memcpy(s->ctrl, ctrl, 16);
	newly = (u16)(~old_dis & get_be16(s->ctrl + 8));
	for (u32 i = 0; i < ARRAY_LEN(tca_ext); i++)
		if (ext_disabled(newly, tca_ext[i].thr - 1u))
			(void)tca_set(ctx, s, me, tca_ext[i].tca, false);
	if (s->ctrl[6] & 0x80u) {
		internal_sync(ctx, mib, me, s);
		for (u32 i = 0; i < ARRAY_LEN(tca_ext); i++)
			(void)tca_set(ctx, s, me, tca_ext[i].tca, false);
		set_be16(s->ctrl + 6, (u16)(get_be16(s->ctrl + 6) & 0x7fffu));
	}
}

/* =========================================================================================== the init checks
 * As each class's init in the vendor's daemon. Returns 0, PM_ERR_NOT_FOUND (a parent missing: mib_me_find) or PM_ERR_INVALID. */
static int init_check(struct mib *mib, struct me *me)
{
	u16 id = me->instance;
	u32 v;
	int rc;
	switch (me->class_id) {
	case PM_CLS_ETH_PMHD: case PM_CLS_ETH_PMHD2: case PM_CLS_ETH_PMHD3:
		return mib_me_find(mib, 11, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_BRIDGE_PMHD:
		return mib_me_find(mib, 45, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_BP_PMHD:
		return mib_me_find(mib, 47, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_GEM_PMHD: case PM_CLS_CTP_PMHD:
		return mib_me_find(mib, 268, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_GAL_PMHD:
		return mib_me_find(mib, 266, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_FEC_PMHD:
		return mib_me_find(mib, 263, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_IPHOST_MON:
		return mib_me_find(mib, 134, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_EFR_DS: case PM_CLS_EFR_US:
		rc = me_attr_u(mib, 47, id, 3, &v);
		if (rc != 0)
			return rc;
		if (v != 1u)
			return PM_ERR_INVALID;
		rc = me_attr_u(mib, 47, id, 4, &v);
		if (rc != 0)
			return rc;
		return mib_me_find(mib, 11, (u16)v) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_EXT_PMHD: case PM_CLS_EXT_PMHD64:
		return ext_parent_check(mib, me->data + 1);
	default:
		return 0;
	}
}

static void class_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u32 gpix;
	switch (me->class_id) {
	case PM_CLS_ETH_PMHD: (void)omci_api_ethernet_pmhd_cnt_reset(ctx, me->instance); break;
	case PM_CLS_EFR_DS:   (void)omci_api_ethernet_ds_pmhd_cnt_reset(ctx, me->instance); break;
	case PM_CLS_EFR_US:   (void)omci_api_ethernet_us_pmhd_cnt_reset(ctx, me->instance); break;
	case PM_CLS_GEM_PMHD:
		if (fetch_gpix(ctx, mib, me->instance, &gpix) != 0)
			gpix = OMCID_PM_GPIX_NONE;
		(void)omci_api_gem_port_pmhd_cnt_reset(ctx, gpix);
		break;
	default:
		break;
	}
}

/* ================================================================================================ handlers */
static enum omci_result pm_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct pm_slot *s;
	int rc;
	dp_sbc_parse(me->cls, req, me->data);
	rc = init_check(mib, me);
	if (rc == 0 && !is_thr(me->class_id) && !(s = slot_new(me)))
		rc = -4;   /* OMCI_ERROR_MEMORY -> device busy */
	if (rc != 0) {
		enum omci_result r = rc == PM_ERR_NOT_FOUND ? OMCI_MR_PARAM_ERR : rc == -4 ? OMCI_MR_DEVICE_BUSY : OMCI_MR_PROC_ERR;
		(void)mib_me_delete(mib, me->class_id, me->instance);
		dp_create_rsp(rsp, r, 0);
		return r;
	}
	if (is_thr(me->class_id)) {
		thr_update_walk(ctx, mib, me->instance);   /* default_me_init -> me_data_write -> 273/274 update */
	} else {
		s = slot_of(me);
		if (is_ext(me->class_id))
			ext_ctrl_set(ctx, mib, me, s, me->data + 1);
		if (is_internal(me->class_id))
			internal_sync(ctx, mib, me, s);
		if (me->class_id == PM_CLS_BRIDGE_PMHD || me->class_id == PM_CLS_IPHOST_MON)
			pm_default_update_thr(ctx, mib, me);
		pm_thr_apply(ctx, mib, me);
	}
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

static void pm_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	class_shutdown(ctx, mib, me);
	slot_free(me);
}

static enum omci_result pm_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			       const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask, exec = 0;
	enum omci_result r = OMCI_MR_OK;
	struct pm_slot *s = slot_of(me);
	if (!omcid_set_front(mib, me, req, rsp, &mask, stage, &r))
		return r;
	/* nothing changed -> result 0 with no update and no pm_me_thr_set (the Set core returns before both, as
	 * dp_set's rule) */
	if (omcid_me_changed(me, stage, mask) == 0)
		goto out;
	if (omcid_class_validate(me->cls)) {
		u16 v = 0;
		if (omcid_class_validate(me->cls)(mib, me, stage, &v) != OMCI_MR_OK) {
			r = OMCI_MR_PROC_ERR;
			goto out;
		}
		if (v & mask) {
			omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, (u16)(~v & omcid_me_nsup_mask(mib, me->cls)), (u16)(v & mask));
			return OMCI_MR_PARAM_ERR;
		}
	}
	if (is_thr(me->class_id)) {
		memcpy(me->data, stage, sizeof stage);
		thr_update_walk(ctx, mib, me->instance);
	} else if (is_ext(me->class_id) && (mask & 0x4000u)) {
		int rc = ext_parent_check(mib, stage + 1);
		if (rc == 0) {
			memcpy(me->data, stage, sizeof stage);
			if (s)
				ext_ctrl_set(ctx, mib, me, s, me->data + 1);
		}
		pm_thr_apply(ctx, mib, me);   /* before the update result is checked (on failure: the old id) */
		if (rc != 0) {
			r = OMCI_MR_PARAM_ERR;
			exec = mask;
		}
	} else {
		memcpy(me->data, stage, sizeof stage);
		pm_default_update_thr(ctx, mib, me);   /* the class update = default_me_update: its own thr_set */
		if (mask & 0x4000u)
			pm_thr_apply(ctx, mib, me);
	}
out:
	omci_rsp_put_u8(rsp, (u8)r);
	omci_rsp_put_be16(rsp, 0);
	omci_rsp_put_be16(rsp, exec);
	if (r == OMCI_MR_OK)
		mib_data_sync_bump(mib);
	return r;
}

static int pm_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me, bool curr)
{
	struct pm_slot *s;
	if (is_thr(me->class_id))
		return 0;
	s = slot_of(me);
	if (!s)
		return PM_ERR_DRV;
	if (is_internal(me->class_id))
		return internal_update(ctx, mib, me, s);
	return counters_fetch(ctx, mib, me, curr, me->data, s);
}

static enum omci_result pm_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			       const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 vals[OMCI_EXT_CONTENT_MAX], src[OMCID_ME_DATA_MAX];
	u32 nv = 0, used = 0, max = req->extended ? 1959u : OMCI_BASELINE_GET_VALUES_MAX;
	u16 mask, amask = 0, exec = 0, failed = 0, undef = 0, opt, valid;
	bool curr = req->action == OMCI_ACT_GET_CURRENT;
	struct pm_slot *s;
	u8 result;
	if (req->content_len < 2) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
		return OMCI_MR_PROC_ERR;
	}
	mask = get_be16(req->content);
	valid = mib ? omcid_me_valid_mask(mib, me->cls) : 0xFFFFu;
	for (u8 n = 1; n <= 16; n++) {       /* the pre-check */
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *a;
		if (!(mask & bit))
			continue;
		a = attr_of(me->cls, n);
		if (!a || !(valid & bit)) {
			undef |= bit;            /* answered by the stock ONT's rule (omcid_get_result) */
		} else {
			struct omcid_attr_shown sh;   /* what the OLT is shown */
			omcid_attr_shown(mib, me->cls, n, &sh);
			if (!sh.defined || !sh.readable)
				exec |= bit;
		}
	}
	for (u8 n = 1; n <= 16; n++) {       /* get_handle_helper: one refresh per requested attribute that fits */
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *a;
		if (!(mask & bit))
			continue;
		a = attr_of(me->cls, n);
		if (a && used + a->size > max)
			break;
		if (pm_refresh(ctx, mib, me, curr) != 0)
			failed |= bit;
		else
			used += a ? a->size : 0u;
	}
	s = slot_of(me);
	memcpy(src, (s && is_internal(me->class_id) && !curr) ? s->hist : me->data, sizeof src);
	if (s) {
		src[0] = fifteen_min(s) ? pm.iet : 0u;
		if (is_ext(me->class_id))
			memcpy(src + 1, s->ctrl, 16);
	}
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *a;
		if (!(mask & bit))
			continue;
		a = attr_of(me->cls, n);
		if (!a)
			continue;                   /* flagged by the pre-check */
		if (omcid_persona_slot(OMCID_POL_GET_UNDEFINED) == OMCID_GU_9_MASKS && ((undef | exec) & bit))
			continue;                   /* MecMgr's walk takes only the valid attributes (omcid_get_result) */
		if (nv + a->size > max)
			break;
		if (failed & bit) {
			exec |= bit;
			continue;
		}
		memcpy(vals + nv, src + a->offset, a->size);
		nv += a->size;
		amask |= bit;
	}
	result = omcid_get_result(mask, undef, exec, &amask, &opt, &exec);
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, amask);
	if (req->extended) {
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
		omci_rsp_put_bytes(rsp, vals, nv);
	} else {
		u8 pad[OMCI_BASELINE_GET_VALUES_MAX];
		omci_rsp_put_bytes(rsp, vals, nv);
		memset(pad, 0, sizeof pad);
		omci_rsp_put_bytes(rsp, pad, OMCI_BASELINE_GET_VALUES_MAX - nv);
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
	}
	return (enum omci_result)result;
}

/* ============================================================================= interval end / tick / sync time */
/* every instance of the PM classes `want` accepts, class by class in the registry's order */
static bool not_thr(u16 cls) { return !is_thr(cls); }
static void walk_pm(struct omci_ctx *ctx, struct mib *mib, bool (*want)(u16),
		    void (*fn)(struct omci_ctx *, struct mib *, struct me *))
{
	u32 nc;
	const struct me_class *const *cl = pm_classes_list(&nc);
	for (u32 c = 0; c < nc; c++) {
		if (!want(cl[c]->class_id))
			continue;
		for (struct me *m = mib_me_next(mib, cl[c]->class_id, NULL); m; m = mib_me_next(mib, cl[c]->class_id, m))
			fn(ctx, mib, m);
	}
}

static void interval_end_one(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct pm_slot *s = slot_of(me);
	if (!s || !fifteen_min(s))
		return;
	if (is_internal(me->class_id)) {
		u32 hdr = is_ext(me->class_id) ? 17u : 3u;
		(void)internal_update(ctx, mib, me, s);
		memcpy(s->hist, me->data, sizeof s->hist);
		memset(me->data + hdr, 0, me->cls->data_size - hdr);
	}
	if (!bitmap_empty(s->tca) && tca_send(ctx, me, s->tca) == 0)
		memset(s->tca, 0, sizeof s->tca);
}

void omcid_pm_interval_end_event(struct omci_ctx *ctx, struct mib *mib)
{
	u8 iet = pm.ev_cnt;
	pm.ev_cnt++;
	(void)omcid_pm_interval_end(ctx, mib, iet);
}

int omcid_pm_interval_end(struct omci_ctx *ctx, struct mib *mib, u8 interval_end_time)
{
	pm.iet = interval_end_time;
	if (!mib)
		return 0;
	mib_lock(mib);
	walk_pm(ctx, mib, not_thr, interval_end_one);
	mib_unlock(mib);
	return 0;
}

/* the tick updates only the classes whose counters the daemon keeps itself (is_internal): the walk passes over the others
 * by class, before any instance's context is looked up */
static void tick_one(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct pm_slot *s = slot_of(me);
	if (s)
		(void)internal_update(ctx, mib, me, s);   /* "PmThread - Managed Entity counters update error" is only logged */
}

void omcid_pm_tick(struct omci_ctx *ctx, struct mib *mib, u32 elapsed_ms)
{
	if (mib) {
		mib_lock(mib);
		walk_pm(ctx, mib, is_internal, tick_one);
		mib_unlock(mib);
	}
	pm.acc_ms += elapsed_ms;
	if (pm.acc_ms > 899999u) {
		pm.iet++;
		pm.acc_ms = 0;
	}
}

static void sync_one(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct pm_slot *s = slot_of(me);
	(void)ctx; (void)mib;
	if (s)
		memset(s->tca, 0, sizeof s->tca);
}

void omcid_pm_sync_reset(struct omci_ctx *ctx, struct mib *mib)
{
	pm.iet = 0;
	pm.acc_ms = 0;
	if (mib)
		walk_pm(ctx, mib, not_thr, sync_one);
	pm.ev_cnt = 0;
}

int omcid_pm_sync_time(struct omci_ctx *ctx, struct mib *mib)
{
	if (mib)
		mib_lock(mib);
	omcid_pm_sync_reset(ctx, mib);
	if (mib)
		mib_unlock(mib);
	return omci_api_sync_time(ctx);
}

/* ============================================================================================== the classes */
#define PM_ACTIONS(get) { \
	[OMCI_ACT_CREATE] = pm_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = pm_set, \
	[OMCI_ACT_GET] = get, [OMCI_ACT_GET_CURRENT] = get }
#define PM_CLASS(var, id, nm, at, dsz) \
	static const struct me_class var = { .class_id = (id), .name = (nm), .attrs = (at), \
		.nattr = (u8)ARRAY_LEN(at), .data_size = (dsz), .sbc_mask = 0x4000u, .shutdown_ex = pm_shutdown, \
		.actions = PM_ACTIONS(pm_get) }
PM_CLASS(me_eth_pmhd, PM_CLS_ETH_PMHD, "Ethernet performance monitoring history data", eth_pmhd_attrs, 59);
PM_CLASS(me_bridge_pmhd, PM_CLS_BRIDGE_PMHD, "MAC bridge performance monitoring history data", bridge_pmhd_attrs, 7);
PM_CLASS(me_bp_pmhd, PM_CLS_BP_PMHD, "MAC bridge port performance monitoring history data", bp_pmhd_attrs, 23);
PM_CLASS(me_eth_pmhd2, PM_CLS_ETH_PMHD2, "Ethernet performance monitoring history data 2", eth_pmhd2_attrs, 7);
PM_CLASS(me_iphost_mon, PM_CLS_IPHOST_MON, "IP host performance monitoring history data", iphost_mon_attrs, 19);
PM_CLASS(me_gem_pmhd, PM_CLS_GEM_PMHD, "GEM port performance monitoring history data", gem_pmhd_attrs, 30);
PM_CLASS(me_gal_pmhd, PM_CLS_GAL_PMHD, "GAL Ethernet performance monitoring history data", gal_pmhd_attrs, 7);
PM_CLASS(me_eth_pmhd3, PM_CLS_ETH_PMHD3, "Ethernet performance monitoring history data 3", eth_pmhd3_attrs, 59);
PM_CLASS(me_fec_pmhd, PM_CLS_FEC_PMHD, "FEC performance monitoring history data", fec_pmhd_attrs, 21);
PM_CLASS(me_efr_ds, PM_CLS_EFR_DS, "Ethernet frame performance monitoring history data downstream", efr_ds_attrs, 59);
PM_CLASS(me_efr_us, PM_CLS_EFR_US, "Ethernet frame performance monitoring history data upstream", efr_us_attrs, 59);
PM_CLASS(me_ext_pmhd, PM_CLS_EXT_PMHD, "Ethernet frame extended PM", ext_pmhd_attrs, 73);
PM_CLASS(me_ctp_pmhd, PM_CLS_CTP_PMHD, "GEM port network CTP performance monitoring history data", ctp_pmhd_attrs, 31);
PM_CLASS(me_energy_pmhd, PM_CLS_ENERGY_PMHD, "Energy consumption performance monitoring history data", energy_pmhd_attrs, 15);
PM_CLASS(me_ext_pmhd64, PM_CLS_EXT_PMHD64, "Ethernet frame extended PM 64-bit", ext_pmhd64_attrs, 129);
/* Threshold data 1/2: actions 4, 6, 8, 9 (no Get-current-data); every attribute set-by-create */
static const struct me_class me_thr1 = { .class_id = PM_CLS_THR1, .name = "Threshold data 1", .attrs = thr1_attrs,
	.nattr = (u8)ARRAY_LEN(thr1_attrs), .data_size = 28, .sbc_mask = 0xfe00u, .shutdown_ex = pm_shutdown,
	.actions = { [OMCI_ACT_CREATE] = pm_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = pm_set,
		     [OMCI_ACT_GET] = pm_get } };
static const struct me_class me_thr2 = { .class_id = PM_CLS_THR2, .name = "Threshold data 2", .attrs = thr2_attrs,
	.nattr = (u8)ARRAY_LEN(thr2_attrs), .data_size = 28, .sbc_mask = 0xfe00u, .shutdown_ex = pm_shutdown,
	.actions = { [OMCI_ACT_CREATE] = pm_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = pm_set,
		     [OMCI_ACT_GET] = pm_get } };

/* a persona's PM class (the library loader, omcid_library.c `pm`) takes every PM class's actions and shutdown */
void omcid_pm_persona_class(struct me_class *cls)
{
	static const struct me_class pm_like = { .actions = PM_ACTIONS(pm_get) };
	for (u32 a = 0; a < OMCI_ACTIONS_NUM; a++)
		if (pm_like.actions[a])
			cls->actions[a] = pm_like.actions[a];
	cls->shutdown_ex = pm_shutdown;
}

static const struct me_class *const pm_classes[] = {
	&me_eth_pmhd, &me_bridge_pmhd, &me_bp_pmhd, &me_eth_pmhd2, &me_iphost_mon, &me_gem_pmhd, &me_thr1, &me_thr2,
	&me_gal_pmhd, &me_eth_pmhd3, &me_fec_pmhd, &me_efr_ds, &me_efr_us, &me_ext_pmhd, &me_ctp_pmhd, &me_energy_pmhd,
	&me_ext_pmhd64,
};

static const struct me_class *const *pm_classes_list(u32 *n)
{
	*n = (u32)ARRAY_LEN(pm_classes);
	return pm_classes;
}

static void pm_reset(struct omci_ctx *ctx)
{
	for (u32 i = 0; i < pm.nslot; i++)
		slot_at(i)->used = false;
	pm.nslot = 0;
	omcid_pool_release(&pm_slots);   /* the grown contexts given back (every PM ME is gone) */
	if (!ctx) {
		pm.iet = 0;
		pm.acc_ms = 0;
		pm.ev_cnt = 0;
	}
}

static const struct omcid_group pm_group = {
	"pm", pm_classes, (u32)ARRAY_LEN(pm_classes), NULL, 0, pm_reset
};
OMCID_GROUP(pm_group);
