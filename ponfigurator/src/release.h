/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: the release — the FILE the user supplies (the program downloads nothing): the .7z the releases are
 * published as, a .zip, or the unpacked folder.
 *
 * WHAT A RELEASE IS (as the published releases are made): one directory (peter-pon-rNNN/) whose images/ holds the firmware image, the
 * module-side scripts (install.sh, g010sa.sh, pmg3000.sh and their PC helpers), IMAGES.manifest (label=, flash=<image name>
 * flash_md5= flash_size=, kernel=, built=), MD5SUMS and SHA256SUMS. The release root is the directory whose images/ holds
 * IMAGES.manifest: the folder given, its images/ itself, or the one directory inside it (or inside the archive).
 * THE RULES: every member this program uses is read through release_get, which proves it against the release's own
 * images/SHA256SUMS first — a member the file does not list is NOT used (refused, never trusted); the image is also held to
 * IMAGES.manifest's size and md5, and slot_inspect (omci-utils-ng, the module's own reader of a firmware image) must find a
 * Peter-Pon kernel (its uImage name, its data CRC) and, in its root file system, /etc/peterpon_release naming the label.
 * The archive's own checks (each zip member's CRC-32, each 7z stream's CRC) are made on extraction as well.
 * .7z: this program's own container reader (rel_7z.c) over liblzma's raw decoders (LZMA, LZMA2, the BCJ / delta filters); a
 * block it cannot decode (BCJ2: the published archives use it for the two add-languages programs only) leaves those members
 * unavailable and is no error. .zip: stored and deflate members (zlib); no ZIP64, no encryption.
 */
#ifndef PONF_RELEASE_H
#define PONF_RELEASE_H

#include "ponf.h"

enum { REL_DIR, REL_ZIP, REL_7Z };

/* one member of an archive (a folder's members are read by name) */
struct rel_member {
	char *name;                 /* the archive's path, '/' separated */
	uint64_t size;
	uint32_t crc;
	bool has_crc;
	int method;                 /* zip: 0 stored, 8 deflate · 7z: the block's index */
	uint64_t off, csize;        /* zip: the local header's offset, the compressed size · 7z: the offset in its block */
	bool readable;              /* 7z: its block's coders are ones this program decodes */
};

struct sz;                      /* rel_7z.c's archive state */
struct release {
	int kind;
	char *path;                 /* as given */
	char *root;                 /* the release root: a folder path (REL_DIR) or the archive's prefix ("" or "peter-pon-rNNN/") */
	struct buf data;            /* an archive's bytes */
	struct rel_member *m;
	size_t nm;
	struct sz *sz;
	/* the release as it states itself */
	char label[32], image[160], image_md5[40], kernel[48], built[40];
	uint64_t image_size;
	struct buf sha256sums;      /* images/SHA256SUMS */
	struct buf lang_sums;       /* images/lang/SHA256SUMS: the language packages' own list (empty: the release has none) */
	/* the image as slot_inspect read it */
	char uimage_name[40], revision[32];
	char image_sha256[65];
};

enum {
	REL_OK = 0,
	REL_MISSING = -1,           /* no such member */
	REL_UNLISTED = -2,          /* not in images/SHA256SUMS: not used */
	REL_MISMATCH = -3,          /* its sha256 is not the one SHA256SUMS states */
	REL_BROKEN = -4,            /* the archive could not give its bytes (a CRC, a block this program does not decode) */
};
/* open and prove the release: RC_OK, or RC_REFUSED with the reason in err (not a release, a member missing or not proven, not
 * Peter-Pon's), or RC_FAIL (the file cannot be read) */
int release_open(const char *path, struct release *r, char *err, size_t errlen);
/* does the release's checksum list name this member of images/ */
bool release_lists(const struct release *r, const char *name);
/* a member of images/ (e.g. "install.sh"; "lang/…" by that folder's own list), proven against SHA256SUMS: REL_OK and its bytes in out, else REL_* (err says it) */
int release_get(struct release *r, const char *name, struct buf *out, char *err, size_t errlen);
/* the release's document: kind, root, label, image (name, size, md5, sha256, kernel name, revision), and each script's state */
void release_json(struct release *r, struct buf *out);
void release_close(struct release *r);

/* the archive readers: fill r->m (the member list); read one member's bytes (its CRC checked) */
int zip_open(struct release *r, char *err, size_t errlen);
int zip_read(struct release *r, const struct rel_member *m, struct buf *out, char *err, size_t errlen);
int sz_open(struct release *r, char *err, size_t errlen);
int sz_read(struct release *r, const struct rel_member *m, struct buf *out, char *err, size_t errlen);
void sz_free(struct release *r);

#endif
