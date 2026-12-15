/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_FWVER_H
#define OMCID_FWVER_H

#include "omcid.h"
#include "base/base.h"

#define OMCID_FWVER_SCAN       4096u          /* the cramfs magic is looked for in the image's first 4 KiB, 4-aligned */
#define OMCID_FWVER_BLOCK      4096u          /* cramfs's data block (mkcramfs's PAGE_SIZE) */
#define OMCID_FWVER_COMP_MAX   8192u          /* one compressed block, at most (zlib's worst case for 4 KiB is ~4.1 KiB) */
#define OMCID_FWVER_CFG_MAX    (128u * 1024u)
#define OMCID_FWVER_DIR_MAX    4096u          /* entries looked at per directory */
#define OMCID_FWVER_READ_MAX   (4u * 1024u * 1024u)   /* bytes fetched through the callback, in all */
#define OMCID_FWVER_LEN        14u            /* ME 7's version attribute: a longer SWVER is not used */

/* the format the End recognised (sw_download.image_format) */
#define OMCID_FWVER_FMT_NONE    0u   /* not looked at yet */
#define OMCID_FWVER_FMT_UIMAGE  1u
#define OMCID_FWVER_FMT_CRAMFS  2u   /* "cramfs": a cramfs superblock (magic + "Compressed ROMFS") in the first 4 KiB */
#define OMCID_FWVER_FMT_UNKNOWN 3u   /* "unknown": no format below (a uImage of another arch included: its header is in `uimage`) */
#define OMCID_FWVER_FMT_HWNP      4u   /* "hwnp": a Huawei HWNP package (its item table's release string) */
#define OMCID_FWVER_FMT_ZTE       5u   /* "zte_header": ZTE's 99999999 44444444 upgrade header */
#define OMCID_FWVER_FMT_COPYRIGHT 6u   /* "copyright_header": the 1 KiB "Copyright" header (ALU/ZTE .upf, Pace) */
#define OMCID_FWVER_FMT_HDR2      7u   /* "skyworth_hdr2": Skyworth's HDR2 header (GN630V) */
#define OMCID_FWVER_FMT_G7220     8u   /* "skyworth_g7220": Skyworth's 010064aa header (SK-G7220) */
#define OMCID_FWVER_FMT_VSOL      9u   /* "vsol_header": V-SOL's a0000003 header */
#define OMCID_FWVER_FMT_MSTC      10u  /* "mitrastar_header": MitraStar's "6\0\0\0MSTC" header */
#define OMCID_FWVER_FMT_SERCOMM   11u  /* "sercomm_tail": Sercomm's 2100ff03 image, its version the image's last bytes */
#define OMCID_FWVER_FMT_DLINK     12u  /* "dlink_tar": D-Link's tar package (first member fwu.sh), its version in the last member */
/* where the version came from (sw_download.version_source) */
#define OMCID_FWVER_SRC_NONE           0u
#define OMCID_FWVER_SRC_UIMAGE_TRAILER 1u
#define OMCID_FWVER_SRC_CRAMFS_SYSCFG  2u   /* "cramfs_sys_cfg": /etc/sys.cfg's SWVER= line */
#define OMCID_FWVER_SRC_HWNP_DERIVED   3u   /* "hwnp_derived": the HWNP release string, V<d>00R..SPC.. -> V<d>R..S.. (derived) */
#define OMCID_FWVER_SRC_HEADER_FIELD   4u   /* "header_field": a container header's version field */
#define OMCID_FWVER_SRC_TAIL           5u   /* "tail": a container's version near the image's end */
#define OMCID_FWVER_SRC_SHAPE          6u   /* "shape": the one string of the presented versions' shape (omcid_fwfmt.h) */
#define OMCID_FWVER_SRC_OWNER          7u   /* "owner": gpon.onu.olt_fw_version (the owner's value wins over a read one) */
/* why no version was read (sw_download.version_why; the words: omcid_fwver_why_name / _text) */
#define OMCID_FWVER_WHY_NONE       0u
#define OMCID_FWVER_WHY_NOT_KEPT   1u   /* "not_kept": the bytes are not in RAM, a cramfs cannot be read */
#define OMCID_FWVER_WHY_NO_FORMAT  2u   /* "no_known_format": neither a MIPS uImage nor a cramfs */
#define OMCID_FWVER_WHY_CRAMFS_BAD 3u   /* "cramfs_malformed": a superblock, inode or block pointer out of rule */
#define OMCID_FWVER_WHY_TRUNCATED  4u   /* "truncated": the cramfs reaches past the image's end */
#define OMCID_FWVER_WHY_NO_SYSCFG  5u   /* "no_sys_cfg": /etc/sys.cfg absent (or /etc, sys.cfg not a directory / file) */
#define OMCID_FWVER_WHY_SYSCFG_BAD 6u   /* "sys_cfg_unreadable": too large, or a block that does not inflate to its size */
#define OMCID_FWVER_WHY_NO_SWVER   7u   /* "no_swver": no SWVER= line */
#define OMCID_FWVER_WHY_SWVER_LONG 8u   /* "swver_too_long": its value is longer than ME 7's 14 bytes */
#define OMCID_FWVER_WHY_READ_ERROR 9u   /* "read_error": the capture file could not be read */
#define OMCID_FWVER_WHY_LIMIT      10u  /* "limit": a bound was hit (entries, bytes fetched, the stream's ranges) */
#define OMCID_FWVER_WHY_NO_FIELD   12u  /* "no_field": a known container whose version field is empty or not text */
#define OMCID_FWVER_WHY_NOT_DERIVED 13u /* "release_not_derived": an HWNP release string not of the one shape the rule maps */
#define OMCID_FWVER_WHY_AMBIGUOUS  14u  /* "shape_ambiguous": the shape scan found several different strings (never a guess) */
#define OMCID_FWVER_WHY_TOO_SHORT  15u  /* "too_short": under OMCID_SWDL_IMAGE_MIN bytes — NOT stored (omcid_swimage.h) */
#define OMCID_FWVER_WHY_PASSED     11u  /* "stream_passed": on the stream, a byte the reader needed had gone by unheld (a cramfs
                                           whose sys.cfg lies before the directory naming it, past the head) — and no copy */

