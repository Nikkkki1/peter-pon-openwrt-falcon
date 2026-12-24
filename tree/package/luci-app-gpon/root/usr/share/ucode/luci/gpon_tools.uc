// SPDX-License-Identifier: Apache-2.0
'use strict';

import { readfile, open, stat, lsdir, mkdir, unlink, rename, chmod } from 'fs';
return function(H) {
// the plugin's helpers and constants (luci.gpon tools_helpers) in ONE declaration, lower-case first: a test's
// `^const NAME = …;$` rewrite of a plugin constant then finds the plugin's own line only
const be32 = H.be32, crc32 = H.crc32, envmap = H.envmap, every = H.every, exec_argv = H.exec_argv, file_age = H.file_age,
	jparse = H.jparse, log_note = H.log_note, mono = H.mono, mt_num = H.mt_num, mt_table = H.mt_table, omng_doc = H.omng_doc, onu_reg = H.onu_reg, read_at = H.read_at,
	run = H.run, shellquote = H.shellquote, slot_names = H.slot_names, spawn_bg = H.spawn_bg, stamp = H.stamp,
	stamp_age = H.stamp_age, status = H.status, tmp_free = H.tmp_free, tmp_new = H.tmp_new, uptime = H.uptime, ONU = H.ONU,
	ONU_PROC = H.ONU_PROC, OPTIC = H.OPTIC, BIN_OMNG = H.BIN_OMNG;

// UBOOT-BEGIN
// UBOOT-PATHS BEGIN
const UBOOT_CO = '/usr/sbin/config_onu';
const UBOOT_PRINTENV = '/usr/sbin/fw_printenv';
const UBOOT_UNDO = '/etc/omci-ng/uboot_undo';
const UBOOT_TMP = '/tmp';
const UBOOT_CMDLINE = '/proc/cmdline';
// UBOOT-PATHS END
const UBOOT_KERNEL_APPEND = 'rootfstype=erofs mem=63M mem=1008K@0x3f04000';
const UBOOT_SECRETS = { nSerial: true, nPassword: true, gSerial: true, ethaddr: true, goi_config: true, goi_calibrated: true,
	sfp_a0_low_128: true, sfp_a2_info: true, sfp_snapshot: true, omci_loid: true, omci_lpwd: true, 'serial#': true, ssh_username: true,
	ssh_password: true, ssh_public_key: true };
const UBOOT_KNOWN = [ 'bootdelay', 'baudrate', 'committed_image', 'image0_is_valid', 'image1_is_valid', 'max_kernel_size',
	'flashargs', 'addmisc', 'boot_image0', 'boot_image1', 'addip', 'addmtdparts0', 'addmtdparts1', 'kernel0_from_sf',
	'kernel1_from_sf', 'kernel0_from_sf_std', 'kernel1_from_sf_std', 'kernel0_offs', 'kernel1_offs', 'image0_addr', 'image1_addr', 'ram_addr', 'machtype', 'bootcmd',
	'flash_flash', 'select_image', 'boot_image', 'boot_image_err', 'preboot', 'ipaddr', 'netmask', 'gatewayip', 'serverip',
	'asc0', 'reboottry', 'rebootcause', 'mib_file', 'omci_iop_mask', 'ploam_emergency_stop_state', 'olt_type', 'sgmii_mode',
	'bertEnable', 'gDtiaGentEnable', 'is1PPS_mode', 'isTod_init', 'tx_fault_pin', 'temp_slope', 'temp_offset',
	'sfp_i2c_addr_eeprom_0', 'sfp_i2c_addr_eeprom_1', 'nDyingGaspEnable', 'nOntVersion', 'nOmcidVersion', 'image0_version', 'image1_version', 'image_name',
	'ver', 'fileaddr', 'filesize', 'ethact', 'ethprime', 'stdin', 'stdout', 'stderr', 'env_offs', 'env_offs_redund',
	'magic_addr', 'magic_val', 'act_img_addr', 'gphy0_phyaddr', 'gphy1_phyaddr', 'update_image0', 'update_image1',
	'update_openwrt', 'update_uboot', 'load_kernel', 'load_uboot', 'save_uboot', 'reset_uboot_env', 'net_nfs', 'nfsargs',
	'nfsoptions' ];
const UBOOT_CHANGES_MAX = 16;          // co_uboot.h CU_MAXCH
const UBOOT_VALUE_MAX = 4096;

function uboot_name_ok(n) {
	return type(n) == 'string' && !!match(n, /^[A-Za-z0-9_]{1,63}$/);
}

// { set: { name: value }, delete: [ name ] } -> null, or why it is refused (nothing is started for a refused request)
function uboot_changes_error(ch) {
	if (type(ch) != 'object')
		return 'changes must be an object';
	const set = ch.set ?? {}, del = ch['delete'] ?? [];
	if (type(set) != 'object' || type(del) != 'array')
		return 'changes.set must be an object and changes.delete an array';
	const seen = {};
	let n = 0;
	for (let k in keys(set)) {
		if (!uboot_name_ok(k))
			return sprintf('%s is not a variable name', k);
		const v = set[k];
		if (type(v) != 'string' || length(v) == 0 || length(v) > UBOOT_VALUE_MAX)
			return sprintf('the value of %s must be a non-empty string of at most %d bytes', k, UBOOT_VALUE_MAX);
		for (let i = 0; i < length(v); i++) {
			const c = ord(v, i);
			if (c < 32 || c == 127)
				return sprintf('the value of %s holds a control character', k);
		}
		seen[k] = true;
		n++;
	}
	for (let k in del) {
		if (!uboot_name_ok(k))
			return sprintf('%s is not a variable name', '' + k);
		if (seen[k])
			return sprintf('%s is both set and deleted', k);
		seen[k] = true;
		n++;
	}
	if (n == 0)
		return 'no change';
	if (n > UBOOT_CHANGES_MAX)
		return sprintf('at most %d variables per change', UBOOT_CHANGES_MAX);
	return null;
}

// the batch file config_onu uboot_set reads: NAME=VALUE (set) and NAME (delete), one per line
function uboot_batch_text(ch) {
	let t = '';
	for (let k in sort(keys(ch.set ?? {})))
		t += k + '=' + ch.set[k] + '\n';
	for (let k in (ch['delete'] ?? []))
		t += k + '\n';
	return t;
}

// config_onu uboot_set / uboot_undo stdout -> { status: first line, errors: [ "code[:arg]" ] }
function uboot_parse_result(out) {
	const lines = filter(split(out ?? '', '\n'), (l) => l != '');
	const errors = [];
	for (let l in lines) {
		const m = match(l, /^finding error ([a-z0-9_]+(:[A-Za-z0-9_]+)?)$/);
		if (m)
			push(errors, m[1]);
	}
	return { status: length(lines) ? lines[0] : '', errors: errors };
}

// fw_printenv output -> { env: known non-secret values, unknown: [ { name, length } ], secrets: { name: { present, length, value } } }
function uboot_split_env(text) {
	const env = {}, unknown = [], secrets = {}, known = {};
	for (let k in UBOOT_KNOWN)
		known[k] = true;
	for (let k in keys(UBOOT_SECRETS))
		secrets[k] = { present: false, length: 0, value: null };
	for (let line in split(text ?? '', '\n')) {
		const i = index(line, '=');
		if (i <= 0)
			continue;
		const k = substr(line, 0, i), v = substr(line, i + 1);
		if (UBOOT_SECRETS[k])
			secrets[k] = { present: true, length: length(v), value: v };
		else if (known[k])
			env[k] = v;
		else
			push(unknown, { name: k, length: length(v) });
	}
	return { env: env, unknown: unknown, secrets: secrets };
}

// the undo file's variable names (its values stay on the unit; the page shows names and when)
function uboot_undo_names(text) {
	const out = [];
	for (let l in split(text ?? '', '\n')) {
		if (l == '' || substr(l, 0, 1) == '#')
			continue;
		const i = index(l, '=');
		push(out, (i < 0) ? l : substr(l, 0, i));
	}
	return out;
}

function uboot_confirm_error(confirm) {
	return (confirm === 'uboot') ? null : 'confirm must be "uboot"';
}
// UBOOT-GLUE
function uboot_exec(args, secs) {
	return exec_argv(UBOOT_CO, args, { secs: secs });
}

function uboot_slot_view(s) {
	const r = { slot: s.slot, present: !!s.present, dev: s.dev, size: s.size, name: s.name };
	if (!s.present || type(s.dev) != 'string' || !match(s.dev, /^mtd[0-9]+$/))
		return r;
	const h = read_at('/dev/' + s.dev, 0, 64);
	if (h && length(h) == 64 && be32(h, 0) == 0x27051956)
		r.time = be32(h, 8);
	return r;
}

// config_onu's `uboot_state` document (the env's health, the two slots as its checker sees them, …) or { readable: false, error }
function uboot_health() {
	const r = uboot_exec([ 'uboot_state' ], 30);
	const h = jparse(trim(r.out));
	return (type(h) == 'object') ? h : { readable: false, error: sprintf('config_onu uboot_state: rc %d', r.rc) };
}

// the ONU page's partition switch: which slot boots, which one is committed, and whether the OTHER one is bootable — config_onu's
// verdict (uboot_health; other_reason = its reason code, other_kind = ours / stock / empty / bad / absent: the page words them)
function slot_state() {
	const s = slot_names();
	const env = envmap(run(UBOOT_PRINTENV + ' bootcmd committed_image image0_is_valid image1_is_valid'));
	// a bootcmd that starts one slot directly: committed_image is not read
	const direct = match(env.bootcmd ?? '', /^run boot_image([01])$/);
	const r = {
		flash: s.flash,
		current: s.flash ? s.current : 'ram',
		other: s.other,
		single: s.single,                                      // the single-slot layout — no other slot
		committed: direct ? 'image' + direct[1] : env.committed_image != null ? 'image' + env.committed_image : null,
		image0_is_valid: env.image0_is_valid,
		image1_is_valid: env.image1_is_valid,
		other_ok: false,
		other_kind: 'absent',
		other_reason: s.single ? 'single_slot' : null
	};
	if (s.other) {
		const n = (s.other == 'image0') ? 0 : 1;
		const f = filter(uboot_health().slots ?? [], (x) => type(x) == 'object' && x.slot === n)[0];
		if (f && f.present) {
			r.other_ok = f.ok === true;
			r.other_name = f.name || null;
			r.other_kind = f.kind;
			r.other_reason = r.other_ok ? null : (f.reason || null);
		}
	}
	return r;
}

function uboot_state() {
	const e = uboot_split_env(exec_argv(UBOOT_PRINTENV, []).out);
	const health = uboot_health();
	const sl = slot_names();
	const slots = [];
	for (let s in (health.slots ?? []))
		push(slots, uboot_slot_view(s));
	const cmdline = trim(readfile(UBOOT_CMDLINE) ?? '');
	const n = length(UBOOT_KERNEL_APPEND);
	const st = stat(UBOOT_UNDO);
	return {
		ok: !!health.readable,
		env: e.env,
		unknown: e.unknown,
		secrets: e.secrets,
		health: health,
		slots: slots,
		running_slot: sl.flash ? ((sl.current == 'image0') ? 0 : ((sl.current == 'image1') ? 1 : null)) : null,
		ram_boot: !sl.flash,
		cmdline: cmdline,                                     // as the kernel got it (ethaddr= included)
		kernel_append: UBOOT_KERNEL_APPEND,
		append_seen: length(cmdline) >= n && substr(cmdline, length(cmdline) - n) == UBOOT_KERNEL_APPEND,
		undo: st ? { present: true, when: st.mtime, names: uboot_undo_names(readfile(UBOOT_UNDO)) } : { present: false }
	};
}

function uboot_value(name) {
	if (type(name) != 'string' || !match(name, /^[^-=[:space:]][^=[:space:]]{0,63}$/))
		return { ok: false, error: 'not a variable name' };
	const r = exec_argv(UBOOT_PRINTENV, [ '-n', name ]);
	return (r.rc == 0) ? { ok: true, name: name, value: replace(r.out, /\n$/, '') } : { ok: false, error: (r.rc < 0) ? 'cannot run fw_printenv' : 'not set' };
}

function uboot_result(r) {
	const res = uboot_parse_result(r.out);
	return { ok: r.rc == 0, rc: r.rc, status: res.status, errors: res.errors, state: uboot_state() };
}

function uboot_apply(changes, base, confirm) {
	const ce = uboot_confirm_error(confirm);
	if (ce)
		return { ok: false, error: ce };
	if (type(base) != 'string' || !match(base, /^[0-9a-f]{8}$/))
		return { ok: false, error: 'base must be the 8 hex digits uboot_state returned' };
	const e = uboot_changes_error(changes);
	if (e)
		return { ok: false, error: e };
	const tmp = tmp_new(UBOOT_TMP, 'uboot');
	if (!tmp)
		return { ok: false, error: 'cannot create a temporary directory' };
	const file = tmp + '/changes';
	const f = open(file, 'w');
	let wrote = false;
	if (f) {
		chmod(file, 0600);
		const t = uboot_batch_text(changes);
		wrote = f.write(t) == length(t);
		wrote = f.close() && wrote;     // (the close is part of the write: a full /tmp may show only there)
	}
	const r = wrote ? uboot_exec([ 'uboot_set', file, base ], 60) : null;
	tmp_free(tmp);
	if (!r)
		return { ok: false, error: 'cannot write the change file' };
	return uboot_result(r);
}

function uboot_undo(confirm) {
	const ce = uboot_confirm_error(confirm);
	if (ce)
		return { ok: false, error: ce };
	return uboot_result(uboot_exec([ 'uboot_undo' ], 60));
}
// UBOOT-END
// SLOT-INSPECT-BEGIN
// SLOT-INSPECT-PATHS BEGIN
const SI_BIN = '/usr/sbin/omng';
const SI_CACHE = '/tmp/omci-ng';
const SI_DEVDIR = '/dev';
const SI_TIMEOUT = 60;
// SLOT-INSPECT-PATHS END
// the mtd device holding the whole slot (0 / 1): the plugin's slot_names(), the one reader of the layout
function si_slot_dev(slot) {
	return slot_names().devs[slot];
}

function si_read(dev, off, len) {
	return read_at(SI_DEVDIR + '/' + dev, off, len);
}

// the cache key: "<uImage header CRC>-<CRC of the first 1152 bytes at both rootfs positions>", or "noimage"
function si_key(dev) {
	const h = si_read(dev, 0, 64);
	if (!h || length(h) < 64 || be32(h, 0) != 0x27051956)
		return 'noimage';
	const kend = 64 + be32(h, 12);
	let sb = '';
	for (let off in [ kend, (kend + 0xFFFF) & ~0xFFFF ])
		sb += si_read(dev, off, 1152) ?? '';
	return sprintf('%08x-%08x', be32(h, 4), crc32(sb));
}

function si_cache_name(slot, key) {
	return sprintf('%s/slot_inspect.%d.%s.json', SI_CACHE, slot, key);
}

function slot_inspect(slot, force) {
	if (slot !== 0 && slot !== 1)
		return { error: 'bad_args' };
	const dev = si_slot_dev(slot);
	if (!dev)
		return { error: 'no_slot', slot: slot };
	const key = si_key(dev);
	const cache = si_cache_name(slot, key);
	if (!force) {
		const d = jparse(readfile(cache));
		if (type(d) == 'object' && d.tool == 'slot_inspect' && type(d.slot_inspect) == 'object') {
			const st = stat(cache);
			return { slot: slot, dev: dev, key: key, cached: true, age_s: stamp_age(cache, st), doc: d };
		}
	}
	const r = omng_doc(SI_BIN, [ 'slot_inspect', '--slot', '' + slot, SI_DEVDIR + '/' + dev ], 'slot_inspect', SI_TIMEOUT);
	const d = r.d, out = r.out;
	if (d == null || type(d.slot_inspect.errors) != 'array')
		return { error: r.timed_out ? 'timeout' : 'failed', slot: slot, rc: r.rc };
	// cached only when complete: a timeout or a failed read is worth another try
	const errs = d.slot_inspect.errors;
	if (index(errs, 'timeout') < 0 && index(errs, 'read_failed') < 0 && index(errs, 'open_failed') < 0) {
		if (!stat(SI_CACHE))
			mkdir(SI_CACHE, 0755);
		for (let n in (lsdir(SI_CACHE) ?? []))                // one answer per slot: the older keys go
			if (index(n, sprintf('slot_inspect.%d.', slot)) == 0)
				unlink(SI_CACHE + '/' + n);
		const tmp = cache + '.tmp';
		const f = open(tmp, 'w');
		if (f) {
			const w = f.write(out), closed = f.close();
			if (w != length(out) || !closed || !rename(tmp, cache))
				unlink(tmp);
			else
				stamp(cache);
		}
	}
	return { slot: slot, dev: dev, key: key, cached: false, age_s: 0, doc: d };
}
// SLOT-INSPECT-END

// UBOOT-INSPECT-BEGIN
// UBOOT-INSPECT-PATHS BEGIN
const UBI_BIN = '/usr/sbin/omng';
const UBI_SYSMTD = '/sys/class/mtd';
const UBI_DEVDIR = '/dev';
const UBI_TIMEOUT = 20;
// UBOOT-INSPECT-PATHS END

// U-Boot's partition: the mtd at flash offset 0 — the one named "uboot" when there is one, else the smallest there
function ubi_dev() {
	let best = null, brank = null;
	for (let n in (lsdir(UBI_SYSMTD) ?? [])) {
		if (!match(n, /^mtd[0-9]+$/))
			continue;
		const off = +trim(readfile(UBI_SYSMTD + '/' + n + '/offset') ?? '-1');
		const size = +trim(readfile(UBI_SYSMTD + '/' + n + '/size') ?? '0');
		if (off !== 0 || !(size > 0))
			continue;
		// rank: the name "uboot" first, then the smaller size, then the lower number (independent of the directory order)
		const rank = [ (trim(readfile(UBI_SYSMTD + '/' + n + '/name') ?? '') == 'uboot') ? 0 : 1, size, +substr(n, 3) ];
		if (best == null || rank[0] < brank[0] || (rank[0] == brank[0] && (rank[1] < brank[1] ||
		    (rank[1] == brank[1] && rank[2] < brank[2])))) {
			best = n;
			brank = rank;
		}
	}
	return best;
}

function ubi_class(name, known) {
	return UBOOT_SECRETS[name] ? 'secret' : (known[name] ? 'known' : 'unknown');
}

// defaults [ {name, value} ] + the fw_printenv text -> { env, diff, same }; the last of a repeated default wins (U-Boot imports
// the block in order)
function ubi_diff(defaults, text, rc) {
	const known = {};
	for (let k in UBOOT_KNOWN)
		known[k] = true;
	const run = {}, rorder = [];
	let count = 0;
	for (let line in split(text ?? '', '\n')) {
		const i = index(line, '=');
		if (i <= 0)
			continue;
		const k = substr(line, 0, i);
		if (!exists(run, k))
			push(rorder, k);
		run[k] = substr(line, i + 1);
		count++;
	}
	const env = { readable: rc == 0 && count > 0, bad_crc: !!match(text ?? '', /Bad CRC/), count: count };
	if (!env.readable)
		env.error = (rc == 0) ? 'empty' : sprintf('fw_printenv rc %d', rc);
	const def = {}, dorder = [];
	for (let e in (defaults ?? [])) {
		if (type(e) != 'object' || type(e.name) != 'string')
			continue;
		if (!exists(def, e.name))
			push(dorder, e.name);
		def[e.name] = '' + e.value;
	}
	const diff = [];
	let same = 0;
	if (!env.readable)
		return { env: env, diff: diff, same: null };
	const item = function(name, status) {
		const c = ubi_class(name, known);
		const rv = exists(run, name) ? run[name] : null;
		return { name: name, status: status, 'class': c, 'default': exists(def, name) ? def[name] : null,
			value: (c != 'unknown') ? rv : null, length: (rv == null) ? null : length(rv) };
	};
	for (let k in dorder) {
		if (!exists(run, k))
			push(diff, item(k, 'removed'));
		else if (run[k] !== def[k])
			push(diff, item(k, 'changed'));
		else
			same++;
	}
	for (let k in sort(rorder))
		if (!exists(def, k))
			push(diff, item(k, 'added'));
	return { env: env, diff: diff, same: same };
}

function uboot_inspect() {
	const dev = ubi_dev();
	if (!dev)
		return { error: 'no_partition' };
	const u = omng_doc(UBI_BIN, [ 'uboot_inspect', UBI_DEVDIR + '/' + dev ], 'uboot_inspect', UBI_TIMEOUT);
	const d = u.d;
	if (d == null || type(d.uboot_inspect.errors) != 'array')
		return { error: u.timed_out ? 'timeout' : 'failed', rc: u.rc };
	const q = exec_argv(UBOOT_PRINTENV, [], { err: true });     // (stderr in the text: fw_printenv's "Bad CRC" warning)
	const de = d.uboot_inspect.default_env;
	const r = ubi_diff((type(de) == 'object') ? de.entries : null, q.out, q.rc);
	return { dev: dev, doc: d, env: r.env, diff: r.diff, same: r.same, defaults: (type(de) == 'object') ? de.count : null };
}
// UBOOT-INSPECT-END

// HW-CLOCKS-BEGIN
const SFC_NOR = '/sys/bus/spi/devices/spi0.0/spi-nor';

function sfc_line(p) {
	const t = readfile(p);
	if (t == null)
		return null;
	const l = trim(split(t, '\n')[0]);
	return (l == '') ? null : l;
}

const SFC_PARTS = [
	[ '0120184d0080', 'S25FL128S' ], [ '0120184d0180', 'S25FL128S' ],
	[ '0120184d00', 'S25FL129P' ], [ '0120184d01', 'S25FL129P' ],
	[ 'ef4018', 'W25Q128' ], [ 'c22018', 'MX25L128' ], [ 'c84017', 'GD25Q64' ], [ 'c84018', 'GD25Q128' ]
];
const SFC_MAKERS = { spansion: 'Spansion', winbond: 'Winbond', macronix: 'Macronix', micron: 'Micron', st: 'ST', eon: 'EON',
	gigadevice: 'GigaDevice', issi: 'ISSI', sst: 'SST', atmel: 'Atmel', xmc: 'XMC', xtx: 'XTX' };
function flash_part() {
	const name = sfc_line(SFC_NOR + '/partname'), jedec = sfc_line(SFC_NOR + '/jedec_id'), mfr = sfc_line(SFC_NOR + '/manufacturer');
	let model = null;
	for (let p in SFC_PARTS)
		if (model == null && jedec != null && substr(lc(jedec), 0, length(p[0])) == p[0])
			model = p[1];
	model ??= (name != null) ? uc(name) : null;
	const maker = (mfr != null) ? (SFC_MAKERS[mfr] ?? mfr) : null;
	const label = (maker != null && model != null) ? maker + ' ' + model : (model ?? maker);
	// the capacity is the JEDEC ID's third byte: 2^n bytes (0x17 = 8 MB, 0x18 = 16 MB, 0x19 = 32 MB); null when it is no such code
	const cap = (jedec != null && length(jedec) >= 6) ? hex(substr(jedec, 4, 2)) : null;
	const size_mb = (cap != null && cap >= 0x14 && cap <= 0x1a) ? (1 << (cap - 20)) : null;
	return { name: name, jedec_id: jedec, manufacturer: mfr, label: label, size_mb: size_mb };
}

const CLK_GPE_MHZ = [ 769.2, 625, 555.6, 500 ];
const CLK_PORTW = [ '1-1-1', '1-1-2', '1-2-2', '2-2-2', '1-1-4', '1-4-4', '4-4-4', null ];
let clk_regs = null;
function clock_info() {
	if (!clk_regs) {
		const r = { cpu0cc: onu_reg('0x1ef00040'), infrac: onu_reg('0x1ef000bc'), ebucc: onu_reg('0x1ef000c4'),
			sftime: onu_reg('0x18000084'), sfcon: onu_reg('0x18000080') };
		for (let k in r)
			if (r[k] == null)
				return { error: 'registers not readable (the GPON driver is not loaded)', flash: flash_part() };
		clk_regs = r;
	}
	const c = clk_regs;
	const online = trim(readfile('/sys/devices/system/cpu/online') ?? '');
	let threads = 0;
	for (let rg in split(online, ','))
		if (rg != '') {
			const m = match(rg, /^([0-9]+)-([0-9]+)$/);
			threads += m ? (+m[2] - +m[1] + 1) : 1;
		}
	const code = (c.infrac >> 26) & 3, ebu = (c.ebucc & 1) ? 100 : 50, per = c.sftime & 15;
	const opc = c.sfcon & 255, lines = CLK_PORTW[(c.sfcon >> 29) & 7];
	return {
		cpu: { mhz: (c.cpu0cc & 1) ? 200 : 400, div: c.cpu0cc & 1, cpus: threads || null },
		gpe: { mhz: CLK_GPE_MHZ[code], code: code, enabled: !!((c.infrac >> 25) & 1) },
		nor: { ebu_mhz: ebu, sck_per: per, sck_mhz: (per >= 2 && !(per & 1)) ? ebu / (per / 2) : null,
			read: ((opc == 0x3b && lines == '1-1-2') || (opc == 0x6b && lines == '1-1-4')) ? 'direct' : 'pio',
			opcode: sprintf('%02Xh', opc), lines: lines },
		flash: flash_part(),
		raw: { cpu0cc: sprintf('0x%08x', c.cpu0cc), infrac: sprintf('0x%08x', c.infrac), ebucc: sprintf('0x%08x', c.ebucc),
			sftime: sprintf('0x%08x', c.sftime), sfcon: sprintf('0x%08x', c.sfcon) }
	};
}
// HW-CLOCKS-END

// FLASH-HEALTH-BEGIN
// FLASH-HEALTH-PATHS BEGIN
const FH_BIN = '/usr/sbin/omng';
const FH_TIMEOUT = 30;
// FLASH-HEALTH-PATHS END
const FH_SCANS = [ 'none', 'linux', 'all' ];

function flash_health(scan) {
	const mode = (scan == null) ? 'none' : scan;
	if (type(mode) != 'string' || index(FH_SCANS, mode) < 0)
		return { error: 'bad_args' };
	const r = omng_doc(FH_BIN, [ 'flash_health', '--json', '--scan', mode ], 'flash_health', FH_TIMEOUT);
	const d = r.d;
	if (d == null || type(d.flash_health.errors) != 'array')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return d;
}
// FLASH-HEALTH-END

// UNIT-ENV-RESET-BEGIN
// `omng unit_env reset` (omci-utils-ng src/unit_env/ue.h "the reset") — the settings partition ERASED and the boot loader
// settings put back to this module's factory state (the GPON identity: the factory serial, no PLOAM password / LOID; our settings
// gone; the address 192.168.1.1), its calibration, MAC address, console and boot settings kept. --go only commits it (a marker in
// the boot loader settings) and starts the restart (`--reboot`: the same clean reboot as `omng reboot_unit`); the work runs at the
// next start, in preinit before the settings partition is mounted (/lib/preinit/79_unit_env_reset), and leaves its result in
// /var/run/omci-ng/unit_env_reset.json. Every answer is the omci-ng/1 document (tool unit_env_reset) — NAMES, never a value.
// The flash view's "Perform reset" (a menu.d subclass of LuCI's own view) calls these three; nothing here writes the env itself.
//   ubus call luci.gpon unit_env_reset_plan '{"other_slot":false}'   { plan: doc (result planned | refused), last: the last
//        start's doc or null }  — { error: 'bad_args' | 'unsupported' (an omng without the verb) | 'failed', rc? }
//   ubus call luci.gpon unit_env_reset '{"confirm":"reset","other_slot":false}'   the doc (result pending: the module restarts
//        now; refused / failed: nothing was done, refused names why) — { error }
//   ubus call luci.gpon unit_env_reset_cancel '{"confirm":"cancel"}'   the doc (result cancelled / nothing / refused) — { error }
// UNIT-ENV-RESET-PATHS BEGIN
const UER_BIN = '/usr/sbin/omng';
const UER_REPORT = '/var/run/omci-ng/unit_env_reset.json';
const UER_TIMEOUT = 90;
// UNIT-ENV-RESET-PATHS END

function uer_run(words) {
	const r = omng_doc(UER_BIN, [ 'unit_env', 'reset', ...words, '--json' ], 'unit_env_reset', UER_TIMEOUT);
	const rc = r.rc;
	if (r.d == null)
		return { error: (rc == 2) ? 'unsupported' : 'failed', rc: rc };
	return r.d;
}

function unit_env_reset_plan(other) {
	if (other != null && type(other) != 'bool')
		return { error: 'bad_args' };
	const d = uer_run(other ? [ '--plan', '--other-slot' ] : [ '--plan' ]);
	if (d.error)
		return d;
	let last = jparse(readfile(UER_REPORT));
	if (type(last) != 'object' || last.tool != 'unit_env_reset')
		last = null;
	return { plan: d, last: last };
}

function unit_env_reset_go(confirm, other) {
	if (confirm !== 'reset' || (other != null && type(other) != 'bool'))
		return { error: 'bad_args' };
	log_note('reset to defaults requested from the web interface');
	return uer_run(other ? [ '--go', '--reboot', '--other-slot' ] : [ '--go', '--reboot' ]);
}

function unit_env_reset_cancel(confirm) {
	if (confirm !== 'cancel')
		return { error: 'bad_args' };
	return uer_run([ '--cancel' ]);
}
// UNIT-ENV-RESET-END

// UNIT-ENV-RESTORE-BEGIN
// will do with the archive it just uploaded (/tmp/backup.tar.gz, the path luci-mod-system's flash view uses): `omng unit_env plan
// --archive` — this module's own backup or another module's, and what each part becomes — and, after the restore's restart, the
// report `omng unit_env restore` left in /etc/omci-ng/restore_report.json. Read only; NAMES, never a value (the documents' own rule).
// The flash view (view/gpon/flash.js, a subclass of LuCI's) shows them; nothing here restores anything.
//   ubus call luci.gpon unit_env_restore_plan    the omci-ng/1 document (tool unit_env, verb plan) — { error: 'no_archive' |
//        'unsupported' | 'failed', rc? }
//   ubus call luci.gpon unit_env_restore_report  { report: the last restore's document or null, mtime: its time or null }
// UNIT-ENV-RESTORE-PATHS BEGIN
const UEP_BIN = '/usr/sbin/omng';
const UEP_ARCHIVE = '/tmp/backup.tar.gz';
const UEP_REPORT = '/etc/omci-ng/restore_report.json';
const UEP_TIMEOUT = 30;
// UNIT-ENV-RESTORE-PATHS END

function unit_env_restore_plan() {
	if (!stat(UEP_ARCHIVE))
		return { error: 'no_archive' };
	const r = omng_doc(UEP_BIN, [ 'unit_env', 'plan', '--archive', UEP_ARCHIVE, '--json' ], 'unit_env', UEP_TIMEOUT);
	const rc = r.rc;
	if (r.d == null)
		return { error: (rc == 2) ? 'unsupported' : 'failed', rc: rc };
	return r.d;
}

function unit_env_restore_report() {
	const st = stat(UEP_REPORT);
	const d = jparse(readfile(UEP_REPORT));
	if (type(d) != 'object' || d.tool != 'unit_env' || type(d.unit_env) != 'object')
		return { report: null, mtime: null };
	return { report: d, mtime: st ? st.mtime : null };
}
// UNIT-ENV-RESTORE-END

// UNIT-ENV-ENVTEST-BEGIN
// UNIT-ENV-ENVTEST-PATHS BEGIN
const UEE_BIN = '/usr/sbin/omng';
const UEE_REPORT = '/var/run/omci-ng/unit_env_envtest.json';
const UEE_TMP = '/tmp';
const UEE_TIMEOUT = 60;                 // the refusals are answered at once; a run detaches after its plan
// UNIT-ENV-ENVTEST-PATHS END
const UEE_UPLOAD_MAX = 65536;

function uee_run(words, tool) {
	const r = omng_doc(UEE_BIN, [ 'unit_env', ...words, '--json' ], tool, UEE_TIMEOUT);
	const rc = r.rc;
	if (r.d == null)
		return { error: (rc == 2) ? 'unsupported' : 'failed', rc: rc };
	return r.d;
}

function unit_env_calgate_download() {
	const r = exec_argv(UEE_BIN, [ 'unit_env', 'calgate', 'download' ], { secs: UEE_TIMEOUT });
	let out = r.out;
	const rc = r.rc;
	if (rc != 0 || !length(out))
		return { error: (rc == 2) ? 'unsupported' : 'failed', rc: rc };
	if (substr(out, -1) == '\n')
		out = substr(out, 0, length(out) - 1);
	return { data: out, length: length(out) };
}

function unit_env_calgate_verify(data) {
	if (type(data) != 'string')
		return { error: 'bad_args' };
	if (length(data) > UEE_UPLOAD_MAX)
		return { error: 'too_big' };
	const tmp = tmp_new(UEE_TMP, 'calgate');
	if (!tmp)
		return { error: 'failed' };
	const f = tmp + '/upload';
	const h = open(f, 'w', 0600);
	let d = { error: 'failed' };
	if (h) {
		const w = h.write(data), closed = h.close();
		if (w == length(data) && closed)
			d = uee_run([ 'calgate', 'verify', f ], 'unit_env_calgate');
	}
	tmp_free(tmp);
	return d;
}

function unit_env_envtest_plan(full, rebuild) {
	if ((full != null && type(full) != 'bool') || (rebuild != null && type(rebuild) != 'bool') || (full && rebuild))
		return { error: 'bad_args' };
	const d = uee_run([ rebuild ? 'rebuild' : 'envtest', '--plan', ...(full ? [ '--full' ] : []) ], 'unit_env_envtest');
	if (d.error)
		return d;
	let last = jparse(readfile(UEE_REPORT));
	if (type(last) != 'object' || last.tool != 'unit_env_envtest')
		last = null;
	return { plan: d, last: last };
}

function unit_env_envtest_go(confirm, full) {
	if ((confirm !== 'envtest' && confirm !== 'rebuild') || (full != null && type(full) != 'bool') || (full && confirm !== 'envtest'))
		return { error: 'bad_args' };
	log_note(confirm == 'rebuild' ? 'boot loader settings rebuild requested from the web interface'
				      : 'boot loader settings test requested from the web interface');
	return uee_run([ confirm, '--go', '--detach', ...(full ? [ '--full' ] : []) ], 'unit_env_envtest');
}
// UNIT-ENV-ENVTEST-END

// FLASH-TEST-BEGIN
// FLASH-TEST-PATHS BEGIN
const FT_BIN = '/usr/sbin/omng';
const FT_TIMEOUT = 30;
const SV_DIR = '/var/run/omci-ng';
const SV_TIMEOUT = 180;
const SV_COMPARE = '/tmp/pp_compare.bin';          // the compare upload (tools/pp_flash.js COMPARE_PATH; the ACL's one write grant)
// FLASH-TEST-PATHS END
const FT_SLOTS = [ 'free', '0', '1' ];
const SV_SLOTS = [ 'running', 'free', '0', '1' ];

function ft_args(slot, patterns) {
	const s = (slot == null) ? 'free' : slot, p = (patterns == null) ? 'full' : patterns;
	if (type(s) != 'string' || index(FT_SLOTS, s) < 0 || type(p) != 'string' || length(p) > 40 ||
	    !match(p, /^(quick|full|(00|55|aa|addr|prng)(,(00|55|aa|addr|prng)){0,5})$/))
		return null;
	return [ '--slot', s, '--patterns', p ];
}

function ft_doc(words) {
	return omng_doc(FT_BIN, [ 'flash_test', ...words ], 'flash_test', FT_TIMEOUT);
}

function ft_valid(d) {
	return d != null && type(d.flash_test.refused) == 'array';
}

function flash_test_call(verb, slot, patterns, confirm) {
	const a = ft_args(slot, patterns);
	if (a == null || (verb == 'start' && confirm !== 'erase'))   // the erase carries its confirm word
		return { error: 'bad_args' };
	const r = ft_doc(verb == 'start' ? [ 'run', '--go', '--background', '--json', ...a ] : [ 'plan', '--json', ...a ]);
	if (!ft_valid(r.d))
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return r.d;
}

function flash_test_status() {
	const r = ft_doc([ 'status', '--json' ]);
	if (r.rc == 1 && jparse(r.out) == null)   // the exit status first: a job's document is parsed once (omng_doc)
		return { state: 'none', doc: null };
	if (!ft_valid(r.d))
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return { state: (r.rc == 4) ? 'running' : (r.rc == 5) ? 'died' : 'finished', doc: r.d };
}

function sv_slot_ok(slot) {
	return type(slot) == 'string' && index(SV_SLOTS, slot) >= 0;
}

// when THIS process started each slot's job (mono()); a job's.tmp is "running" for SV_TIMEOUT + 10 s from then — from its
// mtime (file_age) only for a job this process did not start
const sv_started = {};
function sv_running(s, st) {
	if (!st)
		return false;
	return ((sv_started[s] != null) ? mono() - sv_started[s] : file_age(st)) < SV_TIMEOUT + 10;
}

// the compare image is the page's upload, SV_COMPARE — the one file the ACL lets a page write for it — and a
// started job owns it: the job's line moves it to its own name and removes it when the check ends, however the page goes (a page
// left mid-check kept ~7 MB of a ~25 MB unit's RAM until the next check or a reboot). A start that is refused leaves it to the page
// that uploaded it (it has the answer at once). Any other path is bad_args: this READ method never moves another file.
function slot_verify_start(slot, compare) {
	const s = (slot == null) ? 'running' : slot;
	if (!sv_slot_ok(s))
		return { error: 'bad_args' };
	if (compare != null && compare !== SV_COMPARE)
		return { error: 'bad_args' };
	const fin = sprintf('%s/slot_verify.%s.json', SV_DIR, s), tmp = fin + '.tmp', own = fin + '.compare';
	if (sv_running(s, stat(tmp)))
		return { error: 'busy' };
	mkdir(SV_DIR);
	const job = sprintf('timeout %d %s slot_verify --slot %s --json%s > %s', SV_TIMEOUT, FT_BIN, s,
			    (compare != null) ? ' --compare ' + own : '', tmp);
	if (!spawn_bg((compare != null) ? sprintf('mv -f %s %s; %s; rm -f %s; mv -f %s %s', SV_COMPARE, own, job, own, tmp, fin)
					: sprintf('%s; mv -f %s %s', job, tmp, fin)))
		return { error: 'failed' };
	sv_started[s] = mono();
	return { started: true };
}

function slot_verify_result(slot) {
	const s = (slot == null) ? 'running' : slot;
	if (!sv_slot_ok(s))
		return { error: 'bad_args' };
	const fin = sprintf('%s/slot_verify.%s.json', SV_DIR, s);
	if (sv_running(s, stat(fin + '.tmp')))
		return { state: 'running', doc: null };
	const txt = readfile(fin);
	if (txt == null)
		return { state: 'none', doc: null };
	const d = jparse(txt);
	if (type(d) != 'object' || d.schema != 'omci-ng/1' || d.tool != 'slot_verify' || type(d.slot_verify) != 'object')
		return { error: 'failed' };
	return { state: 'done', doc: d };
}
// FLASH-TEST-END

// FLASH-MAP-BEGIN
// FLASH-MAP-PATHS BEGIN
const FM_BIN = '/usr/sbin/omng';
const FM_TIMEOUT = 30;
// FLASH-MAP-PATHS END
const FM_EXEC = '/usr/sbin/omng flash_map backup';
// the upgrade page's upload (LuCI's own name for it): the one image file these methods take
const FM_IMAGE = '/tmp/firmware.bin';

function fm_doc(words, secs) {
	return omng_doc(FM_BIN, [ 'flash_map', ...words ], 'flash_map', secs ?? FM_TIMEOUT);
}

// the document of a verb, refused or not (rc 3 is an answer); { error } when the applet gave none
function fm_answer(r) {
	if (r.d == null || type(r.d.flash_map) != 'object')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return r.d;
}

function fm_settings_ok(settings) {
	return settings == null || type(settings) == 'bool';
}

// the layout arguments -> the applet's words, or null (exactly one of boundary_kib / factory / single)
function fm_layout_words(a) {
	a = a ?? {};
	const has_b = a.boundary_kib != null, fac = a.factory === true, sgl = a.single === true;
	if ((a.factory != null && type(a.factory) != 'bool') || (a.single != null && type(a.single) != 'bool'))
		return null;
	if ((has_b ? 1 : 0) + (fac ? 1 : 0) + (sgl ? 1 : 0) != 1)
		return null;
	if (has_b) {
		const k = a.boundary_kib;
		if (type(k) != 'int' || k <= 768 || k >= 16384 || k % 64)
			return null;
		return [ '--boundary', '' + k ];
	}
	return [ fac ? '--factory' : '--single' ];
}

function flash_map() {
	return fm_answer(fm_doc([ 'show', '--json' ]));
}

function flash_copy_plan(settings) {
	if (!fm_settings_ok(settings))
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'copy', 'plan', '--json', ...(settings === false ? [ '--no-settings' ] : []) ]));
}

