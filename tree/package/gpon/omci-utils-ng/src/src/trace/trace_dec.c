/* SPDX-License-Identifier: GPL-2.0-only */
#include "trace_dec.h"
#include "str/str.h"
#include "crc32/crc32.h"
#include <string.h>

/* ------------------------------------------------------------------------------------------------ reader */
/* the renderers read a record's flags by their OMIO_TRF_* names (omci_wire.h); omci_log.h's are the same bits */
_Static_assert(OLOG_F_EXT == OMIO_TRF_EXT && OLOG_F_DROPPED == OMIO_TRF_DROPPED && OLOG_F_INTERNAL == OMIO_TRF_INTERNAL &&
		 OLOG_F_TRUNC == OMIO_TRF_TRUNC, "one set of record flags");

u32 trc_work_bytes(const void *map, u64 size)
{
	const u32 *w = map;
	if (!map || size < 8u) return 0;
	if (w[0] == OLOG_MAGIC && size >= OLOG_HDR_BYTES) {
		const struct olog_hdr *h = map;
		u32 D = h->data_size;
		if (D > (64u << 20)) return 0;
		return D + 8u * (D / OLOG_REC_HDR + 1u) + 8u;     /* the data's copy + one index pair per possible record */
	}
	return 0;
}

int trc_load(const void *map, u64 size, void *work, u32 work_bytes, struct trc_src *s, struct trc_info *inf)
{
	const u32 *w = map;
	int r;
	memset(s, 0, sizeof *s);
	memset(inf, 0, sizeof *inf);
	if (!map || size < 8u) return -1;
	if (w[0] == OLOG_MAGIC) {
		struct olog_entry e;
		u32 cur = 0, prev = 0, wb = trc_work_bytes(map, size);
		const struct olog_hdr *h = map;
		if ((r = olog_check(map, size))) return r;
		if (!wb || work_bytes < wb) return -5;
		if ((r = olog_snapshot(map, size, work, h->data_size, &s->v))) return r;
		s->ix = (u32 *)(void *)((u8 *)work + ((h->data_size + 7u) & ~7u));
		/* every record the copy holds, in order, while the headers hold and the seqs run on by one */
		for (;;) {
			u32 at = cur;
			int k = olog_next(&s->v, &cur, &e);
			if (k <= 0) break;
			if (prev && e.seq != prev + 1u) break;
			prev = e.seq;
			s->ix[2u * s->count] = e.seq - 1u;
			s->ix[2u * s->count + 1u] = at;
			s->count++;
		}
		s->w1 = s->v.head;
		if (s->count && (s32)(s->ix[2u * (s->count - 1u)] + 1u - s->w1) > 0)
			s->w1 = s->ix[2u * (s->count - 1u)] + 1u;           /* (records written after head was read) */
		s->w0 = s->v.tseq ? s->v.tseq - 1u : 0u;
		if ((u32)(s->w1 - s->w0) > s->w1) s->w0 = 0;
		inf->head = s->v.head;
		inf->held = s->w1 - s->w0;
		inf->slots = inf->held;
		inf->created_s = s->v.created_s;
		inf->enabled = s->v.enabled;
		inf->bytes = s->v.bytes;
		inf->kind = __atomic_load_n(&h->kind, __ATOMIC_ACQUIRE);       /* a kept log's words (0: omci.log) */
		inf->state = __atomic_load_n(&h->state, __ATOMIC_ACQUIRE);
		inf->opened_s = h->opened_s;
		inf->not_kept = __atomic_load_n(&h->not_kept, __ATOMIC_RELAXED);
	} else {
		return -2;
	}
	trc_select(s, false, 0, 0);
	return 0;
}

void trc_select(struct trc_src *s, bool since_set, u32 since, u32 last)
{
	u32 start = s->w0, i;
	if (since_set) {
		if (since >= s->w1) start = s->w1;
		else if (since > start) start = since;
	}
	if (last && s->w1 - start > last) start = s->w1 - last;
	for (i = 0; i < s->count && s->ix[2u * i] < start; i++) {}
	s->lo = i;
	s->hi = s->count;
	s->skipped = (s->w1 - start) - (s->hi - s->lo);
}

void trc_get(const struct trc_src *s, u32 i, struct trc_rec *r)
{
	struct olog_entry e;
	u32 cur = s->ix[2u * i + 1u];
	(void)olog_next(&s->v, &cur, &e);                    /* (trc_load walked it: it holds) */
	r->seq = e.seq;
	r->clock_s = e.sec;
	r->ms = e.ms;
	r->len = (u16)e.len;
	r->dir = (u8)e.dir;
	r->flags = (u8)(e.flags & ~OMIO_TRF_SECRET);
	r->origin = (u8)e.origin;
	r->n = e.len > OMIO_TRACE_MSG ? e.len : OMIO_TRACE_MSG;
	memcpy(r->msg, e.msg, e.len);
	memset(r->msg + e.len, 0, r->n - e.len);
	trc_prepare(r);
}

/* the marks of n bytes of b held (zero past the message's len): 1 = a credential */
static u8 marks(const u8 *b, u32 len, u32 n, u8 *map)
{
	memset(map, 0, n);
	return (u8)(omio_trace_secret_map_n(b, len, n, map) != 0u);
}

void trc_prepare(struct trc_rec *r)
{
	r->masked = 0;
	r->secret = marks(r->msg, r->len, r->n, r->smap);
	if (!r->secret) memset(r->smap, 0, r->n);       /* zero padding alone is not a secret: nothing to mark */
}

void trc_mask(struct trc_rec *r)
{
	for (u32 i = 0; i < r->n; i++)
		if (r->smap[i]) r->msg[i] = 0;
	r->masked = 1;
}

/* the bytes of r->msg a renderer shows: max(len, 48) */
static u32 held(const struct trc_rec *r)
{
	return r->n;
}

/* does msg[lo..hi) hold a marked byte? */
static bool marked(const struct trc_rec *r, u32 lo, u32 hi)
{
	for (u32 i = lo; i < hi && i < held(r); i++)
		if (r->smap[i]) return true;
	return false;
}

/* ------------------------------------------------------------------------------------------------ names */
static const char *const type_names[32] = {
	[4] = "Create", [6] = "Delete", [8] = "Set", [9] = "Get", [11] = "Get all alarms", [12] = "Get all alarms next",
	[13] = "MIB upload", [14] = "MIB upload next", [15] = "MIB reset", [16] = "Alarm", [17] = "Attribute value change",
	[18] = "Test", [19] = "Start software download", [20] = "Download section", [21] = "End software download",
	[22] = "Activate software", [23] = "Commit software", [24] = "Synchronize time", [25] = "Reboot", [26] = "Get next",
	[27] = "Test result", [28] = "Get current data", [29] = "Set table",
};