struct omcid_fwver {
	u8   format;                  /* OMCID_FWVER_FMT_* */
	u8   source;                  /* OMCID_FWVER_SRC_* (NONE: no version) */
	u8   why;                     /* OMCID_FWVER_WHY_* (NONE when a version was read) */
	bool cramfs;                  /* a cramfs superblock was found: the four fields below */
	bool big_endian;
	u32  offset;                  /* the superblock's offset in the image */
	u32  fs_size;                 /* its size field (the filesystem's length: > the image's = a truncated push) */
	u32  files;                   /* its fsid.files */
	u8   version[OMCID_FWVER_LEN];   /* NUL-padded */
	bool derived;                 /* the version was DERIVED from a longer release string (HWNP), not read as such */
	char release[24];             /* HWNP: the item table's release string as found (information; "" none) */
};

/* the bytes of the image: up to n at offset off into buf; returns the count (short only at the image's end), < 0 an error */
typedef long (*omcid_fwver_read_fn)(void *user, u32 off, u8 *buf, u32 n);

/* reader 2: look for a cramfs in an image of `size` bytes and read /etc/sys.cfg's SWVER. Fills *r (format CRAMFS or
 * UNKNOWN, source CRAMFS_SYSCFG with the version, or the why); true when a version was read. rd NULL = WHY_NOT_KEPT. */
bool omcid_fwver_cramfs(omcid_fwver_read_fn rd, void *user, u32 size, struct omcid_fwver *r);

#define OMCID_FWVER_HEAD    (16u * 1024u)
#define OMCID_FWVER_ARENA   (32u * 1024u)
#define OMCID_FWVER_RANGES  16u
#define OMCID_FWVER_STREAM_READ   1u    /* done: a version */
#define OMCID_FWVER_STREAM_FAILED 2u    /* done: no version (res.why) */
struct omcid_fwver_stream {
	u32  size;                    /* the image's declared size */
	u32  pos;                     /* bytes fed */
	u32  run_at;                  /* the reader runs again when pos reaches it */
	u8   done;                    /* 0 running, OMCID_FWVER_STREAM_READ / _FAILED */
	bool pending, passed, limit;  /* the last run: waited for bytes not yet fed / needed bytes gone / out of room */
	u32  need;                    /* the last run: the end of the bytes it waits for */
	u32  runs;                    /* runs of the reader (information) */
	u32  nr, used;                /* ranges held, arena bytes used */
	struct { u32 off, len, at; } r[OMCID_FWVER_RANGES];
	struct omcid_fwver res;       /* the last run's result */
	u8   head[OMCID_FWVER_HEAD];
	u8   arena[OMCID_FWVER_ARENA];
};
/* a new download of `size` bytes */
void omcid_fwver_stream_init(struct omcid_fwver_stream *s, u32 size);
/* the download's next n bytes, in order (bytes past the declared size are ignored) */
void omcid_fwver_stream_feed(struct omcid_fwver_stream *s, const u8 *p, u32 n);
/* at the End: fills *r as omcid_fwver_cramfs does over the same bytes; true when a version was read */
bool omcid_fwver_stream_result(struct omcid_fwver_stream *s, struct omcid_fwver *r);
const u8 *omcid_fwver_stream_head(const struct omcid_fwver_stream *s, u32 *n);

/* the format / source / why as the document's words (NULL for NONE) and the why in words for a log line */
const char *omcid_fwver_format_name(u8 f);
const char *omcid_fwver_source_name(u8 s);
const char *omcid_fwver_why_name(u8 w);
const char *omcid_fwver_why_text(u8 w);

#endif /* OMCID_FWVER_H */
