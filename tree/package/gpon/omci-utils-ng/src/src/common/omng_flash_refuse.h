/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_FLASH_REFUSE_H
#define OMNG_FLASH_REFUSE_H

#include "base/base.h"
#include "str/str.h"
#include "omng_status.h"
#include "mtd/mtd.h"
#include "omng_bootslot.h"

/* a set of refusals, one bit each */
typedef u64 omng_fr;
#define OMNG_FR_BIT(n) ((omng_fr)1 << (n))

#define OMNG_FR_NO_MTD           OMNG_FR_BIT(0)   /* /proc/mtd cannot be read, or holds more rows than the tool keeps */
#define OMNG_FR_RAM_BOOT         OMNG_FR_BIT(1)   /* the root is not the flash (/proc/mounts: no /dev/root on /rom) */
#define OMNG_FR_NO_CMDLINE       OMNG_FR_BIT(2)   /* flash_test: no U-Boot mtdparts= naming "linux" on the kernel command line */
#define OMNG_FR_RUNNING_UNKNOWN  OMNG_FR_BIT(3)   /* the running slot's sources (U-Boot's mtdparts=, the mtd named "linux", the other
					      * slot's name) are missing or disagree */
#define OMNG_FR_NO_SLOT          OMNG_FR_BIT(4)   /* flash_test: no mtd named image<N> for the slot asked for */
#define OMNG_FR_BOOTED           OMNG_FR_BIT(5)   /* flash_test: the slot asked for is the running one */
#define OMNG_FR_ENV              OMNG_FR_BIT(6)   /* the env cannot be read, or its copies are not safe to act on */
#define OMNG_FR_LAYOUT           OMNG_FR_BIT(7)   /* flash_map: the env's slot variables are not in a form the tool knows */
#define OMNG_FR_TABLE            OMNG_FR_BIT(8)   /* flash_map: the kernel's partition table is not the env's layout (changed since
					      * the start) */
#define OMNG_FR_SINGLE           OMNG_FR_BIT(9)   /* the single-slot layout: no other slot */
#define OMNG_FR_RUNNING_INVALID  OMNG_FR_BIT(10)  /* omng_fr_running_valid: the running slot's imageN_is_valid is not 1 */
#define OMNG_FR_START_UNSET      OMNG_FR_BIT(11)  /* omng_fr_start: committed_image names neither slot */
#define OMNG_FR_STARTS_TARGET    OMNG_FR_BIT(12)  /* omng_fr_start: committed_image names the slot the action would write */
#define OMNG_FR_RETIRED          OMNG_FR_BIT(13)  /* flash_bad names the slot the action would write */
#define OMNG_FR_MTD0             OMNG_FR_BIT(14)  /* flash_test: the range touches U-Boot ([0, 0x40000)) */
#define OMNG_FR_MTD1             OMNG_FR_BIT(15)  /* flash_test: the range touches the env ([0x40000, 0xC0000)) */
#define OMNG_FR_WINDOW           OMNG_FR_BIT(16)  /* flash_test: not where U-Boot's table puts the slot, or not 64 KiB erase blocks */
#define OMNG_FR_NO_FIT           OMNG_FR_BIT(17)  /* flash_map: the image + the settings + 5 overlay blocks do not fit */
#define OMNG_FR_SPAN             OMNG_FR_BIT(18)  /* flash_map: the running image's span is unknown (no rootfs_data) */
#define OMNG_FR_BUSY             OMNG_FR_BIT(19)  /* the flash job's or the flash test's lock is held (flash_map takes both) */
#define OMNG_FR_PENDING          OMNG_FR_BIT(20)  /* flash_map: a layout change or a reset to defaults waits for the next start */
#define OMNG_FR_NOT_IMAGE0       OMNG_FR_BIT(21)  /* flash_map layout: the running slot is not image0 */
#define OMNG_FR_START_NOT_IMAGE0 OMNG_FR_BIT(22)  /* omng_fr_start: a layout change, and committed_image names image1 */
#define OMNG_FR_SAME             OMNG_FR_BIT(23)  /* flash_map layout: the layout asked for is the one in place */
#define OMNG_FR_BOUNDARY         OMNG_FR_BIT(24)  /* flash_map layout: the boundary is not on an erase block inside the flash */
#define OMNG_FR_ARCHIVE          OMNG_FR_BIT(25)  /* flash_map: the settings archive could not be made, or is too big */
#define OMNG_FR_DEVICE           OMNG_FR_BIT(26)  /* the device opened is not the mtd examined (set by the program at open) */
#define OMNG_FR_LOCKED           OMNG_FR_BIT(27)  /* flash_test: the slot has a write-protected block (set by the program) */
#define OMNG_FR_VALIDATOR        OMNG_FR_BIT(28)  /* flash_map: config_onu's U-Boot validator finds an error in the new settings */
#define OMNG_FR_MKS              OMNG_FR_BIT(29)  /* flash_map layout: max_kernel_size would exceed a slot */
#define OMNG_FR_ONE_SLOT         OMNG_FR_BIT(30)  /* omng_fr_one_slot: the module's flash has ONE firmware partition (both tools) */
#define OMNG_FR_PART_LIMITS      OMNG_FR_BIT(31)  /* flash_test: no erase / program time limits are known for the flash chip */
#define OMNG_FR_TARGET_INVALID   OMNG_FR_BIT(32)  /* flash_map start: imageN_is_valid of the slot to start is not 1 */
#define OMNG_FR_TARGET_BAD       OMNG_FR_BIT(33)  /* flash_map start: the slot to start fails the slot check (cu_slot_check) */
#define OMNG_FR_IMAGE            OMNG_FR_BIT(34)  /* flash_map upgrade: the image file is refused (the document's image.code says why) */
#define OMNG_FR_OTHER_FW         OMNG_FR_BIT(35)  /* flash_map upgrade: the other slot holds a firmware that is not ours, and the
						   * caller did not say it may be replaced */
