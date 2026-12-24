// SPDX-License-Identifier: GPL-2.0-only
'use strict';

const fs = require('fs');
const ROOT = getenv('OMNG_AGENT_ROOT') ?? '';
const ALIB = getenv('OMCI_ASSIST_LIB') ?? '/usr/share/omci-ng/assist';
const SELF = getenv('OMNG_AGENT_SELF') ?? '/usr/sbin/omng';
// WHO OPENED AN EXPERIMENT: 'api' when this process came through the API's door (`omng agent`: agent.c sets
// OMNG_AGENT_VIA itself, after the switch's check — never a caller's word), else 'module' — the module's own programs (the
// Connection assistant's identity fixes, `omng profile import`) run this journal directly. The switch going off reverts an
// experiment of the API only (revert_open): the switch gates the API's callers, never the module's own programs. A trial keeps its
// opener's origin: a change of the other origin never joins it (try: refused by name — R5)
const VIA = (getenv('OMNG_AGENT_VIA') == 'api') ? 'api' : 'module';
const VERSION = 'omci-utils-ng agent 1';

const DEFAULT_REVERT_S = 300, MAX_REVERT_S = 3600;
const BOUNDED_MAX_S = 120, BOUNDED_MIN_S = 30, COLLECT_S = 25, ARCHIVE_MAX_KB = 192, FREE_RESERVE_KB = 64;
const HISTORY_MAX = 16384, OLD_MAX = 32768, DOC_MAX = 60 * 1024;
const RUN_TAIL = 4096;          // the bytes of a run's stdout and of its stderr the reply carries: all the run keeps (cmd_run)
// <door table
const DOORS = {
	goi_config: {
		what: 'the laser calibration (U-Boot variable goi_config, in the boot loader settings partition mtd1): unique per module, without it the laser never fires',
		trial: true,
		env: [ 'goi_config' ],
		value: [],
		uci: [ [ 'gpon.goi.overwrite', 'gpon.goi.goivalue', 'goi_config', 'the calibration import: config_onu writes gpon.goi.goivalue into goi_config when gpon is committed with gpon.goi.overwrite 1' ] ],
		item: [],
		write: [],
		run: [
			[ '[ /]mtd .*(write|erase|jffs2write).*(uboot_env|mtd1[^0-9])', 'mtd write / erase of the boot loader settings (mtd1)' ],
			[ 'of=/dev/mtd(block)?1[^0-9]', 'dd onto mtd1' ],
			[ 'flash_erase.*/dev/mtd1[^0-9]', 'flash_erase of mtd1' ],
			[ 'unit_env (envtest|rebuild) .*--go', 'omng unit_env envtest / rebuild --go (rewrites mtd1 block by block)' ],
			[ 'unit_env_envtest([^_a-z]|$)', 'luci.gpon unit_env_envtest (the same test)' ],
			[ '(^|[ /])fw_setenv -s', 'fw_setenv -s FILE (any variable)' ],
			[ 'config_onu update', 'config_onu update (the calibration import)' ],
			[ 'gpon\\.goi\\.', 'a command naming gpon.goi.* (the calibration import\'s options)' ],
			[ 'goi_store', 'goi_store_uboot.sh / luci.gpon goi_store (the calibration written into the boot loader settings)' ]
		]
	},
	uboot: {
		what: 'the boot loader itself (mtd0): a module whose boot loader does not start needs a serial cable',
		trial: false,
		env: [],
		value: [],
		uci: [],
		item: [],
		write: [],
		run: [
			[ '[ /]mtd .*(write|erase|jffs2write).* uboot ', 'mtd write / erase of the boot loader (mtd0)' ],
			[ 'of=/dev/mtd(block)?0[^0-9]', 'dd onto mtd0' ],
			[ 'flash_erase.*/dev/mtd0[^0-9]', 'flash_erase of mtd0' ]
		]
	},
	slot: {
		what: 'what boots: a firmware image (sysupgrade, a write to a firmware partition), a boot loader setting that picks the slot or the boot command, or one that stops U-Boot from starting a firmware by itself',
		trial: false,
		env: [ 'bootcmd', 'altbootcmd', 'preboot', 'bootargs', 'committed_image', 'image[0-9]+_is_valid', 'select_image', 'flash_flash',
			'boot_image[0-9]*', 'kernel[0-9]*_from_sf(_std)?', 'kernel[0-9]*_offs', 'image[0-9]+_addr', 'max_kernel_size', 'ram_addr',
			'loadaddr', 'flashargs', 'addmisc', 'addmtdparts[0-9]*', 'mtdparts', 'magic_addr', 'magic_val', 'act_img_addr',
			'activate_image', 'c_img', 'bootcount', 'bootlimit', 'upgrade_available' ],
		value: [ [ 'bootdelay', [ 'bootdelay_negative', 'bootdelay_format' ], 'a negative or malformed bootdelay: U-Boot never starts the firmware by itself, only a serial console can' ] ],
		uci: [],
		item: [],
		write: [],
		run: [
			[ 'sysupgrade', 'sysupgrade' ],
			[ '[ /]mtd .*(write|erase|jffs2write).*(linux|image0|image1|rootfs([^_]|$)|firmware)', 'mtd write / erase of a firmware partition' ],
			[ 'of=/dev/mtd(block)?[2-9]', 'dd onto a firmware partition' ],
			[ 'flash_erase.*/dev/mtd[2-9]', 'flash_erase of a firmware partition' ],
			[ 'flash_test run', 'omng flash_test run' ],
			[ 'flash_map ((copy|upgrade|start|layout) run|preinit|finish)', 'omng flash_map copy / upgrade / start / layout run, preinit, finish (the other slot, which slot boots or the layout)' ],
			[ 'config_onu (uboot_set|uboot_undo|uboot_sf|uboot_defaults)', 'config_onu uboot_set / uboot_undo / uboot_sf / uboot_defaults (boot loader scripts)' ],
			[ 'unit_env restore ', 'omng unit_env restore (rewrites the boot scripts flashargs / addmisc)' ],
			[ 'unit_env reset .*--other-slot', 'omng unit_env reset --other-slot (erases the other firmware slot)' ],
			[ '(^|[ /])fw_setenv -s', 'fw_setenv -s FILE (any variable)' ],
			[ 'luci\\.gpon .*(slot_switch|uboot_apply|uboot_undo|flash_copy_start|flash_upgrade_start|flash_start|flash_layout_start|flash_test_start)([^_]|$)', 'luci.gpon slot_switch / uboot_apply / uboot_undo / flash_copy_start / flash_upgrade_start / flash_start / flash_layout_start / flash_test_start' ],
			[ 'rpc-sys .*upgrade_start', 'rpc-sys upgrade_start (a sysupgrade)' ]
		]
	},
	identity: {
		what: 'what the module answers the operator about its own identity (ONU data, software image, ONU-G, ONU2-G): the operator judges the module by these answers',
		trial: true,
		env: [],
		value: [],
		uci: [],
		item: [ [ 'gpon.@profile.answer', '(2|7|256|257)\\..*', 'an answer row of ME 2, 7, 256 or 257' ] ],
		write: [],
		run: [
			[ 'gpon\\.u_[a-z0-9_]+\\.answer', 'a command naming a custom profile\'s answer list (gpon.u_NAME.answer)' ]
		]
	},
	github: {
		what: 'a public issue and a secret gist posted to GitHub under the owner\'s GitHub login (gh_issue submit, LuCI\'s report form, omng agent issue --submit): it cannot be taken back from the module, only deleted on GitHub',
		trial: false,
		env: [],
		value: [],
		uci: [],
		item: [],
		write: [],
		run: [
			[ 'gh_issue .*submit', 'gh_issue submit (an issue and a gist posted to GitHub)' ],
			[ 'luci\\.gpon .*gh_send', 'luci.gpon gh_send (the same post)' ]
		]
	},
	wipe: {
		what: 'the overlay (every setting, the configuration, the journal of this API and its saved old values): nothing is left to restore from, so no revert can undo it',
		trial: false,
		env: [ 'pp_reset' ],
		value: [],
		uci: [],
		item: [],
		write: [],
		run: [
			[ '(^|[ /])(firstboot|jffs2reset|jffs2mark)( |$)', 'firstboot / jffs2reset / jffs2mark (the overlay erased, now or at the next start)' ],
			[ 'unit_env reset .*--(go|preinit)', 'omng unit_env reset --go / --preinit (the reset to defaults: the overlay erased at the next start, the GPON identity back to the factory serial)' ],
			[ 'unit_env_reset([^_a-z]|$)', 'luci.gpon unit_env_reset (the same reset)' ],
			[ '[ /]mtd .*(write|erase|jffs2write).*rootfs_data', 'mtd write / erase of the overlay partition (rootfs_data)' ],
			[ '(^|[ /])fw_setenv -s', 'fw_setenv -s FILE (any variable: the reset marker pp_reset among them)' ],
			[ 'rpc-sys .*factory', 'rpc-sys factory (the overlay erased)' ]
		]
	},
	chip: {
		what: 'the board\'s own EEPROM chip (on a board whose chip answers the router at A0h and can be written): the six vendor fields written into it; a revert restores the settings, never the chip',
		trial: true,
		env: [],
		value: [],
		uci: [],
		item: [],
		write: [ [ 'sfp_eeprom.default.chip_write', [ 'sfp_eeprom.default.a0_vendor_name', 'sfp_eeprom.default.a0_vendor_oui', 'sfp_eeprom.default.a0_vendor_pn', 'sfp_eeprom.default.a0_vendor_rev', 'sfp_eeprom.default.a0_vendor_sn', 'sfp_eeprom.default.a0_date_code' ], 'sfp_i2c.json', 'sfp_i2c.chip_write.supported', 'the EEPROM monitor writes the set a0_* fields into the board\'s own chip at the commit while chip_write is 1' ] ],
		run: [
			[ '(of=|>[ ]*|tee .*)/proc/driver/sfp_i2c/chip_a0', 'a write into /proc/driver/sfp_i2c/chip_a0 (the chip itself)' ],
			[ 'sfp_eeprom\\.(default|@[a-z_]+\\[0\\])\\.chip_write=1', 'a command setting sfp_eeprom.default.chip_write to 1' ]
		]
	}
};
const OWNER_ONLY = 'omci_agent';
const RUN_KEEP = {
	env: 'every boot loader variable (fw_printenv): the ones the command changed, created or deleted, with their old and new values',
	config: 'every file of /etc/config: the ones the command changed, created or removed (text and mode); the revert announces each file it restores to its package, as a Save does',
	profiles: 'every file of /etc/omci-ng/models (the models installed from profile files): the ones the command changed, created or removed',
	olt_fw: 'the file /etc/omci-ng/olt_fw.state (the OLT software-image pretence): changed, created or removed',
	boot: 'every link of /etc/rc.d (which services start at boot: /etc/init.d/NAME enable / disable, or any other way): the ones the command made, changed or removed'
};
const RUN_UNDO = {
	unit_env_reset: 'a reset to defaults left pending (omng unit_env reset --go: the boot loader settings gained its marker pp_reset): the revert runs omng unit_env reset --cancel, which refuses once the reset has begun',
	assist: 'a fix of the Connection assistant (omci_assist apply ID: the assistant\'s record of applied fixes gained ID): the revert runs omci_assist undo ID'
};
const ASK = {
	goi_config: 'this rewrites the laser calibration, which exists only on this module: a wrong value stops the laser, and only the old value kept by this trial can bring it back',
	uboot: 'this rewrites the boot loader itself: if the write fails or the new one does not start, the module never starts again until someone connects a serial cable to it',
	slot: 'this changes which firmware the module starts, or whether it starts one at all: if that firmware does not start, nothing can undo it without a serial cable',
	wipe: 'this erases every setting of the module, with the saved old values that undo every other change: nothing can be restored afterwards',
	identity: 'this makes the module answer the operator differently about what device it is: the operator may then treat it as another device, refuse it or restart its set-up until the trial reverts',
	accepted: 'the module has already re-registered with the operator several times today: each time cuts the connection for a moment, and a line that keeps doing it can look faulty to the operator',
	refused: 'the operator has already refused this module more than once today, and some operators block a line after three refused attempts until a technician unblocks it',
	chip: 'this writes the module\'s own EEPROM chip. Taking the setting back does not take the chip back: what the chip held before the first write is kept in /etc/omci-ng/chip_a0.original',
	cooldown: 'the operator has not finished with the last re-registration yet, and coming back before it has can make it hold the line for several more minutes'
};
// </door table>
const ENV_CRED = { 'env:nSerial': 'credential', 'env:nPassword': 'credential', 'env:omci_loid': 'credential',
	'env:omci_lpwd': 'credential', 'env:goi_config': 'line', 'env:sfp_a2_info': 'line' };
// c.judge and c.credential from the option's facts f (a uci change: key_facts' answer). FAIL CLOSED (R5, the second reader's R-2):
// an option whose facts were not read is a CREDENTIAL here — plan() refuses such a try before anything is recorded, and nothing
// that reaches this without facts is ever shown with its value (shown()). A custom profile's whole section (c.section, type
// profile: section_plan) holds no credential row (the option table's credentials are gpon.onu's: CRED_KEYS)
function classify(c, f) {
	if (c.kind == 'uci' && c.section) {
		c.judge = 'line';
		c.credential = false;
	}
	else if (c.kind == 'uci') {
		c.judge = f ? (f.judge ?? 'line') : 'credential';
		c.credential = !f || !!(f.secret || f.judge == 'credential');
	}
	else if (c.kind == 'env') {
		c.judge = ENV_CRED[c.target] ?? 'line';
		c.credential = ENV_CRED[c.target] != null;
	}
	else {
		c.judge = 'line';
		c.credential = false;
	}
}
// what the OLT SEES: an option omcid re-registers for, or a credential the OLT reads (counted as an attempt)
function rereg(c) {
	return c.effect == 'reregister' || c.judge == 'credential';
}
// services a trial may not stop: the timer's own (a trial would take its revert with it)
const NO_STOP = { omci_agent: true };

// <generated verbs: written from the agent reference's source — do not edit>
// each write verb's options for opts_parse: flags (no value), values (one value), accept (the doors --accept-one-way=DOOR names)
const OPTS = {
	try: { accept: [ 'goi_config', 'identity', 'chip' ], flags: [ 'dry-run', 'bounded', 'wait', 'permanent', 'keep-if-held', 'across-reboot', 'i-understand' ], values: [ 'revert-after', 'heartbeat', 'join', 'note' ] },
	confirm: { accept: [  ], flags: [  ], values: [  ] },
	revert: { accept: [  ], flags: [ 'force', 'i-understand' ], values: [ 'why' ] },
	extend: { accept: [  ], flags: [  ], values: [ 'by' ] },
	do: { accept: [  ], flags: [ 'i-understand' ], values: [ 'why' ] },
	run: { accept: [ 'goi_config', 'uboot', 'slot', 'wipe', 'identity', 'github', 'chip' ], flags: [  ], values: [ 'why', 'timeout' ] },
	close: { accept: [  ], flags: [  ], values: [ 'why', 'trigger' ] },
	collect: { accept: [  ], flags: [  ], values: [  ] },
	doc: { accept: [  ], flags: [  ], values: [  ] },
};
// each write verb's reply members (its `out` line + the envelope ok code error rc; a nested object's / list item's members):
// reply() refuses to answer with a member this table lacks (rc 6 internal) — the reference documents every member
const OUT = {
	try: { ask: true, attempts_24h: true, changes: [ 'also', 'class', 'door', 'effect', 'from', 'note', 'olt_visible', 'owner', 'target', 'to' ], costs: [ 'counted', 'host_link', 'reregistrations', 'verdict', 'why' ], diff: true, effects: true, errors: true, id: true, limit: true, needs: true, needs_reboot: true, olt_before: true, preview: [ 'base', 'cells', 'changes', 'checks', 'detail', 'error', 'grade', 'label', 'name', 'overrides', 'plan', 'same', 'suggest' ], retry_in_s: true, revert_costs: true, trial: [ 'across_reboot', 'archive', 'bounded', 'collect_in_s', 'heartbeat_s', 'keep_if_held', 'revert_in_s' ], verdict: [ 'archive', 'archive_bytes', 'collection', 'differs', 'line', 'reverted_at_s', 'settings_equal' ], warning: true },
	confirm: { id: true, olt: [ 'after', 'before', 'says' ] },
	revert: { attempts_24h: true, failed: [ 'target', 'why' ], id: true, kept: [ 'target', 'why' ], limit: true, olt: [ 'after', 'before', 'says' ], restarted: true, restored: [ 'from', 'target', 'to', 'why' ], retry_in_s: true, verdict: [ 'archive', 'archive_bytes', 'collection', 'differs', 'line', 'reverted_at_s', 'settings_equal' ] },
	extend: { id: true, revert_in_s: true, warning: true },
	do: { action: true, attempts_24h: true, id: true, limit: true, retry_in_s: true, warning: true },
	run: { doors: true, duration_ms: true, exit: true, id: true, needs: true, revertible: true, saved: true, stderr_tail: true, stdout_tail: true, warning: true },
	close: { attempts_24h: true, failed: [ 'target', 'why' ], id: true, kept: [ 'target', 'why' ], limit: true, olt: [ 'after', 'before', 'says' ], restarted: true, restored: [ 'from', 'target', 'to', 'why' ], retry_in_s: true, verdict: [ 'archive', 'archive_bytes', 'collection', 'differs', 'line', 'reverted_at_s', 'settings_equal' ] },
	collect: { bytes: true, id: true },
	doc: {  },
};
// every identity option (PROFILE_FIELDS' label, model, family and change homes = gpon_keys.h GK_OLT): what a dry run's
// preview hands omcid's profile_resolve
const PROFILE_KEYS = [ 'gpon.onu.vendor_id', 'gpon.onu.equipment_id', 'gpon.onu.ont_version', 'gpon.onu.omcid_version', 'gpon.onu.omcid_version2', 'gpon.onu.omcc_version', 'gpon.onu.mib_file', 'gpon.onu.uni_type', 'gpon.onu.veip_layout', 'gpon.onu.pon_slot', 'gpon.onu.ip_hosts', 'gpon.onu.persona' ];
// the options the owner alone changes (gpon_keys.h GK_OWNER) outside OWNER_ONLY's configuration -> the sentence try
// and run answer with (a run is refused when it names the option's last word)
const OWNER_KEYS = {
	'pon_watch.main.collect_personal': 'pon_watch.main.collect_personal: the owner\'s (try refuses it, rc 6): the owner\'s consent, on the PON Logger page — an agent never changes it; read it with get uci:pon_watch.main.collect_personal',
};
// the option table's credential rows (judge credential): a run masks their values, as found before or after its
// command, in the command line it stores
const CRED_KEYS = [ 'gpon.onu.nSerial', 'gpon.onu.omci_loid', 'gpon.onu.omci_lpwd', 'gpon.onu.ploam_password' ];
// </generated verbs>

const A = {
	dir: ROOT + '/etc/omci-ng/agent',
	open: ROOT + '/etc/omci-ng/agent/open.json',
	hist: ROOT + '/etc/omci-ng/agent/history.jsonl',
	hist1: ROOT + '/etc/omci-ng/agent/history.1.jsonl',
	old: ROOT + '/etc/omci-ng/agent/old',
	seq: ROOT + '/etc/omci-ng/agent/seq',
	// a bounded trial's evidence (the archive and its verdict line; the owner's private data: 0700 / 0600, read by
	// no export — the logger packs its own tree and two named /etc/omci-ng files only) and its collector's pid file (RAM)
	evidence: ROOT + '/etc/omci-ng/agent/evidence',
	collect_pid: ROOT + '/var/run/omci-ng/agent.collect.pid',
	run: ROOT + '/var/run/omci-ng',
	doc: ROOT + '/var/run/omci-ng/agent.json',
	verdict: ROOT + '/var/run/omci-ng/agent.verdict',
	init: ROOT + '/etc/init.d/omci_agent',
	uptime: ROOT + '/proc/uptime',
	boot_id: ROOT + '/proc/sys/kernel/random/boot_id',
	monitor: ROOT + '/var/run/omci-ng/monitor.json',
	omcid_doc: ROOT + '/var/run/omci-ng/omcid.json',
	tv_doc: ROOT + '/var/run/omci-ng/tv.json',
	olt_fw_state: '/etc/omci-ng/olt_fw.state',
	profiles_rel: '/etc/omci-ng/models',
	proc: ROOT + '/proc',
	config_onu: ROOT + '/usr/sbin/config_onu',
	fw_setenv: ROOT + '/usr/sbin/fw_setenv',
	// the models installed from profile files (omcid reads /etc/omci-ng/models/x_NAME.json beside the shipped library),
	// installed and removed ONLY by the one installer, `omng profile` (OMNG_AGENT_PROFILE: a test's stand-in for `omng profile`)
	profiles: ROOT + '/etc/omci-ng/models',
	profile: getenv('OMNG_AGENT_PROFILE'),
	omcid: getenv('OMNG_AGENT_OMCID') ?? (ROOT + '/usr/sbin/omcid'),
	// RUN_UNDO's two programs (the undo a run's revert runs): the assistant, and `omng unit_env` (OMNG_AGENT_UNIT_ENV: a test's
	// stand-in — a sandbox must never reach the real env writer)
	assist: ROOT + '/usr/bin/omci_assist',
	unit_env: getenv('OMNG_AGENT_UNIT_ENV') ? [ getenv('OMNG_AGENT_UNIT_ENV') ] : [ SELF, 'unit_env' ],
	reboot_unit: getenv('OMNG_AGENT_REBOOT') ?? SELF
};

