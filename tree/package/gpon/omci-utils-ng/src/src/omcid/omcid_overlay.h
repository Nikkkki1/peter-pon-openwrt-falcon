/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_OVERLAY_H
#define OMCID_OVERLAY_H
#include "base/base.h"

struct omci_ctx;
struct mib;
struct me;

#define OMCID_OV_MAX      96u       /* entries in force / wanted (a compile names ~20 on the busiest corpus line) */
#define OMCID_OV_VAL      24u       /* the widest overridden attribute: ME 84 attr 1 (24 B); a row is 16 B */
#define OMCID_OV_IMG      56u       /* a LOCAL create's image: the widest class it makes, ME 171 (50 B) */
#define OMCID_OV_NOTE     72u
#define OMCID_OV_LOCAL_LO 0xF000u
#define OMCID_OV_LOCAL_HI 0xF0FFu

enum { OMCID_OV_ATTR = 1, OMCID_OV_ROW = 2, OMCID_OV_LOCAL = 3 };

/* one overlay entry (what a compile wants; the store adds the shadow) */
struct omcid_ov {
	u8   op;                    /* OMCID_OV_* */
	u8   rule;                  /* 1..7: the placement rule (R1..R7) that named it */
	u16  cls, inst;
	u8   attr;                  /* ATTR: the attribute; ROW: 6; LOCAL: 0 */
	u8   len;                   /* ATTR: the value's size; ROW: 16 */
	u8   val[OMCID_OV_VAL];     /* ATTR: the value; ROW: the row (its filter key = bytes 0-7) */
	u8   img[OMCID_OV_IMG];     /* LOCAL: the create's image (the class's attribute layout; mec's create, hidden) */
	u32  ident;                 /* LOCAL: what the instance IS for its rule (a bridge port's TP type << 16 | bridge, an
				     * ext-VLAN ME's association << 16 | pointer): a later compile gives that id to the same
				     * identity only (omcid_place.c local_id) */
	char note[OMCID_OV_NOTE];   /* the Service Map's overlay[].note */
};
struct omcid_ov_set {
	u32 n;
	struct omcid_ov e[OMCID_OV_MAX];
};

/* drop every entry WITHOUT undoing it (the MIB was rebuilt: nothing of it is left) */
void omcid_overlay_clear(void);
/* the number of entries in force */
u32  omcid_overlay_count(void);
/* entry i in force (NULL past the last): the Service Map's overlay[] */
const struct omcid_ov *omcid_overlay_at(u32 i);
/* is (cls, inst) a LOCAL instance (hidden from every OLT-visible path)? An id of a LOCAL bridge port is local for every class
 * it names: its ME 84 and the children its create made (48 / 49 / 50 / 79) */
bool omcid_overlay_is_local(u16 cls, u16 inst);

/* the realisation: make what is in force equal `want` — what it no longer names undone (the OLT's value / row back, a LOCAL
 * deleted), the rest applied in order (LOCAL creates, then attributes — one write per ME —, then rows). Nothing applied
 * twice: an entry in force with the same value stays as it is. Returns the number of writes, < 0 = a write was refused
 * (the rest still ran; the refused entry is not in force). */
int  omcid_overlay_apply(struct omci_ctx *ctx, struct mib *mib, const struct omcid_ov_set *want);
struct omcid_ov_refusal { bool any; u8 op, attr, rule; u16 cls, inst; int rc; };   /* rule: the refused entry's */
bool omcid_overlay_refusal(struct omcid_ov_refusal *r);

/* ---- the OLT's view ---- */
/* the OLT's image of me: data (a copy of me->data) gets the shadow of every overridden attribute */
void omcid_overlay_olt_image(const struct me *me, u8 *data);
/* the OLT's value of one attribute of (cls, inst) into out (size bytes): true = overridden (out = the shadow) */
bool omcid_overlay_olt_value(u16 cls, u16 inst, u8 attr, u8 *out, u32 size);
/* msg_handle, origin OLT, around a read (Get / Get next / Get current data): the shadows in me->data and ME 171's table
 * copy in the OLT's view while the handler runs; end puts the effective values back */
