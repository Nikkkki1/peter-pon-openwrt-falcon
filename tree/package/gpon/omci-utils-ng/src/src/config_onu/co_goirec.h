/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CO_GOIREC_H
#define CO_GOIREC_H

#include "base/base.h"
#include "str/str.h"
#include "co_goi.h"

#define CO_GOIREC_REC_MAX  (256u * 1024)
#define CO_GOIREC_TAR_MAX  (256u * 1024)     /* the unpacked tar (the two units' archives: 44 and 56 KiB) */
#define CO_GOIREC_FILE_MAX 16383u            /* one result file: what optic_cal.c / goi_decode read (16 KiB with the NUL) */
#define CO_GOIREC_MEMBERS  32u
#define CO_GOIREC_NFILES   5u
#define CO_GOIREC_VAPD_MAX 256u

struct co_goirec_fmt { u32 size, store, file; const char *dir; };    /* omng_board.h cal_size / cal_store / cal_file / cal_dir */

struct co_goirec_out {
	const char *path;                   /* relative to / ("etc/optic/goi_age") */
	const u8 *data;
	u32 size;
	u32 mode;                           /* the env path's archive modes: 0644 the tables, 0755 goi_age and goi_config */
};

enum co_goirec_res {
	CO_GOIREC_OK = 0,
	CO_GOIREC_E_SIZE = -1,              /* the record is not the row's size */
	CO_GOIREC_E_CRC = -2,               /* the record's own CRC does not match */
	CO_GOIREC_E_NOFILE = -3,            /* the store holds no file */
	CO_GOIREC_E_FILECRC = -4,           /* the file's CRC does not match */
	CO_GOIREC_E_ARCHIVE = -5,           /* gzip / tar */
	CO_GOIREC_E_CONTENT = -6,           /* a member missing, goi_config refused, a file too large, no APD inputs */
};

struct co_goirec {
	u8 tar[CO_GOIREC_TAR_MAX];
	u32 tarlen;
	struct co_goi_member m[CO_GOIREC_MEMBERS];
	u32 nm;
	char cfg[CO_GOIREC_FILE_MAX + 1];
	u32 cfglen;
	char vapd[CO_GOIREC_VAPD_MAX];
	u32 vapdlen;
	bool vapd_built;                    /* the APD table was built from Tref / VAPD_bd_ref (the archive had none) */
	struct co_goirec_out f[CO_GOIREC_NFILES];
};

/* the record rec[0..len) in format fmt -> r->f[0..CO_GOIREC_NFILES). Returns CO_GOIREC_OK or a CO_GOIREC_E_*; *why (may be
 * NULL) = the reason in plain words ("its checksum does not match"), to follow "the calibration record …". Not reentrant: r
 * holds every byte the result points to. */
int co_goirec_extract(struct co_goirec *r, const u8 *rec, u32 len, const struct co_goirec_fmt *fmt, strbuf *why);

int co_goirec_normal(const char *in, u32 len, char *out, u32 cap, u32 *olen, strbuf *why);

#endif