#define OMNG_FR_TRIAL            OMNG_FR_BIT(36)  /* flash_map upgrade / start: a settings trial is open */
#define OMNG_FR_NOT_OURS         OMNG_FR_BIT(37)  /* flash_map start --settings today: the slot to start holds a firmware that is not ours */
#define OMNG_FR_ENV_COPY         OMNG_FR_BIT(38)  /* flash_map: two copies of the env, and only one is good or this start's last write
						   * failed (omng_envdoc_one_left) */
#define OMNG_FR_N                39u

struct omng_fr_row { omng_fr bit; const char *code, *text; };

static inline const struct omng_fr_row *omng_fr_at(u32 i)
{
	static const struct omng_fr_row T[OMNG_FR_N] = {
		{OMNG_FR_NO_MTD, "no_mtd", "The partition table cannot be read."},
		{OMNG_FR_RAM_BOOT, "ram_boot", "The module was not booted from flash, which the flash tools require."},
		{OMNG_FR_NO_CMDLINE, "no_uboot_mtdparts", "The boot loader did not name the running slot on the kernel command line."},
		{OMNG_FR_RUNNING_UNKNOWN, "running_unknown", "The running slot cannot be determined unambiguously."},
		{OMNG_FR_NO_SLOT, "no_slot", "No flash slot with that name exists."},
		{OMNG_FR_BOOTED, "booted", "That is the slot the module is running from."},
		{OMNG_FR_ENV, "env", "The boot loader settings cannot be read safely."},
		{OMNG_FR_LAYOUT, "layout_unsupported", "The boot loader's slot settings use an unsupported format."},
		{OMNG_FR_TABLE, "restart_needed", "The flash layout was changed. Restart the module first."},
		{OMNG_FR_SINGLE, "single_slot", "The single-slot layout has no second slot."},
		{OMNG_FR_RUNNING_INVALID, "running_invalid",
		 "The running slot is not marked valid. With the other slot changed too, the boot loader could start neither. Mark the "
		 "running slot valid first."},
		{OMNG_FR_START_UNSET, "start_unset", "The boot loader's start setting names neither slot. Choose the slot to start first."},
		{OMNG_FR_STARTS_TARGET, "starts_target",
		 "The boot loader is set to start that slot next. Set it to start the running slot first."},
		{OMNG_FR_RETIRED, "retired", "That slot was retired after a flash failure and is never written again."},
		{OMNG_FR_MTD0, "mtd0", "The range touches the boot loader."},
		{OMNG_FR_MTD1, "mtd1", "The range touches the boot loader settings."},
		{OMNG_FR_WINDOW, "window", "The slot does not match this module's flash layout."},
		{OMNG_FR_NO_FIT, "no_fit", "The firmware and the space its settings need do not fit."},
		{OMNG_FR_SPAN, "span_unknown", "The size of the running firmware cannot be read."},
		{OMNG_FR_BUSY, "busy", "Another flash job or flash test is running."},
		{OMNG_FR_PENDING, "pending", "A layout change or a reset to defaults waits for the next boot."},
		{OMNG_FR_NOT_IMAGE0, "not_image0", "A layout change runs only while the module runs from image0."},
		{OMNG_FR_START_NOT_IMAGE0, "start_not_image0",
		 "Set the boot loader to start image0 before changing the layout."},
		{OMNG_FR_SAME, "same", "That is the layout in place."},
		{OMNG_FR_BOUNDARY, "boundary", "The boundary must be on a 64 KiB block inside the flash."},
		{OMNG_FR_ARCHIVE, "settings", "The settings backup could not be made, or it is too big."},
		{OMNG_FR_DEVICE, "device", "The flash device is not the one examined."},
		{OMNG_FR_LOCKED, "write_protected", "The slot is write-protected."},
		{OMNG_FR_VALIDATOR, "validator", "The boot loader settings would not pass the Boot loader page's checks."},
		{OMNG_FR_MKS, "kernel_size", "The boot loader's kernel read size would not fit a slot."},
		{OMNG_FR_ONE_SLOT, "one_slot", "This module has one firmware slot: there is nothing to copy, switch or test."},
		{OMNG_FR_PART_LIMITS, "part_limits",
		 "Erase and write time limits are unknown for this flash chip, so testing is disabled."},
		{OMNG_FR_TARGET_INVALID, "target_invalid",
		 "That slot is not marked valid: it is empty, or writing it did not finish. Write a firmware into it first."},
		{OMNG_FR_TARGET_BAD, "target_bad", "That slot does not hold a firmware the boot loader can start."},
		{OMNG_FR_IMAGE, "image", "The image file cannot be installed on this module."},
		{OMNG_FR_OTHER_FW, "other_firmware", "That slot holds another firmware. Confirm that it may be replaced."},
		{OMNG_FR_TRIAL, "trial_open", "A settings trial is open. Keep or revert it first."},
		{OMNG_FR_NOT_OURS, "not_ours", "That firmware is not ours: it cannot use these settings. Start it with its own."},
		{OMNG_FR_ENV_COPY, "env_copy",
		 "Only one of the two copies of the boot loader settings is good, and this would write them several times. To upgrade, install "
		 "over the running version."},
	};
	return i < OMNG_FR_N ? &T[i] : NULL;
}

