/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_PERSONA_H
#define OMCID_PERSONA_H
#include "omcid.h"
#include "omcid_table.h"
#include "base/base.h"
#include "sysglue/omcid_rb.h"
#include "../common/profile_fields.h"   /* PROFILE_POLICY: the policy vocabulary (its rows ARE the slots and behaviours) */

enum { OMCID_UNSUP_REFUSE = 0, OMCID_UNSUP_SUCCESS = 1, OMCID_UNSUP_DEFAULT = 2 };
enum { OMCID_ANS_STRICT = 0, OMCID_ANS_PROMISC = 1 };
enum { OMCID_POL_UNKNOWN_CLASS = PP_UNKNOWN_CLASS, OMCID_POL_CREATE_UNKNOWN_CLASS = PP_CREATE_UNKNOWN_CLASS,
       OMCID_POL_ABSENT_INSTANCE = PP_ABSENT_INSTANCE, OMCID_POL_ABSENT_ACTION = PP_ABSENT_ACTION,
       OMCID_POL_GET_UNDEFINED = PP_GET_UNDEFINED, OMCID_POL_TABLE_WITH_OTHERS = PP_TABLE_WITH_OTHERS, OMCID_POL__N = PP_SLOT_N };
enum { OMCID_UC_DEFAULT = 0, OMCID_UC_4 = 1, OMCID_UC_0 = 2 };
enum { OMCID_CU_AS_UNKNOWN = 0, OMCID_CU_DEFAULT = 1, OMCID_CU_4 = 2, OMCID_CU_0 = 3 };   /* (CU_x = UC_x + 1) */
enum { OMCID_AI_DEFAULT = 0, OMCID_AI_5 = 1 };
enum { OMCID_AA_DEFAULT = 0, OMCID_AA_2 = 1 };
enum { OMCID_GU_DEFAULT = 0, OMCID_GU_1, OMCID_GU_3, OMCID_GU_9_BARE, OMCID_GU_9_MASKS };
enum { OMCID_TW_STOCK = 0, OMCID_TW_ALL = 1 };
/* a layer's policy: each slot's word (its index in the slot's vocabulary) and the behaviours on (OMCID_PQ_*) */
struct omcid_policy {
	u8  slot[OMCID_POL__N];
	u32 behaviours;
};
u8 omcid_policy_unknown_word(const struct omcid_policy *pol, u8 action);
bool omcid_policy_reads_set(const struct omcid_policy *pol);
/* what a layer document is: a stock ONT MODEL (a device: chosen by the identity, or by name) or a FAMILY (an OMCI
 * software family: the model's own, else the one the serial's maker code names) */
enum { OMCID_PK_MODEL = 0, OMCID_PK_FAMILY = 1 };
enum { OMCID_PEV_MODEL = 0, OMCID_PEV_MAKER = 1, OMCID_PEV_PROVISIONAL = 2 };
/* what a device's evidence comes from (struct omcid_persona.evidence_from; the words: omcid_library_evfrom_word) —
 * its own firmware read, or a recording of it answering an OLT */
enum { OMCID_PEF_FIRMWARE = 1u << 0, OMCID_PEF_RECORDING = 1u << 1 };
enum { OMCID_PF_POLICY = 0, OMCID_PF_KNOWN, OMCID_PF_ABSENT, OMCID_PF_SUCCESS, OMCID_PF_REFUSALS, OMCID_PF_FIXED,
       OMCID_PF_CLASSES, OMCID_PF_EXT_LEN, OMCID_PF_SINK, OMCID_PF_ROUTER, OMCID_PF_SWIMG, OMCID_PF_READINGS,
       OMCID_PF_ME_TYPES, OMCID_PF_INSTANCES, OMCID_PF__N };
_Static_assert(PROFILE_FACTS_N == OMCID_PF__N, "PROFILE_FACTS: one row per OMCID_PF_* kind, in the enum's order");

#define OMCID_PQ_EVTOCD_TPID_8100   (1u << (PP_EXT_VLAN_TPID_8100 - PP_BEH0))
#define OMCID_PQ_CP_VENDOR_FROM_MIB (1u << (PP_CP_VENDOR_FROM_MIB - PP_BEH0))
#define OMCID_PQ_CP_TYPE_ANY        (1u << (PP_CP_TYPE_ANY - PP_BEH0))
#define OMCID_PQ_DYN_PWR_LATER      (1u << (PP_DYN_PWR_LATER - PP_BEH0))
#define OMCID_PQ_ANIG_TEST_ANY      (1u << (PP_ANI_G_TEST_ANY_SELECT - PP_BEH0))
#define OMCID_PQ_ACTIVATE_KEEPS_COMMIT (1u << (PP_ACTIVATE_KEEPS_COMMIT - PP_BEH0))


/* a value a persona class's Get PRESENTS in place of the stored bytes */
struct omcid_persona_get {
	u16 cls;
	u8  attr, len;
	u8  v[4];
};

/* a template device's ME 7 instance as the OEM presents it (omcid_me_swimage.c: the boot picture the pretence lays
 * over; an owner's configured software version still wins for attribute 1) */
struct omcid_persona_swimg {
	u8 version[14];
	u8 committed, active, valid;
};
/* ME 7 attributes 5 / 6 of image i as the model's cells state them (7.i.5 the product code, 7.i.6 the
 * image hash: `sw_images` entries' product_code / image_hash) — the instance's STORED values where the class in force has the
 * attribute (a derived ME 7: omcid_me_swimage.c), never the pretence's */
struct omcid_persona_swcell {
	u8 product_code[25], image_hash[16];
	bool has_pc, has_hash;
};
/* a reading the OEM appends to the ANI-G self-test result (omcid_me_equip.c omcid_equip_test_result) */
struct omcid_persona_reading {
	u8  type;
	u16 value;
};
/* one identity a persona matches: vendor id + equipment-id prefix */
struct omcid_persona_id {
	const char *vendor, *equip;
};

struct omcid_refusal_row {
	u16 cls;
	u32 actions;                           /* 1 << OMCI_ACT_* */
	s16 result;                            /* the OEM's result code; -1 = omcid's own answer */
	u8  evidence;                          /* OMCID_PEV_* */
};

