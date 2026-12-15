/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_PRESENT_H
#define OMCID_PRESENT_H
#include "omcid.h"

enum { OMCID_PRESENT_SHOWN = 1, OMCID_PRESENT_BOUND };

struct omcid_present_ent {
	u8   kind;            /* OMCID_PRESENT_* */
	bool hidden;          /* never uploaded (the row's upload statement in the mode in force, or — a class not engine-owned —
			       * a class the module never uploads); the upload reads this alone (omcid_mib.c shown_uploaded) */
	u16  unknown;         /* the attributes of the image no source gave (zero: VALUE UNKNOWN) */
	u16  unknown_bytes;   /* their bytes */
	u16  run_cls, run_id;
	struct me me;         /* class_id + instance = the id the OLT sees; cls = the layout; data = the image */
};

void omcid_present_reset(void);
void omcid_present_build(struct omci_ctx *ctx, struct mib *mib);
/* the table's ONE insertion (the build's; S4's BOUND entries): 0, or -1 when the memory floor refuses the growth. _drop: the
 * entry of (cls, inst) leaves — the engine's instance now stands at that id (an OLT's Create the class carried out) */
int  omcid_present_add(const struct omcid_present_ent *e);
void omcid_present_drop(u16 cls, u16 inst);
u32  omcid_present_count(void);
const struct omcid_present_ent *omcid_present_at(u32 i);   /* (class, then instance order: the upload's class-ordered walk) */
struct omcid_present_ent *omcid_present_find(u16 cls, u16 inst);
/* THE ANSWER (omcid_dispatch.c, an OLT request naming a SHOWN entry): _get — a Get answered from the image, by the class entry in
 * force (the model's own rule over it is the dispatcher's, as over a held instance's); _take — a Set's values the layout takes
 * written into the image (r untouched): the Set itself goes on down today's path, so its ANSWER and the record of it (the default
 * policy's store, which the Service Map reads) are those of a Set on an entry that is not shown, and a Get after it reads
 * the written value. Every other request naming the id is answered as for an entry that is not shown. Nothing driven, no alarm,
 * no AVC */
void omcid_present_get(struct omci_ctx *ctx, struct mib *mib, struct omcid_present_ent *e, const struct omci_msg *m,
		       struct omci_rsp *r);
void omcid_present_take(struct mib *mib, struct omcid_present_ent *e, const struct omci_msg *m);
/* mask names a TABLE attribute of e's layout: its rows are not in the image — a Get naming one, and its Get next, go on down
 * today's path (the store keeps the rows the OLT wrote and snapshots them for the Get next) */
bool omcid_present_tbl(const struct omcid_present_ent *e, u16 mask);
/* the module's ANI-side card pair goes to the id a list row in force of a class in its ids alone states for a cardholder 5 /
 * circuit pack 6 of a PON plug-in type (G.988 Table 9.1.5-1: 243-249, the G-PON types): that id, else -1 (omcid_mibfile.c
 * xform_line, the M25 way: the engine's instance IS at the stated id, no conversion) */
int  omcid_present_ani_id(void);
bool omcid_present_pon_type(u8 type);
void omcid_present_over_upload(const struct mib *mib, const struct me *me, u8 *data);
void omcid_present_over_out(struct mib *mib, const struct omci_msg *m, struct omci_rsp *r);
void omcid_present_over_taken(const struct omci_msg *m, const struct omci_rsp *r);
struct omcid_rb_ops;
void omcid_present_unit_render(struct omci_ctx *ctx, struct mib *mib, const struct omcid_rb_ops *rb);
struct omcid_rb_ops;
void omcid_present_render(const struct omcid_rb_ops *rb);