const char *trc_type_name(u32 action)
{
	return action < 32u ? type_names[action] : NULL;
}

static const char *const result_names[16] = {
	"success", "processing error", "not supported", "parameter error", "unknown ME", "unknown ME instance",
	"device busy", "instance exists", NULL, "attribute(s) failed or unknown",
};

const char *trc_result_name(u32 result)
{
	return result < 16u ? result_names[result] : NULL;
}

/* the class names: generated from the daemon's names table (trace_names.h) */
#include "trace_names.h"

const char *trc_class_name(u32 cls)
{
	u32 lo = 0, hi = ARRAY_LEN(class_names);
	while (lo < hi) {                                    /* the table is sorted by class id */
		u32 mid = (lo + hi) / 2;
		if (class_names[mid].cls == cls) return class_names[mid].name;
		if (class_names[mid].cls < cls) lo = mid + 1;
		else hi = mid;
	}
	return NULL;
}

/* ------------------------------------------------------------------------------------------------ attribute layouts
 * The size and value type of each attribute this decoder prints; the names are the daemon's names table's (G.988's, by the rule
 * of src/omcid/me_desc/omcid751_me.json). A table stops at the last attribute this decoder knows: a mask bit past it ends the
 * decode with a note. */
static const struct trc_attr a2[] = { { 1, TRC_U, "MIB data sync" } };
static const struct trc_attr a7[] = {
	{ 14, TRC_S, "Version" }, { 1, TRC_U, "Is committed" }, { 1, TRC_U, "Is active" }, { 1, TRC_U, "Is valid" },
	{ 25, TRC_S, "Product code" }, { 16, TRC_H, "Image hash" } };
static const struct trc_attr a11[] = {
	{ 1, TRC_U, "Expected type" }, { 1, TRC_U, "Sensed type" }, { 1, TRC_U, "Auto detection configuration" },
	{ 1, TRC_U, "Ethernet loopback configuration" }, { 1, TRC_U, "Administrative state" },
	{ 1, TRC_U, "Operational state" }, { 1, TRC_U, "Configuration ind" }, { 2, TRC_U, "Max frame size" },
	{ 1, TRC_U, "DTE or DCE ind" }, { 2, TRC_U, "Pause time" }, { 1, TRC_U, "Bridged or IP ind" }, { 1, TRC_U, "ARC" },
	{ 1, TRC_U, "ARC interval" }, { 1, TRC_U, "PPPoE filter" }, { 1, TRC_U, "Power control" } };
static const struct trc_attr a47[] = {
	{ 2, TRC_P, "Bridge id pointer" }, { 1, TRC_U, "Port num" }, { 1, TRC_U, "TP type" }, { 2, TRC_P, "TP pointer" },
	{ 2, TRC_U, "Port priority" }, { 2, TRC_U, "Port path cost" }, { 1, TRC_U, "Port spanning tree ind" },
	{ 1, TRC_U, "Deprecated 1" }, { 1, TRC_U, "Deprecated 2" }, { 6, TRC_H, "Port MAC address" },
	{ 2, TRC_P, "Outbound TD pointer" }, { 2, TRC_P, "Inbound TD pointer" }, { 1, TRC_U, "MAC learning depth" } };
static const struct trc_attr a84[] = {
	{ 24, TRC_VF, "VLAN filter list" }, { 1, TRC_U, "Forward operation" }, { 1, TRC_U, "Number of entries" } };
static const struct trc_attr a130[] = {
	{ 2, TRC_P, "TP pointer" }, { 2, TRC_P, "Interwork TP pointer for P-bit priority 0" },
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 1" }, { 2, TRC_P, "Interwork TP pointer for P-bit priority 2" },
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 3" }, { 2, TRC_P, "Interwork TP pointer for P-bit priority 4" },
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 5" }, { 2, TRC_P, "Interwork TP pointer for P-bit priority 6" },
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 7" }, { 1, TRC_U, "Unmarked frame option" },
	{ 24, TRC_H, "DSCP to P-bit mapping" }, { 1, TRC_U, "Default P-bit assumption" }, { 1, TRC_U, "TP type" } };
static const struct trc_attr a131[] = {
	{ 4, TRC_S, "OLT vendor id" }, { 20, TRC_S, "Equipment id" }, { 14, TRC_S, "Version" },
	{ 14, TRC_H, "Time of day information" } };
static const struct trc_attr a171[] = {
	{ 1, TRC_U, "Association type" }, { 2, TRC_U, "Received frame VLAN tagging operation table max size" },
	{ 2, TRC_H, "Input TPID" }, { 2, TRC_H, "Output TPID" }, { 1, TRC_U, "Downstream mode" },
	{ 16, TRC_XV, "Received frame VLAN tagging operation table" }, { 2, TRC_P, "Associated ME pointer" },
	{ 24, TRC_H, "DSCP to P-bit mapping" } };
static const struct trc_attr a256[] = {
	{ 4, TRC_S, "Vendor id" }, { 14, TRC_S, "Version" }, { 8, TRC_H, "Serial number" },
	{ 1, TRC_U, "Traffic management option" }, { 1, TRC_U, "Deprecated" }, { 1, TRC_U, "Battery backup" },
	{ 1, TRC_U, "Administrative state" }, { 1, TRC_U, "Operational state" }, { 1, TRC_U, "ONU survival time" },
	{ 24, TRC_S, "Logical ONU ID" }, { 12, TRC_S, "Logical password" }, { 1, TRC_U, "Credentials status" },
	{ 2, TRC_H, "Extended TC-layer options" } };
static const struct trc_attr a257[] = {
	{ 20, TRC_S, "Equipment id" }, { 1, TRC_H, "OMCC version" }, { 2, TRC_U, "Vendor product code" },
	{ 1, TRC_U, "Security capability" }, { 1, TRC_U, "Security mode" }, { 2, TRC_U, "Total priority queue number" },
	{ 1, TRC_U, "Total traffic scheduler number" }, { 1, TRC_U, "Deprecated" }, { 2, TRC_U, "Total GEM port-ID number" },
	{ 4, TRC_U, "SysUpTime" }, { 2, TRC_H, "Connectivity capability" }, { 1, TRC_U, "Current connectivity mode" },
	{ 2, TRC_H, "QoS configuration flexibility" }, { 2, TRC_U, "Priority queue scale factor" } };
static const struct trc_attr a262[] = {
	{ 2, TRC_U, "Alloc-ID" }, { 1, TRC_U, "Deprecated" }, { 1, TRC_U, "Policy" } };
