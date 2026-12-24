/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_LIBRARY_H
#define OMCID_LIBRARY_H
#include "omcid.h"
#include "omcid_persona.h"

#define OMCID_LIB_SHIPPED   "/usr/share/omci-ng/personas.json"
#define OMCID_LIB_TEMPLATES "/usr/share/omci-ng/persona/"
#define OMCID_LIB_LOCAL_DIR "/etc/omci-ng/models/"
/* the image's files under the directory above that this unit's flash replaces, where the image has it mounted: absent on a unit
 * whose library is the one the image was built with */
#define OMCID_LIB_REPLACED  "/overlay/upper/usr/share/omci-ng"
#define OMCID_LIB_DOC       "/var/run/omci-ng/library.json"   /* the picker's list (omcid_profile_library_render) */
#define OMCID_LIB_TEXT_MAX  (192u * 1024u)
#define OMCID_LIB_TABLES    "/usr/share/omci-ng/oem_tables/"   /* one document per OEM table, <sha256>.json — the
                                                 shipped file's directory + oem_tables/ */
#define OMCID_LIB_TABLE_TEXT_MAX (128u * 1024u)
#define OMCID_LIB_TABLES_MAX 64u              /* the index's tables */
#define OMCID_LIB_ROWS      "/usr/share/omci-ng/mib_rows/"
#define OMCID_LIB_ROWS_TEXT_MAX (64u * 1024u)
#define OMCID_INST_ROWS_MAX 256u              /* rows of one document, and its not_created / not_decoded classes (largest: 75) */
#define OMCID_INST_IDS_MAX  4096u             /* ids of one list row, except ids of one parent (largest: 984) */
#define OMCID_INST_WORDS_MAX 1024u            /* values_not_decoded's words (largest: 418 characters) */
#define OMCID_LIB_TMPL_MAX  (32u * 1024u)     /* one template's text (fgw6.ini: 9 KB) */
#define OMCID_LIB_DEV_MAX   516u
#define OMCID_LIB_STK_MAX   64u
#define OMCID_LIB_LOCAL_MAX 4u                /* local profiles loaded */
#define OMCID_LIB_LOCAL_MODEL_MAX (64u * 1024u)
#define OMCID_LIB_LOCAL_TEXT_MAX (OMCID_LIB_LOCAL_MODEL_MAX + 3u * OMCID_LIB_ROWS_TEXT_MAX + 6u * OMCID_LIB_TMPL_MAX)
#define OMCID_LIB_EXPORT_MAX (OMCID_LIB_LOCAL_TEXT_MAX + 32u * 1024u)
                                              /* an export document (= PF_FILE_MAX: the installed text + based_on, changes,
                                                 line, verdict): omcid --profile-export's buffer */
#define OMCID_LIB_LOCAL_SHOWN 8u              /* local files the library names (the loaded ones and the first refused) */
#define OMCID_LIB_CLASSES_MAX 32u             /* a model's own class entries (`classes`; the largest shipped model states 12) */
#define OMCID_LIB_TABLE_CLASSES_MAX 512u      /* an OEM table document's class entries (shipped, exact: the largest 205) */
#define OMCID_LIB_CLASS_IDS_MAX 256u           /* a list of class ids (known / success / absent classes, sinks, ME types,
                                                 a rows document's class lists): within what the MIB registers */
#define OMCID_LIB_DOC_MAX   131072u

/* THE LOADER'S REASONS ARE NEVER CUT. A reason the loader gives — a document that does not load, a refusal —
 * names a label, an id or a path; every buffer one is written into is sized here from the bounds of what is formatted into it,
 * and each form is checked against them at compile time beside its snprintf (omcid_library.c WHY_FITS). The bounds are the
 * loader's own (each is the number its parser takes; lib_dist.py loader_texts_check reads them from here for every shipped
 * document): */