/* one row of a persona's extended answer lengths — the first row naming the request's action (and the answer's
 * result, when the row states one) gives the answer's content length */
struct omcid_ext_len {
	u32 actions;                           /* 1 << OMCI_ACT_* */
	u16 results;                           /* 1 << the answer's result byte (0-9); 0 = any */
	u8  len;                               /* the content length (the header's, for an answer carrying values) */
};

/* one VALUE rule of a class fact (`refuse`): an OLT Set of attribute n with a value in [min, max] gets the OEM's result */
struct omcid_val_refusal {
	u8   n;                                /* the attribute (1-16; at most 4 bytes in the class's layout) */
	u8   result;                           /* the OEM's result (1-7, 9) */
	u8   mode;                             /* only in this MODE of the persona stating the rule (1 + its index in that
						* persona's `modes`, omcid_olt.h); 0 = in every mode */
	u32  min, max;                         /* the values refused, inclusive */
};

struct omcid_olt_cond {
	u8   vlen;                             /* olt_version: the bytes compared */
	u8   voff;
	u8   vmin[4], vmax[4];                 /* inclusive, on the version's bytes from voff */
};

/* ONE NAMED MODE of a persona — what the stock ONT does per OLT maker, entered on the OLT it
 * KEPT (omcid_olt.h: the first mode whose `when` holds on the kept record, the last unconditional) */
struct omcid_mode {
	const char *name;                      /* a-z, 0-9, _; at most 16 */
	u8   ident;
	u8   vendor_op;                        /* 0 = no vendor atom, 1 = olt_vendor (equal), 2 = olt_vendor_not (an identification
						* that names no vendor is not that vendor) */
	u8   vendor[4];
	struct omcid_olt_cond ver;             /* ver.vlen 0 = no version atom */
};

/* ONE RULE of a layer document's `identify` list — an OLT request other than OLT-G that
 * identifies the OLT as the stock ONT does (the Huawei HGUs: a Set of ME 350 -> a Huawei OLT, a Set of ME 262 -> a third
 * party's). The list is read by THE WALK (omcid_olt.h: the first layer of the profile that states modes gives it), the first
 * rule the OLT's request matches identifies; the OLT-G rule is every model's own (omcid_olt.h), and a list states OLT-G's Set
 * (no vendor: the one the Set names) only to read it while unidentified alone */
#define OMCID_IDENT_MAX 8u
struct omcid_ident_rule {
	u16  cls;                              /* the class the request names */
	u8   action;                           /* OMCI_ACT_SET or OMCI_ACT_CREATE */
	bool open_only;                        /* `while: unidentified`: only while no identification has been made since the
						* OLT's last MIB reset */
	u8   vendor[4];                        /* `as.vendor`: the vendor the identification names; all zero = "" (the OLT names
						* none) */
};

/* a class the library lays out: a TEMPLATE device's store-only class (registered in its MIB), or a layout + the OEM's default
 * values for a FAKED Get (the default policy's probe answer) */
struct omcid_lib_class {
	struct me_class cls;                   /* cls.attrs NULL = a class omcid models: defaults on the model's layout */
	struct omci_tbl_class tbl;
	const u8 *def;                         /* the default image (OMCID_ME_DATA_MAX bytes, def_on's offsets); NULL = none */
	const struct me_class *def_on;         /* THE ENTRY KEEPS ITS LAYOUT: the layout the loader laid the entry
						* — and def — on (omcid_library.c one_class: the entry's own class — a class of its
						* own, a derived one —, else omcid's — the model's stand-in, else the registered
						* class — OF THE LAYOUT the compiled `layout` names); set for every entry
						* that has a layout, read by every reader of def (the image, the probe, the store,
						* the export) and by the registration (omcid_fallback.c omcid_layout_stated: which of
						* omcid's layouts of the class the entry is laid on — the compiled `layout`'s one
						* place) — none chooses it again. A copy of the entry points at the original's layout */
	u16 def_mask;                          /* the attributes that have a default */
	/* what the OLT is SHOWN of an attribute, the OEM's word over omcid's model — read by ONE
	 * accessor (omcid_mib.c omcid_attr_shown); each from an access word (R / RW / RWS / RS / W / - / WS: the class entry's `access`,
	 * a restatement's attrs' — omcid_library.c) */
	u16 wr_on, wr_off;                     /* attributes the OEM makes writable / read-only */
	u16 rd_on, rd_off;
	u16 sbc_on, sbc_off;                   /* attributes the OEM sets / does not set by create */
	u16 added;                             /* a DERIVED class — attributes the OEM's class has and omcid's lacks,
						* appended to omcid's class (cls: its handlers, its attributes at their offsets),
						* stored and presented, never driven (omcid_mib.c omcid_me_drive_mask, me_update);
						* 0 = none */
	u16 absent;                            /* a modelled class's attributes the OEM's class LACKS — a Get
						* answers the stock ONT's undefined-attribute rule, a Set 9, never uploaded (the
						* validity rule, omcid_mib.c attr_valid_in) — and the ones it holds
						* unsupported, below */
	u16 unsupported;                       /* of `absent`, the attributes the stock ONT's record
						* HOLDS under a support word outside its stack's defined ones — absent FOR THE OLT
						* (a Get, a Set, the upload), HELD for the module: their storage, their default, their
						* place in a Create's content where their word or omcid's says set by create
						* (omcid_mib.c omcid_attr_shown, the one accessor). Always a subset of absent: an
						* attribute in absent and not here is one the record LACKS (no Create carries it, no
						* default). The entry's `unsupported` [n…], in every entry form */
	u16 present;
	u16 not_uploaded;                      /* attributes that exist (valid for a Get / Set) and are only left out of the
						* MIB upload (the DPN-FX3060V's option-word filter) */
	bool restated;                         /* THE ENTRY'S FORM — a restatement (its `attrs` restate omcid's
						* class, a derived class among them: omcid_library.c one_class sets it), not a bare
						* entry nor none. A member, never derived from the masks: a restatement may state its
						* items with no access word (an `attrs` item without `access`: no mask then says the
						* form) and it stays a restatement — the export writes it as one (omcid_profile.c
						* x_class), an owner's row lays on it as on one (omcid_prof_attr_lay), every copy
						* carries it */
	bool lib;                              /* the entry is the library's OEM table's (omcid_library.h `oem_tables`): an
						* export names the table instead of carrying it */
	bool unknown;
	bool act_word;
	u32 actions;                           /* ... the word: bit a-1 = OMCI action a the stock ONT's class takes (the policy
						* slot absent_action: a Create / Set it lacks answered 2 — omcid_dispatch.c) */
	bool pm;                              /* a PM history class of its own (the PM group's handlers, omcid_pm.h) */
	u8  src[16];                           /* attribute n's module counter (src[n - 1]: OMCID_PMSRC_*, 0 = none) */
	const struct omcid_olt_cond *when;     /* the OLT release this entry applies to (NULL = every release; a class's
						* entries are tried in library order, the first that holds is in force) */
	u8  mode;                              /* the MODE this entry applies in (1 + the index in its persona's `modes`);
						* 0 = every mode */
	const struct omcid_val_refusal *refuse;   /* the values the OEM's Set refuses (nrefuse 0 = none) */
	u8  nrefuse;
	u8  evidence;
	/* THE SERVICE AN INSTANCE OF THE CLASS NAMES — the entry's `service` {tp_attr, vid_attr, pcp_attr}: the
	 * attribute (2 bytes) holding a GEM interworking TP's id, the one (2 bytes, low 12 bits) holding the service's VLAN, and
	 * optionally the one holding its priority (0 = none). The placement (omcid_place.c place_class_svc) joins such a TP the OLT
	 * put on no bridge port to the router's bridge; svc_tp 0 = the entry states no service */
	u8  svc_tp, svc_vid, svc_pcp;
};