void omcid_overlay_view_begin(struct me *me);
void omcid_overlay_view_end(struct me *me);
bool omcid_overlay_view_on(void);
/* msg_handle, origin OLT, around a Set whose mask names an attribute the overlay overrides on me while an override of me is
 * applied: begin puts the OLT's image in me->data (true) and the handler runs on it; false = none named (the Set runs on the
 * effective image: what it names is the OLT's in both) or none applied (me->data IS the OLT's image);
 * end (only after a true begin; me as the handler left it, ok = it answered done) makes me->data's values the shadows of every
 * override of the ME, each waiting for the next compile — or, where the Set moved nothing, puts the effective image back */
bool omcid_overlay_set_begin(struct me *me, u16 mask);
void omcid_overlay_set_end(struct me *me, bool ok);
/* msg_handle, origin OLT, after a write the handler ran (Create / Delete / Set / Set table; result r): a row of the OLT's
 * may have taken an overlay row's place (the row entries of the ME wait for the compile); a Delete drops the ME's entries;
 * a Create of a LOCAL id was yielded before (omcid_overlay_yield) */
void omcid_overlay_olt_wrote(struct mib *mib, u16 cls, u16 inst, u8 action, u16 mask, u8 result);
/* msg_handle, origin OLT: the OLT creates an id of a LOCAL family (a bridge port and its ME 84 / 48 / 49 / 50 / 79 share
 * one) — every LOCAL instance of the family at that id goes, newest first, and every entry of the family there; the OLT's
 * Create proceeds; the next compile picks another id */
void omcid_overlay_yield(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst);
/* ... and an OLT ME the overlay moved into the place an OLT request now names: its attributes back as the OLT has them */
void omcid_overlay_give_back(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst);

/* ---- the VLAN group's side (omcid_me_vlan.c) ---- */
enum { OMCID_OV_ROWS_OLT = 0, OMCID_OV_ROWS_OURS, OMCID_OV_ROWS_RESTORE };
/* how ev_entry_set marks the row it writes now: OLT (a row of the OLT's: any overlay mark on that key goes), OURS (the
 * overlay's: the OLT row it replaces kept as its shadow), RESTORE (the OLT's own row put back) */
u8   omcid_overlay_rows_mode(void);
/* ME 171 inst's rows as the OLT wrote them (an overlay row replaced by its shadow, or left out), in programmed order: the
 * number of rows (at most max) */
u32  omcid_ev_olt_rows(u16 inst, u8 (*rows)[16], u32 max);
/* the row with the filter of `key` (its bytes 0-7, compared as the VLAN group merges rows) on ME 171 inst: false = none */
struct omcid_ev_rowinfo {
	u8   data[16];
	bool ours;                     /* written by the overlay */
	bool has_olt;                  /* ... over the OLT's row olt[] (put back when the overlay lets the row go) */
	u8   olt[16];
};
bool omcid_ev_row_find(u16 inst, const u8 *key, struct omcid_ev_rowinfo *ri);

/* the ext-VLAN API's side (omcid_api_vlan.c): does a key hold LAN port `lan`'s ext-VLAN slot (true + *key) */
bool omcid_ev_lan_held(u32 lan, u32 *key);
/* the key whose table LAN port `lan`'s row names now (the last one written), 0 = none */
u32 omcid_ev_lan_runs(u32 lan);
/* after a compile: every table where it leads now (omcid_me_vlan.c, ev_port_leads) */
void omcid_ev_ports_sync(struct omci_ctx *ctx, struct mib *mib);
/* ME 171 me_id gives its place up (its rows kept) until that says otherwise */
void omcid_ev_leave(struct omci_ctx *ctx, u16 me_id);