static const struct trc_attr a268[] = {
	{ 2, TRC_U, "Port-ID" }, { 2, TRC_P, "T-CONT pointer" }, { 1, TRC_U, "Direction" },
	{ 2, TRC_P, "Traffic management pointer for upstream" }, { 2, TRC_P, "Traffic descriptor profile pointer for upstream" },
	{ 1, TRC_U, "UNI counter" }, { 2, TRC_P, "Priority queue pointer for downstream" }, { 1, TRC_U, "Encryption state" },
	{ 2, TRC_P, "Traffic descriptor profile pointer for downstream" }, { 1, TRC_U, "Encryption key ring" } };
static const struct trc_attr a277[] = {
	{ 1, TRC_U, "Queue configuration option" }, { 2, TRC_U, "Maximum queue size" }, { 2, TRC_U, "Allocated queue size" },
	{ 2, TRC_U, "Discard-block counter reset interval" }, { 2, TRC_U, "Threshold value for discarded blocks due to buffer overflow" },
	{ 4, TRC_H, "Related port" }, { 2, TRC_P, "Traffic scheduler pointer" }, { 1, TRC_U, "Weight" },
	{ 2, TRC_U, "Back pressure operation" }, { 4, TRC_U, "Back pressure time" },
	{ 2, TRC_U, "Back pressure occur queue threshold" }, { 2, TRC_U, "Back pressure clear queue threshold" },
	{ 8, TRC_H, "Packet drop queue thresholds" }, { 2, TRC_H, "Packet drop max_p" }, { 1, TRC_U, "Queue drop w_q" },
	{ 1, TRC_U, "Drop precedence colour marking" } };
static const struct trc_attr a278[] = {
	{ 2, TRC_P, "T-CONT pointer" }, { 2, TRC_P, "Traffic scheduler pointer" }, { 1, TRC_U, "Policy" },
	{ 1, TRC_U, "Priority/weight" } };
static const struct trc_attr a281[] = {
	{ 2, TRC_P, "GEM port network CTP connectivity pointer" }, { 1, TRC_U, "Interworking option" }, { 2, TRC_P, "Service profile pointer" },
	{ 2, TRC_P, "Not used 1" }, { 1, TRC_U, "PPTP counter" }, { 1, TRC_U, "Operational state" },
	{ 2, TRC_U, "GAL profile pointer" }, { 1, TRC_U, "Not used 2" }, { 12, TRC_H, "IPv4 multicast address table" },
	{ 24, TRC_H, "IPv6 multicast address table" } };
static const struct trc_attr a309[] = {
	{ 1, TRC_U, "IGMP version" }, { 1, TRC_U, "IGMP function" }, { 1, TRC_U, "Immediate leave" },
	{ 2, TRC_H, "Upstream IGMP TCI" }, { 1, TRC_U, "Upstream IGMP tag control" }, { 4, TRC_U, "Upstream IGMP rate" },
	{ 24, TRC_H, "Dynamic access control list table" }, { 24, TRC_H, "Static access control list table" },
	{ 10, TRC_H, "Lost groups list table" }, { 1, TRC_U, "Robustness" }, { 4, TRC_H, "Querier IP address" },
	{ 4, TRC_U, "Query interval" }, { 4, TRC_U, "Query max response time" }, { 4, TRC_U, "Last member query interval" },
	{ 1, TRC_U, "Unauthorized join request behaviour" }, { 3, TRC_H, "Downstream IGMP and multicast TCI" } };
static const struct trc_attr a310[] = {
	{ 1, TRC_U, "ME type" }, { 2, TRC_P, "Multicast operations profile pointer" }, { 2, TRC_U, "Max simultaneous groups" },
	{ 4, TRC_U, "Max multicast bandwidth" }, { 1, TRC_U, "Bandwidth enforcement" },
	{ 20, TRC_H, "Multicast service package table" }, { 22, TRC_H, "Allowed preview groups table" } };
static const struct trc_attr a329[] = {
	{ 1, TRC_U, "Administrative state" }, { 1, TRC_U, "Operational state" }, { 25, TRC_S, "Interdomain name" },
	{ 2, TRC_P, "TCP/UDP pointer" }, { 2, TRC_U, "IANA assigned port" } };

const struct trc_attr *trc_attr_table(u32 cls, u32 *n)
{
#define T(c, a) case c: *n = ARRAY_LEN(a); return a
	switch (cls) {
	T(2, a2); T(7, a7); T(11, a11); T(47, a47); T(84, a84); T(130, a130); T(131, a131); T(171, a171); T(256, a256);
	T(257, a257); T(262, a262); T(268, a268); T(277, a277); T(278, a278); T(281, a281); T(309, a309); T(310, a310); T(329, a329);
	}
#undef T
	*n = 0;
	return NULL;
}

#include "trace_sbc.h"

const struct trc_attr *trc_sbc_table(u32 cls, u32 *n, u32 *mask)
{
	for (u32 i = 0; i < ARRAY_LEN(trc_sbc_tab); i++)
		if (trc_sbc_tab[i].cls == cls) {
			*n = trc_sbc_tab[i].n;
			*mask = trc_sbc_tab[i].mask;
			return trc_sbc_tab[i].a;
		}
	*n = 0;
	*mask = 0;
	return NULL;
}

/* ------------------------------------------------------------------------------------------------ message layout */
struct trc_lay {
	u32 tci, mt, action, dev, ext, cls, inst, hdr_cls;
	bool ar, ak, has_result, has_mask, has_values, upload;
	bool create;                 /* a Create request: values = the set-by-create attributes (trc_sbc_table), no mask */
	u32 result, mask, v0, v1;    /* values in msg[v0..v1) (clipped to what was recorded) */
	u32 count;                   /* MIB upload response: the number of upload next commands; 0xffffffff = none */
};

