/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_SWSTREAM_H
#define OMCID_SWSTREAM_H

#include "base/base.h"
#include "omng_oltimg.h"

#define OMCID_SWSTREAM_RING     (1024u * 1024u)
#define OMCID_SWSTREAM_READERS  4u

/* the newest download's stream, for the document (sw_download.stream) */
#define OMCID_SWSTREAM_OFF        0u   /* "off": no reader when the download started */
#define OMCID_SWSTREAM_STREAMING  1u   /* "streaming" */
#define OMCID_SWSTREAM_COMPLETE   2u   /* "complete": at least one reader got every byte and the End */
#define OMCID_SWSTREAM_TRUNCATED  3u   /* "truncated": every reader lost the copy */
struct omcid_swstream_status {
	u32  readers;            /* attached now */
	u8   state;              /* OMCID_SWSTREAM_* of the newest download */
	u32  bytes;              /* image bytes offered to the readers (the newest download) */
	char why[64];            /* the last truncation's reason ("" none) */
	u32  why_at;
	/* the sink's newest report ('R'), credentials never in it (the sink strips them) */
	bool sink;
	char sink_target[96], sink_state[16], sink_error[96];
	u32  sink_bytes;
	u32  changes;            /* +1 at every change but the byte count (the document is published again when it moves) */
};

/* the SYS side: a reader connected (its descriptor) — the slot, or -1 when all OMCID_SWSTREAM_READERS are taken */
int  omcid_swstream_attach(int fd);
/* the reader went away (its descriptor is closed by the caller) */
void omcid_swstream_detach(int slot);
int  omcid_swstream_fd(int slot);              /* -1 = a free slot */
bool omcid_swstream_want_write(int slot);
/* send what the reader can take: send() returns >= 0 bytes taken or < 0 (-EAGAIN = full for now). Returns 0 = keep, 1 = the stream
 * is over for this reader (close it), < 0 = an error (close it) */
int  omcid_swstream_flush(int slot, long (*tx)(void *user, int fd, const void *p, u32 n), void *user);
/* bytes the reader sent (report frames) */
void omcid_swstream_input(int slot, const u8 *p, u32 n);

/* the software-image group (omcid_me_swimage.c), PRETEND mode, the newest Start's download only */
void omcid_swstream_dl_start(u8 instance, bool extended, u32 declared);
void omcid_swstream_dl_data(const u8 *p, u32 n);
/* the download's outcome: outcome name (omcid_oltreq.c's words), crc_olt (< 0: not known), the format name, the 14-byte version (NULL
 * = none) and how it was found */
void omcid_swstream_dl_end(const char *outcome, u32 received, u32 declared, s64 crc_olt, const char *format, const u8 *version,
			   const char *how);
void omcid_swstream_status(struct omcid_swstream_status *st);
/* tests: every reader dropped, the ring freed, the record cleared */
void omcid_swstream_reset(void);

/* the SYS side (omcid_sys_swdl.c, MIPS only): the listening socket at OMNG_OLTIMG_SOCK (its fd, < 0 none); omcid's loop polls the
 * 1 + OMCID_SWSTREAM_READERS descriptors pollfds fills and hands the results to service (accept, reports, hang-ups, sends) */
struct pollfd;
int  omcid_sys_swstream_open(void);
u32  omcid_sys_swstream_pollfds(struct pollfd *pf, u32 max);
void omcid_sys_swstream_service(const struct pollfd *pf, u32 n);

#endif /* OMCID_SWSTREAM_H */