#define OMCID_LIB_PATH_MAX   128u   /* the shipped library's path, the templates' and the local profiles' directories (the daemon's
                                       are the constants above): a longer one is refused whole, never cut */
#define OMCID_LIB_LABEL_MAX  80u    /* a label (bytes): a device's, a family's, an OEM table's */
#define OMCID_LIB_ID_MAX     40u    /* a model's id, an OEM table's id (1-40 of A-Z a-z 0-9 _) */
#define OMCID_LIB_NAME_MAX   24u    /* a device's or a family's name (a-z, 0-9, _) */
#define OMCID_LIB_MIB_FILE_MAX 48u  /* a model's `mib` file name */
#define OMCID_LIB_MODE_WORD_MAX 16u /* a name of `mib_not_known` */
/* one document beside the library: <dir>oem_tables/<sha256 hex>.json (the longer: <dir>mib_rows/<model id>.json is asserted
 * shorter) */
#define OMCID_LIB_DOC_PATH_MAX (OMCID_LIB_PATH_MAX + sizeof "oem_tables/" - 1u + 64u + sizeof ".json" - 1u)
/* the fixed words of one reason's form, its NUL included (each form is asserted within it) */
#define OMCID_LIB_WHY_WORDS  96u
/* ONE REASON: the words of two forms (a parse error is where it stands and its message), a label and a document's path —
 * every form of the loader's reasons is asserted within it; the size of every buffer holding one: the library's and a local
 * profile's error, the base's table_why (omcid_profile.h) */
#define OMCID_LIB_WHY_MAX    (2u * OMCID_LIB_WHY_WORDS + OMCID_LIB_LABEL_MAX + OMCID_LIB_DOC_PATH_MAX)
/* omcid_library_check_tables' reason: the device's name and one reason, in words of its own */
#define OMCID_LIB_CHECK_WHY_MAX (OMCID_LIB_WHY_WORDS + OMCID_LIB_NAME_MAX + OMCID_LIB_WHY_MAX)

/* the reader of a file: its text into buf (at most cap - 1 bytes, NUL-terminated), the length, or -errno (-ENOENT = absent,
 * -EFBIG = larger than cap - 1) */
typedef long (*omcid_lib_read_fn)(void *user, const char *path, char *buf, u32 cap);
/* the lister of a directory: its entries' names into names, each NUL-terminated, one after the other (no order asked); the
 * bytes written, or -errno (-ENOENT = no such directory, -EFBIG = the names do not fit cap) */
typedef long (*omcid_lib_list_fn)(void *user, const char *dir, char *names, u32 cap);

/* one file of the local directory the library read (or refused to) */
struct omcid_lib_local {
	char file[OMCID_LIB_NAME_MAX + sizeof ".json"];
	char name[28];                  /* the device it holds ("" = it did not load) */
	bool loaded;
	char error[OMCID_LIB_WHY_MAX];  /* why it is not in the library ("" = it is): one reason, whole */
};

struct omcid_library {
	struct omcid_persona *p;        /* devices first (ndev of them: the shipped ones, then the local ones), then the families */
	u32 n, ndev;
	bool loaded;                    /* false: no persona (the shipped file did not load, or none was read) */
	char error[OMCID_LIB_WHY_MAX];  /* why the shipped library did not load ("" = it did): one reason, whole */
	struct omcid_lib_local local[OMCID_LIB_LOCAL_SHOWN];
	u32 nlocal;                     /* entries of local[] */
	u32 local_more;                 /* files of the local directory local[] does not name (never read): past its rows, or
					 * with a name that is no local document's */
	u8 key[32];                     /* the content key: SHA-256 over what the library was read from */
	const struct omcid_fid_ask *fasks;
	u32 nfasks;
};

const struct omcid_library *omcid_library_refresh(const char *shipped_path, const char *tmpl_dir, const char *local_dir,
						  omcid_lib_read_fn rd, omcid_lib_list_fn ls, void *user);