/* the five identity texts an owner's option sets (vendor id, equipment id, ONT version, the two software versions — the
 * cells 256.1 / 257.1 / 256.2 / 7.0.1 / 7.1.1), each in its option's own grammar (omng_ident.h; 4 / 20 / 14 / 14 / 14 bytes) */
enum { OMCID_PL_VENDOR = 0, OMCID_PL_EQUIP, OMCID_PL_VERSION, OMCID_PL_SW0, OMCID_PL_SW1, OMCID_PL__N };
/* one piece of ADVICE FOR THE ROUTER (a DEVICE's `router_advice`, at most 8): what the router must do outside OMCI. Shown,
 * never applied by the module, never a value that identifies a unit (no MAC, no address) */
enum { OMCID_RA_WAN_VLAN = 0, OMCID_RA_WAN_PROTO, OMCID_RA_DHCP_VENDOR_CLASS, OMCID_RA_DHCP_CLIENT_ID, OMCID_RA_WAN_MAC_GATEWAY,
       OMCID_RA_IGMP_VERSION, OMCID_RA_MTU, OMCID_RA__N };
struct omcid_router_advice {
	u8   kind;                             /* OMCID_RA_* */
	u8   evidence;                         /* OMCID_PEV_* */
	u8   lines;                            /* the lines it was seen on */
	bool required;
	bool tagged;                           /* wan_vlan */
	u16  num;                              /* wan_vlan: the VLAN id 1-4094 · igmp_version: 2 | 3 · mtu: bytes */
	const char *text;                      /* wan_proto: dhcp | pppoe | static · dhcp_vendor_class: the text (<= 32) ·
						* dhcp_client_id: mac | text; NULL for the other kinds */
};
/* a request the stock ONT answers with a FIXED result before any other path, nothing carried out (`fixed_answers`, at most 32:
 * the library form of an owner's gpon.onu.persona_answer row) */
struct omcid_fixed_answer {
	u16  cls, inst;
	u16  mask;                             /* the request's attribute mask must equal it; 0 = any mask */
	u8   action;                           /* OMCI_ACT_* */
	u8   result;                           /* 0-7, 9 */
	bool any_inst;                         /* no instance named: every instance */
	u8   evidence;                         /* OMCID_PEV_* */
};

struct omcid_inst_val {                    /* a parent row's value: the attribute's exact bytes */
	u8  attr, len;
	const u8 *bytes;
};
struct omcid_inst_parent {                 /* a parent class of a `parent` row, and the parent ids that get no companion */
	u16 cls, nexcept;
	const u16 *except;
};
struct omcid_inst_byid {                   /* `named_by_id`: what that id's values_by_id names (an attribute mask) */
	u16 id, named;
};
struct omcid_inst_idval {
	u16 id, nvals;                     /* the bytes of the SHOWN-ONLY instance at an id the module does not hold */
	const struct omcid_inst_val *vals;
};
struct omcid_inst_row {
	u16  cls;
	u8   evidence;                         /* the row's own: OMCID_PEV_MODEL | OMCID_PEV_PROVISIONAL */
	u8   modes;                            /* the modes it holds in: bit k = the model's mode k (its `modes`); 0 = every mode */
	u8   nu_modes;                         /* not_uploaded_in (bit k); 0 = every mode it holds in */
	bool parent;                           /* a `parent` row (parents[]); else a list row (ids[]: the set the stock ONT holds) */
	bool not_uploaded;
	u16  named;                            /* `named`: what its values and per_unit name — attribute n = omci_attr_bit(n) */
	u16  unit;
	u16  nids, nparents, nbyid, nvals;
	const u16 *ids;                        /* a list row's ids, in the document's order */
	const struct omcid_inst_parent *parents;
	const struct omcid_inst_byid *byid;    /* a list row: the ids whose values_by_id name attributes */
	const struct omcid_inst_val *vals;     /* a parent row's `values`, attribute order */
	const struct omcid_inst_idval *idv;
	const struct omcid_inst_val *icv;
	const struct omcid_inst_idval *gdv;
	const struct omcid_inst_val *gcv;      /* (id_get_common alone) */
	u16  nidv, nicv, ngdv, ngcv;
	u16  gown;
	const u16 *dalloc;
	u16  ndalloc;
	u16  unalloc;
	bool has_unalloc;
};
enum { OMCID_UPR_PLAIN = 0, OMCID_UPR_VALUES = 1, OMCID_UPR_RAW = 2 };
#define OMCID_UPLOAD_RECS_MAX 1024u            /* records of one plan (lib_dist.py UPLOAD_RECS_MAX) */
#define OMCID_UPLOAD_PLANS_MAX 8u              /* plans of one model: at most one a mode */
struct omcid_upload_rec {
	u16 cls, inst, mask;
	u8  kind;                              /* OMCID_UPR_* */
	u8  len;                               /* the body's bytes: RAW at most 26; VALUES (attribute, length, bytes)… */
	const u8 *body;
};
struct omcid_upload_plan {
	u8  modes;                             /* bit k = the model's mode k; 0 = every mode */
	u8  evidence;                          /* OMCID_PEV_MODEL | OMCID_PEV_PROVISIONAL: in force as a row of that evidence is */
	u16 unknown;
	u16 nrecs;
	const struct omcid_upload_rec *recs;   /* the OEM's order */
};
/* the MIB-upload snapshot of m under plan pl (omcid_mib.c; mib_copy_ex calls it with the plan in force): 0, or <0 = aborted */
int mib_copy_plan(struct omci_ctx *ctx, struct mib *m, const struct omcid_upload_plan *pl);
struct omcid_inst {
	const char *text[2];                   /* the generated lines by evidence class — [0] model, [1] provisional — in the template
						* loader's own grammar (omcid_mibfile.c); NULL = none */
	u32  text_len[2];
	const struct omcid_inst_row *rows;
	u32  nrows;
	const u16 *not_created, *not_decoded;  /* classes, in the document's order */
	u32  nnot_created, nnot_decoded;
	const u16 *ids_alone;                  /* the classes DECODED IN THEIR IDS ALONE (ascending; the model gives
						* their ids, the module their bytes — omcid_persona_module_gives) */
	u32  nids_alone;
	u32  value_unknown;
	const char *words;                     /* `values_not_decoded`: the model's words (NULL = it states none) */
	bool beside_text;                      /* `beside_text`: the rows stand BESIDE the model's MIB text — they are
						* NOT its whole statement of instances (omcid_persona_rows_whole); false = they are */
	const struct omcid_upload_plan *plans; /* the upload plans, at most one a mode (none: the upload is today's walk) */
	u32  nplans;
	u32  bytes;                            /* the memory the parsed rows hold (the attachment's arena): the tests' view */
	u8   sha[32];                          /* the document's SHA-256 (persona.base.key covers the rows a model states) */
};