function flash_copy_start(confirm, settings) {
	if (confirm !== 'copy' || !fm_settings_ok(settings))
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'copy', 'run', '--go', '--background', '--json', ...(settings === false ? [ '--no-settings' ] : []) ], 120));
}

// {settings, replace_other} -> the applet's words after the image file, or null
function fm_upgrade_words(a) {
	a = a ?? {};
	if (!fm_settings_ok(a.settings) || (a.replace_other != null && type(a.replace_other) != 'bool'))
		return null;
	return [ ...(a.settings === false ? [ '--no-settings' ] : []), ...(a.replace_other === true ? [ '--replace-other' ] : []) ];
}

function flash_upgrade_plan(a) {
	const w = fm_upgrade_words(a);
	if (w == null)
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'upgrade', 'plan', FM_IMAGE, '--json', ...w ], 60));
}

function flash_upgrade_start(a) {
	const w = fm_upgrade_words(a);
	if (w == null || (a ?? {}).confirm !== 'upgrade')
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'upgrade', 'run', FM_IMAGE, '--go', '--background', '--remove-image', '--json', ...w ], 60));
}

function flash_start_plan(settings) {
	if (settings !== 'today' && settings !== 'own')
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'start', 'plan', '--settings', settings, '--json' ]));
}

function flash_start(confirm, settings) {
	if (confirm !== 'start' || (settings !== 'today' && settings !== 'own'))
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'start', 'run', '--go', '--settings', settings, ...(settings === 'today' ? [ '--background' ] : []), '--json' ], 60));
}