const TEST_STOP = getenv('OMNG_AGENT_TEST_STOP');
function test_stop(point) {
	if (TEST_STOP != null && TEST_STOP == point)
		exit(99);
}

// ---------------------------------------------------------------------------------------------- the assistant's rails
let F = null, D = null, P = null;
function rails() {
	if (!F) {
		F = loadfile(ALIB + '/fixes.uc')();
		D = F.D;
		P = D.paths(ROOT);
	}
	return F;
}

// ---------------------------------------------------------------------------------------------- small helpers
function q(s) {
	return "'" + replace('' + s, "'", "'\\''") + "'";
}

function sh(cmd, secs) {
	const p = fs.popen(sprintf('timeout %d sh -c %s', secs ?? 30, q(cmd)), 'r');
	if (!p)
		return { rc: -1, out: '' };
	const out = p.read('all') ?? '';
	return { rc: p.close(), out: out };
}

function argv_cmd(words) {
	return join(' ', map(words, q));
}

function readjson(path) {
	const t = fs.readfile(path);
	if (t == null)
		return null;
	try { return json(t); } catch (e) { return null; }
}

function mkdir_p(path, mode) {
	let cur = '';
	for (let part in split(path, '/')) {
		if (part == '') continue;
		cur += '/' + part;
		if (!fs.stat(cur))
			fs.mkdir(cur, mode ?? 0755);
	}
	return fs.stat(path) != null;
}

// path replaced by text WHOLE, or left as it was (false: the caller's to say). The close is part of the write: a short text is
// still in the stream's buffer, so on a full flash f.write answers its length and the close is what fails
function write_atomic(path, text, mode) {
	const tmp = sprintf('%s.tmp.%d', path, time());
	const f = fs.open(tmp, 'w');
	if (!f)
		return false;
	fs.chmod(tmp, mode ?? 0600);
	const n = f.write(text), closed = f.close();
	if (n != length(text) || !closed || !fs.rename(tmp, path)) {
		fs.unlink(tmp);
		return false;
	}
	return true;
}

function jwrite(path, obj) {
	return mkdir_p(A.dir, 0700) && write_atomic(path, sprintf('%J\n', obj), 0600);
}

function uptime_ms() {
	const m = match(fs.readfile(A.uptime) ?? '', /^([0-9]+)(\.([0-9]+))?/);
	if (!m)
		return null;
	const frac = substr((m[3] ?? '') + '000', 0, 3);
	return int(m[1]) * 1000 + int(frac);
}

function boot_id() {
	return trim(fs.readfile(A.boot_id) ?? '');
}

function logline(msg) {
	if (fs.stat(ROOT + '/usr/bin/logger'))
		sh(sprintf('%s -t omng_agent %s', q(ROOT + '/usr/bin/logger'), q(msg)), 5);
}

function conf(opt, def) {
	const uci = require('uci');
	const c = uci.cursor(ROOT + '/etc/config', ROOT + '/tmp/.uci');
	const v = c.get('omci_agent', 'main', opt);
	return (v == null) ? def : v;
}

// a value of change c shown in history / agent.json: a credential never (c.credential: classify); a list as its JSON text
function shown(c, v) {
	if (v == null)
		return null;
	if (c.credential)
		return '(hidden)';
	const t = (type(v) == 'array' || type(v) == 'object') ? sprintf('%J', v) : '' + v;
	// a file's text (it may hold a credential: /etc/config/gpon) and any long value: its size only
	if (substr('' + c.target, 0, 5) == 'file:' || length(t) > 120)
		return sprintf('(%d bytes)', length(t));
	return t;
}

function omcid_pid() {
	for (let e in (fs.lsdir(A.proc) ?? [])) {
		if (!match(e, /^[0-9]+$/)) continue;
		if (trim(fs.readfile(A.proc + '/' + e + '/comm') ?? '') == 'omcid')
			return int(e);
	}
	return null;
}

// the line and omcid at the apply (the timer's "before")
function snapshot() {
	rails();
	const line = F.line_state(P);                       // (the attempt rule's own reading of the line: fixes.uc)
	const om = readjson(A.omcid_doc);
	const opid = omcid_pid();
	const ploam = line.ploam, los = line.los;
	const res = (type(om) == 'object' && om.pid == opid && type(om.omcid) == 'object' && type(om.omcid.mib_state) == 'object' &&
		type(om.omcid.mib_state.resets) == 'object') ? om.omcid.mib_state.resets.olt : null;
	return { ploam: ploam, los: los, omcid_running: opid != null, omcid_pid: opid, resets_olt: res };
}

// does TV reach the router now — the running omcid's tv.json (its services[].traffic: the
// router's LAN port's multicast frames; counters read every 60 s, every 10 s while LuCI watches). base = the apply's reading (the
// journal's before.tv): the frames since it are the after side's. -> { reached_router (true | false | null: not known),
// to_router_packets, to_router_pps, read_s, channels, since_apply (frames since base, null without one) }
function tv_reading(base) {
	const tv_int = (v) => (type(v) == 'int') ? v : null;
	const d = readjson(A.tv_doc), pid = omcid_pid();
	const out = { reached_router: null, to_router_packets: null, to_router_pps: null, read_s: null, channels: null, since_apply: null };
	if (type(d) != 'object' || pid == null || d.pid != pid)
		return out;
	for (let s in (type(d.services) == 'array') ? d.services : []) {
		const t = (type(s) == 'object') ? s.traffic : null;
		if (type(t) == 'object' && type(t.to_router_packets) == 'int') {
			out.to_router_packets = t.to_router_packets;
			out.to_router_pps = tv_int(t.to_router_pps);
			out.read_s = tv_int(t.read_s);
			break;
		}
	}
	if (type(d.watching) == 'object')
		out.channels = tv_int(d.watching.channels);
	if (type(base) == 'object' && type(base.to_router_packets) == 'int' && out.to_router_packets != null &&
	    out.to_router_packets >= base.to_router_packets)
		out.since_apply = out.to_router_packets - base.to_router_packets;
	if (out.since_apply != null && (out.read_s == null || base.read_s == null || out.read_s > base.read_s))
		out.reached_router = out.since_apply > 0;
	else if (base == null && out.to_router_pps != null)
		out.reached_router = out.to_router_pps > 0;
	return out;
}

// what a trial of these changes will cost, said BEFORE it is made (dry run and apply): the re-registrations the OLT will see
// (the apply, and the automatic revert unless confirmed), whether they count against the daily limit now, and whether the line
// can give the trial a verdict at all (held needs O5; better needs the line to reach O5 — not possible without light)
function costs_of(changes, line, permanent) {
	const rr = length(filter(changes, rereg)) > 0;
	const sees = F.olt_sees(line);                      // THE attempt rule (fixes.uc), shared with the assistant
	const why = [];
	let verdict = 'possible';
	if (line.ploam == null) {
		verdict = 'unknown';
		push(why, 'the line state cannot be read (the monitor is not running)');
	}
	else if (line.ploam != 5 && line.los === true) {
		verdict = 'not-possible';
		push(why, 'no light reaches the module: the line cannot reach O5 during the trial, so the trial ends undecided');
	}
	if (rr)
		push(why, sees ? sprintf('the OLT sees the re-registration: it counts under the attempt limits, help safety (%s)', permanent ?
			'the apply' : 'the apply, and the automatic revert unless you confirm') :
			'the line is in O1: the OLT cannot see a re-registration now, so none counts under the attempt limits');
	if (length(filter(changes, (c) => c.judge == 'tv')))
		push(why, 'a TV delivery change is judged by TV reaching the router (TV frames at its port, doc:tv): held or better only once ' +
			'TV reached the router after the change, so keep a channel playing during the trial; TV that stops while the router still ' +
			'holds a channel reverts it');
	const host = length(filter(changes, (c) => c.judge == 'host')) > 0;
	if (host)
		push(why, 'a change of the link to the router: the module takes the lane down and brings the new one up, and cannot be ' +
			'reached from the router until the router runs the same speed. No verdict keeps it (the line says nothing of it): ' +
			(permanent ? 'a permanent change is not taken back by the module' : 'confirm it once you reach the module over the new ' +
			'link, else it reverts by itself at its deadline'));
	return { reregistrations: rr ? (permanent ? 1 : 2) : 0, counted: rr && sees, verdict: verdict, host_link: host, why: why };
}

function fingerprint() {
	const r = sh(argv_cmd([ SELF, 'agent', 'fingerprint' ]), 20);
	let d = null;
	try { d = json(trim(r.out)); } catch (e) { d = null; }
	return (type(d) == 'object') ? d : { salt: null, uid: null };
}

// ---------------------------------------------------------------------------------------------- replies
let JSON_OUT = false;
let AT_EXIT = [];
let HELD = false;                 // the shared lock is ours (locked()): every exit below gives it back first
let VERB = null;                  // the verb this process runs (main): the reply's members are checked against OUT[VERB]

const ENVELOPE = { ok: true, code: true, error: true, rc: true };
function undocumented(res) {
	const spec = OUT[VERB];
	const bad = [];
	if (spec == null)
		return bad;
	for (let k in keys(res)) {
		if (ENVELOPE[k])
			continue;
		if (!exists(spec, k)) {
			push(bad, k);
			continue;
		}
		const sub = spec[k];
		if (type(sub) != 'array')
			continue;
		const items = (type(res[k]) == 'array') ? res[k] : (type(res[k]) == 'object') ? [ res[k] ] : [];
		for (let it in items)
			if (type(it) == 'object')
				for (let m in keys(it))
					if (index(sub, m) < 0 && index(bad, k + '.' + m) < 0)
						push(bad, k + '.' + m);
	}
	return bad;
}

// a reply as text (reply(); a bounded trial's --wait prints its apply with it before it waits)
function say(res) {
	if (!res.ok)
		warn('omng agent: ' + res.error + '\n');
	else {
		let s = sprintf('%s%s', res.code, res.id ? ' ' + res.id : '');
		if (res.trial && res.trial.bounded)
			s += sprintf(' (a bounded trial: it reverts by itself in %d s, always; its evidence is collected from %d s on into %s)',
				res.trial.revert_in_s, res.trial.collect_in_s, res.trial.archive);
		else if (res.trial && res.trial.revert_in_s != null)
			s += sprintf(' (reverts by itself in %d s unless you confirm it)', res.trial.revert_in_s);
		print(s + '\n');
		for (let c in (res.changes ?? [])) {
			print(sprintf('  %s: %s -> %s%s%s\n', c.target, c.from ?? '(absent)', c.to ?? '(absent)',
				c['class'] ? '  [' + c['class'] + (c.effect ? ': ' + c.effect : '') + ']' : c.effect ? '  [' + c.effect + ']' : '',
				c.why ? '  (' + c.why + ')' : ''));
			if (c.note)
				print('    ' + c.note + '\n');
			for (let a in (c.also ?? []))
				print('    also: ' + a + '\n');
		}
		for (let c in (res.kept ?? []))
			print(sprintf('  kept %s: %s\n', c.target, c.why));
		if (res.olt && res.olt.says)
			print('the OLT: ' + res.olt.says + '\n');
		if (res.warning)
			print('warning: ' + res.warning + '\n');
		if (res.stdout_tail != null)
			print(res.stdout_tail);
		if (type(res.verdict) == 'object')
			print(res.verdict.line + '\n');
	}
}

function reply(rc, res) {
	for (let fn in AT_EXIT)
		fn();
	AT_EXIT = [];
	if (HELD) {
		F.unlock(P);
		HELD = false;
	}
	if (getenv('OMNG_AGENT_STRICT_REPLY') == '1') {
		const bad = undocumented(res);
		if (length(bad)) {
			res = { ok: false, code: 'internal', error: sprintf('the %s reply has members its reference does not document: %s', VERB,
				join(', ', bad)) };
			rc = 6;
		}
	}
	res.rc = rc;
	if (JSON_OUT)
		print(sprintf('%J\n', res));
	else
		say(res);
	if (!res.ok && JSON_OUT)
		warn('omng agent: ' + res.error + '\n');
	exit(rc);
}


// two warnings in one sentence (either may be null)
function join_warn(a, b) {
	return (a && b) ? a + '; ' + b : (a ?? b);
}

function refuse(rc, code, error, extra) {
	const r = { ok: false, code: code, error: error };
	for (let k in (extra ?? {})) r[k] = extra[k];
	reply(rc, r);
}

// ---------------------------------------------------------------------------------------------- the options
function opts_parse(args, spec) {
	const o = { words: [], accept: {} };
	for (let i = 0; i < length(args); i++) {
		const a = args[i];
		if (a == '--json') { JSON_OUT = true; continue; }
		if (a == '--') { o.rest = slice(args, i + 1); break; }
		const m = match(a, /^--accept-one-way=([a-z_]+(,[a-z_]+)*)$/);
		if (m && length(spec.accept)) {
			for (let d in split(m[1], ',')) {
				if (index(spec.accept, d) < 0)
					refuse(2, 'usage', sprintf('unknown door "%s" here (%s)', d, join(', ', spec.accept)));
				o.accept[d] = true;
			}
			continue;
		}
		if (substr(a, 0, 2) == '--') {
			const name = substr(a, 2);
			if (spec.flags && index(spec.flags, name) >= 0) { o[replace(name, /-/g, '_')] = true; continue; }
			if (spec.values && index(spec.values, name) >= 0) {
				if (i + 1 >= length(args))
					refuse(2, 'usage', sprintf('%s needs a value', a));
				o[replace(name, /-/g, '_')] = args[++i];
				continue;
			}
			refuse(2, 'usage', sprintf('unknown option %s', a));
		}
		push(o.words, a);
	}
	return o;
}

function secs(v, name, max) {
	if (v == null)
		return null;
	if (!match(v, /^[0-9]{1,6}$/) || +v < 1 || +v > max)
		refuse(2, 'usage', sprintf('%s takes 1-%d seconds, not %s', name, max, v));
	return +v;
}

// ---------------------------------------------------------------------------------------------- the journal
function next_id() {
	let n = int(trim(fs.readfile(A.seq) ?? '0')) + 1;
	// (a counter a full flash kept from being written: never the id of a record that is still there to be reverted)
	while (fs.stat(A.old + '/E' + n + '.json'))
		n++;
	mkdir_p(A.dir, 0700);
	write_atomic(A.seq, sprintf('%d\n', n), 0600);
	return 'E' + n;
}

function history_lines() {
	const out = [];
	for (let p in [ A.hist1, A.hist ])
		for (let l in split(fs.readfile(p) ?? '', '\n')) {
			if (l == '') continue;
			try { push(out, json(l)); } catch (e) { }
		}
	return out;
}

function history_append(entry) {
	mkdir_p(A.dir, 0700);
	let cur = fs.readfile(A.hist) ?? '';
	const line = sprintf('%J\n', entry);
	// (the older half set aside, or kept where it is when that cannot be written: no line is dropped for the room of a new one)
	if (length(cur) + length(line) > HISTORY_MAX && write_atomic(A.hist1, cur, 0600))
		cur = '';
	return write_atomic(A.hist, cur + line, 0600);
}

const HISTORY_ARGV_OLD = '(not kept: this command line was recorded without its passwords hidden)';
function history_clean_once() {
	const mark = A.dir + '/history.masked';
	if (fs.stat(mark) || !fs.stat(A.dir))
		return;
	for (let p in [ A.hist1, A.hist ]) {
		const t = fs.readfile(p);
		if (t == null)
			continue;
		let out = '';
		for (let l in split(t, '\n')) {
			if (l == '') continue;
			let h = null;
			try { h = json(l); } catch (e) { h = null; }
			if (type(h) != 'object')
				continue;
			if (h.kind == 'run' && h.argv != null)
				h.argv = HISTORY_ARGV_OLD;
			out += sprintf('%J\n', h);
		}
		if (out != t && !write_atomic(p, out, 0600))
			return;                             // (not marked: the next boot tries again)
	}
	write_atomic(mark, '1\n', 0600);
}

// what a change looks like in history / agent.json (no credential value)
function change_view(c, outcome) {
	const v = { target: c.target, kind: c.kind, effect: c.effect, credential: !!c.credential, old: shown(c, c.old),
		new: shown(c, c.new) };
	if (c.door)
		v.door = c.door;
	if (outcome)
		v.outcome = outcome;
	return v;
}

function api_value(target, v) {
	if (v == null)
		return null;
	const t = (type(v) == 'array' || type(v) == 'object') ? sprintf('%J', v) : '' + v;
	if (substr('' + target, 0, 5) == 'file:' || length(t) > 1024)
		return sprintf('(%d bytes)', length(t));
	return t;
}

function class_of(c) {
	if (c.effect == 'next_boot' || c.effect == 'uboot')
		return 'reboot';
	if (c.olt_visible)
		return 're-registration';
	if (c.effect == 'live')
		return 'live';
	if (c.effect == 'action')
		return 'action';
	if (c.effect == 'none' || c.effect == 'ui')
		return 'none';
	return 'unknown';
}

function view_of(c) {
	return { target: c.target, from: api_value(c.target, c.old), to: api_value(c.target, c.new), effect: c.effect ?? null,
		class: class_of(c), owner: c.owner ?? null, olt_visible: !!c.olt_visible, door: c.door ?? null, note: c.note ?? null,
		also: c.also ?? null };
}

// the dry run's diff: one line per change, old -> new and its class; effects = the targets of each class
function diff_of(view) {
	return map(view, (v) => sprintf('%s: %s -> %s [%s]', v.target, v.from ?? '(absent)', v.to ?? '(absent)', v['class']));
}
function effects_of(view) {
	const e = {};
	for (let v in view) {
		if (!e[v['class']]) e[v['class']] = [];
		push(e[v['class']], v.target);
	}
	return e;
}

function final_verdict(e) {
	if (e.kind == 'run')
		return null;                                    // (a command is no trial: the timer never judged it)
	const chs = e.changes ?? [];
	if (length(chs) && !length(filter(chs, (c) => c.effect != 'none')))
		return 'no-effect';
	const v = trim(fs.readfile(A.verdict) ?? '');
	return (v == '' || v == 'pending') ? 'undecided' : (v == 'settling') ? 'too-short' : v;
}

// this boot's id, as history and the events name it (8 characters)
function boot8() {
	return substr(boot_id(), 0, 8);
}

function entry_of(e, outcome, why, extra) {
	const h = { id: e.id, kind: e.kind ?? 'experiment', by: e.by, note: e.note, started_s: e.started_s, closed_s: time(),
		started_up_ms: e.started_up_ms, started_boot: e.started_boot, closed_up_ms: uptime_ms(), closed_boot: boot8(),
		boot: substr(e.boot ?? '', 0, 8), outcome: outcome, verdict: final_verdict(e), why: why,
		revertible: outcome == 'kept', changes: map(e.changes ?? [], (c) => change_view(c, c.outcome)), joins: e.joins };
	for (let k in (extra ?? {})) h[k] = extra[k];
	return h;
}

function prune_old(keep) {
	const files = filter(fs.lsdir(A.old) ?? [], (f) => match(f, /^E[0-9]+\.json$/));
	sort(files, (a, b) => int(substr(a, 1)) - int(substr(b, 1)));
	let used = 0;
	for (let f in (fs.lsdir(A.old) ?? []))
		used += (fs.stat(A.old + '/' + f) ?? { size: 0 }).size;
	for (let f in files) {
		if (used <= OLD_MAX) break;
		if (f == keep + '.json')
			continue;
		const e = readjson(A.old + '/' + f);
		if (type(e) == 'object' && length(filter(e.changes ?? [], (c) => c.target == 'env:goi_config')))
			continue;
		used -= (fs.stat(A.old + '/' + f) ?? { size: 0 }).size;
		fs.unlink(A.old + '/' + f);
	}
}

