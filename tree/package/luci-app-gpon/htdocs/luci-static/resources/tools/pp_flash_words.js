// SPDX-License-Identifier: Apache-2.0
// GENERATED from omci-utils-ng/src/common/omng_flash_refuse.h — DO NOT
// EDIT. The words of the flash tools' refusals (omng flash_map's map.refused / job.refused codes, omng flash_test's
// refused codes) for the GPON › Flash page: ONE text per code, the module's own, translated here.
'use strict';
'require baseclass';

return baseclass.extend({
	/* a refusal code in words; a code this table does not have (a newer module): `fallback` (the module's own English
	 * text, flash_map's {code, text}), else the code itself */
	text: function(code, fallback) {
		switch (code) {
		case 'no_mtd': return _('The partition table cannot be read.');
		case 'ram_boot': return _('The module was not booted from flash, which the flash tools require.');
		case 'no_uboot_mtdparts': return _('The boot loader did not name the running slot on the kernel command line.');
		case 'running_unknown': return _('The running slot cannot be determined unambiguously.');
		case 'no_slot': return _('No flash slot with that name exists.');
		case 'booted': return _('That is the slot the module is running from.');
		case 'env': return _('The boot loader settings cannot be read safely.');
		case 'layout_unsupported': return _('The boot loader\'s slot settings use an unsupported format.');
		case 'restart_needed': return _('The flash layout was changed. Restart the module first.');
		case 'single_slot': return _('The single-slot layout has no second slot.');
		case 'running_invalid': return _('The running slot is not marked valid. With the other slot changed too, the boot loader could start neither. Mark the running slot valid first.');
		case 'start_unset': return _('The boot loader\'s start setting names neither slot. Choose the slot to start first.');
		case 'starts_target': return _('The boot loader is set to start that slot next. Set it to start the running slot first.');
		case 'retired': return _('That slot was retired after a flash failure and is never written again.');
		case 'mtd0': return _('The range touches the boot loader.');
		case 'mtd1': return _('The range touches the boot loader settings.');
		case 'window': return _('The slot does not match this module\'s flash layout.');
		case 'no_fit': return _('The firmware and the space its settings need do not fit.');
		case 'span_unknown': return _('The size of the running firmware cannot be read.');
		case 'busy': return _('Another flash job or flash test is running.');
		case 'pending': return _('A layout change or a reset to defaults waits for the next boot.');
		case 'not_image0': return _('A layout change runs only while the module runs from image0.');
		case 'start_not_image0': return _('Set the boot loader to start image0 before changing the layout.');
		case 'same': return _('That is the layout in place.');
		case 'boundary': return _('The boundary must be on a 64 KiB block inside the flash.');
		case 'settings': return _('The settings backup could not be made, or it is too big.');
		case 'device': return _('The flash device is not the one examined.');
		case 'write_protected': return _('The slot is write-protected.');
		case 'validator': return _('The boot loader settings would not pass the Boot loader page\'s checks.');
		case 'kernel_size': return _('The boot loader\'s kernel read size would not fit a slot.');
		case 'one_slot': return _('This module has one firmware slot: there is nothing to copy, switch or test.');
		case 'part_limits': return _('Erase and write time limits are unknown for this flash chip, so testing is disabled.');
		case 'target_invalid': return _('That slot is not marked valid: it is empty, or writing it did not finish. Write a firmware into it first.');
		case 'target_bad': return _('That slot does not hold a firmware the boot loader can start.');
		case 'image': return _('The image file cannot be installed on this module.');
		case 'other_firmware': return _('That slot holds another firmware. Confirm that it may be replaced.');
		case 'trial_open': return _('A settings trial is open. Keep or revert it first.');
		case 'not_ours': return _('That firmware is not ours: it cannot use these settings. Start it with its own.');
		case 'env_copy': return _('Only one of the two copies of the boot loader settings is good, and this would write them several times. To upgrade, install over the running version.');
		}
		return String(fallback || code || '');
	}
});