/* THE START'S READING, the daemon's first: as omcid_library_refresh, but of the shipped text only the index is read — each
 * device's name, evidence and match list, and the families whole — so the device in force costs its own reading alone.
 * omcid_library_entry reads a device whole when something asks for it (the device; NULL = it does not load, and then the
 * library holds none); omcid_library_step reads one more piece of what is left, false when nothing is. A text whose index does
 * not load is read as omcid_library_refresh reads it. For a library known to load whole: the one the image was built with */
const struct omcid_library *omcid_library_start(const char *shipped_path, const char *tmpl_dir, const char *local_dir,
						omcid_lib_read_fn rd, omcid_lib_list_fn ls, void *user);
const struct omcid_persona *omcid_library_entry(const struct omcid_persona *d);
bool omcid_library_step(void);
bool omcid_library_unread(void);   /* a step is left */
const struct omcid_library *omcid_library_current(void);
const char *omcid_library_planned(void);
void omcid_library_keep(const struct omcid_library *const *live, u32 n, const struct omcid_persona *const *bases, u32 nb);
/* a HOLDER of a persona — the memory p lives in (a merged copy, or the view / parsed text whose array holds the entry,
 * with everything it points into) is never freed by a sweep while held. The running profile holds its base, family and
 * matched device (omcid_profile_set); the MIB holds the base its persona classes were registered from until the next build
 * (omcid_persona_mib_bind). Every hold is released once, by the same holder */
void omcid_library_hold(const struct omcid_persona *p);
void omcid_library_release(const struct omcid_persona *p);
/* the holds on the memory p lives in (the tests' view: a reload that changes nothing adds none) */
u32 omcid_library_holds(const struct omcid_persona *p);
/* what the cache holds now: the libraries; *texts (may be NULL) = the parsed texts (the shipped library's and each local
 * profile's) — the tests' and the daemon's view of the sweep */
u32 omcid_library_cached(u32 *texts);
bool omcid_library_check_profile(const struct omcid_library *lib, const char *file, const char *text, u32 len,
				 struct omcid_lib_local *res);
/* the persona of that name in the current library (a device or a family; a device with its OEM table merged:
 * omcid_library_attach), else NULL (also: its table does not load) */
const struct omcid_persona *omcid_library_find(const char *name);
const struct omcid_persona *omcid_library_attach(const struct omcid_persona *d, char *why, size_t cap);
/* THE TEXT of the compiled rows document of d's model — d a copy omcid_library_attach returned, its
 * rows attached — into buf (cap bytes, at least OMCID_LIB_ROWS_TEXT_MAX + 1), NUL-ended: the shipped file's bytes, or a local
 * profile's mib_rows_text decoded (its file read again and checked to be the text the library read). The export carries it
 * inline, byte for byte (the key hashes its SHA-256). Its length, or -1 and why (wcap bytes; OMCID_LIB_WHY_MAX holds every
 * reason whole) */
long omcid_library_rows_text(const struct omcid_persona *d, char *buf, u32 cap, char *why, size_t wcap);
/* the merged copies held now; *docs (may be NULL) = the table documents read, *bytes (may be NULL) = the memory both hold —
 * the tests' view of the sweep and of the cost */
u32 omcid_library_tables_held(u32 *docs, u32 *bytes);
u32 omcid_library_rows_held(u32 *bytes);
/* every device of lib naming an OEM table or stating its own instances as rows, attached (the build's validator and `omcid
 * --check-profile`: each shipped table and rows document loads); false = the first that does not, named in why (whole in
 * OMCID_LIB_CHECK_WHY_MAX) */
bool omcid_library_check_tables(const struct omcid_library *lib, char *why, size_t cap);
/* WHAT AN OWNER'S ROWS MAY STATE (omcid_library.c, the rule above rows_owned), judged on an attached device a (its rows read,
 * its OEM table merged): true, or false and the one sentence that refuses it in why. A profile document is judged so at its check
 * and at its attach; the tests judge every shipped model so (an export of one must never be refused at its import) */
