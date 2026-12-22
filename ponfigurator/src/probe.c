// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the probe's gather step (probe.h) — the fixed list of commands, each one only READS.
 *
 * Every command sets PATH first (TR_PATH_SET). A missing file or program is an answer (ok false), not a failure; only a lost
 * connection ends the probe early. The partitions (U-Boot, the factory record) are fetched whole by tr_fetch, so each copy is
 * proved by the module's own md5sum of the same device.
 */
#include "probe.h"
#include "tr.h"
#include "sid.h"
#include "mtd/mtd.h"
#include <stdlib.h>
#include <string.h>

/* the programs whose presence the later steps (backup, install, set-up) and the verdict read */
#define PROGRAMS "fw_printenv fw_setenv mtd md5sum dd cat sysupgrade omng uci flock sha256sum hexdump mkfifo tee reboot"
/* Peter-Pon's identity options (gpon_keys.h): asked whether each is set — the value stays on the module */
#define IDENT_OPTIONS "gpon.onu.nSerial gpon.onu.ploam_password gpon.onu.omci_loid gpon.onu.omci_lpwd network.host_dev.macaddr"

#define T_CMD 20000u               /* one small read */
#define T_PART 120000u             /* one partition (at most 1 MiB, over a slow link) */

void facts_error(struct facts *f, const char *code)
{
	for (unsigned i = 0; i < f->nerrs; i++)
		if (!strcmp(f->errs[i], code))
			return;
	if (f->nerrs < PF_MAX_ERRS)
		f->errs[f->nerrs++] = code;
}

void facts_free(struct facts *f)
{
	for (int i = 0; i < PF_N; i++)
		buf_wipe(&f->r[i].out);       /* the env and the record hold identity values */
	memset(f, 0, sizeof *f);
}

/* one command into item i: -1 only when the connection is gone */
static int ask(struct transport *t, struct facts *f, int i, const char *cmd)
{
	struct tr_res r;
	struct buf c = { 0 };
	buf_adds(&c, TR_PATH_SET);
	buf_adds(&c, cmd);
	int rc = tr_run(t, buf_str(&c), NULL, 0, T_CMD, &r);
	buf_free(&c);
	f->r[i].ran = true;
	if (rc < 0) {
		tr_res_free(&r);
		facts_error(f, "connection_lost");
		return -1;
	}
	if (r.timed_out)
		facts_error(f, "a_read_timed_out");
	f->r[i].ok = !r.timed_out && r.rc == 0;
	buf_free(&f->r[i].out);
	f->r[i].out = r.out;
	r.out.p = NULL;
	r.out.n = r.out.cap = 0;
	tr_res_free(&r);
	return 0;
}

/* a partition's device by name from /proc/mtd ("" when none is named so) */
static void dev_of(const char *mtd, size_t len, const char *name, char *out, size_t cap)
{
	struct mtd_row r[32];
	u32 k = mtd_rows(mtd, len, r, 32);
	int i = k <= 32 ? mtd_row_find(r, k, name) : -1;
	if (i >= 0)
		snprintf(out, cap, "/dev/mtd%u", r[i].idx);
	else
		out[0] = 0;
}

static int part(struct transport *t, struct facts *f, int i, const char *dev)
{
	f->r[i].ran = true;
	int rc = tr_fetch(t, dev, &f->r[i].out, T_PART);
	if (rc == -1) {
		facts_error(f, "connection_lost");
		return -1;
	}
	f->r[i].ok = rc == 0;
	if (rc == -3)
		facts_error(f, i == PF_UBOOT ? "uboot_md5_mismatch" : "factory_record_md5_mismatch");
	else if (rc)
		facts_error(f, i == PF_UBOOT ? "uboot_unreadable" : "factory_record_unreadable");
	return 0;
}