enum { OMCID_CELL_VALUE = 0, OMCID_CELL_PER_UNIT, OMCID_CELL_NOT_KNOWN };
struct omcid_cell {
	u16 cls, inst;
	u8  attr, state, len, ev;
	const u8 *bytes;
	const char *words;
	const char *typed;
};

#define OMCID_FID_UA_MAX   40u
#define OMCID_FID_ASKS_MAX 3u
#define OMCID_FID_CMDS_MAX 8u
#define OMCID_FID_ID_MAX   32u
#define OMCID_FID_CMD_MAX  200u
enum { OMCID_FID_L_NONE = 0, OMCID_FID_L_RUNS, OMCID_FID_L_MATCHED };
struct omcid_fid {
	u8  g, l, s;                           /* grade 1-3 · OMCID_FID_L_* · omcid_fid_word(1, s) */
	u8  nua, nasks;
	u16 k, i, u, z;
	u16 p;                                 /* the fourth count, "the unit's own or live" (has_p false = not stated) */
	bool has_p;
	const char *const *ua;                 /* nua decision values: CLASS.ATTR, or CLASS.WORD (262.in_use) */
	const char *asks[OMCID_FID_ASKS_MAX];  /* ask ids (each one of the library's table) */
};
struct omcid_fid_ask {                     /* the library's `fidelity_asks`: one ask, compiled once */
	const char *id, *where, *family, *doc;
	const char *cmds[OMCID_FID_CMDS_MAX];
	u8 ncmds;
	bool priv;                             /* `private`: its output carries the unit's serial or a credential (a FILE, never pasted) */
};
/* the words: kind 0 = a line (OMCID_FID_L_*), 1 = a source ("recording", "firmware", "display", "text", "identity"); NULL past */
const char *omcid_fid_word(u32 kind, u32 i);

#define OMCID_BUILDS_MAX 8u          /* builds of one device, the default included */
#define OMCID_BUILD_MAX 14u          /* a build: an ME 7 version (14 bytes) */
#define OMCID_MIB_VALUES_MAX 16u     /* a build variant's values over its base's text (mib_values) */
struct omcid_build {
	const char *build, *name;
};