function flash_layout_plan(a) {
	const w = fm_layout_words(a);
	if (w == null)
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'layout', 'plan', '--json', ...w ]));
}

function flash_layout_start(a) {
	const w = fm_layout_words(a);
	if (w == null || (a ?? {}).confirm !== 'layout')
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'layout', 'run', '--go', '--background', '--json', ...w ], 120));
}

function flash_job_status() {
	const r = fm_doc([ 'status', '--json' ]);
	if (r.rc == 1 && jparse(r.out) == null)   // the exit status first: a job's document is parsed once (omng_doc)
		return { state: 'none', doc: null };
	if (r.d == null || type(r.d.flash_map) != 'object')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return { state: (r.rc == 4) ? 'running' : (r.rc == 5) ? 'died' : 'finished', doc: r.d };
}

function flash_backup_plan() {
	const r = fm_doc([ 'backup', '--plan', '--json' ]);
	if (r.d == null || type(r.d.flash_map) != 'object' || type(r.d.flash_map.backup) != 'object')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	const t = gmtime(time());
	return { plan: r.d.flash_map.backup, exec: FM_EXEC,
		 filename: sprintf('ma5671a-flash-%04d%02d%02d-%02d%02d.tar', t.year, t.mon, t.mday, t.hour, t.min) };
}
// FLASH-MAP-END