static void layout(const struct trc_rec *r, struct trc_lay *L)
{
	const u8 *m = r->msg;
	u32 n = r->len < held(r) ? r->len : held(r), c0, cend;
	memset(L, 0, sizeof *L);
	L->count = 0xffffffffu;
	if (n < 8u) return;
	L->tci = get_be16(m);
	L->mt = m[2];
	L->action = m[2] & OMIO_MT_ACTION;
	L->ar = (m[2] & OMIO_MT_AR) != 0;
	L->ak = (m[2] & OMIO_MT_AK) != 0;
	L->dev = m[3];
	L->cls = L->hdr_cls = get_be16(m + 4);
	L->inst = get_be16(m + 6);
	if (L->dev != OMIO_DEV_BASE && L->dev != OMIO_DEV_EXT) return;
	L->ext = L->dev == OMIO_DEV_EXT;
	c0 = L->ext ? 10u : 8u;
	/* the content's end: baseline 40 (the trailer follows); extended 10 + its length field, clipped to the record */
	cend = L->ext ? (n >= 10u ? 10u + get_be16(m + 8) : n) : 40u;
	if (cend > n) cend = n;
	if (c0 >= cend) return;
	if (L->ak && !L->ar && ((OMIO_RESULT_ACTIONS >> L->action) & 1u)) {
		L->has_result = true;
		L->result = m[c0] & 15u;
	}
	if (L->ar && !L->ak && (L->action == OMIO_ACT_SET || L->action == OMIO_ACT_GET || L->action == 29u ||
				L->action == 28u)) {
		if (c0 + 2u <= cend) { L->has_mask = true; L->mask = get_be16(m + c0); }
		if (L->action == OMIO_ACT_SET || L->action == 29u) { L->has_values = true; L->v0 = c0 + 2u; L->v1 = cend; }
	} else if (L->ar && !L->ak && L->action == OMIO_ACT_CREATE) {   /* the set-by-create values, from the content's start */
		L->create = true;
		L->has_values = true; L->v0 = c0; L->v1 = cend;
	} else if (L->ak && !L->ar && L->action == OMIO_ACT_GET) {
		if (c0 + 3u <= cend) { L->has_mask = true; L->mask = get_be16(m + c0 + 1u); }
		/* baseline: 25 value bytes, then the optional-attribute and attribute-execution masks (content 28..31) */
		L->has_values = true; L->v0 = c0 + 3u; L->v1 = L->ext ? cend : c0 + 28u;
	} else if (!L->ar && !L->ak && L->action == 17u) {  /* AVC */
		if (c0 + 2u <= cend) { L->has_mask = true; L->mask = get_be16(m + c0); }
		L->has_values = true; L->v0 = c0 + 2u; L->v1 = cend;
	} else if (L->ak && !L->ar && L->action == OMIO_ACT_MIB_UPLOAD_NEXT && L->hdr_cls == OMIO_CLASS_DATA && !L->ext) {
		if (c0 + 6u <= cend) {
			L->upload = true;
			L->cls = get_be16(m + c0);
			L->inst = get_be16(m + c0 + 2u);
			L->has_mask = true;
			L->mask = get_be16(m + c0 + 4u);
			L->has_values = true; L->v0 = c0 + 6u; L->v1 = cend;
		}
	} else if (L->ak && !L->ar && L->action == OMIO_ACT_MIB_UPLOAD && c0 + 2u <= cend) {
		L->count = get_be16(m + c0);
	}
	if (L->v1 > n) L->v1 = n;
	if (L->v0 > L->v1) L->v0 = L->v1;
}

/* ------------------------------------------------------------------------------------------------ a message to give away */
/* the attributes of cls that may stay (trace_dec.h trc_mask_but's list); 0 = none */
static u32 keep_of(const char *p, u32 cls)
{
	while (p && *p) {
		u32 c = 0, m = 0;
		for (; *p >= '0' && *p <= '9'; p++) c = c * 10u + (u32)(*p - '0');
		if (*p++ != ':') return 0;
		for (;; p++) {
			if (*p >= '0' && *p <= '9') m = m << 4 | (u32)(*p - '0');
			else if (*p >= 'a' && *p <= 'f') m = m << 4 | (u32)(*p - 'a' + 10);
			else break;
		}
		if (c == cls) return m & 0xffffu;
		if (*p == ',') p++;
		else if (*p) return 0;
	}
	return 0;
}

static void mark(struct trc_rec *r, u32 lo, u32 hi)
{
	for (; lo < hi && lo < r->n; lo++) r->smap[lo] = 1;
}

/* bytes that should be padding: zero ones stay, anything else is of nobody knows what */
static void mark_rest(struct trc_rec *r, u32 lo, u32 hi)
{
	for (u32 i = lo; i < hi && i < r->n; i++)
		if (r->msg[i]) { mark(r, lo, hi); return; }
}

/* the attributes of msg[off..end) that keep does not name. A position is only known while every attribute before it has a
 * known size, so from the first one without a size on, all of it goes when a private one is still to come; so does what
 * follows a kept attribute of more than 8 bytes (a table: a Get answers its size, not a row) */
static void mark_attrs(struct trc_rec *r, const struct trc_attr *tab, u32 na, u32 mask, u32 keep, u32 off, u32 end)
{
	for (u32 a = 0; a < 16u; a++) {
		u32 bit = 0x8000u >> a, priv = mask & ~keep & (bit | (bit - 1u)), size;
		if (!(mask & bit)) continue;
		size = tab && a < na ? tab[a].size : 0;
		if (!size || off + size > end || (priv && !(priv & bit) && size > 8u)) {
			if (priv) mark(r, off, end);
			return;
		}
		if (priv & bit) mark(r, off, off + size);
		off += size;
	}
	mark_rest(r, off, end);
}

void trc_mask_but(struct trc_rec *r, const char *list)
{
	/* message types without a value, requests and answers: numbers, masks and results in the first bytes of the content */
	const u32 noval_ar = 1u << 6 | 1u << 9 | 1u << 11 | 1u << 12 | 1u << 13 | 1u << 14 | 1u << 15 | 1u << 25 | 1u << 26 | 1u << 28;
	const u32 noval_ak = 1u << 4 | 1u << 6 | 1u << 8 | 1u << 13 | 1u << 15 | 1u << 25 | 1u << 29;
	struct trc_lay L;
	u32 len = r->len < r->n ? r->len : r->n, c0, end, keep, na, any = 0, mask;
	const struct trc_attr *tab;
	layout(r, &L);
	if (len < 8u || (L.dev != OMIO_DEV_BASE && L.dev != OMIO_DEV_EXT)) {
		mark(r, len < 8u ? 0u : 8u, r->n);
		for (u32 i = 0; i < r->n; i++) if (r->smap[i]) r->msg[i] = 'x';
		r->masked = 1;
		return;
	}
	c0 = L.ext ? 10u : 8u;
	end = L.ext ? (len >= 10u ? 10u + get_be16(r->msg + 8) : len) : 40u;
	if (end > len) end = len;
	keep = keep_of(list, L.cls);
	if ((L.ar && !L.ak && ((noval_ar >> L.action) & 1u)) || (L.ak && !L.ar && ((noval_ak >> L.action) & 1u))) {
		mark_rest(r, c0 + 5u, end);
	} else if (L.create) {
		tab = trc_sbc_table(L.cls, &na, &mask);
		if (tab) mark_attrs(r, tab, na, mask, keep, L.v0, L.v1);
		else if (keep != 0xffffu) mark(r, L.v0, L.v1);
	} else if (L.has_mask && L.has_values && L.action != 29u) {
		tab = trc_attr_table(L.cls, &na);
		mark_attrs(r, tab, na, L.mask, keep, L.v0, L.v1);
	} else if (keep != 0xffffu) {
		mark(r, c0, end);                                /* values this reader has no layout for */
	}
	mark_rest(r, L.ext ? end + 4u : 48u, r->n);              /* past the message's own checksum */
	for (u32 i = 0; i < r->n; i++) {
		if (!r->smap[i]) continue;
		r->msg[i] = 'x';
		any = 1;
	}
	r->masked = 1;
	if (!any) return;
	/* the checksum of the real bytes would give a short value away: this one is of the bytes that are left */
	if (!L.ext) {
		if (r->n >= 48u) set_be32(r->msg + 44, r->len >= 48u ? crc32_aal5(r->msg, 44) : 0u);
	} else if (end + 4u <= len) {
		set_be32(r->msg + end, crc32_aal5(r->msg, end));
	}
}