struct omcid_persona {
	const char *name, *label, *oem;
	u8  kind;                              /* OMCID_PK_* */
	u8  evidence;                          /* the persona's own (OMCID_PEV_*) */
	/* a DEVICE's selection */
	const struct omcid_persona_id *ids;
	u32 nids;
	/* a FAMILY's selection (where the model names none: R2) and what it shows */
	const char *const *maker_codes;        /* the serial maker codes (4 letters) */
	u32 nmaker_codes;
	const char *maker, *software;          /* a FAMILY's maker and its software's name */
	u8  answers;                           /* OMCID_ANS_*: how the family's dispatcher answers what the OEM ONT lacks (shown) */
	s8  answers_ev;                        /* its evidence, -1 = not stated */
	/* a FAMILY's `start_offset` {v: {OLT maker code: header | zero}} — the upstream grant scheme the OLTs of a
	 * maker start with (1 the header offset, 0 none): a STARTING HINT for the keeper (omcid_soe.c), never a lock */
	struct { char olt[5]; u8 flag; } soe[4];
	u8  nsoe;
	/* a DEVICE's presented values and shape */
	const char *mib;                       /* the template text (read from mib_file); NULL = no template (the module's MIB) */
	u32 mib_len;
	const char *mib_file;
	const struct omcid_build *builds;
	u32 nbuilds;
	const char *build_of, *build;
	/* ITS CELLS — a model's identity (`cells`), a family's 257.2 — in PROFILE_FIELDS' order (ncells 0 = none) */
	const struct omcid_cell *cells;
	u32 ncells;
	u16 router_cls;                        /* 11 / 329: P0's class (0 = the placement's own rule: the VEIP first) */
	u8  unsupported;                       /* OMCID_UNSUP_* (a model's; a family's is always DEFAULT) */
	bool dying_gasp;                       /* a reboot is announced with a Dying_Gasp (omng_line.h) */
	struct omcid_policy policy;            /* the slots and behaviours it states (under fact_ev[OMCID_PF_POLICY]) */
	bool policy_set;                       /* the layer states a policy (it is then the policy, whole) */
	/* the model states `unsupported` / `dying_gasp` itself
	 * (else the value above is the module's default), and the evidence of each fact that is one object in the library
	 * (policy, known_classes, success_classes, ext_lengths: OMCID_PEV_*; a refusal row and a class carry their own) */
	bool unsupported_set, dying_gasp_set;
	u8  fact_ev[OMCID_PF__N];
	const struct omcid_persona_reading *readings;   /* a template device: ANI-G self-test readings after the five */
	u32 nreadings;
	const u16 *sink;
	u32 nsink;
	const struct omcid_lib_class *classes; /* a template device: its store-only classes; any persona: layouts / defaults /
						* the OEM's access of a modelled class's attributes */
	u32 nclasses;
	const struct omcid_persona_get *gets;
	u32 ngets;
	const u16 *me_types;
	u32 nme_types;
	/* THE ANSWER FACTS — each statement under its own evidence (a whole fact's in fact_ev[], a row's in the row): the resolver
	 * decides which are in force (omcid_profile.h R6) */
	const u16 *known;                      /* the OEM's class set, ascending (nknown 0 = none stated) */
	u32 nknown;
	const u16 *success;                    /* classes a strict family answers success though it lacks them (FiberHome's five) */
	u32 nsuccess;
	const struct omcid_refusal_row *refusals;
	u32 nrefusals;
	const struct omcid_ext_len *ext_len;   /* the OEM's extended answer lengths (next_len 0 = none) */
	u32 next_len;
	u32 leaves;
	const char *family_name;               /* MODEL `family`: its OMCI software family, a family's name (NULL = none stated: the
						* serial's maker code names it) */
	u32 nlines;                            /* DEVICE `lines`: the lines it is proven on (the list's length) */
	bool pif;
	const char *pif_date;                  /* its date (YYYY-MM-DD); NULL = not stated */
	const struct omcid_fid *fid;
	const char *based_on;
	u8  evidence_from;
	const char *const *operators;          /* DEVICE `operators`: who issues the model (the picker's grouping) */
	u32 noperators;
	const struct omcid_router_advice *advice;   /* DEVICE `router_advice` */
	u32 nadvice;
	const struct omcid_fixed_answer *fixed;     /* `fixed_answers` (a model's / a family's rows) */
	u32 nfixed;
	const u16 *absent;                     /* `absent_classes` (a model's / a family's fact), ascending */
	u32 nabsent;
	u8  ident_pad;                         /* DEVICE `ident_pad`: 0 = not stated, 1 = nul, 2 = space */
	u8  card[6];
	bool card_stated;
	bool iop_set;                          /* DEVICE `iop_mask` stated */
	u32 iop_mask;
	const char *module_mib;                /* DEVICE `module_mib`: a template of /etc/mibs (exclusive with mib) */
	const char *uni_type, *veip_layout, *pon_slot, *ip_hosts;   /* DEVICE: the module template's options, each the option's
									 * own value (refused beside mib); NULL = not stated */
	bool local;                            /* DEVICE: a local profile (/etc/omci-ng/models/x_<name>.json) */
	const char *oem_id, *oem_label;
	u8 oem_sha[32];
	bool oem_merged;                       /* the table's classes are in classes / known (an attached copy) */
	bool oem_known;                        /* its class set is the table's (not stated by the entry: an owner's folded rows are) */
	/* THE NAMED MODES of this layer document (a model's, a family's): the first whose `when` holds
	 * on the KEPT OLT is the mode in force — a model's fixed at each MIB build, a family's at once (omcid_olt.h omcid_mode_of);
	 * a class entry, a value refusal and a MIB text section ([mode A B]) name one. nmodes 0 = none; else 2-8, the last
	 * unconditional */
	const struct omcid_mode *modes;
	u8  nmodes;
	bool modes_tab;                        /* the modes are its OEM table's (oem_tables: merged at the attach), not stated by the
						* entry (an export names the table, never writes them) */
	const char *tm_mode[8];
	u8  tm_mode_v[8];
	u8  ntm_mode;
	/* the `identify` list BESIDE the modes, in the document that states them (a table document's —
	 * taken at the attach with its modes —, a model's, a family's): 0-OMCID_IDENT_MAX rules; none without modes */
	const struct omcid_ident_rule *identify;
	u8  nidentify;
	const char *const *mib_unknown;        /* a DEVICE (`mib_not_known`): the modes whose MIB is NOT KNOWN — its text loads in
						* them as it is (persona.mode.mib_known) */
	u8  nmib_unknown;
	const char *model_id;
	bool rows_named;
	const struct omcid_inst *inst;
	bool rows_on_stated;
	u8 rows_on;
};

/* the persona the configured identity names (vendor / equipment = the option texts as read, NULL = absent), else NULL */
const struct omcid_persona *omcid_persona_match(const char *vendor, const char *equip);
/* the same, and *id (may be NULL) = the identity of its `match` that the texts matched */
const struct omcid_persona *omcid_persona_match_id(const char *vendor, const char *equip, const struct omcid_persona_id **id);
/* p's own `match` list names the configured identity (the texts as omcid_persona_match reads them): 1 yes, 0 no, -1 = p
 * is no device or names no identity of its own (ma5671a_own, the label devices) */
int omcid_persona_ids_match(const struct omcid_persona *p, const char *vendor, const char *equip);
/* an AUTOMATIC device — the configured identity chooses it: a match list and evidence model | maker (a local
 * profile's evidence is provisional). Any other device is chosen only by name (gpon.onu.persona): omcid_persona_match
 * passes it over, and the loader holds none of its facts back */