// STICK-ID-BEGIN
// STICK-ID-PATHS BEGIN
const SID_BIN = '/usr/sbin/omng';
const SID_TIMEOUT = 10;
// STICK-ID-PATHS END

function stick_id() {
	const r = omng_doc(SID_BIN, [ 'stick_id', '--json' ], 'stick_id', SID_TIMEOUT);
	const d = r.d;
	if (d == null || type(d.stick_id.errors) != 'array')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return d;
}
// STICK-ID-END
// GOI-DECODE-BEGIN
// GOI-DECODE-PATHS BEGIN
const GD_BIN = '/usr/sbin/omng';
const GD_TIMEOUT = 20;
// GOI-DECODE-PATHS END

function goi_decode() {
	const r = exec_argv(GD_BIN, [ 'goi_decode', '--env' ], { secs: GD_TIMEOUT });
	const d = jparse(r.out);
	if (type(d) != 'object' || d.schema != 'goi_decode/1' || d.tool != 'goi_decode' || type(d.fields) != 'array')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return { doc: d };
}
// GOI-DECODE-END
// LIGHT-LIMITS-BEGIN
function light_limits() {
	const kv = {};
	for (let w in split(trim(run(OPTIC + ' bosarcg', 3)), /[ \t\n]+/)) {
		const m = match(w, /^([a-z_]+)=(-?[0-9]+)$/);
		if (m)
			kv[m[1]] = +m[2];
	}
	if (kv.errorcode !== 0)
		return { error: 'unread' };
	const q = function(k) {
		const v = kv[k];
		return (type(v) == 'int' && v > 0) ? { q17: v, nw: v * 1000000.0 / 131072 } : null;
	};
	return { los_set: q('los_threshold_set'), los_clear: q('los_threshold_clear'), overload: q('rx_overload_threshold'),
		power_low: q('power_threshold_low'), power_high: q('power_threshold_high') };
}
// LIGHT-LIMITS-END