/* ------------------------------------------------------------------------------------------------ value text */
static void put_hex(strbuf *sb, const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++) sb_printf(sb, "%02x", p[i]);
}

/* printable text: trailing NULs dropped, other bytes outside 0x20..0x7e and '\' as \xNN (ngd.json's escaping) */
static void put_text(strbuf *sb, const u8 *p, u32 n)
{
	while (n && p[n - 1] == 0) n--;
	for (u32 i = 0; i < n; i++) {
		if (p[i] >= 0x20 && p[i] < 0x7f && p[i] != '\\') sb_putc(sb, (char)p[i]);
		else sb_printf(sb, "\\x%02x", p[i]);
	}
}

static u32 be_n(const u8 *p, u32 n)
{
	u32 v = 0;
	for (u32 i = 0; i < n; i++) v = v << 8 | p[i];
	return v;
}

/* one ME 171 received-frame VLAN tagging operation table row (G.988 9.3.13, INFERENCE): four words — filter outer
 * (priority 4 bits, VID 13, TPID/DEI 3), filter inner (the same + an ethertype 4 bits), treatment (tags to remove 2,
 * outer priority 4, VID 13, TPID/DEI 3), treatment inner (priority 4, VID 13, TPID/DEI 3) */
struct xv { u32 fo_p, fo_v, fo_t, fi_p, fi_v, fi_t, eth, rm, to_p, to_v, to_t, ti_p, ti_v, ti_t; };
static void xv_split(const u8 *p, struct xv *x)
{
	u32 w1 = get_be32(p), w2 = get_be32(p + 4), w3 = get_be32(p + 8), w4 = get_be32(p + 12);
	x->fo_p = w1 >> 28; x->fo_v = (w1 >> 15) & 0x1fffu; x->fo_t = (w1 >> 12) & 7u;
	x->fi_p = w2 >> 28; x->fi_v = (w2 >> 15) & 0x1fffu; x->fi_t = (w2 >> 12) & 7u; x->eth = w2 & 15u;
	x->rm = w3 >> 30; x->to_p = (w3 >> 16) & 15u; x->to_v = (w3 >> 3) & 0x1fffu; x->to_t = w3 & 7u;
	x->ti_p = (w4 >> 16) & 15u; x->ti_v = (w4 >> 3) & 0x1fffu; x->ti_t = w4 & 7u;
}

/* the three default rows G.988 names: the filter fields at their "do not filter" values with outer/inner priority
 * 15/15 (untagged), 15/14 (single-tagged), 14/14 (double-tagged) */
static const char *xv_default(const struct xv *x)
{
	if (x->fo_v != 4096u || x->fi_v != 4096u || x->fo_t || x->fi_t || x->eth) return NULL;
	if (x->fo_p == 15u && x->fi_p == 15u) return "default rule for untagged frames";
	if (x->fo_p == 15u && x->fi_p == 14u) return "default rule for single-tagged frames";
	if (x->fo_p == 14u && x->fi_p == 14u) return "default rule for double-tagged frames";
	return NULL;
}

static void xv_text(strbuf *sb, const u8 *p)
{
	struct xv x;
	const char *d;
	xv_split(p, &x);
	sb_printf(sb, "filter outer prio %u vid %u tpid/dei %u, inner prio %u vid %u tpid/dei %u, ethertype %u; "
		     "treatment remove %u, outer prio %u vid %u tpid/dei %u, inner prio %u vid %u tpid/dei %u",
		     x.fo_p, x.fo_v, x.fo_t, x.fi_p, x.fi_v, x.fi_t, x.eth, x.rm, x.to_p, x.to_v, x.to_t, x.ti_p, x.ti_v, x.ti_t);
	d = xv_default(&x);
	if (d) sb_printf(sb, " (%s)", d);
}

static void xv_json(strbuf *sb, const u8 *p)
{
	struct xv x;
	const char *d;
	xv_split(p, &x);
	sb_printf(sb, "{\"filter_outer\":{\"prio\":%u,\"vid\":%u,\"tpid_dei\":%u},\"filter_inner\":{\"prio\":%u,\"vid\":%u,"
		     "\"tpid_dei\":%u},\"ethertype\":%u,\"remove\":%u,\"treat_outer\":{\"prio\":%u,\"vid\":%u,\"tpid_dei\":%u},"
		     "\"treat_inner\":{\"prio\":%u,\"vid\":%u,\"tpid_dei\":%u},\"default\":",
		     x.fo_p, x.fo_v, x.fo_t, x.fi_p, x.fi_v, x.fi_t, x.eth, x.rm, x.to_p, x.to_v, x.to_t, x.ti_p, x.ti_v, x.ti_t);
	d = xv_default(&x);
	if (d) omng_json_str(sb, d);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"raw\":\"");           /* the 16-byte row verbatim, so a harvest can re-emit it (diagnose.uc trace_attrs reads v.raw) */
	put_hex(sb, p, 16);
	sb_putc(sb, '"');
	sb_putc(sb, '}');
}

/* the attribute-by-attribute walk shared by the text and JSON renderers. cb gets each attribute (index 1-based, its
 * layout, its bytes, secret?, masked?) or, once, the reason the walk stopped early (stop != NULL; p NULL; a = the layout
 * when the attribute is known but its value is cut, else NULL; secret = a marked byte in what is left). */
typedef void (*attr_cb)(strbuf *sb, u32 idx, const struct trc_attr *a, const u8 *p, bool secret, bool masked, const char *stop,
			u32 k);
static u32 walk(strbuf *sb, const struct trc_rec *r, const struct trc_lay *L, attr_cb cb)
{
	u32 na, off = L->v0, k = 0, mask = L->mask;
	const struct trc_attr *tab;
	if (!L->has_values) return 0;
	if (L->create) tab = trc_sbc_table(L->cls, &na, &mask);   /* a Create walks its class's set-by-create mask */
	else if (!L->has_mask) return 0;
	else tab = trc_attr_table(L->cls, &na);
	if (!tab || !mask) return 0;
	for (u32 a = 0; a < 16u; a++) {
		u32 bit = 0x8000u >> a;
		if (!(mask & bit)) continue;
		bool msk = r->masked != 0;
		if (a >= na) {
			cb(sb, a + 1u, NULL, NULL, marked(r, off, L->v1), msk, "attribute layout not known to this decoder", k++);
			break;
		}
		if (off + tab[a].size > L->v1) {
			cb(sb, a + 1u, &tab[a], NULL, marked(r, off, L->v1), msk,
			   off >= L->v1 ? "not in this message (the values end before it)" : "value cut at the end of the value bytes", k++);
			break;
		}
		cb(sb, a + 1u, &tab[a], r->msg + off, marked(r, off, off + tab[a].size), msk, NULL, k++);
		off += tab[a].size;
	}
	return k;
}

