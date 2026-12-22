/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: the probe — what this module is, read and never written — and its ONE verdict.
 *
 * GATHER (probe.c) runs a fixed list of commands that only read: /proc/mtd, /proc/cmdline, /proc/version, /proc/mounts, the
 * release files, which programs exist, the user id, the boot environment by the firmware's own fw_printenv (every vendor firmware
 * of the three boards has it: their start writes /etc/fw_env.config from /proc/mtd), the flash part (sysfs on a recent kernel,
 * else the kernel's probe line), the U-Boot partition and the board's factory record when the board table names one (read whole
 * and hashed HERE, each proved by the module's md5sum), and on Peter-Pon the EEPROM driver's census and whether the identity
 * options are set — asked so that the values never cross the connection ("set" / "unset"); and the first 512 bytes of each
 * firmware slot (its image header: what the slot holds).
 * EVALUATE (verdict.c, PURE: no transport) hands the board / maker inputs to omci-utils-ng's stick_id core — the same source the
 * module's `omng stick_id` runs — and derives the rest: the flash map with offsets, the flash size and part, the firmware family,
 * the slots (which one runs, which one the boot settings start next), the identity values present or absent, and the verdict:
 *   peterpon     Peter-Pon runs: set-up is offered (and an upgrade when a newer release is supplied)
 *   supported    one of the boards this program cross-flashes, on a firmware that is not Peter-Pon: the cross-flash is offered,
 *                through the board's script (install.sh; g010sa.sh for a Nokia G-010S-A not yet converted; pmg3000.sh)
 *   unsupported  anything else: what was found is described and nothing that writes is offered
 * The verdict only says what to OFFER: whether a write is possible is the script's own dry run, which the install step shows.
 */
#ifndef PONF_PROBE_H
#define PONF_PROBE_H

#include "ponf.h"

enum pf_item {
	PF_MTD, PF_CMDLINE, PF_VERSION, PF_MOUNTS,
	PF_REL_PETERPON, PF_REL_OPENWRT, PF_REL_OPENWRT_VERSION, PF_REL_IMAGE_VERSION, PF_REL_LANTIQ_VERSION,
	PF_PROGRAMS, PF_UID, PF_ENV, PF_FLASH_SYSFS, PF_FLASH_LOG, PF_SFP_STATS, PF_CHIP_A0, PF_IDENT_CONFIG,
	PF_UBOOT, PF_FREC, PF_SLOT_HEADS,
	PF_N
};

struct pf_read {
	bool ran;          /* the command was run (false: not asked, e.g. the factory record on a board that names none) */
	bool ok;           /* it answered with exit code 0 (and, for a partition, the md5 matched) */
	struct buf out;
};

#define PF_MAX_ERRS 16
struct facts {
	struct pf_read r[PF_N];
	char uboot_dev[48], frec_dev[48], frec_part[32];
	const char *errs[PF_MAX_ERRS];     /* error codes (static strings) */
	unsigned nerrs;
	/* the connection, for the document (NULL: a test's facts) */
	const char *address, *transport, *host_key_type, *host_key_sha256, *login;
};
void facts_free(struct facts *f);
void facts_error(struct facts *f, const char *code);

struct transport;
/* run the probe's commands: 0, or -1 when the connection was lost before the facts were complete (the facts so far kept and
 * the codes recorded) */
int probe_gather(struct transport *t, struct facts *f);

enum { V_PETERPON = 0, V_SUPPORTED, V_UNSUPPORTED };
struct probe_opts {
	const uint8_t *uboot_sha256;       /* TEST ONLY (a test program): this sha256 for the U-Boot partition's bytes, as
					    * stick_id's host core takes it — a vendor's U-Boot is never in this tree */
};
/* the document (JSON, one object, newline-terminated) and the console summary; the verdict V_* */
int probe_eval(const struct facts *f, const struct probe_opts *o, struct buf *json, struct buf *text);
const char *verdict_name(int v);

#endif