bool omcid_persona_automatic(const struct omcid_persona *p);
bool omcid_persona_consents(const struct omcid_persona *p);
bool omcid_persona_consent_of(const struct omcid_persona *d);
bool omcid_shown_over_owned(u32 cls);
/* a DEVICE of the current library by name (a family's name answers NULL), else NULL */
const struct omcid_persona *omcid_persona_device(const char *name);
const struct omcid_persona *omcid_persona_family_of(const char *prefix);
/* a FAMILY of the current library by its name (a model's `family`), else NULL */
const struct omcid_persona *omcid_persona_family_named(const char *name);
/* true = p carries its own MIB template (a SHAPE persona); false = an ANSWER persona, or none */
bool omcid_persona_shape(const struct omcid_persona *p);
/* a persona of the current library (omcid_library.h) by name, else NULL */
const struct omcid_persona *omcid_persona_find(const char *name);
/* the "persona:<name>" -p word of a persona's template (static storage) */
const char *omcid_persona_mib_word(const struct omcid_persona *p);
const char *omcid_persona_template(const char *word, u32 *len);

/* THE RUNNING PROFILE is omcid_profile.h's (omcid_profile_set: the daemon hands it the applied configuration's before
 * every MIB build, and after a reload that re-registers nothing); every accessor below reads it */
/* the record the status document shows, emptied (a MIB rebuild: omcid_mib.c mib_reset_ex; a change of the base) */
void omcid_persona_record_reset(void);
/* the BASE of the running profile: the device in force (NULL = none) */
const struct omcid_persona *omcid_persona_get(void);
/* true = the base's own template is the shape in force (omcid_profile.h R4): the OEM's upload decides (omcid_me_uni.c) */
bool omcid_persona_shape_in_force(void);
/* the rule in force for what the module cannot carry out (OMCID_UNSUP_*; R3: the custom profile's item `unsupported`, else the
 * model's, else the default policy) */
u8 omcid_persona_unsupported(void);
/* THE POLICY in force — the first layer in force gives it whole (a model's, else the family's unless the profile
 * answers by its own rule), each item of the custom profile's `list policy` replacing one slot or behaviour of it (omcid_profile.h
 * R5); omcid_persona_slot = one slot's
 * word (OMCID_UC_* / _AI_* / _GU_* / _TW_*; no persona: the module's own, 0) */
const struct omcid_policy *omcid_persona_policy(void);
u8 omcid_persona_slot(u32 slot);
/* a BEHAVIOUR of the stock ONT in force (OMCID_PQ_*: the policy in force's behaviours) */
bool omcid_persona_quirk(u32 q);
/* the stock ONT's own facts about class cls (its classes entry: layout, defaults, the access of a modelled
 * class's attributes) — the model's, else the family's unless the profile answers by its own rule — with the owner's
 * gpon.onu.persona_attr rows of that class laid over it (R5); NULL = none */
const struct omcid_lib_class *omcid_persona_class_fact(u16 cls);
/* the class entries in force that state a service (`service`), each once (-> the count into out, at most max), and
 * whether class cls is one (the placement's trigger) */
u32  omcid_persona_service_classes(const struct omcid_lib_class **out, u32 max);
/* the upstream scheme a family in force states for OLT maker olt (4 characters): 1 header, 0 zero, -1 none */
s8   omcid_persona_soe_default(const char *olt);
bool omcid_persona_service_class(u16 cls);
bool omcid_persona_swimage(u32 img, struct omcid_persona_swimg *out);
bool omcid_persona_swcells(u32 img, struct omcid_persona_swcell *out);
/* p's cell of that coordinate (an ME's one instance: inst 0), else NULL — and a number cell's value */
const struct omcid_cell *omcid_persona_cell(const struct omcid_persona *p, u16 cls, u16 inst, u8 attr);
u32 omcid_cell_num(const struct omcid_cell *c);
/* p's cells are an ME 7 PICTURE: the three flags (7.I.2-4) of both images values */
bool omcid_persona_picture(const struct omcid_persona *p);
bool omcid_persona_instances_closed(struct mib *mib, u16 cls, u16 inst);
/* A MODEL'S ANSWER RULE NEVER REFUSES AN INSTANCE ITS OWN ROWS STATE — true iff a row in force
 * gives the id (the closure's reading) and the module does not hold the instance (mib_me_find). Under the model's own answer rule
 * such an instance ANSWERS EVERY REQUEST AS A HELD INSTANCE OF ITS CLASS DOES (the stock ONT holds it): its values are the default
 * policy's store (omcid_accept.c: the Get family and the Sets its class takes — the class's initial image on the one layout the
 * probe uses, a write kept), every other request the dispatcher's as on a held instance (omcid_accept_unheld_answer: a Create 7,
 * a request the class has no handler for 2, one its handler would carry out 1), and what it refuses the model's rule answers
 * (omcid_persona_answer) as a held instance's refusal. No rows in force: false */
bool omcid_persona_row_unheld(struct mib *mib, u16 cls, u16 inst);
bool omcid_engine_owned(u16 cls);
bool omcid_module_made(u16 cls);
bool omcid_module_keeps(u16 cls);
bool omcid_persona_module_gives(u16 cls);
bool omcid_persona_inst_states(u16 cls);
bool omcid_persona_rows_whole(const struct omcid_persona *d);
bool omcid_persona_inst_line(u16 cls, bool model_text);
/* ... and of a template line the class test passed, its instance inst — read AFTER the owner's transform (its slot): a class in
 * its ids alone lays the line iff a row in force gives that id (the closure open); every other class, and an engine-owned one
 * whatever the rows' ids (their ids are the engine's index), the line as the class test said */
bool omcid_persona_inst_line_at(struct mib *mib, u16 cls, u16 inst);
/* A ROW'S UPLOAD STATEMENT FOLLOWS ITS ID — the template line of a class in its ids alone, laid at an id a
 * list row in force gives, is hidden (never uploaded) where that row states `not_uploaded` in the mode in force (its
 * `not_uploaded_in`, else every mode); never an engine-owned class. Read once, at the laying (omcid_mibfile.c parse_line) */