/* the code / the text of one bit; "?" for a bit no row has */
static inline const char *omng_fr_code(omng_fr bit)
{
	for (u32 i = 0; i < OMNG_FR_N; i++)
		if (omng_fr_at(i)->bit == bit) return omng_fr_at(i)->code;
	return "?";
}

static inline const char *omng_fr_text(omng_fr bit)
{
	for (u32 i = 0; i < OMNG_FR_N; i++)
		if (omng_fr_at(i)->bit == bit) return omng_fr_at(i)->text;
	return "?";
}

static inline bool omng_fr_one_slot(const struct mtd_row *m, u32 n)
{
	int li = mtd_row_find(m, n, "linux");
	if (li < 0 || mtd_row_find(m, n, "image0") != -1 || mtd_row_find(m, n, "image1") != -1) return false;
	return !(m[li].offset == 0xC0000 && m[li].size == 0x1000000u - 0xC0000u);
}

/* THE START SETTING, for both tools: nothing when the env was not read (OMNG_FR_ENV says so); START_UNSET when `committed`
 * (omng_boot_slot) names neither slot; else STARTS_TARGET when it names `target` (the slot the action would
 * write, -1 none) and START_NOT_IMAGE0 when the action needs image0 to start (a layout change) and it names image1 */
static inline omng_fr omng_fr_start(bool env_read, s32 committed, s32 target, bool need_image0)
{
	if (!env_read) return 0;
	if (committed != 0 && committed != 1) return OMNG_FR_START_UNSET;
	return (committed == target ? OMNG_FR_STARTS_TARGET : 0) | (need_image0 && committed != 0 ? OMNG_FR_START_NOT_IMAGE0 : 0);
}

/* THE RUNNING SLOT'S VALID FLAG, for both tools: only when the env was read and the running slot is known (OMNG_FR_ENV /
 * OMNG_FR_RUNNING_UNKNOWN say the rest); `valid` = imageN_is_valid of the running slot (1 valid, else not) */
static inline omng_fr omng_fr_running_valid(bool env_read, s32 running, s32 valid)
{
	return env_read && (running == 0 || running == 1) && valid != 1 ? OMNG_FR_RUNNING_INVALID : 0;
}

/* a --json list of the refusals in `bits`, in table order: [ {code, text} … ] (flash_map) or [ code … ] (flash_test) */
static inline void omng_fr_json(strbuf *sb, omng_fr bits, bool with_text)
{
	bool first = true;
	sb_putc(sb, '[');
	for (u32 i = 0; i < OMNG_FR_N; i++) {
		const struct omng_fr_row *r = omng_fr_at(i);
		if (!(bits & r->bit)) continue;
		if (!first) sb_putc(sb, ',');
		first = false;
		if (!with_text) {
			omng_json_str(sb, r->code);
			continue;
		}
		sb_puts(sb, "{\"code\":");
		omng_json_str(sb, r->code);
		sb_puts(sb, ",\"text\":");
		omng_json_str(sb, r->text);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
}

#endif