bool omcid_library_rows_owned(const struct omcid_persona *a, char *why, size_t cap);
const char *omcid_library_pol_name(u32 slot);
const char *omcid_library_pol_word(u32 slot, u32 v);
const char *omcid_library_behaviour_word(u32 i, u32 *bit);
const char *omcid_library_unsup_word(u8 unsup);
u8 omcid_library_unsup_of(u32 word);   /* the OMCID_UNSUP_* of `unsupported`'s word i (an owner's item `unsupported=WORD`) */
const char *omcid_library_answers_word(u32 ans);
bool omcid_library_policy_item(const struct omcid_policy *pol, u32 i, char *out, size_t cap);
/* the i-th word of a device's `evidence_from` (firmware, recording) and its OMCID_PEF_* bit; NULL past the last */
const char *omcid_library_evfrom_word(u32 i, u32 *bit);
/* THE CLASS PARSER'S SETTERS of ONE attribute n (1-16) of a class fact: what one_class lays
 * for an item of a `classes` entry, and the ONLY way an owner's attribute row is laid (omcid_persona.c omcid_prof_attr_lay). A
 * setter states its attribute WHOLE, as an entry of that form would:
 * omcid_library_attr_absent `absent` [n]: the class lacks it — in absent, and the writability a bare entry's `access`
 * item laid before it leaves (a model's statement: never an owner's row; its one caller,
 * the bare entry's `absent` list, runs before anything else of the attribute is read)
 * omcid_library_attr_unsupported `unsupported` [n]: the stock ONT's record HOLDS it and answers no
 * Get or Set of it — absent FOR THE OLT (in absent, out of the set and of not_uploaded) and HELD
 * for the module: its access masks and its default stay, and a Create's content carries it where
 * its word (or omcid's) says set by create (omcid_mib.c omcid_attr_shown) — and what
 * an owner's `=absent` row lays: it hides the attribute from the OLT, it never unmakes it
 * omcid_library_attr_present `present` [n], a restatement's item without a word: in the set, out of absent and of
 * unsupported; its masks as
 * they are (the word the entry states, else omcid's)
 * omcid_library_attr_word a restatement's item with access word `word` (an index of the access table): in the set, out of
 * absent, the word's three properties into the masks (model_rd: omcid's model lets the OLT read it)
 * omcid_library_attr_writable a bare entry's `access` item: the writability alone (an owner's `r` / `rw` lays
 * omcid_library_attr_present first — the loader reads `access` before `absent`, so nothing of
 * the set is this setter's)
 * and THE ACCESS TABLE, the one vocabulary of an attribute's three properties (R RW RWS RS W - WS; `S` alone has no word):
 * omcid_library_access_index the word of (readable, writable, set by create) -> its index; -1 = no word says them
 * omcid_library_access_word an index -> its word; NULL past the table */
void omcid_library_attr_absent(struct omcid_lib_class *lc, u8 n);
void omcid_library_attr_unsupported(struct omcid_lib_class *lc, u8 n);
void omcid_library_attr_present(struct omcid_lib_class *lc, u8 n);
void omcid_library_attr_word(struct omcid_lib_class *lc, u8 n, u32 word, bool model_rd);
void omcid_library_attr_writable(struct omcid_lib_class *lc, u8 n, bool writable);
int omcid_library_access_index(bool readable, bool writable, bool set_by_create);
const char *omcid_library_access_word(int word);

#ifdef OMCID_LIB_TEXT_REPORT
#define OMCID_LIB_TEXTS_N 64u
struct omcid_lib_text {
	char what[48];
	u32 bound, any, prof;
	bool any_reached, prof_reached;
};
extern struct omcid_lib_text omcid_lib_texts[OMCID_LIB_TEXTS_N];
extern u32 omcid_lib_ntexts;
extern bool omcid_lib_texts_over;
void omcid_lib_texts_reset(void);
#endif

#endif
