/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_OLT_H
#define OMCID_OLT_H

#include "base/base.h"

struct mib;
struct omci_msg;
struct omcid_persona;
struct omcid_mode;
struct omcid_olt_cond;
struct omcid_rb_ops;

/* the kept record: one line — the vendor id (4 bytes) and the version (14 bytes) as 8 + 28 lower-case hex digits, a space, the
 * event that made it (olt_g | set N | create N), a newline; 0644, replaced atomically, only when it changes (the daemon:
 * omcid_main.c). Kept across sysupgrade with /etc/omci-ng */
#define OMCID_OLT_KEPT_PATH "/etc/omci-ng/olt_kept"
#define OMCID_OLT_KEPT_MAX  52u                /* the longest line, its newline included ("… create 65535\n") */

/* an OLT's identity as the OLT-G carries it */
struct omcid_olt_id {
	u8   vendor[4];                        /* OLT-G attribute 1 */
	u8   version[14];                      /* OLT-G attribute 3 */
	bool known;                            /* the kept record: an identification is held (its vendor may be four spaces: none
						* named) · the row / the identity: the OLT named a vendor id (neither the OLT-G init's four
						* spaces nor all zero) */
};

/* the daemon's side (omcid_main.c; NULL members = not kept: the tests' default) */
struct omcid_olt_hooks {
	void *user;
	long (*load)(void *user, char *buf, u32 cap);             /* the record's text (<0 = none) */
	int  (*store)(void *user, const char *line, u32 len);      /* replace the record (0 or <0: the memory keeps it either way) */
	void (*reregister)(void *user, const char *line);
	u64  (*now_ms)(void *user);                               /* monotonic ms (persona.mode.changed_s) */
};
void omcid_olt_hooks_set(const struct omcid_olt_hooks *h);

/* the kept record (loaded at the first need: a MIB build with a persona stating modes) */
const struct omcid_olt_id *omcid_olt_kept(void);
/* the event that made it: 0 = the OLT-G rule (or none held), else the rule's action (OMCI_ACT_SET / OMCI_ACT_CREATE) with *cls */
u8 omcid_olt_kept_by(u16 *cls);
void omcid_olt_row(const struct mib *mib, struct omcid_olt_id *out);
/* THE OLT'S IDENTITY AS THE ENGINE KNOWS IT (above): attributes 1 / 3 into out (known: a vendor id named), attribute 2 into
 * equip (20 bytes; NULL = not wanted); mib NULL = the live MIB of the last build; blank (the init's spaces) until learned */
void omcid_olt_named(const struct mib *mib, struct omcid_olt_id *out, u8 *equip);
/* a class entry's release condition on an OLT-G row; a mode's condition on an OLT identity */
bool omcid_olt_cond_holds(const struct omcid_olt_cond *c, const struct omcid_olt_id *id);
bool omcid_olt_mode_holds(const struct omcid_mode *m, const struct omcid_olt_id *id);
/* p's MODE IN FORCE: the index of its mode in p->modes (above: a model's fixed at each MIB build, a family's at once); -1 = p
 * states no modes */
int omcid_mode_of(const struct omcid_persona *p);
/* the mode p's modes give an identity (the same rule; -1 = p states none) */
int omcid_mode_for(const struct omcid_persona *p, const struct omcid_olt_id *id);
const struct omcid_olt_id *omcid_olt_built(void);

/* THE MIB BUILD (omcid_mib.c: mib_register_classes and mib_reset_ex's rebuild, before any class or template is chosen): m is
 * the live MIB; with a persona stating modes in force the kept record is read (once) and taken as the build's — a model's modes
 * are fixed by it until the next build */
void omcid_olt_build(struct mib *m);
/* the live MIB goes (a re-registration's teardown, the tests between two MIBs): the row reads blank until the next build */
void omcid_olt_unbind(void);
/* THE OLT-G RULE where the module's class stored the write (omcid_me_equip.c olt_g_update, after the Set — or the CLI's write —
 * stored its attributes in m's ME 131): the identity as omcid_olt_named then reads it; an OLT-origin write (m->origin) alone
 * identifies — the CLI's (rmr, meads) never */
void omcid_olt_set(const struct mib *m);
/* THE REQUEST (omcid_core.c, after the frame is answered): a Set of OLT-G (any frame's: the OLT's, or a replay's) the engine's
 * own class would take notes the attributes the class in force does not take (THE OLT'S IDENTITY above) and, where that changed
 * the identity, runs what follows (the OLT type; the OLT-G rule for an OLT-origin one) — whatever was answered; then, for an
 * OLT-origin request, the identification: its MIB reset opens one, else the walk's `identify` list is read. A response, a DB
 * frame or the CLI's frame is no request of the OLT */
void omcid_olt_request(const struct mib *mib, const struct omci_msg *m);
/* what the engine took of the frame omcid_olt_request last read (omcid_ubusapi.c omcid_api_frame_done, the same frame; read
 * once): true = a Set of OLT-G the engine's own class would take; *held = its attributes 1-3 the identity now holds as the Set
 * wrote them (the note's, or the row's where the class stored them or held them already) — 0x8000 vendor id, 0x4000 equipment
 * id, 0x2000 version */
bool omcid_olt_g_frame(u16 *held);
/* the layer whose `modes` (and `identify`) are in force for profile p: its base's when it states modes, else its family's,
 * else NULL — persona.mode's and the identification's one walk */
struct omcid_profile;
const struct omcid_persona *omcid_olt_walk(const struct omcid_profile *p);

void omcid_olt_mode_render(const struct omcid_rb_ops *rb, const char *key, const struct omcid_profile *p);

void omcid_olt_facts_note(const struct mib *mib, u16 held, u64 now_ms);
void omcid_olt_facts_render(const struct omcid_rb_ops *rb);
bool omcid_olt_facts_known(void);   /* the provider's OLT named its vendor id since the start */

/* what the mechanism did since the start (the tests: a profile without modes runs none of it) */
struct omcid_olt_stats {
	u32 loads;                             /* reads of the kept record */
	u32 stores;                            /* records stored (changes) */
	u32 decisions;                         /* MIB builds that fixed a mode */
	u32 reregs;                            /* re-registrations queued */
	u32 opened;                            /* identifications opened (OLT MIB resets) */
	u32 rule_fires;                        /* identifications made by an `identify` rule */
	u32 olt_g_after;                       /* OLT-G Sets naming another OLT than the record after an identification since the
						* last MIB reset: each that changed the record, or — under a list that reads OLT-G only
						* while unidentified — the first a session that was not read; each one logged */
};
const struct omcid_olt_stats *omcid_olt_stats(void);
/* the tests: forget the record, the build's copy, the identification, the counters and the facts (as a new process) */
void omcid_olt_reset(void);

#endif