// ---------------------------------------------------------------------------------------------- the timer
// start: the service (its instances: the timer while a trial is open, the idle switch-off); stop: the TIMER instance only —
// a bare `stop` would end the idle switch-off too
function timer(action) {
	if (fs.stat(A.init))
		sh(argv_cmd((action == 'stop') ? [ A.init, 'stop', 'timer' ] : [ A.init, action ]), 30);
}

function doc_change(c) {
	return { target: '' + (c.target ?? ''), kind: '' + (c.kind ?? ''), effect: c.effect ?? null, credential: !!c.credential,
		old: (c.old == null) ? null : '' + c.old, new: (c.new == null) ? null : '' + c.new, text: (c.text == null) ? null : '' + c.text,
		door: c.door ?? null, outcome: c.outcome ?? null };
}

function str_or_null(v) {
	return (v == null) ? null : '' + v;
}

function int_or_null(v) {
	return (type(v) == 'int') ? v : null;
}

// a history line's OLT report as agent.json holds it: the sentence and each side's counts (tool agent, history[].olt)
function doc_olt_side(x) {
	if (type(x) != 'object')
		return null;
	const n = {};
	for (let k in [ 'window_s', 'mib_resets', 'mib_uploads', 'writes', 'answers', 'refused', 'ploam', 'internet_services', 'delivered' ])
		n[k] = int_or_null(x[k]);
	n.provisioned = (type(x.provisioned) == 'bool') ? x.provisioned : null;
	return n;
}
function doc_olt(o) {
	if (type(o) != 'object')
		return null;
	return { says: str_or_null(o.says), before: doc_olt_side(o.before), after: doc_olt_side(o.after) };
}

function render_doc() {
	const o = readjson(A.open);
	const now = uptime_ms();
	let open = null;
	if (type(o) == 'object') {
		const same_boot = o.boot == boot_id();
		open = { id: '' + o.id, state: '' + o.state, by: str_or_null(o.by), note: str_or_null(o.note), started_s: int_or_null(o.started_s),
			revert_in_s: (same_boot && type(o.deadline_up_ms) == 'int' && now != null) ? max(0, int((o.deadline_up_ms - now + 999) / 1000)) : null,
			verdict: trim(fs.readfile(A.verdict) ?? '') || 'pending',
			changes: map(o.changes ?? [], (c) => doc_change(change_view(c))) };
	}
	let hist = [];
	for (let h in history_lines()) {
		if (type(h) != 'object') continue;
		const changes = map(h.changes ?? [], (c) => doc_change({ ...c }));
		push(hist, { id: str_or_null(h.id), kind: str_or_null(h.kind), by: str_or_null(h.by), by_close: str_or_null(h.by_close),
			note: str_or_null(h.note), started_s: int_or_null(h.started_s), closed_s: int_or_null(h.closed_s),
			outcome: str_or_null(h.outcome), verdict: str_or_null(h.verdict), why: str_or_null(h.why), revertible: !!h.revertible,
			action: str_or_null(h.action), rc: int_or_null(h.rc), argv: str_or_null(h.argv), changes: changes, olt: doc_olt(h.olt) });
	}
	const kept = length(filter(fs.lsdir(A.old) ?? [], (f) => match(f, /^E[0-9]+\.json$/)));
	const up = (now != null) ? int(now / 1000) : 0;
	const pid = int(split(trim(fs.readfile('/proc/self/stat') ?? '1'), ' ')[0] ?? '1');
	const doc = { schema: 'omci-ng/1', tool: 'agent', version: VERSION, pid: (pid > 0) ? pid : 1,
		agent: { enabled: conf('enabled', '0') == '1', open: open, history: hist, kept: kept }, uptime_s: up, updated_s: up };
	let text = sprintf('%J\n', doc);
	while (length(text) > DOC_MAX && length(hist)) {
		hist = slice(hist, max(1, int(length(hist) / 10)));
		doc.agent.history = hist;
		text = sprintf('%J\n', doc);
	}
	mkdir_p(A.run, 0755);
	write_atomic(A.doc, text, 0644);
}

// ---------------------------------------------------------------------------------------------- changes: parse
function parse_change(s, k) {
	if (substr(s, 0, 8) == 'profile:') {
		const v = substr(s, 8);
		if (substr(v, 0, 1) == '/')
			return { k: k, target: 'profile:' + v, kind: 'profile', src: v };
		// profile:- = the export's TEXT on standard input (the HTTP door's `stdin`, or a pipe over ssh):
		// written to a private file, then exactly what profile:FILE is (stdin_profile)
		if (v == '-')
			return { k: k, target: 'profile:-', kind: 'profile', src: '-' };
		if (!match(v, /^[a-z0-9_]{1,40}$/))
			refuse(2, 'usage', sprintf('"%s": profile:FILE (an absolute path) or profile:NAME (a device of the library: help profile)', s));
		return { k: k, target: 'profile:' + v, kind: 'profile', name: v };
	}
	const i = index(s, '=');
	if (i < 1)
		refuse(2, 'usage', sprintf('"%s" is not a change (TARGET=VALUE, e.g. uci:gpon.onu.omcc_version=160)', s));
	let lhs = substr(s, 0, i), val = substr(s, i + 1), op = 'set';
	const last = substr(lhs, -1);
	if (last == '+' || last == '-') {
		op = (last == '+') ? 'list-add' : 'list-del';
		lhs = substr(lhs, 0, -1);
	}
	const m = match(lhs, /^(uci|env|service):(.+)$/);
	if (!m)
		refuse(2, 'usage', sprintf('"%s": a change targets uci:, env:, service: or profile:', s));
	const c = { k: k, target: lhs, kind: m[1], op: (op == 'set' && val == '') ? 'delete' : op };
	if (c.kind == 'uci') {
		// a CUSTOM PROFILE ITSELF — the section gpon.u_NAME of type profile (the ONT Profile page's New / Delete):
		// uci:gpon.u_NAME=profile makes it (empty: its items are changes of their own), uci:gpon.u_NAME= removes it with every
		// item. Its value is the whole section (section_get); no other section is made or removed by a trial
		const ps = match(m[2], /^gpon\.(u_[a-z0-9_]+)$/);
		if (ps) {
			if (op != 'set' || (val != 'profile' && val != ''))
				refuse(2, 'usage', sprintf('"%s": uci:gpon.u_NAME=profile makes a custom profile, uci:gpon.u_NAME= removes it', s));
			// (the name rule is gpon_keys_table.c gk_profile_section's: u_ + 1 to 22 of a-z 0-9 _)
			if (length(ps[1]) > 24)
				refuse(2, 'usage', sprintf('"%s": a custom profile\'s name is u_ and 1 to 22 of a-z 0-9 _', s));
			c.cfg = 'gpon'; c.sec = ps[1]; c.opt = null; c.section = true;
			c.arg = (val == '') ? null : { '.type': 'profile' };
			return c;
		}
		const u = match(m[2], /^([A-Za-z0-9_-]+)\.([A-Za-z0-9_]+)\.([A-Za-z0-9_]+)$/);
		if (!u)
			refuse(2, 'usage', sprintf('"%s": uci:CONFIG.SECTION.OPTION (named sections); a custom profile itself: ' +
				'uci:gpon.u_NAME=profile or uci:gpon.u_NAME=', lhs));
		c.cfg = u[1]; c.sec = u[2]; c.opt = u[3];
		if (op != 'set' && val == '')
			refuse(2, 'usage', sprintf('"%s": a list change needs a value', s));
		c.arg = val;
	}
	else if (c.kind == 'env') {
		if (!match(m[2], /^[A-Za-z0-9_]{1,64}$/))
			refuse(2, 'usage', sprintf('"%s": not a U-Boot variable name', lhs));
		if (op != 'set')
			refuse(2, 'usage', 'a U-Boot variable is not a list');
		c.name = m[2];
		c.new = (val == '') ? null : val;
	}
	else {
		if (!match(m[2], /^[a-z0-9_.-]{1,40}$/) || (val != 'stopped' && val != 'running'))
			refuse(2, 'usage', sprintf('"%s": service:NAME=stopped or service:NAME=running', s));
		if (NO_STOP[m[2]] && val == 'stopped')
			refuse(6, 'refused', sprintf('%s runs the revert timer itself: a trial may not stop it', m[2]));
		c.name = m[2];
		c.new = val;
		c.op = 'set';
	}
	return c;
}

// ---------------------------------------------------------------------------------------------- changes: read, check
// a custom profile's section as ONE value — { '.type': TYPE, OPTION: value | [ items ], … } in the file's order,
// null when absent (uci's own '.name' / '.anonymous' left out: its place in the file is section_index's)
function section_get(cu, cfg, sec) {
	const a = cu.c.get_all(cfg, sec);
	if (type(a) != 'object')
		return null;
	const v = { '.type': a['.type'] };
	for (let k in keys(a))
		if (substr(k, 0, 1) != '.')
			v[k] = a[k];
	return v;
}
function section_index(cu, cfg, sec) {
	let i = 0, at = null;
	cu.c.foreach(cfg, null, (s) => {
		if (s['.name'] == sec) at = i;
		i++;
	});
	return at;
}

function uci_get(cu, c) {
	return c.section ? section_get(cu, c.cfg, c.sec) : cu.c.get(c.cfg, c.sec, c.opt);
}

function service_of(name) {
	const r = sh(argv_cmd([ A.config_onu, 'service_state', name ]) + ' 2>/dev/null', 30);    // (the answer carries its error)
	let v = null;
	try { v = json(trim(r.out)); } catch (e) { v = null; }
	if (type(v) != 'object')
		return { ok: false, error: 'the service could not be read' };
	if (!v.ok)
		return { ok: false, error: v.error ?? 'the service could not be read' };
	if (type(v.value) != 'object' || v.value.state == null)
		return { ok: false, error: (type(v.value) == 'object' && v.value.note) ? v.value.note : 'procd did not answer' };
	return { ok: true, service: v.value.service ?? name, running: v.value.state == 'running' };
}

function env_read() {
	const vars = {};
	let n = 0;
	const r = sh(argv_cmd([ ROOT + '/usr/sbin/fw_printenv' ]), 20);
	for (let l in split(r.out, '\n')) {
		const i = index(l, '=');
		if (i > 0) {
			vars[substr(l, 0, i)] = substr(l, i + 1);
			n++;
		}
	}
	return { ok: r.rc == 0 && n > 0, vars: vars };
}
const ENV_UNREADABLE = 'the boot loader settings cannot be read (fw_printenv failed)';

// one variable now: { ok, value } (value null = absent, only when ok)
function env_get(name) {
	const e = env_read();
	return { ok: e.ok, value: e.ok ? (e.vars[name] ?? null) : null };
}

// THE BOOT LOADER CHECKER on one env change (config_onu uboot_check: uboot_set's rules, nothing written — co_uboot_cmd.c):
// { judged, findings: [ { level, finding } ], lines }. judged = the checker gave its verdict on this value: rc 0 clean, 1 nothing to
// do, 4 a danger finding, or rc 2 BECAUSE of an error finding. Anything else (a variable outside the U-Boot page's list, an env it
// cannot read, a checker that did not run) is not judged.
function env_check(name, value) {
	const dir = fs.mkdtemp(ROOT + '/tmp/agent_env.XXXXXX');
	if (!dir)
		return { judged: false, findings: [], lines: [] };
	fs.writefile(dir + '/batch', (value == null) ? name + '\n' : name + '=' + value + '\n');
	const r = sh(argv_cmd([ A.config_onu, 'uboot_check', dir + '/batch' ]), 30);
	fs.unlink(dir + '/batch');
	fs.rmdir(dir);
	const lines = filter(split(trim(r.out), '\n'), (l) => l != '');
	const findings = [];
	for (let l in lines) {
		const m = match(l, /^finding ([a-z]+) ([a-z0-9_]+)/);
		if (m)
			push(findings, { level: m[1], finding: m[2] });
	}
	const judged = r.rc == 0 || r.rc == 1 || r.rc == 4 ||
		(r.rc == 2 && length(filter(findings, (f) => f.level == 'error')) > 0);
	return { judged: judged, findings: findings, lines: lines };
}

// THE OPTION FACTS of every uci change (its row of the option table: effect, owner, judge class, credential flag, the stored
// forms of its default, what else it changes) -> { facts: { 'cfg.sec.opt': facts }, unread: [ 'cfg.sec.opt'… ] }.
// read from the option table's own program, `config_onu key_facts` — the printer `omng agent get key:` answers
// with (src/common/gpon_keys_facts.c) — NEVER through the API's door: the journal is the module's own program (the Connection
// assistant's identity fixes and `omng profile import` run their trials through it) and the API's switch closes that door.
// R5 (the second reader's R-2): asked in batches of at most KEY_FACTS_MAX names (config_onu's KF_MAX: one call of 65 names was
// refused whole, and every change of the trial then had no facts); an option a batch did not answer is UNREAD — never "not a
// credential": plan() refuses the whole try by name (fail closed: a credential's value is never recorded unrecognised)
const KEY_FACTS_MAX = 64;
function key_facts(targets) {
	const want = uniq(map(filter(targets, (c) => c.kind == 'uci' && !c.section), (c) => c.cfg + '.' + c.sec + '.' + c.opt));
	const out = { facts: {}, unread: [] };
	for (let i = 0; i < length(want); i += KEY_FACTS_MAX) {
		const batch = slice(want, i, i + KEY_FACTS_MAX);
		const r = sh(argv_cmd([ A.config_onu, 'key_facts', ...batch ]) + ' 2>/dev/null', 30);
		let d = null;
		try { d = json(trim(r.out)); } catch (e) { d = null; }
		for (let k in batch)
			if (r.rc == 0 && type(d) == 'object' && type(d[k]) == 'object')
				out.facts[k] = d[k];
			else
				push(out.unread, k);
	}
	return out;
}
// the refusal of a try whose facts are unread: the names (the first ten, then how many more)
function unread_refusal(names) {
	const n = length(names);
	return sprintf('the option table could not be read for %s%s: nothing was changed', join(', ', slice(names, 0, 10)),
		(n > 10) ? sprintf(' and %d more', n - 10) : '');
}

// ---------------------------------------------------------------------------------------------- the door table's readers
// ONE classifier (the door table at the top): try's plan, its dry run and run's scan call these, nothing else decides a door.
let ENV_ALL = null;
// the env, read once per call (the boot scripts are followed in the module's own settings): env_read's { ok, vars }
function env_all() {
	if (ENV_ALL == null)
		ENV_ALL = env_read();
	return ENV_ALL;
}

// every regular file under the directory rel now (one level): { PATH: { text, mode } } — /etc/config, /etc/omci-ng/models
function dir_read(rel) {
	const out = {};
	for (let f in (fs.lsdir(ROOT + rel) ?? [])) {
		const p = rel + '/' + f, st = fs.stat(ROOT + p);
		if (st && st.type == 'file')
			out[p] = { text: fs.readfile(ROOT + p), mode: st.mode };
	}
	return out;
}

// one file now (absent: none): { PATH: { text, mode } }
function file_read(rel) {
	const st = fs.stat(ROOT + rel), out = {};
	if (st && st.type == 'file')
		out[rel] = { text: fs.readfile(ROOT + rel), mode: st.mode };
	return out;
}

// every symbolic link under the directory rel now (one level): { PATH: TARGET } — /etc/rc.d (procd's S<NN>NAME / K<NN>NAME links)
function links_read(rel) {
	const out = {};
	for (let f in (fs.lsdir(ROOT + rel) ?? [])) {
		const p = rel + '/' + f, st = fs.lstat(ROOT + p);
		if (st && st.type == 'link')
			out[p] = fs.readlink(ROOT + p);
	}
	return out;
}

// THE RAIL's reader: one RUN_KEEP class now -> { ok, v } (v: { KEY: value }; ok false only for an env that cannot be read)
function keep_read(cls) {
	if (cls == 'env') {
		const x = env_read();
		return { ok: x.ok, v: x.vars };
	}
	if (cls == 'config') return { ok: true, v: dir_read('/etc/config') };
	if (cls == 'profiles') return { ok: true, v: dir_read(A.profiles_rel) };
	if (cls == 'olt_fw') return { ok: true, v: file_read(A.olt_fw_state) };
	return { ok: true, v: links_read('/etc/rc.d') };                   // (boot)
}

// what one class's state before (b) and after (a) says the command changed: changes as a trial's (old, new; the revert's
// changed-since rule then applies)
function keep_diff(cls, b, a) {
	const out = [];
	for (let k in sort(uniq([ ...keys(b), ...keys(a) ]))) {
		if (cls == 'env') {
			if (b[k] != a[k])
				push(out, { target: 'env:' + k, kind: 'env', name: k, op: 'set', old: b[k], new: a[k], effect: 'uboot' });
		}
		else if (cls == 'boot') {
			if (b[k] != a[k])
				push(out, { target: 'link:' + k, kind: 'link', path: k, old: b[k], new: a[k], effect: 'next_boot' });
		}
		else if (b[k]?.text != a[k]?.text)
			push(out, { target: 'file:' + k, kind: 'file', path: k, mode: b[k]?.mode ?? 0644, old: b[k]?.text, new: a[k]?.text,
				effect: (cls == 'config') ? 'live' : 'none' });
	}
	return out;
}

// every credential's value now: the U-Boot ones (ENV_CRED's credential variables, from env — a keep_read('env') map, null =
// not known) and the option table's (CRED_KEYS, from /etc/config) -> [ VALUE... ]. A value too short to mask safely is left
// out, by the logger's floor (pon_watch.c cred_add: under 4 characters, or one repeated character)
function cred_values(env) {
	const out = [];
	const add = (v) => {
		if (type(v) == 'string' && length(v) >= 4 && length(replace(v, substr(v, 0, 1), '')) > 0)
			push(out, v);
	};
	for (let t in keys(ENV_CRED))
		if (ENV_CRED[t] == 'credential' && env)
			add(env[substr(t, 4)]);
	const uci = require('uci');
	const cu = uci.cursor(ROOT + '/etc/config', ROOT + '/tmp/.uci');
	for (let k in CRED_KEYS) {
		const p = split(k, '.');
		add(cu.get(p[0], p[1], p[2]));
	}
	return out;
}

// A COMMAND LINE AS THE HISTORY KEEPS IT: no credential's value, typed or stored, landed or not.
// (1) BY ITS KEY: a credential's option or U-Boot variable (CRED_KEYS' option names, ENV_CRED's credential variables) written
// with a value — NAME=VALUE (uci's gpon.onu.NAME=VALUE, a shell's NAME='VALUE') or fw_setenv [-OPT [ARG]…] NAME VALUE… (to the end of
// that command) — whatever the value: a command that did not land, a typo, a value no setting holds;
// (2) BY ITS VALUE, in every notation: each value present before or after the command (vals = cred_values), as written, as the
// text a hex of ASCII spells (a U-Boot nPassword is stored as "0x5a 0x51 …") and as the hex of its ASCII (bare in either case,
// or 0x items, separated by blanks, commas, colons or dashes) — the longest value first (one that contains another is masked
// whole). -> the line masked
function cred_line(line, vals) {
	const names = uniq([ ...map(CRED_KEYS, (k) => split(k, '.')[2]),
		...map(filter(keys(ENV_CRED), (k) => ENV_CRED[k] == 'credential'), (k) => substr(k, 4)) ]);
	const alt = join('|', names);
	line = replace(line, regexp('(^|[^A-Za-z0-9_])(' + alt + ')([\'"]?=)(\'[^\']*\'?|"[^"]*"?|[^ \t;&|)\'"]*)', 'g'),
		(m, pre, name, eq) => (pre ?? '') + name + eq + '(hidden)');
	// (an option may carry an argument — fw_setenv -c FILE nPassword … — so each option is skipped with the word after it when
	// that word is no option: the name is then whichever word the line's own reading leaves)
	line = replace(line, regexp('(fw_setenv([ \t]+-[^ \t;&|]*([ \t]+[^- \t;&|][^ \t;&|]*)?)*[ \t]+[\'"]?(' + alt + ')[\'"]?)[ \t]+[^;&|\n]*', 'g'),
		(m, head) => head + ' (hidden)');
	const forms = [];
	for (let v in vals) {
		push(forms, v, { hex: map(split(v, ''), (c) => ord(c)) });
		// (a value that IS hex — "0x5a 0x51 …", bare digits — spells bytes: those bytes in any notation, and their text)
		const hx = match(v, /^[ \t]*((0[xX])?[0-9A-Fa-f]{2}[ \t,:-]*)+$/) ?
			map(match(v, /[0-9A-Fa-f]{2}/g) ?? [], (x) => hex(x[0])) : [];
		if (length(hx) >= 4) {
			push(forms, { hex: hx });
			if (!length(filter(hx, (x) => x < 0x20 || x > 0x7e)))
				push(forms, join('', map(hx, (x) => chr(x))));
		}
	}
	const text = filter(forms, (f) => type(f) == 'string');
	for (let v in sort(uniq(text), (p, n) => length(n) - length(p)))
		line = replace(line, v, '(hidden)');
	for (let f in sort(filter(forms, (f) => type(f) == 'object'), (p, n) => length(n.hex) - length(p.hex)))
		if (length(f.hex) >= 4)
			line = replace(line, regexp(join('[ \t,:-]*', map(f.hex, (x) => sprintf('(0[xX])?%02x', x))), 'gi'),
				'(hidden)');
	return line;
}