static void attr_value_text(strbuf *sb, const struct trc_attr *a, const u8 *p)
{
	switch (a->type) {
	case TRC_U: sb_printf(sb, "%u", be_n(p, a->size)); break;
	case TRC_P: sb_printf(sb, "0x%04x", be_n(p, a->size)); break;
	case TRC_S: sb_putc(sb, '"'); put_text(sb, p, a->size); sb_putc(sb, '"'); break;
	case TRC_VF:
		for (u32 i = 0; i < a->size / 2u; i++) {
			u32 tci = get_be16(p + 2u * i);
			sb_printf(sb, "%s%u/%u", i ? " " : "", tci & 0xfffu, tci >> 13);
		}
		sb_puts(sb, " (vid/prio of the 12 slots)");
		break;
	case TRC_XV: put_hex(sb, p, a->size); sb_puts(sb, " = "); xv_text(sb, p); break;
	default: put_hex(sb, p, a->size); break;
	}
}

static void cb_text(strbuf *sb, u32 idx, const struct trc_attr *a, const u8 *p, bool secret, bool masked, const char *stop,
		    u32 k)
{
	(void)k;
	if (stop) {
		sb_printf(sb, "      attr %u", idx);
		if (a) sb_printf(sb, " %s", a->name);
		sb_printf(sb, ": %s%s\n", stop, secret ? TRC_SECRET_TAG : "");
		return;
	}
	sb_printf(sb, "      attr %u %s = ", idx, a->name);
	if (secret && masked) sb_puts(sb, "[masked]");
	else attr_value_text(sb, a, p);
	if (secret) sb_puts(sb, TRC_SECRET_TAG);      /* the LAST thing on the line (the marker contract, trace_dec.h) */
	sb_putc(sb, '\n');
}

/* an attribute's decoded value as JSON ("value" of trc_json's attribute objects; --assist's attrs) */
static void json_value(strbuf *sb, const struct trc_attr *a, const u8 *p)
{
	switch (a->type) {
	case TRC_U: case TRC_P: sb_printf(sb, "%u", be_n(p, a->size)); break;
	case TRC_S: {
		char t[4 * 25 + 1];
		strbuf ts;
		sb_init(&ts, t, sizeof t);
		put_text(&ts, p, a->size);
		omng_json_str(sb, t);
		break;
	}
	case TRC_VF:
		sb_putc(sb, '[');
		for (u32 i = 0; i < a->size / 2u; i++) {
			u32 tci = get_be16(p + 2u * i);
			sb_printf(sb, "%s{\"vid\":%u,\"prio\":%u,\"cfi\":%u}", i ? "," : "", tci & 0xfffu, tci >> 13, (tci >> 12) & 1u);
		}
		sb_putc(sb, ']');
		break;
	case TRC_XV: xv_json(sb, p); break;
	default: sb_puts(sb, "\""); put_hex(sb, p, a->size); sb_puts(sb, "\""); break;
	}
}

static void cb_json(strbuf *sb, u32 idx, const struct trc_attr *a, const u8 *p, bool secret, bool masked, const char *stop,
		    u32 k)
{
	bool hide = secret && masked;
	if (k) sb_putc(sb, ',');
	sb_printf(sb, "{\"index\":%u,\"name\":", idx);
	if (stop) {
		if (a) omng_json_str(sb, a->name);
		else sb_puts(sb, "null");
		sb_puts(sb, ",\"secret\":");
		omng_json_bool(sb, secret);
		sb_puts(sb, ",\"value\":null,\"error\":");
		omng_json_str(sb, stop);
		sb_putc(sb, '}');
		return;
	}
	omng_json_str(sb, a->name);
	sb_puts(sb, ",\"raw\":");
	if (hide) sb_puts(sb, "null");
	else {
		sb_putc(sb, '"');
		put_hex(sb, p, a->size);
		sb_putc(sb, '"');
	}
	sb_puts(sb, ",\"secret\":");
	omng_json_bool(sb, secret);
	sb_puts(sb, ",\"value\":");
	if (hide) sb_puts(sb, "null");
	else json_value(sb, a, p);
	sb_putc(sb, '}');
}

/* ------------------------------------------------------------------------------------------------ renderers */
static const char *dir_name(u32 d) { return d ? "up" : "down"; }

void trc_text(strbuf *sb, const struct trc_rec *r)
{
	struct trc_lay L;
	const char *tn, *cn;
	layout(r, &L);
	sb_printf(sb, "#%u t=%us %s %s", r->seq, r->clock_s, dir_name(r->dir), r->dir ? "ONU>OLT" : "OLT>ONU");
	if (r->len < 8u) {
		sb_printf(sb, " short message (%u bytes)%s\n", r->len, r->secret ? TRC_SECRET_TAG : "");
		return;
	}
	if (L.dev != OMIO_DEV_BASE && L.dev != OMIO_DEV_EXT) {
		sb_printf(sb, " device id 0x%02x (not OMCI baseline/extended), %u bytes%s%s\n", L.dev, r->len,
			     r->secret && r->masked ? " [masked]" : "", r->secret ? TRC_SECRET_TAG : "");
		return;
	}
	tn = trc_type_name(L.action);
	sb_printf(sb, " tci=0x%04x ", L.tci);
	if (tn) sb_puts(sb, tn);
	else sb_printf(sb, "type %u", L.action);
	sb_puts(sb, L.ar && !L.ak ? " request" : L.ak && !L.ar ? " response" : L.ar && L.ak ? " (AR+AK)" : "");
	cn = trc_class_name(L.hdr_cls);
	sb_printf(sb, " class %u", L.hdr_cls);
	if (cn) sb_printf(sb, " (%s)", cn);
	sb_printf(sb, " inst 0x%04x", get_be16(r->msg + 6));
	if (L.upload) {
		sb_printf(sb, " uploads ME %u", L.cls);
		if ((cn = trc_class_name(L.cls))) sb_printf(sb, " (%s)", cn);
		sb_printf(sb, " inst 0x%04x", L.inst);
	}
	if (L.has_result) {
		const char *rn = trc_result_name(L.result);
		sb_printf(sb, " result %u", L.result);
		if (rn) sb_printf(sb, " (%s)", rn);
	}
	if (L.has_mask) sb_printf(sb, " mask 0x%04x", L.mask);
	if (L.count != 0xffffffffu) sb_printf(sb, " upload commands %u", L.count);
	if (r->flags & OMIO_TRF_EXT) sb_puts(sb, " [extended]");
	if (r->flags & OMIO_TRF_TRUNC) sb_printf(sb, " [%u bytes, first %u kept]", r->len, held(r));
	if (r->flags & OMIO_TRF_INTERNAL) sb_puts(sb, " [not sent: the answer to a message the OLT did not send]");
	if (r->flags & OLOG_F_NOANSWER) sb_puts(sb, " [no answer: omcid did not answer it]");   /* the refused log */
	if (r->secret && r->masked) sb_puts(sb, " [masked]");
	if (r->secret) sb_puts(sb, TRC_SECRET_TAG);   /* the LAST thing on the line (the marker contract, trace_dec.h) */
	sb_putc(sb, '\n');
	walk(sb, r, &L, cb_text);
}

