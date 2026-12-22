/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * lang_repack — the firmware language repacker (the program add-languages). Shared declarations.
 *
 * The program never extracts a file system onto the host disk: a tree lives in memory (struct tree), travels between
 * processes as a CANONICAL tar file (tar.c: one byte stream per tree, so two trees are equal iff their tar files are),
 * and becomes an EROFS image only inside erofs-utils' own mkfs main, run in a child process of this program.
 */
#ifndef LANG_REPACK_LR_H
#define LANG_REPACK_LR_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

/* exit codes (also in --help and the TOOLS row) */
enum {
	RC_OK = 0,
	RC_FAIL = 1,          /* a check of the output failed or an I/O error: nothing was written */
	RC_USAGE = 2,         /* bad arguments */
	RC_WRONG_IMAGE = 3,   /* the input is not this release's firmware file (or it is damaged / truncated) */
	RC_UNKNOWN_LANG = 4,  /* a language this program does not carry */
	RC_TOO_BIG = 5,       /* the chosen languages do not fit the flash slot */
	RC_BROKEN = 6,        /* the program cannot work on this computer (self-check failed, payload missing/damaged) */
};

/* ---- buffers and messages (util.c) ---- */
struct buf {
	uint8_t *p;
	size_t n, cap;
};
void buf_add(struct buf *b, const void *p, size_t n);
void buf_addz(struct buf *b, size_t n);
void buf_adds(struct buf *b, const char *s);
void buf_free(struct buf *b);
void *xmalloc(size_t n);
void *xcalloc(size_t a, size_t b);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
__attribute__((noreturn, format(printf, 2, 3))) void die(int rc, const char *fmt, ...);
__attribute__((format(printf, 1, 2))) void say(const char *fmt, ...);
extern int lr_quiet;
extern void (*lr_before_exit)(void);   /* e.g. "Press Enter to close" when started by a double-click */
int read_file(const char *path, struct buf *out);       /* 0 or -errno */
int write_file(const char *path, const void *p, size_t n);  /* 0 or -errno; fsynced */
void sha256(const void *p, size_t n, uint8_t out[32]);
void hex(const uint8_t *p, size_t n, char *out);
uint32_t be32(const uint8_t *p);
void put_be32(uint8_t *p, uint32_t v);
uint32_t le32(const uint8_t *p);
uint64_t le64(const uint8_t *p);
uint32_t crc32_zlib(uint32_t crc, const void *p, size_t n);
const char *self_path(void);
const char *temp_root(void);
char *path_join(const char *a, const char *b);
char *dir_of(const char *path);
bool file_exists(const char *path);
int remove_file(const char *path);
int rename_file(const char *from, const char *to);
int make_dir(const char *path);
int remove_dir(const char *path);
char *read_line(char *buf, size_t n);   /* one line of input as UTF-8 (the Windows console read as UTF-16) */

/* ---- trees (tree.c) ---- */
struct node {
	char *path;        /* relative, no leading or trailing '/'; the root is "" */
	uint32_t mode;     /* st_mode: type + permission bits */
	uint32_t uid, gid;
	uint8_t *data;     /* regular file contents (owned) */
	uint64_t size;
	char *link;        /* symlink target */
};
struct tree {
	struct node *v;
	size_t n, cap;
	bool sorted;
};
int path_cmp(const char *a, const char *b);   /* the canonical order: depth-first, siblings by bytes */
void tree_sort(struct tree *t);
struct node *tree_get(struct tree *t, const char *path);
struct node *tree_add(struct tree *t, const char *path, uint32_t mode);  /* new node; the caller fills it */
void tree_free(struct tree *t);
/* the `mkfs.erofs --order-hints` list for tree t, as the image build's erofs_order_resolve.py makes it:
 * ORDER is the release's resolved list with its @rest block unexpanded (the payload's "order"); each named path must be a
 * regular file of t, and @rest becomes every other regular file of t in the resolver's walk order. Lines are written as
 * the tar stream names the files ("./usr/..."): mkfs --tar=f matches a hint against that name. 0, or -1 with err set. */
int order_hints(struct tree *t, const struct buf *order, struct buf *out, char *err, size_t errlen);

/* ---- tar (tar.c) ---- */
/* the canonical stream: preorder, siblings by bytes, ustar headers with fixed fields, mtime = the image's build time */
int tar_write_tree(struct tree *t, uint64_t mtime, struct buf *out, char *err, size_t errlen);
/* parse a ustar stream (ours, Python's tarfile USTAR, apk's) into a tree; directories' trailing '/' and "./" dropped */
int tar_read_tree(const uint8_t *p, size_t n, struct tree *t, char *err, size_t errlen);

/* ---- EROFS through liberofs, in a child process (erofs_rd.c, spawn.c) ---- */
int child_main(int argc, char **argv);                          /* argv[1] = "--x-read" | "--x-mkfs" */
int run_child(const char *const *args, char *err, size_t errlen);   /* runs this program with args; its rc */
/* the mkfs.erofs options of the build (include/image.mk + target/linux/lantiq/image/falcon.mk, kernel 6.18), see main.c */
extern const char *const mkfs_opts[];

/* ---- the sysupgrade image (image.c) ---- */
struct fwimage {
	struct buf raw;            /* the whole file */
	size_t kernel_len;         /* uImage header + data = the rootfs offset */
	size_t rootfs_len;         /* EROFS blocks << blkszbits */
	size_t meta_off, meta_len; /* the fwtool metadata block (8-byte header + JSON), before the 16-byte trailer */
	uint64_t build_time;       /* the EROFS superblock's build time (mkfs -T) */
};
int fw_parse(const uint8_t *p, size_t n, struct fwimage *fw, char *err, size_t errlen);
void fw_assemble(const struct fwimage *in, const uint8_t *rootfs, size_t rootfs_len, struct buf *out);
/* the flash rules: check-size (IMAGE_SIZE 7424k), and at least 5 erase blocks left for the settings in image0 */
#define SLOT_IMAGE0 (7424u * 1024u)
#define ERASE_BLOCK (64u * 1024u)
#define MIN_OVERLAY_BLOCKS 5
int fw_fits(size_t kernel_len, size_t rootfs_len, size_t *free_blocks, char *err, size_t errlen);

/* ---- the payload appended to this program (payload.c) ---- */
struct lang {
	char *code, *name, *package, *version;
	char *key;                  /* its luci.languages option (what LuCI stores in luci.main.lang) */
	struct tree files;          /* the package's paths, as the real apk installs them */
	struct buf stanza;          /* its lib/apk/db/installed entry */
	struct buf scripts;         /* its lib/apk/db/scripts.tar entries (raw 512-byte blocks), post-install removed */
};
struct payload {
	char *label;
	uint8_t image_sha256[32];
	uint64_t image_size;
	char *image_name;
	struct lang *langs;
	size_t nlangs;
	struct buf order;           /* the release's file order (order_hints) */
	struct buf raw;
};
int payload_load(struct payload *pl, char *err, size_t errlen);
struct lang *payload_lang(struct payload *pl, const char *code);

/* ---- what the real apk + the image build would have written (apkdb.c) ---- */
int apply_langs(struct tree *t, struct lang **langs, size_t n, const char *default_code, const char *default_name,
		char *err, size_t errlen);
#define DEFAULT_LANG_FILE "etc/uci-defaults/zz-luci-default-language"

#endif