/* ---- the one ME 171 row decoder (G.988 9.3.13 attribute 6), shared by the Service Map and the realisation ---- */
struct omcid_ev_fields {
	u8  f_o_prio, f_i_prio;        /* 15 = no tag at that position, 14 = the default rule, 8 = any priority */
	u16 f_o_vid, f_i_vid;          /* 4096 = any VID */
	u8  f_o_tpid, f_i_tpid, f_ety;
	u8  t_remove;                  /* 0..2 tags removed, 3 = discard */
	u16 pad;                       /* word 3 bits 29:20: G.988 padding (R6 reads it) */
	u8  t_o_prio, t_i_prio;        /* 15 = no tag added; 8 / 9 = copy from inner / outer; 10 = DSCP */
	u16 t_o_vid, t_i_vid;          /* 4096 / 4097 = copy from inner / outer */
	u8  t_o_tpid, t_i_tpid;
};
void omcid_ev_row_decode(const u8 *row, struct omcid_ev_fields *f);
/* the VLAN group's row semantics: a delete row (G.988 9.3.13: the treatment at every maximum) · two rows of the same filter
 * (the fields a filter does not test ignored) = 0 */
bool omcid_ev_row_is_delete(const u8 *row);
int  omcid_ev_row_key_cmp(const u8 *a, const u8 *b);

#define OMCID_EV_OWN_MAX 17u   /* the uvlan row + OMCID_INTENT_TR_MAX tvlan rows (omcid_place.c asserts it) */
/* after a compile: ME 171 inst's table re-programmed when the owner's rows it holds are not the ones it put first */
void omcid_ev_owner_sync(struct omci_ctx *ctx, u16 inst);
/* a frame as the GPE's ext-VLAN stage sees it: 0 / 1 / 2 tags, [0] the outer (a single tag is [0]), ety the Ethertype class
 * (G.988 9.3.13 filter codes: 1 IPoE, 2 PPPoE, 3 ARP, 4 IPv6; 0 another); a treated frame's pcp OMCID_EV_PCP_UNKNOWN = a
 * priority the walk cannot tell */
struct omcid_ev_frame { u8 ntags; u16 vid[2]; u8 pcp[2]; u8 ety; };
#define OMCID_EV_PCP_UNKNOWN 0xffu
int  omcid_ev_walk(struct omci_ctx *ctx, u16 inst, u8 ds, const struct omcid_ev_frame *f, struct omcid_ev_frame *o);
/* the same over rows alone (their actions in row order: the ME 78 merge's head, as m78_merge issues them) — -3 for more than
 * OMCID_EV_WALK_MAX rows (never a walk of part of them) */
#define OMCID_EV_WALK_MAX 64u
int  omcid_ev_walk_rows(struct omci_ctx *ctx, const u8 (*rows)[16], u32 n, u8 ds, const struct omcid_ev_frame *f,
			struct omcid_ev_frame *o);

struct omcid_ev_prog;
/* the program a ME 171 table WOULD run: ME 171 *holder's rows as the OLT left them (an overlay row taken off, the OLT's under
 * it put back in its place; holder NULL: the three rows a create makes) with `rows` written over them in order AS THE OVERLAY
 * WRITES A ROW (a row of a held filter in its place, its default flag kept; a new one where the OLT's vendor arm puts it — HWTC
 * at the head, ALCL / other appended and the table sorted), downstream mode ds_mode, built by the vendor arm without the
 * owner's rows (named after the choice the judge serves; they go first on whichever ME holds the slot) -> *p. 0, or -3: it
 * cannot be built (a filter the builder refuses, a 65th rule in a direction, more rows than the judge holds). Writes nothing */
int  omcid_ev_prog_over(struct omci_ctx *ctx, const u16 *holder, u8 ds_mode, const u8 (*rows)[16], u32 n,
			struct omcid_ev_prog *p);
int  omcid_ev_prog_of(struct omci_ctx *ctx, u16 inst, struct omcid_ev_prog *p);
/* `rows` as actions in row order, each direction (the ME 78 merge's head: m78_merge's filter2action, downstream mode 0) */
int  omcid_ev_prog_rows(struct omci_ctx *ctx, const u8 (*rows)[16], u32 n, struct omcid_ev_prog *p);
/* frame f through a program, as omcid_ev_walk (first match: the non-default rules in order, then the default ones); *hit (may
 * be NULL) the action that took it, NULL none */
int  omcid_ev_prog_walk(const struct omcid_ev_prog *p, u8 ds, const struct omcid_ev_frame *f, struct omcid_ev_frame *o,
			const u8 **hit);

#endif