bool omcid_persona_row_hides(u16 cls, u16 inst);
u32 omcid_persona_inst_nrows(void);
const struct omcid_inst_row *omcid_persona_shown_row(u32 i, bool *hidden);
struct omcid_profile;
int omcid_persona_row_slot(const struct omcid_profile *p, u16 cls);
const char *omcid_persona_inst_text(u8 ev, u32 *len);
void omcid_persona_companions_made(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst);
void omcid_persona_companions_build(struct omci_ctx *ctx, struct mib *mib);
void omcid_persona_companions_gone(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst);
void omcid_persona_companion_lay(struct mib *mib, const struct me *me, u8 *img);
void omcid_persona_companion_present(struct mib *mib, const struct me *me, u8 *img);
bool omcid_persona_companion_hidden(struct mib *mib, const struct me *me);
u16 omcid_persona_image_of(const struct omcid_lib_class *lc, const struct me_class *k, u16 cls, u16 inst, u16 keep, u8 *img);
u16 omcid_persona_image_lay(const struct me_class *k, u16 cls, u16 inst, u16 keep, u8 *img);
void omcid_persona_row_image(const struct me_class *k, u16 cls, u16 inst, u8 *img);
/* the class registered for class_id is the model's FOR THE MIB ALONE (a row in force names it and no table
 * of the mode in force holds it): stored and uploaded, every OLT request naming it answered as for a class the stock ONT does
 * not know (omcid_dispatch.c, omcid_mib.c mib_copy_ex) */
bool omcid_persona_mib_alone(u16 class_id);
/* the running device's extra ANI-G self-test readings (count; *out the array) */
u32 omcid_persona_readings(const struct omcid_persona_reading **out);
/* true = the profile in force answers by its own rule (strict / promiscuous): the default policy stands aside */
bool omcid_persona_replaces_policy(void);
/* the default policy's facts of the profile in force (the owner's rows first, then the model's, then the family's):
 *   omcid_persona_known      false = the stock ONT lacks this class (an owner's gpon.onu.persona_class row says so; else a
 *                            class set is stated and the class is outside it and not one of its success classes, or an
 *                            absent_classes list names it): omcid's own answer stands, nothing is faked or stored
 *   omcid_persona_refusal    the refusal row for this request, else NULL
 *   omcid_persona_layout     the layout + defaults for a faked Get of this class, else NULL */
bool omcid_persona_known(u16 cls);
/* the persona in force STATES the class — the owner's persona_class row says present, or a class set in force names it
 * explicitly (no class set = nothing stated, whatever omcid_persona_known assumes): what registers a persona capability
 * (struct omcid_group.persona_gated, omcid_me_onu3g.c) */
bool omcid_persona_states(u16 cls);
bool omcid_persona_class_denied(u16 cls);
bool omcid_persona_unknown(u16 cls, u8 action, u8 *word);
const struct omcid_refusal_row *omcid_persona_refusal(u16 cls, u8 action);
const struct omcid_lib_class *omcid_persona_layout(u16 cls);
struct omng_prow;
bool omcid_persona_fixed(u16 cls, u8 action, u16 inst, u16 mask, u8 *result, const struct omng_prow **row);

const struct me_class *omcid_persona_class(u16 class_id);
const struct me_class *omcid_persona_class_at(u32 i);
bool omcid_persona_sink(u16 class_id);
int  omcid_persona_tm_presented(void);
bool omcid_persona_when(const struct omcid_persona *q, const struct omcid_lib_class *lc);
/* class_id has entries for several OLT releases in the running profile (the dispatcher re-points the MIB's class to the
 * one in force before an OLT request: omcid_dispatch.c) */
bool omcid_persona_variants(u16 class_id);
const struct me_class *omcid_persona_class_build(u16 class_id);
/* the running profile's library entry whose class cls is (an ME's me->cls of a persona class), else NULL */
const struct omcid_lib_class *omcid_persona_lib_of(const struct me_class *cls);
/* the MIB build registers the running base's classes — it HOLDS that base until the next build, and until then the class
 * identity lookups (omcid_persona_class, _class_build, _variants, omcid_persona_lib_of) read that base while every live fact is the
 * running profile's newest base, so every class pointer of the MIB is live memory and an entry (omcid_mib.c mib_register_classes
 * calls it first).
 * omcid_persona_mib_unbind: the MIB is being rebuilt (omcid_rereg_teardown) — the next profile's base takes over */
void omcid_persona_mib_bind(void);
void omcid_persona_mib_unbind(void);
/* P0's class for the placement (0 = no persona rule) */
u16 omcid_persona_router(void);
/* ME 287 attribute 1 under the running persona into buf: the bytes, or 0 = no persona list (omcid's own) */
u32 omcid_persona_me_types(u8 *buf, u32 cap);

/* the dispatcher's last step before a response is framed (OLT frames only): under OMCID_UNSUP_SUCCESS, a Create / Delete /
 * Set / Get / Set table whose result is not 0 is answered 0 with every other content byte 0, a write bumps the MIB data
 * sync, and a write on what the module lacks goes into the engine's record (omcid_accept_record); with no persona, the
 * default policy's answer (omcid_accept_answer); true = the answer was rewritten. Every rewrite is noted
 * (omcid_persona_record_render: persona.accepted[] / refused[]). */
bool omcid_persona_answer(struct mib *mib, const struct omci_msg *m, struct omci_rsp *r);
/* the dispatcher's last step before an OLT frame's answer is framed — an EXTENDED answer takes the content length
 * the persona in force states for it (ext_lengths above); a baseline answer, or no persona stating them, is left as built */
void omcid_persona_ext_shape(const struct omci_msg *m, struct omci_rsp *r);
s16  omcid_persona_value_refusal(const struct me *me, const struct omci_msg *m);
bool omcid_persona_value_take(void);
/* the record of a request answered done without being carried out (the result omcid's own path would have answered) */
void omcid_persona_note(const struct omci_msg *m, u8 result);

/* ---- THE RESOURCE REFUSAL (the rules above; omcid_accept.c) ---- */
enum { OMCID_RES_NONE = 0, OMCID_RES_DRIVER = 1, OMCID_RES_MEMORY = 2, OMCID_RES_MIB = 3 };
void omcid_resource_begin(void);          /* the dispatcher, at each OLT frame: no cause */
void omcid_resource_mark(u8 cause);       /* a driver request failed / a table could not grow / the MIB is full (first wins) */
u8   omcid_resource_cause(void);          /* the cause marked since the frame began (OMCID_RES_NONE = none) */
/* the owner's record of resource refusals (every mode): one entry per (class, instance, action), the oldest giving way */
#define OMCID_PERSONA_REFUSALS 16u
struct omcid_persona_refusal {
	u16 cls, inst;
	u8  action, result, cause;   /* the result answered by the class (what the OLT got unless a promiscuous persona) */
	u32 count, last_s;
};
u32 omcid_persona_refusals(const struct omcid_persona_refusal **out, u32 *total);

