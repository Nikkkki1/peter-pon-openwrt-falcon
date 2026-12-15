/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LIB_UCF_H
#define LIB_UCF_H

#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"

typedef struct ucf_val { struct ucf_val *next; char *v; } ucf_val;
typedef struct ucf_opt {
	struct ucf_opt *next;
	char *name;
	bool is_list;
	ucf_val *vals;      /* string: exactly one; list: 0..n in order */
} ucf_opt;
typedef struct ucf_sec {
	struct ucf_sec *next;
	char *type;
	char *name;            /* explicit name, or the generated cfgXXXXXX for an anonymous section */
	bool anonymous;
	ucf_opt *opts;
} ucf_sec;
typedef struct ucf_pkg {
	char name[64];
	ucf_sec *secs;
	u32 n_section;
	struct arena *a;
	int err_line;          /* 1-based line of the first parse error, 0 if none */
	const char *err;       /* static reason string */
} ucf_pkg;

/* ---- codec (PURE) ---- */
bool ucf_valid_name(const char *s);        /* option / section name: [A-Za-z0-9_]+ */
bool ucf_valid_type(const char *s);        /* section type: bytes 33..126 */
bool ucf_valid_package(const char *s);     /* [A-Za-z0-9_-]+ (stricter than libuci: it is a path component) */
int ucf_init(ucf_pkg *p, struct arena *a, const char *pkgname);
/* Parse `len` bytes (need not be NUL-terminated). -EBADMSG on a parse error (p->err, p->err_line). */
int ucf_parse(ucf_pkg *p, const char *text, u32 len);
int ucf_export(const ucf_pkg *p, strbuf *out);
/* Apply a pending delta (/tmp/.uci/<pkg>): a line malformed by its own text is skipped, as libuci does (*skipped counts it).
 * 0, or -ENOMEM when the arena ran out (the model then holds only part of the delta: grow the arena and start again). */
int ucf_apply_delta(ucf_pkg *p, const char *text, u32 len, u32 *applied, u32 *skipped);
/* sec: "name", "cfgXXXXXX", "@type[N]", "@[N]" (N may be negative: from the end) */
ucf_sec *ucf_find_sec(const ucf_pkg *p, const char *sec);
ucf_opt *ucf_find_opt(const ucf_sec *s, const char *opt);
/* Exactly what `uci get pkg.sec[.opt]` prints (without the newline): the string, the list items joined by ' ',
 * or (opt == NULL) the section type. -ENOENT if absent, -ENOBUFS on overflow. */
int ucf_get_joined(const ucf_pkg *p, const char *sec, const char *opt, strbuf *out);
/* Mutators with uci_set/uci_add_list/uci_delete semantics. opt == NULL: section level (set = create/retype). */
int ucf_set(ucf_pkg *p, const char *sec, const char *opt, const char *value);
int ucf_delete(ucf_pkg *p, const char *sec, const char *opt);
int ucf_add_list(ucf_pkg *p, const char *sec, const char *opt, const char *value);
int ucf_del_list(ucf_pkg *p, const char *sec, const char *opt, const char *value);
/* uci rename of a section: it becomes `name` where it stands (options, order, @type[N] indices kept). 1 renamed, 0 already so,
 * -EINVAL an invalid name, -ENOENT no such section, -EEXIST another section has that name (libuci would make a duplicate). */
int ucf_rename(ucf_pkg *p, const char *sec, const char *name);
/* Split "pkg.sec[.opt][=value]" in place (uci_parse_ptr rules). Any out pointer may be NULL. */
int ucf_split_ptr(char *s, char **pkg, char **sec, char **opt, char **val);

/* ---- file layer (SYS) ---- */
#if defined(__mips__)
struct ucf_dirs { const char *confdir, *savedir; };  /* NULL fields = "/etc/config", "/tmp/.uci" */
enum ucf_opk { UCF_SET, UCF_DELETE, UCF_ADD_LIST, UCF_DEL_LIST };
struct ucf_op { enum ucf_opk op; const char *sec, *opt, *val; };
/* Load a package (flock LOCK_SH while reading, then the pending delta applied) into p. `buf` holds the raw
 * file; the model is built in `a`. */
int ucf_load(ucf_pkg *p, struct arena *a, const char *pkg, const struct ucf_dirs *d,
		       char *buf, u32 bufcap);
/* Transaction: lock, re-read, apply pending delta (then truncate it), apply ops in order, write atomically.
 * If the ops change nothing and there was no delta, the file is NOT rewritten (returns 0, *changed = false).
 * An arena too small for the delta: -ENOMEM before anything is written, the delta left as it was (the caller grows and retries). */
int ucf_commit_ops(const char *pkg, const struct ucf_op *ops, u32 nops, const struct ucf_dirs *d,
			     struct arena *scratch, bool *changed);
typedef int (*ucf_edit_fn)(ucf_pkg *p, void *ctx);
int ucf_commit_edit(const char *pkg, ucf_edit_fn edit, void *ctx, const struct ucf_dirs *d, struct arena *scratch,
		    bool *changed);
#define UCF_FILE_MAX (4u << 20)
#define UCF_ARENA_MAX (32u << 20)
struct ucf_big { void *file, *arena; u32 file_cap, arena_cap; };
bool ucf_grow(void **mem, u32 *cap, void *stat_mem, u32 want, u32 max);
int ucf_load_grow(ucf_pkg *p, struct arena *a, const char *pkg, const struct ucf_dirs *d, struct ucf_big *b);
void ucf_big_free(struct ucf_big *b);
/* One-shot `uci get` (default dirs): the package read into the call's own buffers (ucf_load_grow), returned before it returns
 * — re-entrant. 0, the load's error (-ENOENT, -EFBIG past UCF_FILE_MAX, -ENOMEM, …) or ucf_get_joined's. */
int ucf_get_str(const char *path /* "pkg.sec.opt" */, char *out, u32 cap);
#endif

#endif