void trc_json(strbuf *sb, const struct trc_rec *r)
{
	struct trc_lay L;
	const char *s;
	u32 n = r->len < held(r) ? r->len : held(r);
	layout(r, &L);
	sb_printf(sb, "{\"seq\":%u,\"clock_s\":%u,\"dir\":\"%s\",\"len\":%u,\"truncated\":", r->seq, r->clock_s,
		     dir_name(r->dir), r->len);
	omng_json_bool(sb, r->flags & OMIO_TRF_TRUNC);
	sb_puts(sb, ",\"secret\":");
	omng_json_bool(sb, r->secret);
	sb_puts(sb, ",\"masked\":");
	omng_json_bool(sb, r->secret && r->masked);
	sb_puts(sb, ",\"extended\":");
	omng_json_bool(sb, r->flags & OMIO_TRF_EXT);
	sb_puts(sb, ",\"sent\":");                  /* false: held back by omcid (DROPPED, with INTERNAL: an injected answer) */
	omng_json_bool(sb, !(r->flags & OMIO_TRF_DROPPED));
	sb_puts(sb, ",\"injected_answer\":");
	omng_json_bool(sb, r->flags & OMIO_TRF_INTERNAL);
	if (r->flags & OLOG_F_NOANSWER) sb_puts(sb, ",\"no_answer\":true");   /* the refused log's unanswered request */
	if (r->len >= 8u) {
		sb_printf(sb, ",\"tci\":%u,\"type\":%u,\"type_name\":", L.tci, L.action);
		s = trc_type_name(L.action);
		if (s) omng_json_str(sb, s);
		else sb_puts(sb, "null");
		sb_puts(sb, ",\"ar\":");
		omng_json_bool(sb, L.ar);
		sb_puts(sb, ",\"ak\":");
		omng_json_bool(sb, L.ak);
		sb_printf(sb, ",\"dev\":%u,\"class\":%u,\"class_name\":", L.dev, L.hdr_cls);
		s = trc_class_name(L.hdr_cls);
		if (s) omng_json_str(sb, s);
		else sb_puts(sb, "null");
		sb_printf(sb, ",\"inst\":%u", get_be16(r->msg + 6));
		if (L.upload) {
			sb_printf(sb, ",\"uploaded\":{\"class\":%u,\"class_name\":", L.cls);
			s = trc_class_name(L.cls);
			if (s) omng_json_str(sb, s);
			else sb_puts(sb, "null");
			sb_printf(sb, ",\"inst\":%u}", L.inst);
		} else {
			sb_puts(sb, ",\"uploaded\":null");
		}
		if (L.has_result) {
			sb_printf(sb, ",\"result\":%u,\"result_name\":", L.result);
			s = trc_result_name(L.result);
			if (s) omng_json_str(sb, s);
			else sb_puts(sb, "null");
		} else {
			sb_puts(sb, ",\"result\":null,\"result_name\":null");
		}
		if (L.has_mask) sb_printf(sb, ",\"mask\":%u", L.mask);
		else sb_puts(sb, ",\"mask\":null");
		if (L.count != 0xffffffffu) sb_printf(sb, ",\"upload_commands\":%u", L.count);
		sb_puts(sb, ",\"attrs\":[");
		walk(sb, r, &L, cb_json);
		sb_putc(sb, ']');
	}
	sb_puts(sb, ",\"hex\":\"");
	put_hex(sb, r->msg, n);
	sb_puts(sb, "\",\"secret_mask\":");          /* "ff" at every byte of hex to mask (the marker contract) */
	if (!r->secret) sb_puts(sb, "null");
	else {
		sb_putc(sb, '"');
		for (u32 i = 0; i < n; i++) sb_puts(sb, r->smap[i] ? "ff" : "00");
		sb_putc(sb, '"');
	}
	{
		const char *o = olog_origin_name(r->origin);
		sb_printf(sb, ",\"mono_ms\":%llu,\"origin\":", (unsigned long long)r->clock_s * 1000ull + r->ms);
		if (o) omng_json_str(sb, o);
		else sb_puts(sb, "null");
	}
	sb_putc(sb, '}');
}

struct asel {
	struct trc_lay L;
	bool used, up, has_res, uni_create, tcont_set, set171;
	u32 ty, cls, res;
};

static void assist_sel(const struct trc_rec *r, struct asel *x)
{
	memset(x, 0, sizeof *x);
	layout(r, &x->L);
	x->used = r->len >= 8u;
	x->up = r->dir != 0;
	x->ty = x->L.action;
	x->cls = x->L.hdr_cls;
	x->has_res = x->L.has_result;
	x->res = x->L.result;
	x->uni_create = x->ty == OMIO_ACT_CREATE && (x->cls == 47u || x->cls == 171u);
	x->tcont_set = x->ty == OMIO_ACT_SET && x->cls == 262u;      /* the Alloc-ID the OLT writes (IOP 0x02) */
	x->set171 = x->ty == OMIO_ACT_SET && x->cls == 171u;         /* the ext-VLAN tagging rows the OLT SETs — harvested for the ALCL multi-ME consolidation */
}

bool trc_assist_keep(const struct trc_rec *r)
{
	struct asel x;
	assist_sel(r, &x);
	if (!x.used) return false;
	return !(x.up && !x.uni_create && (!x.has_res || x.res == 0u || x.res == 6u));
}

/* attrs of a downstream Create of 47 / 171 or Set of 262: "<index>":<value | null>, in the decoder's order */
static void cb_assist_attr(strbuf *sb, u32 idx, const struct trc_attr *a, const u8 *p, bool secret, bool masked, const char *stop,
			   u32 k)
{
	if (k) sb_putc(sb, ',');
	sb_printf(sb, "\"%u\":", idx);
	if (stop || (secret && masked)) sb_puts(sb, "null");
	else json_value(sb, a, p);
}