// RUN_UNDO's records: the pending undo each program of RUN_UNDO keeps in its own state now -> { CLASS[:ID]: argv (what the
// revert runs) } — one arm per class, as keep_read's per RUN_KEEP class.
// env: the boot loader settings as read (null = not known: the reset's record cannot be read then). A reset's marker of stage 1
// ("<slot>") only: "<slot>:2" = its env half is done, which the program's cancel refuses (ue.h UE_RESET_MARKER)
function run_undos(env) {
	const out = {};
	for (let cls in keys(RUN_UNDO)) {
		if (cls == 'unit_env_reset') {
			if (env && match(env.pp_reset ?? '', /^[0-9]+$/))
				out.unit_env_reset = [ ...A.unit_env, 'reset', '--cancel' ];
		}
		else                                                       // (assist)
			for (let id in sort(keys(D.read_state(P).fixes ?? {})))
				out['assist:' + id] = [ A.assist, 'undo', id ];
	}
	return out;
}
// the scripts the boot command runs: every `run A B ...` followed from bootcmd / preboot / altbootcmd; a name built with ${...}
// stands for every variable of that shape (boot_image${c_img} -> boot_image0, boot_image1). -> { NAME: true }, or null when the
// env cannot be read (then no variable is known NOT to be one)
let BOOT_SCRIPTS = null;
function boot_scripts() {
	if (BOOT_SCRIPTS != null)
		return BOOT_SCRIPTS;
	const all = env_all();
	if (!all.ok)
		return null;
	const env = all.vars, seen = {}, todo = [ 'bootcmd', 'preboot', 'altbootcmd' ];
	while (length(todo)) {
		const n = shift(todo);
		if (seen[n])
			continue;
		seen[n] = true;
		for (let m in (match(env[n] ?? '', /(^|[^A-Za-z0-9_])run[ \t]+([^;&|]+)/g) ?? [])) {
			for (let w in split(trim(m[2]), /[ \t]+/)) {
				if (!match(w, /^[A-Za-z0-9_${}]+$/))
					continue;
				if (index(w, '$') < 0) {
					push(todo, w);
					continue;
				}
				const re = regexp('^' + join('', map(match(w, /\$\{[A-Za-z0-9_]*\}|\$[A-Za-z0-9_]+|[A-Za-z0-9_]+|./g), (x) =>
					(length(x[0]) > 1 && substr(x[0], 0, 1) == '$') ? '[A-Za-z0-9_]*' :
					match(x[0], /^[A-Za-z0-9_]+$/) ? x[0] : '.*')) + '$');
				for (let k in keys(env))
					if (match(k, re))
						push(todo, k);
			}
		}
	}
	BOOT_SCRIPTS = seen;
	return seen;
}

// THE DOOR OF ONE U-BOOT VARIABLE CHANGE (name, its new value — null = unset; ck = env_check of it, made by the caller once):
// { door, why } — door null = an ordinary trial. By effect: a door's env names, a script the boot command runs, then a value the
// checker finds one-way (a checker that cannot judge a value-judged variable = the door)
function env_route(name, value, ck) {
	for (let d in keys(DOORS))
		for (let p in DOORS[d].env)
			if (match(name, regexp('^(' + p + ')$')))
				return { door: d, why: null };
	const bs = boot_scripts();
	if (bs == null)
		return { door: 'slot', why: ENV_UNREADABLE + ', so whether ' + name + ' is a script the boot command runs is not known' };
	if (bs[name])
		return { door: 'slot', why: 'a script the boot command runs' };
	for (let d in keys(DOORS))
		for (let v in DOORS[d].value) {
			if (v[0] != name)
				continue;
			if (!ck.judged)
				return { door: d, why: 'the boot loader checker could not judge this value' };
			if (length(filter(ck.findings, (f) => index(v[1], f.finding) >= 0)))
				return { door: d, why: v[2] };
		}
	return { door: null, why: null };
}

// a uci option now (null = absent or no such section)
function uci_now(key) {
	const k = split(key, '.');
	const cu = F.uci_cursor(P);
	const v = cu.c.get(k[0], k[1], k[2]);
	F.uci_done(cu);
	return v;
}

function uci_routes(changes) {
	rails();
	const out = [];
	for (let d in keys(DOORS))
		for (let u in DOORS[d].uci) {
			const pkg = split(u[0], '.')[0];
			let touched = false, commits = false, gate = uci_now(u[0]), val = uci_now(u[1]);
			const armed0 = gate == '1' && val != null && val != '' ? '' + val : null;
			for (let c in (changes ?? [])) {
				if (c.kind != 'uci') continue;
				const k = c.cfg + '.' + c.sec + '.' + c.opt;
				if (c.cfg == pkg) commits = true;
				if (k == u[0]) { gate = c.new; touched = true; }
				if (k == u[1]) { val = c.new; touched = true; }
			}
			const armed1 = (gate == '1' && val != null && val != '') ? '' + val : null;
			if (!touched && !((commits || changes == null) && armed0 != null))
				continue;
			if (armed0 == null && armed1 == null)
				continue;                                   // (no import before or after: nothing reaches the variable)
			const e = env_all();
			const cur = e.ok ? (e.vars[u[2]] ?? null) : null;
			const pending = armed0 != null && (!e.ok || armed0 != cur), writes = (armed1 != null && (!e.ok || armed1 != cur)) ? armed1 : null;
			if (!pending && writes == null)
				continue;                                   // (an import of the value in place: no effect)
			push(out, { door: d, gate: u[0], option: u[1], variable: u[2], what: u[3], writes: writes, pending: pending, unknown: !e.ok });
		}
	return out;
}

// THE WRITE ROUTES of the door table (DOORS[d].write): may the options' owner write a device the trial cannot restore? MEMBER of
// the device's status document: true -> yes, false -> no (ordinary settings), unreadable / null -> treated as yes
function write_capable(doc, member) {
	let v = readjson(A.run + '/' + doc);
	for (let k in split(member, '.')) {
		if (type(v) != 'object')
			return null;
		v = v[k];
	}
	return (type(v) == 'bool') ? v : null;
}

// -> one entry per write route the planned uci changes reach: { door, gate, keys (the changes' targets that reach it), what, why }.
// changes: the planned changes (c.kind 'uci', c.cfg/.sec/.opt/.new). A route is reached when GATE ends at '1' and either GATE was
// switched to it or an OPTION gets a non-empty value other than the one in place; and the device can be written (write_capable not
// false)
function write_routes(changes) {
	const out = [];
	for (let d in keys(DOORS))
		for (let w in (DOORS[d].write ?? [])) {
			const gate0 = uci_now(w[0]);
			let gate1 = gate0, gate_on = null;
			const hit = [];
			for (let c in changes) {
				if (c.kind != 'uci' || c.section) continue;
				const k = c.cfg + '.' + c.sec + '.' + c.opt;
				if (k == w[0]) {
					gate1 = c.new;
					if ('' + (c.new ?? '') == '1' && '' + (gate0 ?? '') != '1')
						gate_on = c.target;
				}
				else if (index(w[1], k) >= 0 && c.new != null && '' + c.new != '' && '' + c.new != '' + (uci_now(k) ?? ''))
					push(hit, c.target);
			}
			if ('' + (gate1 ?? '') != '1' || (gate_on == null && !length(hit)))
				continue;
			const can = write_capable(w[2], w[3]);
			if (can === false)
				continue;
			push(out, { door: d, gate: w[0], keys: gate_on ? [ gate_on, ...hit ] : hit, what: w[4],
				why: (can == null) ? sprintf('%s could not be read in %s: whether the device can be written is not known, so it counts as the door', w[3], w[2]) : null });
		}
	return out;
}