/* ---- THE DEFAULT POLICY's store (omcid_accept.c; the rules above). Under a model's own answer rule, only at an id a row in force
 * gives that the module does not hold (omcid_persona_row_unheld); the table rows of a class of the model's own in every mode ---- */
/* before the dispatch: a request on a STORED entity (created by the OLT, or configured only) answered from the store; true =
 * answered (rsp staged). A probe of a configured-only entity and every request the store does not hold: false */
bool omcid_accept_serve(struct omci_ctx *ctx, struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp);
/* after the handler, on an ME the module has: a Set it accepted ends what was held for those attributes, its Delete ends the
 * entry, an OLT Get reads the held values — true = the answer now carries a held value (the ledger's `kept`, omcid_asked.h) */
bool omcid_accept_after(struct mib *mib, struct me *me, const struct omci_msg *m, struct omci_rsp *rsp);
/* a refused configuration request: stored and answered done (true), or an exception (false: the answer stands) */
bool omcid_accept_answer(struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp);
/* the frame's write was KEPT by the store (the ledger's `kept`, omcid_asked.h) */
bool omcid_accept_took(void);
/* the profile in force answers done a write of class cls (action) that the class refuses (a `success` rule; the
 * default policy but for its class-level exceptions) — false under a `refuse` rule (the engine's carry rules, omcid_me_datapath.c) */
bool omcid_accept_answers_done(u16 cls, u8 action);
/* the answer the dispatcher gives, before the store and the class, at an instance a row in force states that
 * the module does not hold (under the model's own answer rule), k its registered class: 7 to a Create, 2 to a request k has no
 * handler for, 1 to one whose handler would carry something out there; 0xff = the store's (the Get family and the Sets) */
u8   omcid_accept_unheld_answer(const struct me_class *k, u8 action);
/* the rows the store keeps of a table attribute — the table copy of a class of the model's own and of the
 * model's stand-in (omci_tbl_class.copy) —, a row the OLT wrote into one of an ME the module HOLDS (-1: the memory floor), and
 * the ME gone (mib_me_delete_ex) */
enum omci_result omcid_accept_tbl_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size);
int  omcid_accept_rows_put(u16 cls, u16 inst, u8 attr, const u8 *v, u32 len);
void omcid_accept_rows_gone(u16 cls, u16 inst);
void omcid_accept_reset(void);                    /* a MIB rebuild: the store is emptied (mib_reset_ex) */
u32  omcid_accept_stored(u32 *full);              /* entries held now; *full = requests the store had no room for */
int  omcid_accept_kind(u16 cls, u16 inst, u16 *held);   /* the tests: 0 none, 1 created, 2 configured, 3 held (an entry that
                                                         * ANSWERS: a record-only one reads 0 — the dispatcher's test too) */
/* THE RECORD under a model's own `success` rule — called by omcid_persona_answer once that rule answered
 * the OLT's write 0 (res: the module's own result); records what the default policy would (CREATED / CONFIGURED on what the
 * module lacks), RECORD ONLY: it answers nothing. The tests' view of it: 0 none, 1 created, 2 configured; *rec record only */
void omcid_accept_record(struct mib *mib, const struct omci_msg *m, u8 res);
int  omcid_accept_recorded(u16 cls, u16 inst, bool *rec);
/* the placement's read of a CREATED entry (R5, omcid_place.c): the next of class cls after prev (NULL = the first); its table
 * rows of attribute attr in arrival order (row i, *len its size; NULL past the last) */
const struct me *omcid_accept_created_next(u16 cls, const struct me *prev);
/* the same over CREATED and CONFIGURED entries (the values the OLT wrote where the module holds no instance) */
const struct me *omcid_accept_written_next(u16 cls, const struct me *prev);
const u8 *omcid_accept_row_at(const struct me *me, u8 attr, u32 i, u32 *len);
/* an entity of class cls the OLT created or configured is stored (any layout) — the placement's SIP test */
bool omcid_accept_class_held(u16 cls);
/* the next CONFIGURED entity of class cls after instance prev (-1 = the first; -1 past the last), *admin its
 * attribute 1 as the OLT wrote it (-1 = never) — the placement's RF video service */
s32 omcid_accept_configured_next(u16 cls, s32 prev, s32 *admin);

void omcid_persona_record_render(const struct omcid_rb_ops *rb);
/* the evidence of a whole fact `kind` of q (a row carries its own; a model's plain fields have its entry's) */
u8 omcid_persona_fact_ev(const struct omcid_persona *q, u8 kind);
/* persona.facts[].kind of OMCID_PF_* (its PROFILE_FACTS row's kind), and the kind word of a router advice row (OMCID_RA_*) */
const char *omcid_persona_fact_name(u8 kind);
const char *omcid_persona_advice_name(u8 kind);
#define OMCID_PERSONA_NOTES 32u
struct omcid_persona_note {
	u16 cls, inst;
	u8  action, result;   /* the request's action and the result omcid would have answered */
	u32 count;
	u32 last_s;           /* the newest one, on omcid's monotonic clock in s (omci_stats.json's: mib.last_reset_s) */
};
/* the record's clock (monotonic ms; omcid's loop sets the same one as the OMCI counters'). NULL (the unit tests unless they set
 * one) = every last_s 0 */
void omcid_persona_clock_set(u64 (*now_ms)(void));
/* a Get naming attributes the ME does not have
 * answers 0 with the SUPPORTED subset — the request's mask cut to them before the handler runs (the dispatcher). Returns
 * mask itself when the running persona is not promiscuous */
u16 omcid_persona_get_mask(const struct mib *mib, const struct me *me, u16 mask);
void omcid_persona_note_get(const struct omci_msg *m, u16 dropped);   /* the owner's record of such a Get */
u32 omcid_persona_notes(const struct omcid_persona_note **out, u32 *total);

/* the persona classes' Get (generated tables name it): the stored image with `gets` presented */
enum omci_result omcid_persona_cls_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				       struct omci_rsp *rsp);

#endif