bool trc_assist_rec(strbuf *sb, const struct trc_rec *r, bool comma)
{
	struct asel x;
	if (!trc_assist_keep(r)) return false;
	assist_sel(r, &x);
	if (comma) sb_putc(sb, ',');
	sb_printf(sb, "\n{\"seq\":%u,\"t\":%u,\"dir\":\"%s\",\"type\":%u,\"cls\":%u,\"inst\":%u,\"result\":", r->seq,
		     r->clock_s, dir_name(r->dir), x.ty, x.cls, get_be16(r->msg + 6));
	if (x.has_res) sb_printf(sb, "%u", x.res);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"attrs\":{");
	if (!x.up && (x.uni_create || x.tcont_set || x.set171)) walk(sb, r, &x.L, cb_assist_attr);
	/* the transaction id (a request the OLT sends again with the same one = our answer was not taken), and a
	 * downstream Get's attribute mask (which attributes the OLT read) — the assistant's MIB-reset-loop trigger */
	sb_printf(sb, "},\"tci\":%u", x.L.tci);
	if (!x.up && x.ty == OMIO_ACT_GET) {
		if (x.L.has_mask) sb_printf(sb, ",\"mask\":%u", x.L.mask);
		else sb_puts(sb, ",\"mask\":null");
	}
	sb_putc(sb, '}');
	return true;
}

/* the identity attributes of a class (attribute indexes), 0 = none */
static u32 ident_mask(u32 cls)
{
	return cls == 256u ? (1u << 1) | (1u << 2) : (cls == 257u || cls == 7u) ? (1u << 1) : 0u;
}

struct ident_ctx { u32 want; u32 n; };
static struct ident_ctx ictx;

static bool ident_attr(u32 idx, const char *stop, bool secret, bool masked)
{
	return !stop && !(secret && masked) && idx < 32u && (ictx.want & (1u << idx));
}

static void cb_ident_count(strbuf *sb, u32 idx, const struct trc_attr *a, const u8 *p, bool secret, bool masked,
			   const char *stop, u32 k)
{
	(void)sb; (void)a; (void)p; (void)k;
	if (ident_attr(idx, stop, secret, masked)) ictx.n++;
}

static void cb_ident(strbuf *sb, u32 idx, const struct trc_attr *a, const u8 *p, bool secret, bool masked, const char *stop,
		     u32 k)
{
	(void)k;
	if (!ident_attr(idx, stop, secret, masked)) return;
	if (ictx.n++) sb_putc(sb, ',');
	sb_printf(sb, "\"%u\":\"", idx);
	put_hex(sb, p, a->size);
	sb_putc(sb, '"');
}

bool trc_assist_ident(strbuf *sb, const struct trc_rec *r, bool comma)
{
	struct asel x;
	u32 icls, inst;
	assist_sel(r, &x);
	if (!x.used || !x.up || (x.ty != OMIO_ACT_GET && x.ty != OMIO_ACT_MIB_UPLOAD_NEXT) || (x.has_res && x.res != 0u))
		return false;
	if (x.ty == OMIO_ACT_MIB_UPLOAD_NEXT && x.L.upload) { icls = x.L.cls; inst = x.L.inst; }
	else { icls = x.L.hdr_cls; inst = get_be16(r->msg + 6); }
	ictx.want = ident_mask(icls);
	if (!ictx.want || x.L.cls != icls) return false;        /* (the walk decodes x.L.cls: the same class by construction) */
	ictx.n = 0;
	walk(sb, r, &x.L, cb_ident_count);                      /* writes nothing: is there an identity attribute at all? */
	if (!ictx.n) return false;
	ictx.n = 0;
	if (comma) sb_putc(sb, ',');
	sb_printf(sb, "\n{\"seq\":%u,\"t\":%u,\"cls\":%u,\"inst\":%u,\"raw\":{", r->seq, r->clock_s, icls, inst);
	walk(sb, r, &x.L, cb_ident);
	sb_puts(sb, "}}");
	return true;
}

void trc_raw(strbuf *sb, const struct trc_rec *r)
{
	sb_printf(sb, "%u %u %s %u 0x%02x ", r->seq, r->clock_s, dir_name(r->dir), r->len, r->flags);
	put_hex(sb, r->msg, held(r));                    /* format 3: the whole message (48 bytes at least, zero past len) */
	if (r->secret) sb_puts(sb, TRC_SECRET_TAG);   /* the LAST thing on the line (the marker contract, trace_dec.h) */
	sb_putc(sb, '\n');
}

void trc_hex(strbuf *sb, const struct trc_rec *r)
{
	u32 n = r->len < held(r) ? r->len : held(r);
	sb_puts(sb, "      [hex: ");
	put_hex(sb, r->msg, n);
	sb_putc(sb, ']');
	if (r->secret) sb_puts(sb, TRC_SECRET_TAG);
	sb_putc(sb, '\n');
}

/* libpcap classic format, written big-endian (magic a1b2c3d4 in file order; readers take either byte order), version
 * 2.4, snaplen 65535, link type 1 (Ethernet) */
void trc_pcap_header(u8 out[TRC_PCAP_HDR])
{
	memset(out, 0, TRC_PCAP_HDR);
	set_be32(out, 0xa1b2c3d4u);
	set_be16(out + 4, 2);
	set_be16(out + 6, 4);
	set_be32(out + 16, 65535u);
	set_be32(out + 20, 1u);
}

/* one frame: dst/src = the ONU / the OLT by direction (locally administered 02:00:00 + "ONU" / "OLT", so a filter
 * `eth.src == 02:00:00:4f:4c:54` selects downstream), ethertype 0x88B5, the recorded bytes (the whole message, 48 at least);
 * orig_len = the message's real length + 14 when it was longer than what is recorded (a message past OLOG_MSG_MAX: Wireshark
 * then marks the frame truncated). ts = clock_s; microseconds = the record's milliseconds. Returns the frame's bytes. */
u32 trc_pcap_rec(u8 *out, const struct trc_rec *r)
{
	static const u8 olt[6] = { 0x02, 0x00, 0x00, 'O', 'L', 'T' }, onu[6] = { 0x02, 0x00, 0x00, 'O', 'N', 'U' };
	u32 n = held(r), cap = 14u + n, orig = r->len > n ? 14u + r->len : cap;
	set_be32(out, r->clock_s);
	set_be32(out + 4, r->ms * 1000u);
	set_be32(out + 8, cap);
	set_be32(out + 12, orig);
	memcpy(out + 16, r->dir ? olt : onu, 6);          /* destination */
	memcpy(out + 22, r->dir ? onu : olt, 6);          /* source */
	set_be16(out + 28, TRC_ETHERTYPE);
	memcpy(out + 30, r->msg, n);
	return 16u + cap;
}