// MAC-TABLE-BEGIN
const MAC_TABLE_MIN_S = 5;
const MAC_TABLE_FIELDS = [ 'bridge_index', 'bridge_port_index', 'key_code', 'fid', 'learning_time_stamp', 'activity',
	'dynamic_enable', 'limitation' ];
const MAC_TABLE_PORT_FIELDS = [ 'bridge_index', 'tp_type', 'tp_pointer', 'learning_enable' ];
const MAC_TABLE_SIDE = [ 'uni', null, 'ani', 'ani' ];    // tp_type: 0 PPTP Ethernet UNI · 1 reserved · 2 802.1p mapper · 3 ITP
let mac_table_last = null, mac_table_ts = -1000;

// "0x%04x%08x" (12 hex digits) -> "aa:bb:cc:dd:ee:ff"; a blank cell is the zero address; anything else null
function mt_mac(c) {
	const t = lc(trim(c ?? ''));
	if (t == '')
		return '00:00:00:00:00:00';
	const m = match(t, /^0x([0-9a-f]{12})$/);
	if (!m)
		return null;
	const p = [];
	for (let i = 0; i < 12; i += 2)
		push(p, substr(m[1], i, 2));
	return join(':', p);
}

function mac_table_read() {
	const file = ONU_PROC + '/gpe_shortfwdmac';
	if (!stat(file))
		return { error: 'absent', file: file };
	const text = readfile(file);
	if (text == null || text == '')
		return { error: 'unread', file: file };
	const t = mt_table(text);
	if (t.cols == null || t.cols.no !== 0 || t.cols.mac_address == null ||
	    length(filter(MAC_TABLE_FIELDS, (k) => t.cols[k] == null)))
		return { error: 'format', file: file };
	const read = [ file ];

	// the bridge ports (valid rows only: the driver prints no other)
	const ports = {};
	const pfile = ONU_PROC + '/gpe_bridgeport';
	const ptext = readfile(pfile);
	const pt = ptext ? mt_table(ptext) : null;
	const ports_ok = pt != null && pt.cols != null && !length(filter(MAC_TABLE_PORT_FIELDS, (k) => pt.cols[k] == null));
	if (ports_ok) {
		push(read, pfile);
		for (let r in pt.rows) {
			const p = { bridge_port_index: mt_num(r[0]), entries: 0, active: 0 };
			for (let k in MAC_TABLE_PORT_FIELDS)
				p[k] = mt_num(r[pt.cols[k]]);
			if (p.bridge_port_index == null)
				continue;
			p.side = (p.tp_type != null) ? (MAC_TABLE_SIDE[p.tp_type] ?? null) : null;
			ports['' + p.bridge_port_index] = p;
		}
	}

	const entries = [];
	let active = 0, dynamic = 0, other = 0, skipped = 0;
	for (let r in t.rows) {
		const e = { row: mt_num(r[0]), mac: mt_mac(r[t.cols.mac_address]) };
		for (let k in MAC_TABLE_FIELDS)
			e[k] = mt_num(r[t.cols[k]]);
		if (e.row == null || e.mac == null || length(filter(MAC_TABLE_FIELDS, (k) => e[k] == null))) {
			skipped++;
			continue;
		}
		// key codes 0/1/2 are layer-2 (MAC) keys; any other (4 = IPv4, …) is a forwarding entry whose first column is no MAC
		e.kind = (e.key_code <= 2) ? 'mac' : 'other';
		const key = '' + e.bridge_port_index;
		let p = ports[key];
		if (!p) {
			p = { bridge_port_index: e.bridge_port_index, bridge_index: null, tp_type: null, tp_pointer: null,
				learning_enable: null, side: null, entries: 0, active: 0 };
			ports[key] = p;
		}
		e.side = p.side;
		push(entries, e);
		if (e.kind != 'mac') {
			other++;
			continue;
		}
		p.entries++;
		if (e.activity) {
			p.active++;
			active++;
		}
		if (e.dynamic_enable)
			dynamic++;
	}
	const plist = sort(values(ports), (a, b) => a.bridge_port_index - b.bridge_port_index);
	let behind = null;
	if (ports_ok) {
		behind = { entries: 0, active: 0 };
		for (let p in plist)
			if (p.side == 'uni') {
				behind.entries += p.entries;
				behind.active += p.active;
			}
	}

	// LEARNING_FAIL of every bridge in use (the ports' and the entries'; bridge 0 when neither names one), one shell for all
	const seen = {};
	for (let p in plist)
		if (p.bridge_index != null && p.bridge_index >= 0 && p.bridge_index < 8)
			seen['' + p.bridge_index] = true;
	for (let e in entries)
		if (e.bridge_index >= 0 && e.bridge_index < 8)
			seen['' + e.bridge_index] = true;
	const bridges = sort(map(keys(seen), (k) => +k), (a, b) => a - b);
	if (!length(bridges))
		push(bridges, 0);
	let lf = null;
	const out = run(sprintf('for b in %s; do %s gpe_sce_counter_get 4 $b; done', join(' ', bridges), ONU), 5);
	for (let l in split(out, '\n')) {
		const m = match(l, /errorcode=(-?[0-9]+) cnt_type=4 index=([0-9]+) counter=([0-9]+)/);
		if (!m)
			continue;
		lf ??= [];
		push(lf, { bridge_index: +m[2], count: +m[1] == 0 ? +m[3] : null });
	}

	let total = 0;
	for (let e in entries)
		if (e.kind == 'mac')
			total++;
	return { read: read, entries: entries, total: total, active: active, dynamic: dynamic, other: other, skipped: skipped,
		ports: plist, behind: behind, learning_fail: lf };
}