#define OMCID_ME_F_PRESENT_INTERNAL 0x00200000u   /* (me->flags; free beside omcid.h's OMCI_ME_F_* — seal's own mark) */
enum { OMCID_PIN_PASS = 0, OMCID_PIN_MAPPED, OMCID_PIN_INTERNAL };
struct omcid_present_bnd;
struct omcid_inst_idval;
bool omcid_present_active(void);   /* the table holds a BOUND entry */
/* _bind: one shown entity {cls, shown} onto the engine instance {cls, engine} the MIB holds; row (may be NULL) = the row's
 * values at the shown id, what it states the OLT reads -> 0, or -1 (no such engine instance, its layout over the bound, the shown
 * id or the engine instance already presented, or the memory floor). _rebind: an entry's engine instance changed (bind on first
 * use, the part after) -> 0 / -1; safe BETWEEN two requests; a snapshot taken before it keeps the old mapping (re-take it:
 * mib_copy_ex). _seal: after a bind / rebind, every presented class's engine instances that no entry runs are made internal, and
 * a re-bound one given back. _internal: me is such an instance (omcid_alarm.c: never listed by Get all alarms) */
int  omcid_present_bind(struct mib *mib, u16 cls, u16 shown, u16 engine, const struct omcid_inst_idval *row);
int  omcid_present_rebind(struct mib *mib, u16 cls, u16 shown, u16 engine);
void omcid_present_seal(struct mib *mib);
bool omcid_present_internal(const struct me *me);
/* the dispatcher's: _in_id -> OMCID_PIN_* (*engine = the id the class code runs on); _in_content: a Create's / Set's content
 * (layout k: a Create's class, a Set's instance's; me: the engine instance a Set names, else NULL; shown = the frame's instance)
 * with its pointer values shown -> engine into buf -> true (em->content is then to point at buf), false = nothing to convert;
 * _out: the answer r to em (the request as the engine ran it) engine -> shown; _bound_of: the BOUND entry running {cls, engine},
 * else NULL; _set_taken: a Set on it once answered — engine_result the class's own result, r the answer the OLT gets */
u8   omcid_present_first_use(struct omci_ctx *ctx, struct mib *mib, const struct omci_msg *m);
void omcid_present_upload_begin(struct omci_ctx *ctx);
void omcid_present_upload_end(void);
void omcid_present_upload_seen(void);
void omcid_present_marker_upload(const struct mib *mib, const struct me *me, u8 *data);
void omcid_present_marker_out(struct mib *mib, const struct omci_msg *m, struct omci_rsp *r);
int  omcid_present_in_id(struct mib *mib, u16 cls, u16 shown, u16 *engine);
bool omcid_present_in_content(struct mib *mib, const struct me_class *k, const struct me *me, const struct omci_msg *em, u16 shown,
			      u8 *buf, u32 cap);
void omcid_present_out(struct mib *mib, const struct omci_msg *em, struct omci_rsp *r);
struct omcid_present_bnd *omcid_present_bound_of(u16 cls, u16 engine);
void omcid_present_set_taken(struct mib *mib, struct omcid_present_bnd *e, const struct omci_msg *m, u8 engine_result,
			     const struct omci_rsp *r);
/* an autonomous notification (alarm, AVC) of an engine instance, before omci_rsp_finalize: its instance and an AVC's value as
 * the OLT reads them (omcid_alarm.c notify_emit) */
void omcid_present_rsp_out(struct mib *mib, struct omci_rsp *r);
/* THE UPLOAD (omcid_mib.c): _snap — one snapshot entry of engine instance me (mask, values, len) into the OLT's space, its
 * instance too; _class_on — cls is presented (omcid_mib.c walks its engine instances in the engine's order, every getter run
 * as without the model, then sorts its records by shown id); _shown_id — the id the OLT knows an engine instance by */
void omcid_present_snap(struct mib *mib, const struct me *me, u16 mask, u8 *values, u32 len, u16 *inst);
bool omcid_present_class_on(u16 cls);
u16  omcid_present_shown_id(u16 cls, u16 engine);
s32  omcid_present_olt_id(u16 cls, u16 engine);
bool omcid_present_bound_at(u32 i, u16 *cls, u16 *shown, u16 *engine);   /* BOUND entry i (omcid_mibdump's `bind` lines) */
void omcid_present_not_run_render(const struct omcid_rb_ops *rb);
void omcid_present_not_run_carried(u16 cls, u16 inst, u16 attrs);
bool omcid_present_nowhere(struct mib *mib, u16 cls, u16 v);
u32  omcid_present_refusals(void);    /* forwarded Sets the engine refused (each also in the record) */

#endif