int probe_gather(struct transport *t, struct facts *f)
{
	static const struct { int i; const char *cmd; } TEXT[] = {
		{ PF_MTD, "cat /proc/mtd" },
		{ PF_CMDLINE, "cat /proc/cmdline" },
		{ PF_VERSION, "cat /proc/version" },
		{ PF_MOUNTS, "cat /proc/mounts" },
		{ PF_REL_PETERPON, "cat /etc/peterpon_release" },
		{ PF_REL_OPENWRT, "cat /etc/openwrt_release" },
		{ PF_REL_OPENWRT_VERSION, "cat /etc/openwrt_version" },
		{ PF_REL_IMAGE_VERSION, "cat /etc/image_version" },
		{ PF_REL_LANTIQ_VERSION, "cat /opt/lantiq/image_version" },
		{ PF_PROGRAMS, "for p in " PROGRAMS "; do command -v \"$p\" >/dev/null 2>&1 && echo \"$p\"; done; true" },
		{ PF_UID, "id -u" },
		{ PF_ENV, "fw_printenv" },
		{ PF_FLASH_SYSFS, "cat /sys/bus/spi/devices/*/spi-nor/partname" },
		/* the kernel's probe line of the SPI flash ("m25p80 spi0.0: w25q128 (16384 Kbytes)"), while the log still holds it;
		 * dmesg without -c only reads */
		{ PF_FLASH_LOG, "dmesg | grep -E '[0-9]+ Kbytes\\)' | head -n 3" },
	};
	for (size_t k = 0; k < sizeof TEXT / sizeof TEXT[0]; k++)
		if (ask(t, f, TEXT[k].i, TEXT[k].cmd))
			return -1;
	/* the head of each firmware slot (its image header): "@@NAME" then its first 512 bytes in hex, one line per slot */
	if (ask(t, f, PF_SLOT_HEADS, "hx() { if command -v hexdump >/dev/null 2>&1; then hexdump -v -e '/1 \"%02x\"'; "
		"else od -An -v -tx1 | tr -d ' \\n'; fi; }; for n in linux image0 image1 ImageA ImageB; do "
		"d=$(sed -n \"s/^\\(mtd[0-9]*\\): .* \\\"$n\\\"$/\\1/p\" /proc/mtd); [ -n \"$d\" ] || continue; "
		"printf '@@%s ' \"$n\"; dd if=/dev/$d bs=512 count=1 2>/dev/null | hx; echo; done; true"))
		return -1;
	if (!f->r[PF_MTD].ok)
		facts_error(f, "proc_mtd_unreadable");
	if (!f->r[PF_ENV].ok)
		facts_error(f, "env_unreadable");

	/* the EEPROM driver's census and the identity options: only Peter-Pon has them */
	if (f->r[PF_REL_PETERPON].ok) {
		if (ask(t, f, PF_SFP_STATS, "cat /proc/driver/sfp_i2c/stats") ||
		    ask(t, f, PF_CHIP_A0, "cat /proc/driver/sfp_i2c/chip_a0") ||
		    ask(t, f, PF_IDENT_CONFIG, "for k in " IDENT_OPTIONS "; do if [ -n \"$(uci -q get \"$k\")\" ]; then echo \"$k set\"; "
						 "else echo \"$k unset\"; fi; done"))
			return -1;
	}

	/* the U-Boot partition: U-Boot's own name for it, the T&W boot loader's map name, else mtd0 */
	const char *mtd = buf_str(&f->r[PF_MTD].out);
	size_t ml = f->r[PF_MTD].out.n;
	dev_of(mtd, ml, "uboot", f->uboot_dev, sizeof f->uboot_dev);
	if (!f->uboot_dev[0])
		dev_of(mtd, ml, "Boot", f->uboot_dev, sizeof f->uboot_dev);
	if (!f->uboot_dev[0] && f->r[PF_MTD].ok)
		snprintf(f->uboot_dev, sizeof f->uboot_dev, "/dev/mtd0");
	if (f->uboot_dev[0] && part(t, f, PF_UBOOT, f->uboot_dev))
		return -1;

	/* the factory record a board of the table names (its MAC's prefix only is used, and only when its own CRC holds) */
	const char *names[4];
	u32 nn = sid_frec_parts(names, 4);
	for (u32 j = 0; j < nn && f->r[PF_MTD].ok; j++) {
		dev_of(mtd, ml, names[j], f->frec_dev, sizeof f->frec_dev);
		if (!f->frec_dev[0])
			continue;
		snprintf(f->frec_part, sizeof f->frec_part, "%s", names[j]);
		if (part(t, f, PF_FREC, f->frec_dev))
			return -1;
		break;
	}
	return 0;
}