function mac_table() {
	const now = uptime();
	if (mac_table_last && now - mac_table_ts < MAC_TABLE_MIN_S)
		return { ...mac_table_last, age_s: int(now - mac_table_ts) };
	const r = mac_table_read();
	if (r.error)
		return r;                                      // an error is not kept: the next call looks again
	mac_table_last = r;
	mac_table_ts = now;
	return { ...r, age_s: 0 };
}
// MAC-TABLE-END

// PROFILE-BEGIN
const PROFILE_TMP = '/tmp';
const PROFILE_TRY_WAIT_S = 15;
const PROFILE_POLL_MS = 250;            // (one read of a missing file per tick: the answer reaches the page at most this late)

// the applet's --json reply (one line), or a failure of our own naming what did not answer; file: the temporary file the applet
// read — its refusal names it, the page reads "the file"
function profile_reply(r, what, file) {
	const d = jparse(trim(r.out ?? ''));
	if (type(d) == 'object' && type(d.ok) == 'bool') {
		if (file != null && type(d.error) == 'string')
			d.error = replace(d.error, file, 'the file');
		return d;
	}
	return { ok: false, code: 'failed', error: r.timed_out ? sprintf('%s took too long', what) : sprintf('%s gave no answer (exit %d)', what, r.rc) };
}