function door_scan(words) {
	const s = ' ' + join(' ', words) + ' ';
	const d = {}, why = [];
	for (let k in keys(DOORS))
		for (let r in DOORS[k].run)
			if (match(s, regexp(r[0]))) {
				d[k] = true;
				push(why, r[1]);
			}
	for (let m in (match(s, /(^|[ \/])fw_setenv[ ]+([A-Za-z0-9_]+)([ ]+([^;&|<>'"]*))?/g) ?? [])) {
		const v = trim(m[4] ?? '');
		const val = (v == '') ? null : v;
		const x = env_route(m[2], val, env_check(m[2], val));
		if (x.door) {
			d[x.door] = true;
			push(why, sprintf('fw_setenv %s%s', m[2], x.why ? ' (' + x.why + ')' : ''));
		}
	}
	for (let k in keys(DOORS))
		for (let w in (DOORS[k].write ?? []))
			if ('' + (uci_now(w[0]) ?? '') == '1' && write_capable(w[2], w[3]) !== false)
				for (let o in w[1])
					if (index(s, o + '=') >= 0) {
						d[k] = true;
						push(why, sprintf('a command setting %s while %s is 1 (%s)', o, w[0], w[4]));
						break;
					}
	for (let u in uci_routes(null))
		if (u.pending) {
			d[u.door] = true;
			push(why, sprintf('%s is pending (%s 1) with another value than %s holds: a command that commits %s writes it', u.option,
				u.gate, u.variable, split(u.gate, '.')[0]));
		}
	return { doors: sort(keys(d)), why: why };
}

const OWNER_SENTENCE = 'the agent API\'s own settings (omci_agent: the switch, the idle switch-off, the trial times) are the owner\'s to change, ' +
	'on the PON Logger page — an agent cannot change its own access; read them with omng agent status or get uci:omci_agent.main.OPTION';
function owner_only(words) {
	const s = ' ' + join(' ', words) + ' ';
	if (match(s, regexp('(^|[^A-Za-z0-9_])' + OWNER_ONLY + '([^A-Za-z0-9_]|$)')) != null)
		return OWNER_SENTENCE;
	for (let k in keys(OWNER_KEYS))
		if (match(s, regexp('(^|[^A-Za-z0-9_])' + split(k, '.')[2] + '([^A-Za-z0-9_]|$)')) != null)
			return OWNER_KEYS[k];
	return null;
}

// ---------------------------------------------------------------------------------------------- the profile trials
// a profile is tried as PLAIN uci: changes — the owner's options are the profile's one writable home
//, so the journal, the revert and the boot step need nothing new; a profile:FILE adds ONE change of its own, the file's
// installation through the one installer (`omng profile`), which its revert takes back.

// installed (the installed model NAME's file is there) | null
function profile_now(name) {
	return fs.stat(A.profiles + '/' + name + '.json') ? 'installed' : null;
}

// `omng profile WORDS --json` (A.profile: a test's stand-in): { rc, d } — d the JSON reply, null when there was none
function profile_cmd(words) {
	const r = sh(argv_cmd([ ...(A.profile ? [ A.profile ] : [ SELF, 'profile' ]), ...words, '--json' ]), 60);
	let d = null;
	try { d = json(trim(r.out)); } catch (e) { d = null; }
	return { rc: r.rc, d: (type(d) == 'object') ? d : null };
}

// the import plans of this call's profile:FILE changes, by the model's name (profile_expand): what a dry run's preview shows of
// a file. Kept here, never in the change: the journal records what changed, the plan holds the owner's values
let PLANS = {};

function profile_expand(c) {
	const out = [];
	let name = c.name;
	if (c.src != null) {
		const r = profile_cmd([ 'import', c.src, '--plan' ]);
		if (!r.d)
			return { error: sprintf('%s: omng profile could not check it (exit %d)', c.target, r.rc) };
		if (!r.d.ok)
			return { error: sprintf('%s: %s', c.target, r.d.error ?? 'omng profile refused it') };
		name = r.d.name;
		if (type(name) != 'string' || !match(name, /^x_[a-z0-9_]{1,38}$/))
			return { error: sprintf('%s: omng profile\'s plan names no installable model (x_NAME)', c.target) };
		PLANS[name] = r.d;
		push(out, { k: c.k, target: 'profile:' + name, kind: 'profile', op: 'set', name: name, src: c.src, new: 'installed',
			from_stdin: c.from_stdin });
	}
	const x = parse_change('uci:gpon.onu.persona=' + name, c.k);
	x.profile = name;
	push(out, x);
	return { changes: out };
}

// profile:- — the text on standard input, at most PROFILE_STDIN_MAX bytes (omng profile's own bound of
// an export document, src/profile/pf.h PF_FILE_MAX), written into a private directory (0700, the file 0600) that the try removes
// when it ends; from there the change is a profile:FILE: the same plan, loader and credential scan (`omng profile import FILE
// --plan`), the same installation. -> null, or the refusal
const PROFILE_STDIN_MAX = 480 * 1024;                  // = PF_FILE_MAX (src/profile/pf.h): ONE bound for an export
let STDIN_DIR = null;
function stdin_profile_done() {
	if (STDIN_DIR) {
		for (let n in (fs.lsdir(STDIN_DIR) ?? []))
			fs.unlink(STDIN_DIR + '/' + n);
		fs.rmdir(STDIN_DIR);
		STDIN_DIR = null;
	}
}
function stdin_profile(changes) {
	const mine = filter(changes, (c) => c.kind == 'profile' && c.src == '-');
	if (!length(mine))
		return null;
	if (length(mine) > 1)
		return 'profile:- takes one profile: standard input holds one text';
	let text = '';
	for (let part = fs.stdin.read(16384); part != null && part != ''; part = fs.stdin.read(16384)) {
		text += part;
		if (length(text) > PROFILE_STDIN_MAX)
			return sprintf('profile:-: the text on standard input is over %d bytes, more than a profile export holds', PROFILE_STDIN_MAX);
	}
	if (trim(text) == '')
		return 'profile:-: no profile text on standard input (over HTTP: the call\'s "stdin" parameter carries the export\'s text)';
	mkdir_p(ROOT + '/tmp', 0755);
	STDIN_DIR = fs.mkdtemp(ROOT + '/tmp/agent_profile.XXXXXX');
	if (!STDIN_DIR)
		return 'profile:-: no private temporary directory for the text';
	push(AT_EXIT, stdin_profile_done);
	if (!fs.chmod(STDIN_DIR, 0700))
		return 'profile:-: no private temporary directory for the text';
	const f = STDIN_DIR + '/profile.json';
	if (!write_atomic(f, text, 0600))
		return 'profile:-: the text could not be written to a temporary file';
	mine[0].src = f;
	mine[0].from_stdin = true;
	return null;
}

// every profile: change of the call replaced by its change set: { changes } or { error }
function profiles_expand(changes) {
	if (!length(filter(changes, (c) => c.kind == 'profile')))
		return { changes: changes };
	const out = [];
	for (let c in changes) {
		if (c.kind != 'profile') {
			push(out, c);
			continue;
		}
		const x = profile_expand(c);
		if (x.error)
			return x;
		push(out, ...x.changes);
	}
	return { changes: out };
}

function compose(changes) {
	const groups = {}, out = [];
	for (let c in changes)
		if (c.kind == 'uci' || c.kind == 'env') {
			if (!groups[c.target]) groups[c.target] = [];
			push(groups[c.target], c);
		}
	for (let c in changes) {
		if (c.kind != 'uci' && c.kind != 'env') {
			push(out, c);
			continue;
		}
		const g = groups[c.target];
		if (length(g) == 1) {
			push(out, c);
			continue;
		}
		if (g[0] !== c)
			continue;                                   // (folded into the group's first change)
		if (c.kind == 'env') {
			// a variable is no list: the last value of the call
			push(out, { ...g[length(g) - 1], k: c.k });
			continue;
		}
		let v = uci_now(c.cfg + '.' + c.sec + '.' + c.opt), list = false;
		for (let x in g) {
			if (x.op == 'set') { v = x.arg; list = false; }
			else if (x.op == 'delete') { v = null; list = false; }
			else {
				let cur = (v == null) ? [] : (type(v) == 'array') ? [ ...v ] : [ v ];
				if (x.op == 'list-add')
					push(cur, x.arg);
				else {
					const n0 = length(cur);
					cur = filter(cur, (y) => y != x.arg);
					if (length(cur) == n0)
						return { error: sprintf('%s: the list has no item "%s" at that point of the call', x.target, x.arg) };
				}
				v = cur;
				list = true;
			}
		}
		if (list && type(v) == 'array' && !length(v))
			v = null;
		push(out, { ...c, op: (v == null) ? 'delete' : 'set', arg: v, profile: c.profile ?? g[length(g) - 1].profile });
	}
	return { changes: out };
}

function item_route(key, old, nv) {
	const as_list = (v) => (v == null) ? [] : (type(v) == 'array') ? v : [ v ];
	const a = as_list(old), b = as_list(nv);
	const moved = [ ...filter(a, (x) => index(b, x) < 0), ...filter(b, (x) => index(a, x) < 0) ];
	const sec = match(key, /^gpon\.u_[a-z0-9_]+\.([a-z_]+)$/), tk = sec ? 'gpon.@profile.' + sec[1] : key;
	for (let d in keys(DOORS))
		for (let r in DOORS[d].item)
			if (r[0] == tk && length(filter(moved, (x) => match('' + x, regexp('^(' + r[1] + ')$')))))
				return { door: d, what: r[2] };
	return null;
}

function key_refusals(changes) {
	const pairs = [];
	for (let c in changes)
		// (the base a profile:FILE installs in this same call is not in the library yet: omng profile's own loader judged it)
		if (c.kind == 'uci' && c.planned && !c.section && !(c.profile != null && c.target == 'uci:gpon.onu.persona' && c.new == c.profile &&
		    length(filter(changes, (x) => x.kind == 'profile' && x.name == c.profile))))
			push(pairs, [ c.cfg, c.sec, c.opt, c.new ]);
	const r = F.key_check(P, pairs);
	if (r.error)
		return { '': r.error };
	return r.refused;
}

function ask_text(k) {
	if (k != 'github')
		return ASK[k];
	const r = sh(argv_cmd([ ROOT + '/usr/libexec/omci-ng/gh_issue', 'consent' ]), 15);
	let j = null;
	try { j = json(r.out); } catch (e) { j = null; }
	return (type(j) == 'object' && type(j.text) == 'string' && length(j.text)) ? j.text :
		'this posts to GitHub, and the GitHub backend (gh_issue) gave no answer: it is not installed or not working';
}

function ask_owner(keys, detail, how) {
	const why = join('; and ', map(keys, ask_text));
	return sprintf('Ask the owner first. Tell them: %s%s. Only if they agree, %s.', why, detail ? ' (' + detail + ')' : '', how);
}

// the attempt rule's refusal (fixes.uc attempt_gate's limit) for an AI reader: the owner's question, then --i-understand; the
// cool-down also says how long waiting takes
function attempt_ask(g) {
	if (g.limit == 'cooldown')
		return ask_owner([ 'cooldown' ], sprintf('its outcome is not known yet; waiting %d s needs no one', g.retry_in_s),
			sprintf('pass --i-understand; otherwise call again in %d s', g.retry_in_s));
	if (g.limit == 'refused')
		return ask_owner([ 'refused' ], sprintf('%d re-registrations refused by the operator in the last 24 hours', g.refused),
			'pass --i-understand');
	return ask_owner([ 'accepted' ], sprintf('%d re-registrations in the last 24 hours', g.accepted + g.pending + g.unknown), 'pass --i-understand');
}

// a door that a trial cannot hold, on try: the refusal (rc 6) naming the run command — the only route, when the owner agrees
function not_trial(c, why) {
	const how = (c.kind == 'env') ? sprintf('omng agent run --accept-one-way=%s -- fw_setenv %s%s', c.door, c.name,
		(c.new == null) ? '' : ' ' + q(c.new)) : sprintf('omng agent run --accept-one-way=%s -- COMMAND', c.door);
	c.note = sprintf('not a trial: %s (one-way door %s, through run only)', why ?? DOORS[c.door].what, c.door);
	return ask_owner([ c.door ], sprintf('%s: %s', c.target, why ?? DOORS[c.door].what), sprintf('and with the owner near the module: ' +
		'%s — a trial cannot hold it: no revert would run after it%s', how, (c.door == 'slot') ? ', and the agent API has no slot features' : ''));
}

// the plan of a custom profile's section change. Made: old = what is there (the same section: unchanged), a
// section of another type refused. Removed: old = the whole section (its revert makes it again, in its place); refused while
// gpon.onu.persona names it after this call (the page's Delete sets it to another in the same Save), or beside a change of its
// own items; its answer list removed is the identity door's, item by item, as a change of that list would be
function section_plan(c, changes, cu, errors) {
	c.old = section_get(cu, c.cfg, c.sec);
	c.index = section_index(cu, c.cfg, c.sec);
	c.new = c.arg;
	c.planned = true;
	c.effect = 'none';
	c.owner = null;
	c.note = 'a custom profile: omcid reads it only while gpon.onu.persona names it';
	if (c.new != null) {
		if (c.old != null && c.old['.type'] != 'profile')
			push(errors, sprintf('%s: /etc/config/gpon has a section %s of type %s: not a custom profile', c.target, c.sec, c.old['.type']));
		else if (c.old != null)
			c.new = c.old;                      // (made already: nothing to change)
		return;
	}
	if (c.old == null) {
		push(errors, sprintf('%s: there is no custom profile %s to remove', c.target, c.sec));
		return;
	}
	if (c.old['.type'] != 'profile') {
		push(errors, sprintf('%s: the section %s is of type %s: not a custom profile', c.target, c.sec, c.old['.type']));
		return;
	}
	let persona = cu.c.get('gpon', 'onu', 'persona');
	for (let x in changes)
		if (x.kind == 'uci' && x.target == 'uci:gpon.onu.persona')
			persona = (x.op == 'delete') ? null : x.arg;
	if (persona == c.sec) {
		push(errors, sprintf('%s: gpon.onu.persona names it: choose another model in the same call (uci:gpon.onu.persona=auto, or ' +
			'another name) to remove it', c.target));
		return;
	}
	if (length(filter(changes, (x) => x.kind == 'uci' && !x.section && x.cfg == 'gpon' && x.sec == c.sec))) {
		push(errors, sprintf('%s: a custom profile is removed with every item: change none of its items in the same call', c.target));
		return;
	}
	const ir = item_route('gpon.' + c.sec + '.answer', c.old.answer ?? null, null);
	if (ir) {
		c.door = ir.door;
		c.note += '; ' + ir.what;
	}
}

// every change's old value, effect and checks (nothing written): the plan; doors and checker refusals collected. A uci route of
// the door table (uci_routes) adds the VARIABLE its owner will write as a change of its own (derived: never written by the trial,
// restored by its revert — "an old value saved for everything changed")
function plan(changes, accept) {
	rails();
	// (R5: the facts first — one unread option refuses the whole try before anything is read, written or recorded)
	const kf = key_facts(changes);
	const facts = kf.facts;
	const cu = F.uci_cursor(P);
	const needs = {}, errors = [];
	if (length(kf.unread))
		push(errors, unread_refusal(kf.unread));
	let warning = null;
	const env = (length(filter(changes, (c) => c.kind == 'env'))) ? env_all() : null;
	if (env && !env.ok)
		push(errors, ENV_UNREADABLE + ': no old value can be saved, so nothing is written');
	for (let c in changes) {
		if (c.kind == 'uci') {
			if (c.cfg == OWNER_ONLY) {
				push(errors, sprintf('%s: %s', c.target, OWNER_SENTENCE));
				continue;
			}
			if (OWNER_KEYS[c.cfg + '.' + c.sec + '.' + c.opt]) {
				push(errors, sprintf('%s: %s', c.target, OWNER_KEYS[c.cfg + '.' + c.sec + '.' + c.opt]));
				continue;
			}
			if (c.section) {
				section_plan(c, changes, cu, errors);
				continue;
			}
			if (cu.c.get(c.cfg, c.sec) == null && !length(filter(changes, (x) => x.section && x.k < c.k && x.sec == c.sec &&
			    x.arg != null))) {
				push(errors, sprintf('%s: there is no section "%s" in /etc/config/%s%s', c.target, c.sec, c.cfg,
					match(c.sec, /^u_/) ? sprintf(' (make the custom profile first in the same call: uci:gpon.%s=profile)', c.sec) : ''));
				continue;
			}
			c.old = uci_get(cu, c);
			c.planned = true;
			if (c.op == 'set') c.new = c.arg;
			else if (c.op == 'delete') c.new = null;
			else {
				const cur = (c.old == null) ? [] : (type(c.old) == 'array') ? [ ...c.old ] : [ c.old ];
				if (c.op == 'list-add') push(cur, c.arg);
				else {
					const n0 = length(cur);
					c.new = filter(cur, (x) => x != c.arg);
					if (length(c.new) == n0)
						push(errors, sprintf('%s: the list has no item "%s"', c.target, c.arg));
				}
				if (c.op == 'list-add') c.new = cur;
				if (type(c.new) == 'array' && !length(c.new)) c.new = null;
			}
			const rf = facts[c.cfg + '.' + c.sec + '.' + c.opt];
			if (rf?.judge == 'reboot' && c.new != null && index(rf.unchanged ?? [ null ], '' + c.new) < 0) {
				push(errors, sprintf('%s: this option only reboots the module once; reboot with omng agent do reboot (announced: a ' +
					'trial that needs the reboot is tried with --across-reboot, then omng agent do reboot)', c.target));
				continue;
			}
			// the option registry's facts (gpon_keys.h through `get key:`): an option it does not know is SAID, never guessed —
			// effect `none` (a package the registry covers: no program reads the option) or `unknown` (a package outside it).
			// A rail, not a refusal: the change is still made when asked for.
			const f = facts[c.cfg + '.' + c.sec + '.' + c.opt];
			c.effect = f ? f.effect : 'unknown';
			c.owner = f ? f.owner : null;
			c.note = f ? f.note : sprintf('%s: the option registry could not be read, so what a change costs is unknown', c.target);
			c.also = f ? f.also : null;
			const ir = item_route(c.cfg + '.' + c.sec + '.' + c.opt, c.old, c.new);
			if (ir) {
				c.door = ir.door;
				c.note = (c.note ? c.note + '; ' : '') + ir.what;
			}
		}
		else if (c.kind == 'env') {
			// the door table, by effect (env_route): a door's variable, a boot script, a value the checker finds one-way
			if (!env.ok)
				continue;
			c.old = env.vars[c.name] ?? null;
			c.effect = 'uboot';
			const ck = env_check(c.name, c.new);
			const r = env_route(c.name, c.new, ck);
			c.door = r.door;
			if (c.door && !DOORS[c.door].trial)
				push(errors, not_trial(c, r.why));
			else if (c.door == null) {
				// the checker's findings as a note (a rail, never a refusal: the module still boots, so the revert or the boot
				// step restores it — the findings that say it would not are a door above)
				const f = filter(ck.lines, (l) => substr(l, 0, 8) == 'finding ');
				if (length(f))
					c.note = 'the boot loader page\'s checker: ' + join('; ', map(f, (l) => substr(l, 8)));
			}
		}
		else if (c.kind == 'service') {
			// procd's view through `config_onu service_state NAME` (service_of: the ONE reader `omng agent get service:` prints with,
			// never through the door; a program name such as omcid resolves to the service that runs it, omcid.sh)
			const sv = service_of(c.name);
			if (!sv.ok) {
				push(errors, sprintf('%s: %s', c.target, sv.error));
				continue;
			}
			c.name = sv.service;
			c.old = sv.running ? 'running' : 'stopped';
			c.effect = 'live';
			if (NO_STOP[c.name] && c.new == 'stopped') {
				push(errors, sprintf('%s runs the revert timer itself: a trial may not stop it', c.name));
				continue;
			}
		}
		else if (c.kind == 'profile') {
			// the profile's installation (profile_expand made it: a profile:FILE trial) — the file alone changes nothing on
			// the line (its uci changes, beside it, do); its revert removes what it installed. Presence is the value
			c.old = profile_now(c.name);
			c.effect = 'none';
			c.owner = 'omng profile';
			c.note = sprintf('%s installed as the model %s by omng profile (its loader and its credential scan checked ' +
				'it first); the revert removes it', c.from_stdin ? 'the text on standard input' : c.src, c.name);
			if (c.old != null)
				push(errors, sprintf('%s: a model %s is installed already: try profile:%s, or remove it first (omng profile ' +
					'remove %s)', c.target, c.name, c.name, c.name));
		}
		classify(c, (c.kind == 'uci' && !c.section) ? facts[c.cfg + '.' + c.sec + '.' + c.opt] : null);
		c.olt_visible = rereg(c);
	}
	F.uci_done(cu);
	// the uci routes: the option's door, and the variable its owner writes kept as a derived change
	const derived = [];
	for (let u in uci_routes(changes)) {
		for (let c in changes)
			if (c.kind == 'uci' && (c.target == 'uci:' + u.gate || c.target == 'uci:' + u.option ||
			    (u.pending && c.cfg == split(u.gate, '.')[0]))) {
				c.door = u.door;
				c.note = (c.note ? c.note + '; ' : '') + u.what;
			}
		if (u.unknown) {
			push(errors, ENV_UNREADABLE + sprintf(': the old value of %s cannot be saved, so nothing is written', u.variable));
			continue;
		}
		if (u.writes == null || index(map(derived, (x) => x.name), u.variable) >= 0)
			continue;
		const e = env_all();
		const d = { k: length(changes) + length(derived), target: 'env:' + u.variable, kind: 'env', name: u.variable, op: 'set',
			old: e.vars[u.variable] ?? null, new: u.writes, effect: 'uboot', owner: null, door: u.door, derived: true,
			note: 'not written by the trial itself (' + u.what + '): its old value is kept with the trial, and its revert restores it' };
		classify(d, null);
		d.olt_visible = rereg(d);
		push(derived, d);
	}
	for (let d in derived)
		push(changes, d);
	for (let w in write_routes(changes))
		for (let c in changes)
			if (index(w.keys, c.target) >= 0) {
				c.door = w.door;
				c.note = (c.note ? c.note + '; ' : '') + w.what + (w.why ? ' (' + w.why + ')' : '');
			}
	for (let c in changes)
		if (c.door && DOORS[c.door].trial && !accept[c.door])
			needs[c.door] = true;
	const kr = key_refusals(changes);
	if (kr[''])
		push(errors, kr['']);
	for (let c in changes) {
		const why = (c.kind == 'uci') ? kr[c.cfg + '.' + c.sec + '.' + c.opt] : null;
		if (why) {
			push(errors, sprintf('%s: the value is not accepted: %s', c.target, why));
			c.note = 'not accepted: ' + why;
		}
	}
	return { needs: keys(needs), errors: errors, warning: warning };
}

const OLT_WIN_MAX_S = 1800, OLT_TOP = 5;
function internal_json(args) {
	const r = sh(argv_cmd([ SELF, 'agent', ...args, '--json' ]) + ' 2>/dev/null', 30);
	let d = null;
	try { d = json(trim(r.out)); } catch (e) { d = null; }
	return d;
}

function olt_side(from_ms, to_ms, tv) {
	const out = { from_ms: from_ms, to_ms: to_ms, window_s: (from_ms != null && to_ms != null) ? int((to_ms - from_ms) / 1000) : null,
		mib_resets: null, mib_uploads: null, writes: null, answers: null, refused: null, top_refused: [],
		ploam: null, provisioned: null, internet_services: null, delivered: null, services: [] };
	if (from_ms != null && to_ms != null && to_ms > from_ms) {
		const d = internal_json([ 'trace', '--summary', '--from-ms', '' + from_ms, '--to-ms', '' + to_ms ]);
		const s = (type(d) == 'object' && type(d.summary) == 'object') ? d.summary : null;
		if (s) {
			out.mib_resets = s.olt_mib_resets; out.mib_uploads = s.olt_mib_uploads; out.writes = s.olt_writes;
			out.answers = s.answers; out.refused = s.refused;
			const rows = filter(s.rows ?? [], (x) => x.dir == 'up' && type(x.result) == 'int' && x.result != 0);
			out.top_refused = map(slice(rows, 0, OLT_TOP), (x) => ({ class: x.class, action: x.action_name ?? x.action,
				result: x.result, n: x.n }));
		}
	}
	const w = internal_json([ 'wait', '--until', 'O5', '--timeout', '0' ]);
	const l = (type(w) == 'object' && type(w.line) == 'object') ? w.line : null;
	if (l) {
		out.ploam = l.ploam; out.provisioned = l.provisioned; out.internet_services = l.internet_services;
		out.delivered = l.delivered;
		out.services = map(l.services ?? [], (x) => ({ id: x.id, purpose: x.purpose, delivered: x.delivered }));
	}
	if (tv)
		out.tv = tv_reading((type(tv) == 'object') ? tv : null);
	return out;
}

// the before side at the apply: the window of the trial's length that ends now
function olt_before(revert_s, tv) {
	const now = uptime_ms();
	if (now == null)
		return null;
	const rs = revert_s ?? 600;
	const w = ((rs > OLT_WIN_MAX_S) ? OLT_WIN_MAX_S : (rs < 60) ? 60 : rs) * 1000;
	return olt_side(max(0, now - w), now, tv);
}

// "a -> b" for one count, or null when either is unknown
function olt_pair(name, a, b) {
	return (a == null || b == null) ? null : sprintf('%s %s -> %s', name, '' + a, '' + b);
}
function olt_says(b, a) {
	const yes = (v) => (v == null) ? null : v ? 'yes' : 'no';
	const parts = filter([
		olt_pair('the OLT\'s MIB resets', b.mib_resets, a.mib_resets),
		olt_pair('its MIB uploads', b.mib_uploads, a.mib_uploads),
		olt_pair('its writes', b.writes, a.writes),
		olt_pair('refused answers', b.refused, a.refused),
		(b.ploam == null || a.ploam == null) ? null : sprintf('PLOAM state O%d -> O%d', b.ploam, a.ploam),
		olt_pair('internet service set up', yes(b.provisioned), yes(a.provisioned)),
		olt_pair('services delivered', b.delivered, a.delivered),
		(type(b.tv) == 'object' && type(a.tv) == 'object') ? olt_pair('TV reaching the router', yes(b.tv.reached_router),
			yes(a.tv.reached_router)) : null,
	], (x) => x != null);
	return length(parts) ? sprintf('%s (%s s before the change, %s s after it)', join('; ', parts), '' + (b.window_s ?? '?'),
		'' + (a.window_s ?? '?')) : 'nothing could be read (no OMCI recording and no line state)';
}

// the report at the close: { before, after, says } — null for a record that kept no before (a command)
function olt_report(e, by) {
	if ((e.kind ?? 'experiment') != 'experiment' || type(e.olt_before) != 'object')
		return null;
	if (by == 'boot' || e.started_boot != boot8())
		return { before: e.olt_before, after: null, says: 'a reboot came between the change and its close: the OLT\'s side after ' +
			'it is not recorded' };
	if (by == 'switch')
		return { before: e.olt_before, after: null, says: 'closed by switching agent access off: the OLT\'s side after it was not read' };
	if (conf('enabled', '0') != '1')
		return { before: e.olt_before, after: null, says: 'agent access was off when the change closed: the OLT\'s side after it was not read' };
	const now = uptime_ms();
	const a = olt_side(e.applied_up_ms, now, (index(e.judge ?? [], 'tv') >= 0) ? (e.olt_before.tv ?? e.before?.tv ?? {}) : null);
	return { before: e.olt_before, after: a, says: olt_says(e.olt_before, a) };
}

// ---------------------------------------------------------------------------------------------- changes: write one value
// the value now (for the changed-since rule): { ok, v } — ok false = it cannot be read (UNKNOWN, never a value: the revert
// writes nothing then — a service excepted, restore_all; why = what could not be read)
function now_value(c) {
	if (c.kind == 'uci') {
		const cu = F.uci_cursor(P);
		const v = uci_get(cu, c);
		F.uci_done(cu);
		return { ok: true, v: v };
	}
	if (c.kind == 'env') {
		const e = env_get(c.name);
		return { ok: e.ok, v: e.value };
	}
	if (c.kind == 'file') return { ok: true, v: fs.readfile(ROOT + c.path) };
	if (c.kind == 'link') return { ok: true, v: fs.readlink(ROOT + c.path) };
	if (c.kind == 'profile') return { ok: true, v: profile_now(c.name) };   // installed | null
	if (c.kind == 'cancel') return { ok: true, v: c.new };      // (the pending action: nothing reads it back; the revert cancels it)
	// a service: procd's view (service_of), its state only when it was READ — a failed read is never "stopped"
	const sv = service_of(c.name);
	return sv.ok ? { ok: true, v: sv.running ? 'running' : 'stopped' } : { ok: false, why: sv.error };
}

function same(a, b) {
	return sprintf('%J', a) == sprintf('%J', b);
}

const TEST_EVENTS = (ROOT != '') ? getenv('OMNG_AGENT_TEST_EVENTS') : null;
function announce(ann) {
	for (let pkg in sort(keys(ann ?? {}))) {
		F.bus_call(P, 'service', 'event', { type: 'config.change', data: { package: pkg } });
		if (TEST_EVENTS) {
			const f = fs.open(TEST_EVENTS, 'a');
			if (f) {
				f.write('config.change ' + pkg + '\n');
				f.close();
			}
		}
	}
}

// write value v for change c. ann: the write's set of packages to announce (announce() above), null = none (the boot step:
// nothing runs yet to read the event). -> null, or the error
function put(c, v, ann) {
	if (c.kind == 'profile') {
		// the ONE installer both ways — `omng profile import FILE --install-only` (its loader and its
		// credential scan again: what it refuses is the error) and `omng profile remove NAME`; omcid reads the directory at its
		// next configuration load, which the uci changes beside this one cause
		const r = (v == null) ? profile_cmd([ 'remove', c.name ]) : profile_cmd([ 'import', c.src, '--install-only' ]);
		if (r.d && r.d.ok === false)
			return (v == null ? 'omng profile remove: ' : 'omng profile import: ') + (r.d.error ?? sprintf('exit %d', r.rc));
		if (r.rc != 0)
			return sprintf('omng profile %s failed (exit %d)', (v == null) ? 'remove' : 'import', r.rc);
		if (same(profile_now(c.name), v))
			return null;
		return (v == null) ? sprintf('the installed model %s is still there', c.name) :
			sprintf('omng profile installed no model %s', c.name);
	}
	if (c.kind == 'file') {
		// a configuration file a `run` changed: its saved text back (absent = removed), then the change announced to its owner
		let ok = true;
		if (v == null)
			ok = fs.unlink(ROOT + c.path) || !fs.stat(ROOT + c.path);
		else
			ok = write_atomic(ROOT + c.path, v, c.mode ?? 0644);
		if (!ok)
			return sprintf('cannot write %s', c.path);
		if (ann && substr(c.path, 0, 12) == '/etc/config/')
			ann[substr(c.path, 12)] = true;
		return null;
	}
	if (c.kind == 'link') {
		// a start-at-boot link a `run` made, changed or removed (procd's /etc/rc.d): its saved target back (absent = removed)
		fs.unlink(ROOT + c.path);
		if (v != null && !fs.symlink(v, ROOT + c.path))
			return sprintf('cannot write %s', c.path);
		return (v == null && fs.lstat(ROOT + c.path)) ? sprintf('cannot remove %s', c.path) : null;
	}
	if (c.kind == 'cancel') {
		const r = sh(argv_cmd(c.argv), 60);
		return (r.rc == 0) ? null : sprintf('%s failed (exit %d)', join(' ', c.argv), r.rc);
	}
	if (c.kind == 'uci' && c.section) {
		// the custom profile made (its type, then each option of the value: a revert of a removal makes it
		// again whole, at its old place) or removed with its items
		const cu = F.uci_cursor(P);
		let ok = true;
		if (v == null)
			cu.c.delete(c.cfg, c.sec);
		else {
			ok = cu.c.set(c.cfg, c.sec, v['.type']);
			for (let k in keys(v)) {
				if (ok === false) break;
				if (substr(k, 0, 1) != '.')
					ok = cu.c.set(c.cfg, c.sec, k, v[k]);
			}
			if (ok !== false && c.index != null)
				cu.c.reorder(c.cfg, c.sec, c.index);
		}
		if (ok !== false)
			ok = cu.c.commit(c.cfg);
		F.uci_done(cu);
		if (!ok)
			return sprintf('cannot write /etc/config/%s', c.cfg);
		if (ann)
			ann[c.cfg] = true;
		return null;
	}
	if (c.kind == 'uci') {
		const cu = F.uci_cursor(P);
		let ok = true;
		if (v == null)
			cu.c.delete(c.cfg, c.sec, c.opt);
		else
			ok = cu.c.set(c.cfg, c.sec, c.opt, v);
		if (ok !== false)
			ok = cu.c.commit(c.cfg);
		F.uci_done(cu);
		if (!ok)
			return sprintf('cannot write /etc/config/%s', c.cfg);
		if (ann)
			ann[c.cfg] = true;
		return null;
	}
	if (c.kind == 'env') {
		// ONE writer for every U-Boot variable a trial may change (fw_setenv: the redundant copies, its lock); the boot
		// variables never get here (the door table refuses them in try)
		const r = sh(argv_cmd((v == null) ? [ A.fw_setenv, c.name ] : [ A.fw_setenv, c.name, v ]), 120);
		return (r.rc == 0) ? null : 'the boot loader settings could not be written (fw_setenv failed)';
	}
	const r = sh(argv_cmd([ ROOT + '/etc/init.d/' + c.name, (v == 'running') ? 'start' : 'stop' ]), 60);
	return (r.rc == 0) ? null : sprintf('/etc/init.d/%s %s failed', c.name, (v == 'running') ? 'start' : 'stop');
}

// ---------------------------------------------------------------------------------------------- revert one experiment
// e: the experiment record; by: person / timer / boot / switch. -> { restored, kept, failed }
// the kinds of change this firmware makes (now_value / put read and write each)
const CHANGE_KINDS = [ 'uci', 'env', 'file', 'link', 'profile', 'cancel', 'service' ];
function restore_all(e, by, force) {
	const res = { restored: [], kept: [], failed: [] };
	const live = by != 'boot';
	const ann = live ? {} : null;                       // (the restore's packages, announced once each after it: announce())
	const chs = e.changes ?? [];
	for (let i = length(chs) - 1; i >= 0; i--) {
		const c = chs[i];
		// a change of a kind this firmware does not make: nothing here reads or writes it — nothing is restored and nothing
		// blocks the close
		if (index(CHANGE_KINDS, c.kind) < 0) {
			c.outcome = 'changed-since';
			push(res.kept, { target: c.target, why: 'not a change this firmware makes: nothing to restore' });
			continue;
		}
		const old = c.old;
		// R5 (the second reader's R-3): a service change whose record holds no state before the trial (not running / stopped) has
		// nothing to be put back to: FAILED by name, nothing started or stopped (a revert of `undefined` stopped a running service)
		if (c.kind == 'service' && old != 'running' && old != 'stopped') {
			c.outcome = 'revert-failed';
			push(res.failed, { target: c.target, why: 'no state before the trial was recorded for this service: nothing was started ' +
				'or stopped' });
			continue;
		}
		const nv = now_value(c);
		if (!nv.ok && c.kind == 'service') {
			// a service whose state could not be read is put back to the state the trial RECORDED before it (start
			// / stop are the same whatever it is now), and the reply and the record say so — never decided on a state not read
			// (a refused read taken as "stopped" left a service the trial had started running, recorded as restored)
			const err = put(c, old, ann);
			const why = sprintf('its state could not be read (%s): put back to its state before the trial, %s', nv.why ??
				'not read', '' + old);
			c.outcome = err ? 'revert-failed' : 'restored';
			if (err)
				push(res.failed, { target: c.target, why: why + ' — ' + err });
			else
				push(res.restored, { target: c.target, from: null, to: shown(c, old), why: why });
			continue;
		}
		if (!nv.ok) {
			c.outcome = 'revert-failed';
			push(res.failed, { target: c.target, why: ENV_UNREADABLE + ': nothing restored' });
			continue;
		}
		const cur = nv.v;
		if (same(cur, old)) {
			c.outcome = 'restored';
			push(res.restored, { target: c.target, from: shown(c, cur), to: shown(c, old) });
			continue;
		}
		// restored only while it holds what the experiment wrote — or, for an experiment that never left `applying`, either
		if (!same(cur, c.new) && !force) {
			c.outcome = 'changed-since';
			push(res.kept, { target: c.target, why: 'changed-since: it was changed after the experiment wrote it' });
			continue;
		}
		const err = put(c, old, ann);
		if (err) {
			c.outcome = 'revert-failed';
			push(res.failed, { target: c.target, why: err });
		}
		else {
			c.outcome = 'restored';
			push(res.restored, { target: c.target, from: shown(c, cur), to: shown(c, old) });
		}
	}
	announce(ann);
	// omcid not running after the restore (procd gave up on a crash loop): started again — never at boot (it has not started yet)
	if (live && e.before && e.before.omcid_running && omcid_pid() == null && fs.stat(A.config_onu)) {
		sh(argv_cmd([ A.config_onu, 'omcid_restart_process', 'agent' ]), 60);
		res.restarted = [ 'omcid' ];
	}
	return res;
}

// the open journal closed with its history line h: the line first (a stop between the two leaves the journal, resolved again), and
// once more after it when a full flash refused it — the journal's own room is free then
function journal_close(h) {
	const written = history_append(h);
	fs.unlink(A.open);
	fs.unlink(A.verdict);
	if (!written && !history_append(h))
		logline(sprintf('experiment %s closed (%s): the history could not be written (flash full?)', h.id, h.outcome));
}

// -> the OLT report the history line got (olt_report), for the closing reply. extra: more members of the history line
function close_open(e, outcome, why, by, extra) {
	const rep = olt_report(e, by);
	journal_close(entry_of(e, outcome, why, { by_close: by, olt: rep, ...(extra ?? {}) }));
	return rep;
}

// ---------------------------------------------------------------------------------------------- the bounded trial's evidence
// THE COLLECTOR: src/agent/trial_collect.uc beside this file, loaded on the bounded paths only (the collect verb
// the timer starts, a bounded trial's close, its try). -> its functions, or null (not installed: a bounded trial is refused)
let COLL = null;
function collector() {
	if (COLL == null) {
		const path = (getenv('OMNG_AGENT_LIB') ?? '/usr/share/omci-ng/agent') + '/trial_collect.uc';
		try {
			COLL = loadfile(path)()({ root: ROOT, sh: sh, q: q, uptime_ms: uptime_ms, readjson: readjson, write_atomic: write_atomic,
				mkdir_p: mkdir_p, shown: shown, self: SELF });
		} catch (err) {
			COLL = false;
		}
	}
	return COLL || null;
}

// the overlay's free KiB where the evidence goes (statvfs: overlayfs answers with its upper file system, the flash) | null.
// OMNG_AGENT_TEST_FREE_KB: a sandbox's figure (honoured only with OMNG_AGENT_ROOT)
function free_kb() {
	if (ROOT != '' && getenv('OMNG_AGENT_TEST_FREE_KB') != null)
		return int(getenv('OMNG_AGENT_TEST_FREE_KB'));
	for (let d in [ A.evidence, A.dir, ROOT + '/etc/omci-ng', ROOT + '/etc' ]) {
		const v = fs.statvfs(d);
		if (type(v) == 'object' && v.bavail != null)
			return int(v.bavail * v.frsize / 1024);
	}
	return null;
}

// what refuses a bounded trial before anything is written (null: nothing): a change read only at the next boot (the trial
// reverts without a reboot), no collector, too little room on the overlay for its evidence
function bounded_refusal(changes, needs_reboot) {
	if (needs_reboot)
		return sprintf('a bounded trial reverts without a reboot: %s takes effect only at the next boot', join(', ', map(filter(changes,
			(c) => c.effect == 'next_boot' || c.effect == 'uboot'), (c) => c.target)));
	if (!collector())
		return 'a bounded trial needs its evidence collector (trial_collect.uc beside the agent API\'s write verbs): it is not installed';
	const need = ARCHIVE_MAX_KB + FREE_RESERVE_KB, have = free_kb();
	if (have == null)
		return 'the free space of the overlay cannot be read, so a bounded trial\'s evidence may not fit: nothing was changed';
	if (have < need)
		return sprintf('the overlay has %d KiB free; a bounded trial needs %d KiB (its evidence archive, at most %d KiB, and %d KiB left ' +
			'free): nothing was changed', have, need, ARCHIVE_MAX_KB, FREE_RESERVE_KB);
	return null;
}

// the revert timer running within secs seconds (its pid file names a live process)
const TIMER_WAIT_S = 10;
function timer_running(secs) {
	for (let i = 0; i <= secs * 4; i++) {
		const pid = trim(fs.readfile(A.run + '/agent.timer.pid') ?? '');
		if (match(pid, /^[0-9]+$/) && (fs.readfile('/proc/' + pid + '/cmdline') ?? '') != '')
			return true;
		sleep(250);
	}
	return false;
}

// the open experiment when it is a bounded trial, else null
function bounded_open() {
	const o = readjson(A.open);
	return (type(o) == 'object' && type(o.bounded) == 'object') ? o : null;
}

// the refusal of what a bounded trial cannot take (confirm, extend, join, do, run): it reverts at its deadline, always
function bounded_busy(e, what) {
	const now = uptime_ms();
	const left = (type(e.deadline_up_ms) == 'int' && now != null) ? max(0, int((e.deadline_up_ms - now + 999) / 1000)) : null;
	return sprintf('experiment %s is a bounded trial: it reverts by itself%s, always — %s', e.id,
		(left != null) ? sprintf(' in %d s', left) : '', what);
}

// a bounded trial's collector still running is KILLED — its whole session (the timer starts it with setsid: its pid is the
// session's process group) — never waited for: the revert depends on nothing the collector does. -> true when one was running
function collector_stop(e) {
	const t = split(trim(fs.readfile(A.collect_pid) ?? ''), ' ');
	let was = false;
	if (length(t) == 2 && t[1] == e.id && match(t[0], /^[0-9]+$/)) {
		const cmd = () => fs.readfile('/proc/' + t[0] + '/cmdline') ?? '';
		if (index(cmd(), 'collect') >= 0 && index(cmd(), e.id) >= 0) {
			was = true;
			sh(sprintf('kill -9 -%s %s 2>/dev/null', t[0], t[0]), 5);
			// (dead = no command line: gone, or a zombie its parent, the timer, reaps at its next tick; a process stuck in a driver
			// call dies when the call returns — not waited for beyond this)
			for (let i = 0; i < 20 && cmd() != ''; i++)
				sleep(100);
		}
	}
	fs.unlink(A.collect_pid);
	return was;
}

// a bounded trial's close, AFTER its restore: the archive made whole (the collector's own when it finished in time; else what it
// had gathered — `cut` —, or a manifest alone — `not-started` —, or, at the boot step, the archive marked `interrupted`), the
// settings read back against the saved values, and THE VERDICT LINE (beside the archive, in the system log, in the reply)
function bounded_close(e, by, outcome, was_running, t_up) {
	const C = collector();
	const arch = ROOT + e.bounded.archive;
	let how = 'complete', err = null;
	if (C) {
		const staged = fs.stat(C.stage(e)) != null;
		how = (by == 'boot') ? 'interrupted' : (was_running || (staged && fs.stat(arch))) ? 'cut' :
			fs.stat(arch) ? 'complete' : staged ? 'cut' : 'not-started';
		if (how != 'complete') {
			try { C.pack(e, how, by); } catch (x) { err = x.message; }
		}
	}
	else
		err = 'the evidence collector is not installed';
	const differs = [];
	for (let c in e.changes ?? []) {
		const nv = now_value(c);
		if (!nv.ok || !same(nv.v, c.old))
			push(differs, c.target);
	}
	const st = fs.stat(arch);
	const at = (by == 'boot' || t_up == null || e.bounded.armed_up_ms == null) ? null :
		int((t_up - e.bounded.armed_up_ms + 500) / 1000);
	const word = (outcome == 'partly') ? 'partly reverted' : 'reverted';
	const line = sprintf('%s: %s %s · archive %s · settings equal to the saved ones: %s', e.id, word,
		(at == null) ? 'at the boot after a restart (the trial was interrupted)' : sprintf('at %d s', at),
		st ? sprintf('%d bytes, %s', st.size, e.bounded.archive) : sprintf('none (%s)', err ?? 'nothing was written'),
		length(differs) ? 'no (' + join(', ', differs) + ')' : 'yes');
	mkdir_p(A.evidence, 0700);
	write_atomic(A.evidence + '/' + e.id + '.verdict', line + '\n', 0600);
	logline(line);
	return { line: line, reverted_at_s: at, archive: st ? e.bounded.archive : null, archive_bytes: st ? st.size : null,
		settings_equal: !length(differs), differs: differs, collection: how };
}

function revert_core(e, by, why, force, from_old) {
	// a bounded trial's collector first — killed, never waited for
	const bnd = !from_old && type(e.bounded) == 'object';
	const was_running = bnd ? collector_stop(e) : false;
	// (this write and `revert-failed` below are not waited on: the restore goes on whatever the flash takes, and the journal left as
	// it was restores the same values at the next boot)
	if (!from_old) {
		e.state = 'reverting';
		jwrite(A.open, e);
		test_stop('after-reverting');
	}
	const r = restore_all(e, by, force);
	const t_up = uptime_ms();
	const outcome = length(r.failed) ? 'revert-failed' : length(r.kept) ? 'partly' : 'reverted';
	if (outcome == 'revert-failed') {
		if (!from_old) {
			e.state = 'revert-failed';
			jwrite(A.open, e);
		}
		logline(sprintf('experiment %s could not be reverted: %s', e.id, r.failed[0].why));
		return { r: r, outcome: outcome, rep: null, bv: null };
	}
	let rep = null;
	const bv = bnd ? bounded_close(e, by, outcome, was_running, t_up) : null;
	if (from_old) {
		history_append(entry_of(e, outcome, why, { by_close: by }));
		fs.unlink(A.old + '/' + e.id + '.json');
	}
	else
		rep = close_open(e, outcome, why, by, bv ? { bounded: bv } : null);
	logline(sprintf('experiment %s %s by %s%s', e.id, outcome, by, why ? ': ' + why : ''));
	return { r: r, outcome: outcome, rep: rep, bv: bv };
}

// a revert as the revert / close verbs answer it
function do_revert(e, by, why, force, from_old) {
	const x = revert_core(e, by, why, force, from_old), r = x.r;
	if (x.outcome == 'revert-failed')
		return { ok: false, code: 'revert-failed', id: e.id, error: sprintf('%s could not be restored: %s', r.failed[0].target,
			r.failed[0].why), restored: r.restored, kept: r.kept, failed: r.failed, rc: 6 };
	const res = { ok: length(r.failed) == 0, code: (x.outcome == 'partly') ? 'partly' : 'reverted', id: e.id, restored: r.restored, kept: r.kept, failed: r.failed,
		restarted: r.restarted ?? [], olt: x.rep, error: length(r.failed) ? r.failed[0].why : null, rc: length(r.failed) ? 6 : 0 };
	if (x.bv)
		res.verdict = x.bv;
	return res;
}

// ---------------------------------------------------------------------------------------------- the attempt budget
// THE ATTEMPT RULE is fixes.uc's (attempt_gate: the OLT's verdicts, the limits, the cool-down — one copy, the assistant's too).
// Every agent re-registration is AUTOMATED (the cool-down holds it). counted false (no re-registration, or one the OLT cannot see):
// no gate. what: apply | undo; undo_of: the id an undo takes back (its refused apply passes at once). dry: report, never refuse
// -> { n, limit (dry only), warning, …the gate's counts }; a limit not acknowledged = the refusal (rc 3 attempt-limit)
function attempts_check(counted, ack, what, undo_of, dry) {
	const st = D.read_state(P);
	if (!counted)
		return { n: F.attempts_24h(st), limit: null, warning: null };
	const g = F.attempt_gate(P, st, { what: what, automated: true, undo_of: undo_of, ack: !!ack });
	if (g.limit && !dry)
		refuse(3, 'attempt-limit', attempt_ask(g), { attempts_24h: g.n, limit: g.limit, retry_in_s: g.retry_in_s });
	return g;
}

function attempt_by(e) {
	return D.assistant_trial(e) ? 'assistant' : 'agent';
}
function attempt_apply(id, rec) {
	const st = D.read_state(P);
	if (F.attempt_apply(P, st, 'agent:' + id, rec, attempt_by(rec)))
		F.state_save(P, st);
}

// the attempts a revert spends — THE attempt rule's undo (fixes.uc attempt_undo): only where the OLT sees it, after an apply it
// did not see. Never refused by a count; the cool-down is undo_gate's
function count_undo(e) {
	if (!length(filter(e.changes ?? [], rereg)))
		return;
	const st = D.read_state(P);
	if (F.attempt_undo(P, st, 'agent:' + e.id, e, attempt_by(e)))
		F.state_save(P, st);
}

function locked(fn) {
	rails();
	if (!F.lock(P))
		refuse(4, 'busy', 'another assistant or agent action is running; try again in a few seconds');
	HELD = true;
	let r = null;
	try { r = fn(); } catch (e) { r = { ok: false, code: 'internal', error: 'the agent API failed: ' + e.message, rc: 6 }; }
	if (HELD) {
		F.unlock(P);
		HELD = false;
	}
	return r;
}

function profile_preview(changes) {
	const set = {};
	let n = 0, file = null;
	for (let c in changes)
		if (c.kind == 'profile' && c.src != null)
			file = c.name;
	for (let c in changes) {
		const k = substr(c.target, 4);
		if (c.kind != 'uci' || c.derived || (index(PROFILE_KEYS, k) < 0 && !match(k, /^gpon\.u_[a-z0-9_]+\.[a-z_]+$/)))
			continue;
		if (file != null && k == 'gpon.onu.persona' && c.new == file)
			continue;                   // (the file's own choice: its plan is the preview)
		set[k] = (c.new == null) ? '' : c.new;
		n++;
	}
	if (file != null) {
		const d = PLANS[file];
		if (n)
			return { error: 'combined', detail: 'a profile file is previewed by its import plan, which judges the saved settings: ' +
				'try the file alone to see it, or the other identity changes alone' };
		if (type(d) != 'object')
			return { error: 'failed', detail: 'omng profile gave no plan for the file' };
		return { name: d.name, label: d.label ?? null, base: d.base ?? null, grade: d.grade ?? null, overrides: d.overrides ?? [],
			checks: d.checks ?? [] };
	}
	if (!n)
		return null;
	const r = F.bus_call(P, 'omcid', 'profile_resolve', { set: set });
	const d = r.reply;
	if (type(d) != 'object')
		return (r.status == 4 || r.status == -1) ?
			{ error: 'not_running', detail: 'omcid is not running: the changes are checked when it starts' } :
			{ error: 'failed', detail: sprintf('omcid did not answer the preview (ubus status %d)', r.status) };
	if (d.ok !== true)
		return { error: d.error ?? 'failed', detail: d.detail ?? null };
	const p = (type(d.persona) == 'object') ? d.persona : {};
	const ow = (type(d.owner) == 'object') ? d.owner : {};
	return { same: d.same, plan: d.plan, checks: d.checks, changes: ow.changes ?? [], suggest: d.suggest ?? [],
		cells: p.cells ?? [] };
}

const WAIT_GRACE_S = 180;
function bounded_wait(r) {
	for (let fn in AT_EXIT)
		fn();
	AT_EXIT = [];
	if (!JSON_OUT) {
		say(r);
		fs.stdout.flush();
	}
	const t0 = uptime_ms() ?? 0, limit = ((r.trial.revert_in_s ?? BOUNDED_MAX_S) + WAIT_GRACE_S) * 1000;
	let v = null;
	while (v == null && (uptime_ms() ?? 0) - t0 < limit) {
		sleep(1000);
		for (let h in history_lines())
			if (type(h) == 'object' && h.id == r.id && type(h.bounded) == 'object')
				v = h.bounded;
	}
	r.verdict = v;
	if (!JSON_OUT) {
		if (v)
			print(v.line + '\n');
		else
			warn(sprintf('omng agent: %s has no verdict yet: its revert has not completed (omng agent history --id %s)\n', r.id, r.id));
		exit(v ? 0 : 6);
	}
	if (!v) {
		r.ok = false;
		r.code = 'failed';
		r.error = sprintf('%s has no verdict yet: its revert has not completed', r.id);
	}
	reply(v ? 0 : 6, r);
}

function cmd_try(args) {
	const o = opts_parse(args, OPTS.try);
	if (!length(o.words))
		refuse(2, 'usage', 'try needs at least one CHANGE (TARGET=VALUE)');
	const max_s = int(conf('max_revert_after', '' + MAX_REVERT_S)) || MAX_REVERT_S;
	// --bounded (the header's THE BOUNDED TRIAL) — BOUNDED_MIN_S..BOUNDED_MAX_S s, default the maximum, alone
	const bounded = !!o.bounded;
	if (o.wait && !bounded)
		refuse(2, 'usage', '--wait waits for a bounded trial\'s revert: it goes with --bounded');
	if (bounded && (o.permanent || o.keep_if_held || o.across_reboot || o.heartbeat || o.join))
		refuse(2, 'usage', '--bounded always reverts at its deadline, as one experiment: leave out --permanent, --keep-if-held, ' +
			'--across-reboot, --heartbeat and --join');
	const rev = bounded ? (secs(o.revert_after, '--revert-after', BOUNDED_MAX_S) ?? BOUNDED_MAX_S) :
		(secs(o.revert_after, '--revert-after', max_s) ?? (int(conf('revert_after', '' + DEFAULT_REVERT_S)) || DEFAULT_REVERT_S));
	if (bounded && rev < BOUNDED_MIN_S)
		refuse(2, 'usage', sprintf('a bounded trial runs %d-%d seconds (its evidence is collected in its last %d)', BOUNDED_MIN_S,
			BOUNDED_MAX_S, COLLECT_S));
	const hb = secs(o.heartbeat, '--heartbeat', max_s);
	if (o.permanent && (o.revert_after || o.keep_if_held || o.heartbeat))
		refuse(2, 'usage', '--permanent has no revert time: leave out --revert-after, --keep-if-held and --heartbeat');
	if (o.note != null && length(o.note) > 200)
		refuse(2, 'usage', '--note takes at most 200 characters');
	let changes = map(o.words, (w, k) => parse_change(w, k));
	const sp = stdin_profile(changes);
	if (sp)
		refuse(2, 'usage', sp);             // (reply runs AT_EXIT: the private file of profile:- goes with every answer)
	const r = locked(() => {
		const open = readjson(A.open);
		// R5 (the second reader's R-1): a trial keeps its OPENER's origin — a change of another origin never joins it (an API call
		// joining the Connection assistant's trial made it the API's: gone from the page, the owner's Undo refused, reverted by the
		// switch). Splitting one trial between two origins is a design of its own; the join across origins is refused by name
		const other = type(open) == 'object' && (open.via ?? 'api') != VIA;
		if (type(open) == 'object' && type(open.bounded) == 'object' && o.join == open.id)
			return { ok: false, code: 'refused', error: bounded_busy(open, 'nothing can be added to it'), id: open.id, rc: 6 };
		if (other && o.join == open.id)
			return { ok: false, code: 'refused', error: (VIA == 'api') ?
				sprintf('experiment %s is the module\'s own trial (made by the Connection assistant or a profile import, not through ' +
					'agent access): nothing can be added to it here; wait for it to end, or ask the owner to undo it', open.id) :
				sprintf('experiment %s was made through agent access: nothing can be added to it here; confirm or revert it first',
					open.id), id: open.id, rc: 6 };
		if (type(open) == 'object' && o.join != open.id)
			return { ok: false, code: 'experiment-open', error: other ?
				sprintf('experiment %s is open, and it is %s: wait for it to end%s', open.id, (VIA == 'api') ?
					'the module\'s own trial (not made through agent access)' : 'a trial made through agent access',
					(VIA == 'api') ? ', or ask the owner to undo it' : ' or revert it') :
				sprintf('experiment %s is open: confirm or revert it first, or add to it with --join %s', open.id, open.id),
				id: open.id, rc: 6 };
		if (o.join && type(open) != 'object')
			return { ok: false, code: 'nothing-open', error: sprintf('no open experiment %s to join', o.join), rc: 7 };
		// a profile: change becomes its plain changes (and a profile:FILE its installation), and the changes of one option
		// become one, before anything is planned
		const px = profiles_expand(changes);
		if (px.error)
			return { ok: false, code: 'refused', error: px.error, errors: [ px.error ], rc: 6 };
		const cx = compose(px.changes);
		if (cx.error)
			return { ok: false, code: 'refused', error: cx.error, errors: [ cx.error ], rc: 6 };
		changes = cx.changes;
		const p = plan(changes, o.accept);
		const line = snapshot();
		const costs = costs_of(changes, line, !!o.permanent);
		if (length(p.errors))
			return { ok: false, code: 'refused', error: p.errors[0], errors: p.errors, rc: 6, changes: map(changes, view_of) };
		const counted = costs.counted;
		const view = map(changes, view_of);
		const needs_reboot = length(filter(changes, (c) => c.effect == 'next_boot' || c.effect == 'uboot')) > 0;
		// a bounded trial reverts without a reboot, and its evidence needs room and its collector
		if (bounded) {
			const why = bounded_refusal(changes, needs_reboot);
			if (why)
				return { ok: false, code: 'refused', error: why, errors: [ why ], rc: 6, changes: view };
		}
		if (o.dry_run) {
			const at = attempts_check(counted, o.i_understand, 'apply', null, true);
			const need = map(p.needs, (d) => '--accept-one-way=' + d);
			const asks = [];
			if (length(p.needs))
				push(asks, ask_owner(p.needs, null, 'pass ' + join(' ', need)));
			if (at.limit) {
				push(need, '--i-understand');
				push(asks, attempt_ask(at));
			}
			return { ok: true, code: 'dry-run', changes: view, diff: diff_of(view), effects: effects_of(view), attempts_24h: at.n,
				needs_reboot: needs_reboot, warning: at.warning, costs: costs, needs: need, ask: length(asks) ? join(' ', asks) : null,
				preview: profile_preview(changes), rc: 0 };
		}
		if (length(p.needs))
			return { ok: false, code: 'needs-ack', needs: map(p.needs, (d) => '--accept-one-way=' + d), rc: 3,
				changes: view, costs: costs,
				error: ask_owner(p.needs, null, 'pass ' + join(' ', map(p.needs, (d) => '--accept-one-way=' + d))) };
		const at = attempts_check(counted, o.i_understand, 'apply', null);
		// nothing to change
		if (!length(filter(changes, (c) => !same(c.old, c.new))))
			return { ok: true, code: 'unchanged', changes: view, attempts_24h: at.n, rc: 0 };
		const now = uptime_ms() ?? 0;
		// a TV delivery change: does TV reach the router at the apply (the timer's before.tv)
		const tv = length(filter(changes, (c) => c.judge == 'tv' && !same(c.old, c.new))) > 0;
		if (tv)
			line.tv = tv_reading(null);
		let e = open;
		if (!e) {
			const unit = fingerprint();
			// a bounded trial must come back at a power cut — the boot step reverts only a journal it can prove this
			// module's (its flash unique ID or its calibration): neither readable = refused, nothing written
			if (bounded && type(unit) == 'object' && unit.uid == null && unit.calibration == null)
				return { ok: false, code: 'refused', rc: 6, error: 'a bounded trial needs this module\'s flash unique ID or its ' +
					'calibration to be readable (the boot step reverts only a journal proven this module\'s): neither is; nothing was changed' };
			e = { version: 1, kind: 'experiment', id: next_id(), state: 'applying', unit: unit, boot: boot_id(),
				started_s: time(), started_up_ms: now, started_boot: boot8(), start_n: length(changes),
				applied_up_ms: now, revert_after_s: rev, permanent: !!o.permanent,
				keep_if_held: !!o.keep_if_held, across_reboot: !!o.across_reboot || needs_reboot, boots_kept: 0,
				reboot_announced: false, heartbeat_s: hb ?? 0, note: o.note, by: 'person', via: VIA, before: line, changes: [],
				olt_before: o.permanent ? null : olt_before(rev, tv) };
			if (bounded)
				e.bounded = { collect_s: COLLECT_S, archive: substr(A.evidence, length(ROOT)) + '/' + e.id + '.tgz',
					archive_max_kb: ARCHIVE_MAX_KB, mark: sprintf('experiment %s started:', e.id), armed_up_ms: null };
		}
		else {
			e.state = 'applying';
			// (the events' `joined` record: when, on which boot, how many changes this call added)
			e.joins = [ ...(e.joins ?? []), { up_ms: now, boot: boot8(), n: length(changes) } ];
			if (o.revert_after) e.revert_after_s = rev;
			if (needs_reboot || o.across_reboot) e.across_reboot = true;
			if (tv && type(e.before) == 'object' && e.before.tv == null)
				e.before.tv = line.tv;
			if (tv && type(e.olt_before) == 'object' && e.olt_before.tv == null)
				e.olt_before.tv = line.tv;
		}
		const unproven = (type(e.unit) == 'object' && e.unit.uid == null && e.unit.calibration == null) ?
			'this module has neither a readable flash unique ID nor a calibration to fingerprint its journal with: a reboot nobody ' +
			'announced moves this trial aside instead of reverting it (the timer, revert and the switch still revert it)' : null;
		const warning = join_warn(at.warning, unproven);
		for (let c in changes) {
			push(e.changes, { target: c.target, kind: c.kind, cfg: c.cfg, sec: c.sec, opt: c.opt, name: c.name, src: c.src,
				op: c.op, old: c.old, new: c.new, effect: c.effect, owner: c.owner, door: c.door, derived: c.derived, judge: c.judge,
				credential: c.credential, section: c.section, index: c.index });
		}
		const jc = {};
		for (let c in e.changes)
			if (c.judge && c.judge != 'line' && !same(c.old, c.new))
				jc[c.judge] = true;
		e.judge = sort(keys(jc));
		if (!jwrite(A.open, e))
			return { ok: false, code: 'failed', error: 'cannot write the journal ' + A.open + ' (flash full?)', rc: 6 };
		test_stop('after-applying');
		for (let c in changes)
			if (c.target == 'env:goi_config') {
				const back = readjson(A.open);
				const mine = filter(back.changes, (x) => x.target == 'env:goi_config');
				if (!length(mine) || mine[length(mine) - 1].old !== c.old) {
					fs.unlink(A.open);
					return { ok: false, code: 'failed', error: 'the stored copy of goi_config does not read back the same: nothing written', rc: 6 };
				}
			}
		// apply, in order; a failure undoes this call's changes (reverse) and closes it
		const base = length(e.changes) - length(changes);
		// n: how many of this call's changes are made, err: why the call ends. A change that could not be put back leaves the
		// journal open as it is on flash (`applying`): a revert, else the boot step, restores the rest
		const undo_call = (n, err) => {
			const back = restore_all({ id: e.id, changes: slice(e.changes, base, base + n), before: e.before }, 'person', true);
			const failed = back.failed[0];
			if (!failed && base == 0) {
				e.changes = slice(e.changes, 0, n);
				journal_close(entry_of(e, 'apply-failed', err));
			}
			else if (!failed) {
				e.changes = slice(e.changes, 0, base);
				e.state = 'trial';
				// (a trial whose journal cannot be written has no timer after a start of the service: reverted whole)
				if (jwrite(A.open, e))
					timer('start');
				else
					revert_core(e, 'person', 'the journal could not be written', true, false);
			}
			render_doc();
			return { ok: false, code: 'failed', rc: 6, error: err + (failed ? sprintf('; %s could not be put back (%s): omng agent ' +
				'revert %s tries it again, and so does the next start of the module', failed.target, failed.why, e.id) :
				'; the changes of this call were undone') };
		};
		const ann = {};                                     // (this call's packages, announced once each after the last change)
		for (let i = 0; i < length(changes); i++) {
			const c = e.changes[base + i];
			if (same(c.old, c.new) || c.derived) continue;        // (a derived change is its owner's write: kept, never made here)
			const err = put(c, c.new, ann);
			if (!err)
				test_stop('after-change-' + (i + 1));
			if (err)
				return undo_call(i + 1, sprintf('%s: %s', c.target, err));
		}
		announce(ann);
		// (an apply the OLT cannot see — O1 — is marked on the journal and counted at the close if the line came back)
		if (costs.reregistrations)
			attempt_apply(e.id, e);
		const view2 = map(changes, view_of);
		// THE SECOND WRITE of the journal is what the promise of this call rests on — the revert's deadline (a trial), the
		// values a later revert restores (a permanent change). On a flash too full for it the call fails as one whose change
		// could not be made: what it changed is undone
		const undo_unrecorded = () => {
			count_undo({ id: e.id, via: e.via, note: e.note, apply_uncounted: e.apply_uncounted, changes: slice(e.changes, base) });
			return undo_call(length(changes), 'cannot write the journal ' + A.open + ' (flash full?)');
		};
		if (e.permanent) {
			e.state = 'kept';
			mkdir_p(A.old, 0700);
			if (!jwrite(A.old + '/' + e.id + '.json', e))
				return undo_unrecorded();
			close_open(e, 'kept', 'permanent', e.by);
			prune_old(e.id);
			render_doc();
			return { ok: true, code: 'applied', id: e.id, changes: view2, trial: null, attempts_24h: at.n + (counted ? 1 : 0),
				needs_reboot: needs_reboot, warning: warning, costs: costs, rc: 0 };
		}
		const now2 = uptime_ms() ?? now;
		e.state = 'trial';
		if (!open || o.revert_after)
			e.deadline_up_ms = now2 + e.revert_after_s * 1000;
		if (hb != null) e.heartbeat_s = hb;
		if (o.keep_if_held) e.keep_if_held = true;
		if (bounded) e.bounded.armed_up_ms = now2;
		if (!jwrite(A.open, e))
			return undo_unrecorded();
		test_stop('after-trial');
		// (the syslog line FIRST for a bounded trial: its collector takes the system log from it on — e.bounded.mark)
		logline(sprintf('experiment %s %s: %s', e.id, open ? 'joined' : 'started', join(', ', map(changes, (c) => c.target))));
		timer('start');
		// a bounded trial never stays applied without its revert timer — none running within TIMER_WAIT_S of the start:
		// reverted now, refused
		if (bounded && !timer_running(TIMER_WAIT_S)) {
			revert_core(e, 'person', 'the revert timer did not start', true, false);
			render_doc();
			return { ok: false, code: 'failed', rc: 6, id: e.id, error: 'the revert timer did not start, so the changes were reverted at once' };
		}
		render_doc();
		return { ok: true, code: 'applied', id: e.id, changes: view2, attempts_24h: at.n + (counted ? 1 : 0), needs_reboot: needs_reboot,
			olt_before: e.olt_before ?? null, trial: bounded ? { revert_in_s: int((e.deadline_up_ms - now2 + 999) / 1000), keep_if_held: false,
				across_reboot: false, heartbeat_s: 0, bounded: true, collect_in_s: max(0, int((e.deadline_up_ms - now2) / 1000) - COLLECT_S),
				archive: e.bounded.archive } :
				{ revert_in_s: int((e.deadline_up_ms - now2 + 999) / 1000), keep_if_held: e.keep_if_held,
				across_reboot: e.across_reboot, heartbeat_s: e.heartbeat_s },
			warning: needs_reboot ? ((warning ? warning + '; ' : '') + 'a change takes effect at the next boot: this trial survives one ' +
				'announced reboot (omng agent do reboot)') : warning,
			revert_costs: counted ? 'a revert of this trial is another re-registration attempt' : null, costs: costs, rc: 0 };
	});
	if (bounded && o.wait && r.ok && r.code == 'applied')
		bounded_wait(r);
	reply(r.rc, r);
}


// ---------------------------------------------------------------------------------------------- confirm / revert / extend
function pick_id(want) {
	const open = readjson(A.open);
	if (want != null && !match(want, /^E[0-9]{1,6}$/))
		refuse(2, 'usage', sprintf('"%s" is not an experiment id (E<number>)', want));
	return { open: (type(open) == 'object') ? open : null, want: want };
}


// keep the open trial; by: person | timer (the timer's --keep-if-held verdict)
function keep_open(want, by) {
	const p = pick_id(want);
	if (!p.open || (p.want && p.want != p.open.id))
		return { ok: false, code: 'nothing-open', error: p.want ? sprintf('%s is not the open experiment', p.want)
			: 'no experiment is open', rc: 7 };
	const e = p.open;
	if (e.state != 'trial')
		return { ok: false, code: 'not-trial', error: sprintf('experiment %s is %s, not on trial', e.id, e.state), rc: 6 };
	if (type(e.bounded) == 'object')
		return { ok: false, code: 'refused', error: bounded_busy(e, 'it cannot be kept'), rc: 6 };
	e.state = 'kept';
	mkdir_p(A.old, 0700);
	// (kept = revertible later: without its record the trial stays open and reverts at its deadline)
	if (!jwrite(A.old + '/' + e.id + '.json', e))
		return { ok: false, code: 'failed', id: e.id, error: sprintf('cannot write the record of %s (flash full?), so it was not kept: ' +
			'the trial goes on and reverts at its deadline', e.id), rc: 6 };
	const rep = close_open(e, 'kept', (by == 'timer') ? 'kept-by-verifier' : null, by);
	prune_old(e.id);
	if (by != 'timer') timer('stop');
	render_doc();
	return { ok: true, code: 'kept', id: e.id, olt: rep, rc: 0 };
}

function undo_gate(e, by, trigger, ack) {
	// a bounded trial's revert is never held — it reverts at its deadline whatever the OLT has said (its apply was
	// counted; count_undo still counts this one)
	if (type(e.bounded) == 'object')
		return null;
	if (!length(filter(e.changes ?? [], rereg)) || !F.olt_sees(F.line_state(P)))
		return null;
	const st = D.read_state(P);
	// the timer's refusal candidate: THE attempt rule counts the CONSECUTIVE real rejections (after our Password, the LOID verdict)
	// since the apply and its last accepted O5; the credential trial reverts at REJECT_K (an OLT may reject a correct one for a few
	// windows, then admit it). O7 (disabled) reverts by itself: the OLT switched the module off, no window will come.
	// Fewer = the trial goes on (rc 3 pending; the timer asks again at the next fall)
	if (by == 'timer' && (trigger == 'refused' || trigger == 'disabled')) {
		const n = (trigger == 'refused') ? F.attempt_rejections(P, st, 'agent:' + e.id) : F.REJECT_K;
		if (n < F.REJECT_K)
			return { ok: false, code: 'pending', rc: 3, id: e.id,
				error: sprintf('the OLT rejected the change %d time(s) in a row; it reverts at %d: the trial goes on', n, F.REJECT_K) };
		if (F.attempt_mark(st, 'agent:' + e.id, 'refused'))
			F.state_save(P, st);
	}
	if (!(by == 'person' || (by == 'timer' && trigger == 'deadline')))
		return null;
	const g = F.attempt_gate(P, st, { what: 'undo', automated: true, undo_of: 'agent:' + e.id, ack: !!ack });
	if (!g.limit)
		return null;
	return { ok: false, code: 'attempt-limit', rc: 3, id: e.id, attempts_24h: g.n, limit: g.limit, retry_in_s: g.retry_in_s,
		error: (by == 'person') ? attempt_ask(g) : sprintf('the revert waits for the outcome of the change it takes back (%d s at most)',
			g.retry_in_s) };
}

// what an experiment id names when it is neither open nor kept: closed (and how), or never made
function closed_why(id) {
	let last = null;
	for (let h in history_lines())
		if (type(h) == 'object' && h.id == id)
			last = h;
	if (last == null) {
		const n = int(trim(fs.readfile(A.seq) ?? '0'));
		return { ok: false, code: 'no-such-experiment', rc: 7, error: sprintf('there is no experiment %s (%s)', id,
			n ? sprintf('the newest is E%d', n) : 'none was made yet') };
	}
	if (last.kind != 'experiment' && last.outcome == 'done')
		return { ok: false, code: 'not-revertible', rc: 7, error: sprintf('%s is a %s that changed nothing the API keeps, so there ' +
			'is nothing to undo', id, (last.kind == 'run') ? 'command run' : 'recorded action') };
	if (last.outcome == 'kept' || (last.kind == 'run' && last.revertible))
		return { ok: false, code: 'not-revertible', rc: 7, error: sprintf('%s was kept, but its old values are no longer kept ' +
			'(the oldest go first beyond 32 KiB)', id) };
	return { ok: false, code: 'not-revertible', rc: 7, error: sprintf('%s is closed already: %s%s (omng agent history --id %s)', id,
		last.outcome ?? 'closed', last.by_close ? ' by ' + last.by_close : '', id) };
}

function person_note(e, text) {
	if (text != null && text != '')
		e.note = (e.note != null && e.note != '') ? e.note + ' | revert: ' + text : 'revert: ' + text;
}

// undo the open experiment (or a kept one by id); by: person | timer | switch; trigger (the timer's): deadline | refused | null;
// ack: the person's --i-understand (the cool-down)
function revert_open(want, by, why, force, trigger, ack) {
	const p = pick_id(want);
	const sys_why = (by == 'person') ? null : why;
	// the switch going off reverts the API's experiment only (VIA above; a journal written before `via` existed: the API's). A
	// trial of the module's own program stays open — its timer judges it, as with the API on
	if (by == 'switch' && p.open && (p.open.via ?? 'api') != 'api') {
		logline(sprintf('agent access switched off: the open trial %s was not made through agent access, so it goes on until its ' +
			'own end', p.open.id));
		return { ok: true, code: 'nothing-open', rc: 0 };
	}
	if (p.open && (!p.want || p.want == p.open.id)) {
		const held = undo_gate(p.open, by, trigger, ack);
		if (held)
			return held;
		if (by == 'person') person_note(p.open, why);
		count_undo(p.open);
		const res = do_revert(p.open, by, sys_why, !!force, false);
		if (by != 'timer' && res.code != 'revert-failed') timer('stop');
		render_doc();
		return res;
	}
	if (p.want) {
		const rec = readjson(A.old + '/' + p.want + '.json');
		if (type(rec) != 'object')
			return closed_why(p.want);
		const held = undo_gate(rec, by, trigger, ack);
		if (held)
			return held;
		if (by == 'person') person_note(rec, why);
		count_undo(rec);
		const res = do_revert(rec, by, sys_why, !!force, true);
		render_doc();
		return res;
	}
	return { ok: false, code: 'nothing-open', error: 'no experiment is open (name a confirmed one: revert E<n>)', rc: 7 };
}

function cmd_confirm(args) {
	const o = opts_parse(args, OPTS.confirm);
	if (length(o.words) > 1)
		refuse(2, 'usage', 'confirm takes at most one experiment id');
	const r = locked(() => keep_open(o.words[0], 'person'));
	reply(r.rc, r);
}

function cmd_revert(args) {
	const o = opts_parse(args, OPTS.revert);
	if (length(o.words) > 1)
		refuse(2, 'usage', 'revert takes at most one experiment id');
	const r = locked(() => revert_open(o.words[0], 'person', o.why, o.force, null, o.i_understand));
	reply(r.rc, r);
}

// `close revert timer|switch [--why TEXT] [--trigger deadline|refused]` · `close keep timer`: the system's closes (above); never an
// API verb. --trigger (the timer's): deadline = the trial's time ran out (the cool-down may hold it: rc 3, the timer calls again);
// refused = the OLT refused the trial's new credentials (ag_timer.c: seen from the driver — stored on the apply's attempt)
function cmd_close(args) {
	const o = opts_parse(args, OPTS.close);
	const act = o.words[0], by = o.words[1];
	if (length(o.words) != 2 || !((act == 'revert' && (by == 'timer' || by == 'switch')) || (act == 'keep' && by == 'timer')))
		refuse(2, 'usage', 'close revert timer|switch [--why TEXT] [--trigger deadline|refused|disabled], or close keep timer');
	if (o.trigger != null && !(by == 'timer' && act == 'revert' && index([ 'deadline', 'refused', 'disabled' ], o.trigger) >= 0))
		refuse(2, 'usage', '--trigger is the timer\'s revert only: deadline, refused or disabled');
	const r = locked(() => (act == 'keep') ? keep_open(null, by) : revert_open(null, by, o.why, false, o.trigger, false));
	reply(r.rc, r);
}

function cmd_extend(args) {
	const o = opts_parse(args, OPTS.extend);
	const max_s = int(conf('max_revert_after', '' + MAX_REVERT_S)) || MAX_REVERT_S;
	const add = secs(o.by, '--by', max_s);
	if (add == null)
		refuse(2, 'usage', 'extend needs --by SECONDS');
	const r = locked(() => {
		const p = pick_id(o.words[0]);
		if (!p.open || (p.want && p.want != p.open.id) || p.open.state != 'trial')
			return { ok: false, code: 'nothing-open', error: 'no experiment on trial to extend', rc: 7 };
		if (type(p.open.bounded) == 'object')
			return { ok: false, code: 'refused', error: bounded_busy(p.open, 'it cannot be extended'), rc: 6 };
		const now = uptime_ms() ?? 0;
		let dl = max(p.open.deadline_up_ms ?? now, now) + add * 1000;
		let warning = null;
		if (dl - now > max_s * 1000) {
			dl = now + max_s * 1000;
			warning = sprintf('a trial runs at most %d s from now', max_s);
		}
		p.open.deadline_up_ms = dl;
		if (!jwrite(A.open, p.open))
			return { ok: false, code: 'failed', id: p.open.id, error: 'cannot write the journal ' + A.open + ' (flash full?): the ' +
				'trial keeps the deadline it had', rc: 6 };
		render_doc();
		return { ok: true, code: 'extended', id: p.open.id, revert_in_s: int((dl - now + 999) / 1000), warning: warning, rc: 0 };
	});
	reply(r.rc, r);
}

// ---------------------------------------------------------------------------------------------- do / run
// the moment an action or a command STARTS, on both clocks of a history line (entry_of's rule: wall s + uptime ms of that boot)
function started_now() {
	return { s: time(), up_ms: uptime_ms(), boot: boot8() };
}

function action_entry(kind, id, by, why, extra, start) {
	const up = uptime_ms();
	const h = { id: id, kind: kind, by: by, note: why, started_s: start.s, closed_s: time(), started_up_ms: start.up_ms,
		started_boot: start.boot, closed_up_ms: up, closed_boot: boot8(), boot: start.boot, outcome: 'done', revertible: false,
		changes: [] };
	for (let k in (extra ?? {})) h[k] = extra[k];
	return h;
}

function cmd_do(args) {
	const o = opts_parse(args, OPTS.do);
	const act = o.words[0];
	if (length(o.words) != 1 || !act)
		refuse(2, 'usage', 'do takes one ACTION: reregister, restart:SERVICE, reboot');
	const r = locked(() => {
		const bo = bounded_open();
		if (bo)
			return { ok: false, code: 'refused', error: bounded_busy(bo, 'wait for its revert'), rc: 6 };
		let counted = false;
		if (act == 'reregister' || act == 'reboot' || act == 'restart:omcid') counted = true;
		else if (!match(act, /^restart:[a-z0-9_.-]{1,40}$/))
			return { ok: false, code: 'usage', error: sprintf('unknown action "%s" (reregister, restart:SERVICE, reboot)', act), rc: 2 };
		if (act == 'restart:omci_agent')
			return { ok: false, code: 'refused', error: 'omci_agent runs the revert timer: restarting it is never needed', rc: 6 };
		const at = attempts_check(counted && F.olt_sees(F.line_state(P)), o.i_understand, 'apply', null);
		const id = next_id();
		const start = started_now();
		let rc = 0, detail = null;
		if (act == 'reregister') {
			const b = F.bus_call(P, 'omcid', 'reregister', { by: 'agent' });
			rc = (b.status == 0) ? 0 : 1;
			detail = (b.status == 0) ? null : 'omcid did not answer';
		}
		else if (act == 'restart:omcid') {
			rc = sh(argv_cmd([ A.config_onu, 'omcid_restart_process', 'agent' ]), 60).rc;
		}
		else if (substr(act, 0, 8) == 'restart:') {
			const s = substr(act, 8);
			if (!fs.stat(ROOT + '/etc/init.d/' + s))
				return { ok: false, code: 'refused', error: sprintf('there is no service %s', s), rc: 6 };
			rc = sh(argv_cmd([ ROOT + '/etc/init.d/' + s, 'restart' ]), 120).rc;
		}
		if (counted && act != 'reboot') attempt_apply(id, null);
		if (act == 'reboot') {
			const open = readjson(A.open);
			if (type(open) == 'object' && open.state == 'trial' && open.across_reboot) {
				open.reboot_announced = true;
				if (!jwrite(A.open, open))
					return { ok: false, code: 'failed', id: id, action: act, rc: 6, attempts_24h: at.n, error: sprintf('cannot write ' +
						'the journal %s (flash full?): the reboot was not made, it would have reverted experiment %s', A.open, open.id) };
			}
			attempt_apply(id, null);
			history_append(action_entry('action', id, 'person', o.why, { action: act, rc: 0 }, start));
			render_doc();
			const rr = sh(argv_cmd([ A.reboot_unit, 'reboot_unit', '--why', 'the agent API (omng agent do reboot, ' + id + ')' ]), 30);
			return { ok: rr.rc == 0, code: rr.rc == 0 ? 'done' : 'failed', id: id, action: act, rc: rr.rc == 0 ? 0 : 6,
				error: rr.rc == 0 ? null : 'the reboot could not be started', attempts_24h: at.n + 1,
				warning: (type(open) == 'object' && !open.across_reboot) ? sprintf('experiment %s is open without --across-reboot: the ' +
					'boot reverts it', open.id) : at.warning };
		}
		history_append(action_entry('action', id, 'person', o.why, { action: act, rc: rc }, start));
		render_doc();
		return { ok: rc == 0, code: rc == 0 ? 'done' : 'failed', id: id, action: act, rc: rc == 0 ? 0 : 6,
			error: rc == 0 ? null : (detail ?? sprintf('%s failed (exit %d)', act, rc)), attempts_24h: at.n + (counted ? 1 : 0),
			warning: at.warning };
	});
	reply(r.rc, r);
}

// the shared lock kept FRESH while a long command runs (fixes.uc's lock() takes over a lock older than 60 s, so a `run` holding it
// longer would lose it to the next caller): a background shell renews the lock's stamp every 20 s while this process lives
// and the lock exists, then ends by itself
function lock_keeper() {
	const pid = int(split(trim(fs.readfile('/proc/self/stat') ?? '0'), ' ')[0] ?? '0');
	if (pid > 0)
		sh(sprintf('(while [ -d %s ] && kill -0 %d 2>/dev/null; do cut -d. -f1 /proc/uptime >%s; sleep 20; done) >/dev/null 2>&1 ' +
			'</dev/null &', q(P.lock), pid, q(P.lock + '/up')), 5);
}

function cmd_run(args) {
	const o = opts_parse(args, OPTS.run);
	const words = o.rest ?? [];
	if (length(o.words) || !length(words))
		refuse(2, 'usage', 'run takes the command after --: omng agent run -- COMMAND ARGS');
	const tmo = secs(o.timeout, '--timeout', 600) ?? 60;
	const own = owner_only(words);
	if (own)
		refuse(6, 'refused', own);
	rails();
	const r = locked(() => {
		// a run holds the lock for its whole command — a bounded trial's revert would wait for it
		const bo = bounded_open();
		if (bo)
			return { ok: false, code: 'refused', error: bounded_busy(bo, 'wait for its revert'), rc: 6 };
		const scan = door_scan(words);
		const doors = scan.doors;
		const missing = filter(doors, (d) => !o.accept[d]);
		if (length(missing))
			return { ok: false, code: 'needs-ack', rc: 3, needs: map(missing, (d) => '--accept-one-way=' + d),
				error: ask_owner(missing, 'the command: ' + join('; ', scan.why), 'pass ' + join(' ', map(missing,
					(d) => '--accept-one-way=' + d))) };
		const before = {};
		for (let cls in keys(RUN_KEEP)) {
			const x = keep_read(cls);
			if (!x.ok)
				return { ok: false, code: 'failed', rc: 6, error: ENV_UNREADABLE + ': what the command would change there could not ' +
					'be saved, so it was not run' };
			before[cls] = x.v;
		}
		const undo0 = run_undos(before.env);
		const cred0 = cred_values(before.env);
		const id = next_id();                       // (reserved before the command: under the lock, never taken twice)
		lock_keeper();
		const dir = fs.mkdtemp(ROOT + '/tmp/agent_run.XXXXXX');
		const start = started_now();
		const t0 = start.up_ms ?? 0;
		const started_s = start.s;
		// THE CAPTURE IS BOUNDED: the reply keeps the last RUN_TAIL bytes of each stream, so that is all that is
		// kept — each stream through `tail -c` (a buffer of that size), never the whole output in a file in /tmp (RAM) read back
		// whole. The command under its OWN timeout: in a pipeline the shell no longer execs it, and the outer one (a backstop)
		// would stop the shell alone; pipefail = the command's status. A process the command leaves running with its output
		// open is waited for (until the timeout), as a pipe is
		const x = sh(sprintf('set -o pipefail; { timeout %d %s 2>&1 >&3 3>&- </dev/null | tail -c %d >%s 3>&-; } 3>&1 | ' +
			'tail -c %d >%s', tmo, argv_cmd(words), RUN_TAIL, q(dir + '/err'), RUN_TAIL, q(dir + '/out')), tmo + 10);
		const out = fs.readfile(dir + '/out') ?? '', err = fs.readfile(dir + '/err') ?? '';
		fs.unlink(dir + '/out');
		fs.unlink(dir + '/err');
		fs.rmdir(dir);
		// what it changed: each a change with its old and new value, as a trial's (the revert's changed-since rule then applies)
		let snap = [];
		let warning = null, env1 = null;
		for (let cls in keys(RUN_KEEP)) {
			let a = keep_read(cls);
			for (let i = 0; i < 2 && !a.ok; i++) {
				sleep(2000);
				a = keep_read(cls);
			}
			if (!a.ok) {
				warning = ENV_UNREADABLE + ' after the command: what it changed there is not known, so it cannot be reverted';
				continue;
			}
			if (cls == 'env')
				env1 = a.v;
			snap = [ ...snap, ...keep_diff(cls, before[cls], a.v) ];
		}
		for (let c in snap)
			classify(c, null);
		// no credential's value reaches the history through the command line either, changed or not, typed or stored (cred_line)
		const shown_argv = substr(cred_line(join(' ', words), uniq([ ...cred0, ...cred_values(env1) ])), 0, 400);
		// RUN_UNDO: a pending undo the command left in a program's own record makes the run that program's — its undo is the
		// revert, nothing else the snapshot saw is restored
		// (env1 null: the settings after the command could not be read — the reset's record is not known then)
		const undo1 = run_undos(env1);
		const cancels = [];
		for (let k in keys(undo1))
			if (!undo0[k])
				push(cancels, { target: 'cmd:' + join(' ', undo1[k]), kind: 'cancel', argv: undo1[k], old: 'cancelled', new: 'pending',
					effect: 'next_boot' });
		for (let c in cancels)
			classify(c, null);
		// a record the command REMOVED (omci_assist undo ID, unit_env reset --cancel, any spelling) makes the run the program's
		// too, with nothing for the revert to do: restoring the snapshot would put a fix back behind the assistant's record, or
		// re-arm a reset to defaults that no one acknowledged
		const lost = (env1 == null) ? filter(keys(undo0), (k) => substr(k, 0, 7) == 'assist:' && !undo1[k]) :
			filter(keys(undo0), (k) => !undo1[k]);
		for (let k in lost)
			warning = join_warn(warning, sprintf('%s was taken back by this command; revert does not redo it (run the program\'s ' +
				'own command again)', (k == 'unit_env_reset') ? 'the pending reset to defaults' :
				sprintf('the Connection assistant\'s fix %s', substr(k, 7))));
		const changes = length(cancels) ? cancels : length(lost) ? [] : snap;
		let kept = length(changes) > 0;
		if (kept) {
			const e = { version: 1, kind: 'run', id: id, state: 'kept', unit: fingerprint(), boot: boot_id(), started_s: started_s,
				started_up_ms: t0, started_boot: start.boot, by: 'person', note: o.why, argv: shown_argv, changes: changes };
			mkdir_p(A.old, 0700);
			if (!jwrite(A.old + '/' + id + '.json', e))
				kept = false;
			else
				prune_old(id);
		}
		history_append(action_entry('run', id, 'person', o.why, { rc: x.rc, argv: shown_argv, revertible: kept,
			changes: [ ...map(doors, (d) => ({ target: 'door:' + d, kind: 'door', door: d })), ...map(changes, (c) => change_view(c)) ] },
			start));
		render_doc();
		return { ok: true, code: 'done', id: id, exit: x.rc, duration_ms: (uptime_ms() ?? t0) - t0,
			stdout_tail: substr(out, -RUN_TAIL), stderr_tail: substr(err, -RUN_TAIL), doors: doors, revertible: kept,
			saved: map(changes, (c) => c.target), warning: join_warn(kept ? sprintf('what it changed is kept: omng agent revert %s undoes it',
				id) : null, warning), rc: 0 };
	});
	reply(r.rc, r);
}
// ---------------------------------------------------------------------------------------------- boot (step A)
function cmd_boot(args) {
	if (args[0] == 'rest') {                // (what the start left for later: an open experiment is not its business)
		render_doc();
		exit(0);
	}
	opts_parse(args, {});
	history_clean_once();                   // (the history's run lines recorded unmasked: once)
	const e = readjson(A.open);
	if (type(e) == 'object') {
		rails();
		// one announced reboot: the trial goes on from this boot (the window restarts — the engine's rule)
		if (e.state == 'trial' && e.across_reboot && e.reboot_announced && (e.boots_kept ?? 0) < 1) {
			e.boots_kept = (e.boots_kept ?? 0) + 1;
			e.reboot_announced = false;
			e.boot = boot_id();
			const now = uptime_ms() ?? 0;
			e.applied_up_ms = now;
			e.deadline_up_ms = now + (e.revert_after_s ?? DEFAULT_REVERT_S) * 1000;
			e.before = snapshot();
			// (its deadline on this boot's clock is what reverts it: not on flash, reverted now)
			if (jwrite(A.open, e))
				logline(sprintf('experiment %s kept for the boot it announced; it reverts in %d s unless confirmed', e.id, e.revert_after_s));
			else
				revert_core(e, 'boot', 'the journal could not be written for the boot it announced', false, false);
		}
		else {
			const why = (e.state == 'trial') ? 'the module restarted without an announced reboot' :
				sprintf('the module restarted while the experiment was %s', e.state);
			revert_core(e, 'boot', why, false, false);
		}
	}
	render_doc();
	exit(0);
}

// ---------------------------------------------------------------------------------------------- collect (the timer's)
// `collect E<n>`: a bounded trial's evidence, while it is still in force. Started by the revert timer alone
// (ag_timer.c: COLLECT_S before the deadline, in a session of its own, its pid in A.collect_pid) — no `omng agent` verb and no
// rpcd method reaches it. Takes no lock and writes no journal: the revert never waits for it (collector_stop kills it). The work
// is trial_collect.uc's; in_force() is asked before each item. Exit 0 packed · 7 nothing to collect (no such bounded trial on
// trial) · 6 the collection failed (what it had is packed by the close); its reply (--json): id, bytes (the archive's)
function cmd_collect(args) {
	const o = opts_parse(args, OPTS.collect);
	const id = o.words[0];
	if (length(o.words) != 1 || !match(id ?? '', /^E[0-9]{1,6}$/))
		refuse(2, 'usage', 'collect takes one experiment id (E<n>)');
	const in_force = () => {
		const x = readjson(A.open);
		return type(x) == 'object' && x.id == id && x.state == 'trial' && type(x.bounded) == 'object';
	};
	if (!in_force())
		refuse(7, 'nothing-open', sprintf('%s is not a bounded trial in force: nothing to collect', id), { id: id });
	const C = collector();
	if (!C) {
		logline(sprintf('experiment %s: its evidence collector is not installed', id));
		refuse(6, 'failed', 'the evidence collector is not installed', { id: id });
	}
	const r = C.collect(readjson(A.open), in_force);
	reply(r.ok ? 0 : 6, r.ok ? { ok: true, code: 'collected', id: id, bytes: r.bytes } :
		{ ok: false, code: 'failed', id: id, bytes: null, error: 'the collection stopped before its archive was packed (the close packs ' +
			'what it gathered)' });
}

let SIGNALED = null;
function on_signal(n) {
	SIGNALED = n;
}
for (let sg in [ 'TERM', 'HUP', 'INT', 'PIPE' ])
	signal(sg, on_signal);

const verb = ARGV[0];
const rest = slice(ARGV, 1);
VERB = verb;
if (index(rest, '--json') >= 0) JSON_OUT = true;
if (verb == 'try') cmd_try(rest);
else if (verb == 'confirm') cmd_confirm(rest);
else if (verb == 'revert') cmd_revert(rest);
else if (verb == 'extend') cmd_extend(rest);
else if (verb == 'do') cmd_do(rest);
else if (verb == 'run') cmd_run(rest);
else if (verb == 'boot') cmd_boot(rest);
else if (verb == 'close') cmd_close(rest);
else if (verb == 'collect') cmd_collect(rest);
else if (verb == 'doc') { render_doc(); exit(0); }
else refuse(2, 'usage', sprintf('unknown verb "%s"', verb ?? ''));