// the owner's operator text (omci-utils-ng pf_doc.c pf_operator_ok): 1-40 of letters, digits, blanks and . , - & ( ) ' / +, no
// blank first or last
function profile_operator_ok(s) {
	return type(s) == 'string' && !!match(s, /^[A-Za-z0-9.,&()'\/+-]([A-Za-z0-9 .,&()'\/+-]{0,38}[A-Za-z0-9.,&()'\/+-])?$/);
}

// an import's text -> { dir, file } (written into a private temporary directory) or { error }
function profile_text_file(text) {
	if (type(text) != 'string' || length(text) == 0)
		return { error: 'text: the exported profile is needed' };
	const dir = tmp_new(PROFILE_TMP, 'profile');
	if (!dir)
		return { error: 'no room for a temporary file' };
	const file = dir + '/profile.json';
	const f = open(file, 'w');
	const w = f ? f.write(text) : null, closed = f ? f.close() : null;
	if (w != length(text) || !closed) {
		tmp_free(dir);
		return { error: 'the profile could not be written to a temporary file' };
	}
	return { dir: dir, file: file };
}

// profile_export {operator, country} -> { ok, text, refused: {field, why, advice} | null, not_scannable: [{value, why}], error, code }
// (not_scannable: the values of this unit the scan could not search for — the page names each one the owner must check himself)
function profile_export(operator, country) {
	const none = { ok: false, text: null, refused: null };
	if (operator != null && operator !== '' && !profile_operator_ok(operator))
		return { ...none, code: 'usage', error: 'operator: 1 to 40 letters, digits, blanks and . , - & ( ) \' / +' };
	if (country != null && country !== '' && !(type(country) == 'string' && match(country, /^[A-Z][A-Z]$/)))
		return { ...none, code: 'usage', error: 'country: two capital letters' };
	const args = [ 'profile', 'export', '--json' ];
	if (operator != null && operator !== '')
		push(args, '--operator', operator);
	if (country != null && country !== '')
		push(args, '--country', country);
	const d = profile_reply(exec_argv(BIN_OMNG, args, { secs: 20 }), 'the export');
	return { ok: d.ok === true, code: d.code ?? null, text: (type(d.text) == 'string') ? d.text : null,
		refused: (type(d.refused) == 'object') ? d.refused : null, not_scannable: (type(d.not_scannable) == 'array') ? d.not_scannable : [],
		error: (d.ok === true) ? null : (d.error ?? 'failed') };
}

function profile_import_plan(text) {
	const t = profile_text_file(text);
	if (t.error)
		return { ok: false, code: 'usage', error: t.error };
	const d = profile_reply(exec_argv(BIN_OMNG, [ 'profile', 'import', t.file, '--plan', '--json' ], { secs: 20 }), 'the check', t.file);
	tmp_free(t.dir);
	return d;
}

// a trial's applet run (`omng profile WORDS…` with the file t.file), DETACHED: its answer lands in t.dir/reply whole (renamed);
// the directory goes 120 s later whatever this call did. done(the applet's reply) once it is there — read every PROFILE_POLL_MS from
// rpcd's loop (every) — or done({ ok: false, code: 'pending', … }) when it still runs after PROFILE_TRY_WAIT_S. -> null (done
// comes later), or the answer now: the applet could not be started / no event loop to wait in (a test's plain ucode: pending)
function profile_detached(t, words, what, done) {
	const out = t.dir + '/reply';
	const pending = { ok: false, code: 'pending', error: 'the trial is still starting: the page shows it once it runs' };
	if (!spawn_bg(sprintf('%s profile %s --json >%s 2>/dev/null; mv %s %s; sleep 120; rm -f %s %s; rmdir %s',
		shellquote(BIN_OMNG), join(' ', map(words, (w) => shellquote(w))), shellquote(out + '.part'),
		shellquote(out + '.part'), shellquote(out), shellquote(t.file), shellquote(out), shellquote(t.dir)))) {
		tmp_free(t.dir);
		return { ok: false, code: 'failed', error: sprintf('%s could not be started', what) };
	}
	let n = 0;
	const tick = () => {
		const txt = readfile(out);
		if (txt == null && ++n * PROFILE_POLL_MS < PROFILE_TRY_WAIT_S * 1000)
			return true;
		if (txt == null)
			return done(pending);
		const d = profile_reply({ out: txt, rc: 0, timed_out: false }, what, t.file);
		tmp_free(t.dir);
		done(d);
	};
	if (!every(PROFILE_POLL_MS, tick))
		return pending;
	return null;
}

function profile_import_try(text, done) {
	const shape = (d) => ({ ...d, name: d.name ?? null, experiment: d.experiment ?? null, revert_in_s: d.revert_in_s ?? null,
		error: (d.ok === true) ? null : (d.error ?? 'failed') });
	const t = profile_text_file(text);
	if (t.error)
		return shape({ ok: false, code: 'usage', error: t.error });
	const d = profile_detached(t, [ 'import', t.file ], 'the import', (x) => done(shape(x)));
	return d && shape(d);
}

// profile_try {set, dry, i_understand} -> the journal's reply ({ ok, code, id, trial, costs, needs, ask, error, … }) with
// experiment / revert_in_s always present. The draft goes to the applet as a file (its ONE reader judges it); a dry run is
// answered at once, a trial runs detached (the journal applies it; omcid re-registers in process) and is answered through done
// (the plugin's deferred)
function profile_try(set, dry, i_understand, done) {
	const none = { experiment: null, revert_in_s: null };
	if (type(set) != 'object')
		return { ok: false, code: 'usage', ...none, error: 'set: the options of the draft and their values' };
	if ((dry != null && type(dry) != 'bool') || (i_understand != null && type(i_understand) != 'bool'))
		return { ok: false, code: 'usage', ...none, error: 'dry and i_understand are true or false' };
	const t = profile_text_file(sprintf('%J', set));
	if (t.error)
		return { ok: false, code: 'usage', ...none, error: t.error };
	const words = [ 'try', t.file, ...((i_understand === true) ? [ '--i-understand' ] : []) ];
	const shape = (d) => {
		const trial = (type(d.trial) == 'object') ? d.trial : null;
		return { ...d, experiment: d.id ?? null, revert_in_s: trial ? (trial.revert_in_s ?? null) : null,
			error: (d.ok === true) ? null : (d.error ?? 'failed') };
	};
	if (dry === true) {
		const d = profile_reply(exec_argv(BIN_OMNG, [ 'profile', ...words, '--dry-run', '--json' ], { secs: 60 }), 'the dry run', t.file);
		tmp_free(t.dir);
		return shape(d);
	}
	const d = profile_detached(t, words, 'the trial', (x) => done(shape(x)));
	return d && shape(d);
}

function profile_doc_get(name) {
	if (type(name) != 'string' || !match(name, /^[A-Za-z0-9_-]{1,40}$/))
		return { ok: false, code: 'usage', name: null, origin: null, doc: null, error: 'name: 1 to 40 letters, digits, _ and -' };
	const d = profile_reply(exec_argv(BIN_OMNG, [ 'profile', 'doc', name, '--json' ], { secs: 30 }), 'the document');
	const doc = (d.ok === true && type(d.text) == 'string') ? jparse(d.text) : null;   // (the one parse: luci.gpon's EXEC block)
	if (d.ok === true && type(doc) != 'object')
		return { ok: false, code: 'failed', name: name, origin: null, doc: null, error: 'the document could not be read' };
	return { ok: d.ok === true, code: d.code ?? null, name: name, origin: d.origin ?? null, doc: doc,
		error: (d.ok === true) ? null : (d.error ?? 'failed') };
}

// the loader's refusal sentence -> [{ path, sentence }] (the loader stops at its FIRST refusal: at most one row). The path is the
// member path the sentence names — its "a: b: c: reason" prefix, the words before the last ": " joined by "." (the applet's own
// lead-in "the profile is refused" and a "device NAME" left out); the sentence the loader's own words
function profile_verdict_rows(err) {
	if (type(err) != 'string' || err == '')
		return [];
	let t = replace(err, /^the profile is refused: /, '');
	const parts = split(t, ': ');
	const path = [];
	for (let i = 0; i < length(parts) - 1; i++)
		if (!match(parts[i], /^device /) && !match(parts[i], / /) || match(parts[i], /^[0-9.]+$/))
			push(path, parts[i]);
	return [ { path: join('.', path), sentence: t } ];
}

function profile_doc_put(name, doc, dry_run) {
	const none = { ok: false, name: name, installed: false, verdict: { ok: false, rows: [] }, plan: null };
	if (type(name) != 'string' || !match(name, /^x_[a-z0-9_]{1,38}$/))
		return { ...none, code: 'usage', error: 'name: an installed profile\'s name (x_ and lower-case letters, digits, _)' };
	if (type(doc) != 'object' || type(doc.device) != 'object' || type(doc.model) != 'object')
		return { ...none, code: 'usage', error: 'doc: a profile document (its device and its model)' };
	if (dry_run != null && type(dry_run) != 'bool')
		return { ...none, code: 'usage', error: 'dry_run is true or false' };
	doc.device.name = name;
	const t = profile_text_file(sprintf('%J', doc));
	if (t.error)
		return { ...none, code: 'usage', error: t.error };
	const plan = profile_reply(exec_argv(BIN_OMNG, [ 'profile', 'import', t.file, '--plan', '--json' ], { secs: 30 }), 'the check', t.file);
	if (plan.ok !== true || dry_run !== false) {
		tmp_free(t.dir);
		return { ok: plan.ok === true, code: plan.code ?? null, name: name, installed: false,
			verdict: { ok: plan.ok === true, rows: (plan.ok === true) ? [] : profile_verdict_rows(plan.error) },
			plan: (plan.ok === true) ? plan : null, error: (plan.ok === true) ? null : (plan.error ?? 'failed') };
	}
	const d = profile_reply(exec_argv(BIN_OMNG, [ 'profile', 'import', t.file, '--install-only', '--replace', '--json' ], { secs: 30 }),
		'the save', t.file);
	tmp_free(t.dir);
	return { ok: d.ok === true, code: d.code ?? null, name: name, installed: d.ok === true,
		verdict: { ok: d.ok === true, rows: (d.ok === true) ? [] : profile_verdict_rows(d.error) },
		plan: plan, error: (d.ok === true) ? null : (d.error ?? 'failed') };
}

// profile_remove {name} -> { ok, code, name } or { ok: false, code, error }: an installed model document /etc/omci-ng/models/x_NAME.json
// (refused while gpon.onu.persona or a custom profile's base names it; the answer says which)
function profile_remove(name) {
	if (type(name) != 'string' || !match(name, /^x_[a-z0-9_]{1,38}$/))
		return { ok: false, code: 'usage', error: 'name: an installed profile (x_ and lower-case letters, digits, _)' };
	return profile_reply(exec_argv(BIN_OMNG, [ 'profile', 'remove', name, '--json' ], { secs: 10 }), 'the removal');
}
// PROFILE-END
return { clock_info, flash_backup_plan, flash_copy_plan, flash_copy_start, flash_health, flash_job_status, flash_layout_plan, flash_layout_start, flash_map, flash_part, flash_start, flash_start_plan, flash_test_call, flash_test_status, flash_upgrade_plan, flash_upgrade_start, goi_decode, light_limits, mac_table, profile_doc_get, profile_doc_put, profile_export, profile_import_plan, profile_import_try, profile_remove, profile_try, slot_inspect, slot_state, slot_verify_result, slot_verify_start, stick_id, uboot_apply, uboot_inspect, uboot_state, uboot_undo, uboot_value, unit_env_calgate_download, unit_env_calgate_verify, unit_env_envtest_go, unit_env_envtest_plan, unit_env_reset_cancel, unit_env_reset_go, unit_env_reset_plan, unit_env_restore_plan, unit_env_restore_report };
};
