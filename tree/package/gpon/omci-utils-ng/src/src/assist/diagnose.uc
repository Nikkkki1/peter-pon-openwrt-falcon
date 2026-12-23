// SPDX-License-Identifier: GPL-2.0-only
// diagnose.uc — the Connection Assistant's diagnoser. Installed as /usr/share/omci-ng/assist/diagnose.uc. A script, not a module:
// `loadfile(path)()` returns the API below (the CLI omci_assist and luci.gpon load it that way):
//   collect(opts)   read every input -> an inputs object. Never throws: a missing or unreadable input is null and named in
//                   inputs.missing.
//   diagnose(inp)   PURE (no I/O): inputs -> the assist.json document: five stages, the OLT, findings (each with its fix), the
//                   firmware guard, the recording, the fixes applied earlier.
//   run(opts)       collect + diagnose.
//   fingerprint(opts)  the identity of collect()'s file inputs (+ whether each document's writer runs): a kept diagnosis's key.
//   paths(root)     every path the assistant reads or writes, prefixed with root ('' on the unit).
// opts: { root: '' (OMCI_ASSIST_ROOT: a sandbox prefix for EVERY path, commands included), trace: FILE (a recorded
//         `omci_trace --json` output instead of running omci_trace), no_trace: bool, service_map: FILE (omcid's Service Map
//         from a file — a test, a saved report — instead of the running omcid's), read_json: function (the caller's document
//         reader: rpcd's DOC-CACHE doc_read; absent: each file read and parsed here), ubus: a connection (the caller's — rpcd's
//         luci.gpon hands its own; absent: one opened here, at ubus_socket when given), omcid_answering: false (rpcd's back-off
//         after omcid did not answer it), wall_s: the wall clock (a test pins it), gem_map: [ { id, idx, is_omci } ] (the
//         chip's GEM ports: rpcd's cached `omng qos_hw` gem_ports — the traffic stage then follows each service; absent: only
//         the port totals), keep: function (the caller's store of texts that are pure functions of files — rpcd's RPC-CACHE:
//         the registry's parsed table is kept there; absent: read_keys starts config_onu once per process) }
//
// Wording standard for every `text` / `detail`: a person who knows nothing about GPON understands it — no hex, no ME
// numbers, no jargon without a gloss, at most 20 words per sentence, say what to DO. Numbers and technical names go into
// `facts` (the page's "Details"). Terms: the operator (the company), the OLT (its equipment), the module (the SFP), the
// router; no personification; "you" only for the user's own actions.
// No credential is ever read or written here: this file never asks UCI for a password, a LOID or goi_config, and assist.json
// carries no serial number either.
'use strict';

const fs = require('fs');
const uci = require('uci');
const math = require('math');

const VERSION = 1;

const LIGHT_LOW_DBM = -27;
const LIGHT_HIGH_DBM = -8;          // class B+ receiver overload (INFERENCE: G.984.2)
const SETTLE_S = 60;                // a PLOAM state held this long is "stuck", not "in progress"
const OMCI_SILENT_S = 60;
const FLAP_WINDOW_S = 600;
const FLAP_MIN = 3;
const PASSWORD_WINDOW_MS = 30000;   // a Deactivate / Disable within 30 s of our Password answer is its verdict
const RSSI_MW_DIV = 131072.0;      // sfp_i2c's own DDM conversion: mW = rssi * 2^-17 (sfp_daemon.c:159, DATA)
const REFUSALS_MAX = 16;            // assist.json `refusals`: the newest refused answers (as many as omci_stats.json's last_errors)
const TRACE_LAST = 300;
const TRACE_LAST_LOOP = 1500;       // read while the counters show a MIB-reset loop: two whole restart cycles as OLTs were
                                    // recorded doing them (607-1213 records each); ~5x the parse, only while the line does not work
const TRACE_S = 8;                  // omci_trace's own time bound (timeout 8)
const LIVE_FRESH_S = 10;
const LIVE_WINDOW_MS = 20000;       // the samples of the verdict: the tail's, at most 20 s before its newest one
const LIVE_MIN_SPAN_MS = 5000;      // "none" / one way needs samples (both directions read) >= 5 s apart — so >= 2 of them: the
                                    // port counters are read every 5th FAST sample, so that is two distinct reads
const LIVE_GEM_IDS = 16;            // the sampler's gem.<i>.rx_kbps / tx_kbps exist for GEM port index i 0-15 (NGD_LIVE_GEMS)

const ACT = { create: 4, delete: 6, set: 8, get: 9, get_all_alarms: 11, get_all_alarms_next: 12, mib_upload: 13,
	mib_upload_next: 14, mib_reset: 15, alarm: 16, avc: 17, test: 18, start_software_download: 19,
	download_section: 20, end_software_download: 21, activate_software: 22, commit_software: 23,
	synchronize_time: 24, reboot: 25, get_next: 26, test_result: 27, get_current_data: 28, set_table: 29 };
const ACT_NAME = {};
for (let k in ACT) ACT_NAME[ACT[k]] = k;
const RES = { success: 0, processing_error: 1, not_supported: 2, parameter_error: 3, unknown_me: 4,
	unknown_instance: 5, busy: 6, instance_exists: 7, attribute_failed: 9 };
const RESET_ANSWER = { '1': 'processing_error', '2': 'not_supported', '3': 'parameter_error', '4': 'unknown_me',
	'5': 'unknown_instance', '9': 'attribute_failed' };
const RESET_WRITE = { '4': true, '6': true, '8': true, '29': true };    // Create, Delete, Set, Set table
const RESET_READ = { '9': true, '26': true, '28': true };               // Get, Get next, Get current data


// the makers, the vendor ME classes they own and the shipped virtual-ME layouts come from omci-utils-ng's ONE
// knowledge base (kb.uc + kb.json beside this file; src/kb/ in the source tree) — no table of them here. ONE copy per process:
// a caller that already holds kb.uc's object hands it in with use_kb() right after loading this file (rpcd's
// luci.gpon, which loads the knowledge base for its own pages too); without one it is loaded here at the first question —
// never at module load (an engine tick or a run that names no maker asks none)
let KB_MOD = null;
function kb_load() {
	const dir = sourcepath(0, true);
	for (let p in [ dir + '/kb.uc', dir + '/../kb/kb.uc', '/usr/share/omci-ng/assist/kb.uc' ])
		if (fs.stat(p))
			return loadfile(p)();
	die('diagnose.uc: kb.uc is not installed beside it');
}
function kb() {
	if (KB_MOD == null)
		KB_MOD = kb_load();
	return KB_MOD;
}
function use_kb(K) {
	if (type(K) == 'object')
		KB_MOD = K;
}

function class_owner(c, olt_vendor) {
	return kb().class_owner(c, olt_vendor);
}


// ======================================================================================================== small helpers
function dig(o, ...ks) {
	for (let k in ks) {
		if (o == null || (type(o) != 'object' && type(o) != 'array'))
			return null;
		o = o[k];
	}
	return o;
}

function num(v) {
	return (type(v) == 'int' || type(v) == 'double') ? v : null;
}

function round1(x) {
	return (x == null) ? null : int(x * 10.0 + (x < 0 ? -0.5 : 0.5)) / 10.0;
}

function log10(x) {
	return math.log(x) / math.log(10.0);
}

function readjson(path) {
	const t = fs.readfile(path);
	if (t == null)
		return null;
	let d = null;
	try { d = json(t); } catch (e) { d = null; }
	return d;
}

function doc(path, tool, rd, key) {
	const d = rd ? rd(path) : readjson(path);
	const k = key ?? tool;
	if (type(d) != 'object' || d.schema != 'omci-ng/1' || d.tool != tool || type(d[k]) != 'object')
		return null;
	return { pid: d.pid, updated_s: d.updated_s, s: d[k] };
}

// ======================================================================================================== paths / inputs
function paths(root) {
	const r = root ?? '';
	return {
		root: r,
		run: r + '/var/run/omci-ng',
		ngd: r + '/var/run/omci-ng/ngd.json',
		omcid_doc: r + '/var/run/omci-ng/omcid.json',      // our omcid's configuration as applied
		persona_doc: r + '/var/run/omci-ng/persona.json',  // our omcid's identity in force, `persona`
		oltreq: r + '/var/run/omci-ng/olt_requests.json',   // omcid's record of the OLT's ME 158 / ME 7 requests
		uboot_env: r + '/var/run/omci-ng/uboot_env.json',   // the boot loader settings' two copies and this start's writes of them
		omci_stats: r + '/var/run/omci-ng/omci_stats.json',
		events: r + '/var/run/omci-ng/events.json',
		monitor: r + '/var/run/omci-ng/monitor.json',
		sfp: r + '/var/run/omci-ng/sfp_i2c.json',
		// omcid's Service Map — the services the OLT provisioned and whether each reaches the router,
		// decoded once by omcid. The ONE service source of this file: it never decodes the MIB itself
		service_map: r + '/var/run/omci-ng/service_map.json',
		live_inv: r + '/var/run/omci-ng/live_inv.json',
		ubus_sock: r ? r + '/var/run/ubus/ubus.sock' : null,         // a test root's ubusd; the unit's default path
		guard_log: r + '/var/run/omci-ng/fw_guard.log',
		lock: r + '/var/run/omci-ng/assist.lock',
		trace_cli: r + '/usr/sbin/omci_trace',
		trace_ring: r + '/var/run/omci-ng/omci.log',
		config_onu: r + '/usr/sbin/config_onu',
		uci_dir: r + '/etc/config',
		state: r + '/etc/omci-ng/assistant.state',
		// THE JOURNAL's open experiment (src/agent/agent.uc: the trial an identity fix is, fixes.uc apply_trial)
		agent_open: r + '/etc/omci-ng/agent/open.json',
		// the device library's list, written by omcid at each library load — the devices a
		// pick of fix.enter_identity names, and the label values it takes from one
		library: r + '/var/run/omci-ng/library.json',
		boot_id: r + '/proc/sys/kernel/random/boot_id',
		proc: r + '/proc',
		logger: r + '/usr/bin/logger',
		tmp: r + '/tmp'
	};
}

function shellquote(s) {
	return "'" + replace('' + s, "'", "'\\''") + "'";
}

function alive(P, pid) {
	return type(pid) == 'int' && pid > 0 && fs.stat(P.proc + '/' + pid) != null;
}

const GPON_KEYS = [ 'uvlan', 'tvlan', 'olt_fw_guard', 'uni_type', 'pon_slot', 'mgmt_vlan', 'ip_hosts',
	'sn_power_cycling' ];   // the discovery power stepping switch, read so reg.power_stepping offers it only when off

function read_gpon(P) {
	const c = uci.cursor(P.uci_dir, P.tmp + '/.omci_assist_uci');
	const out = { present: c.get('gpon', 'onu') != null };
	// when the settings last changed (wall clock s): a provider's read older than that is not compared
	const stt = fs.stat(P.uci_dir + '/gpon');
	out._mtime = stt ? stt.mtime : null;
	for (let k in GPON_KEYS) {
		const v = c.get('gpon', 'onu', k);
		out[k] = (type(v) == 'array') ? join(' ', v) : v;
	}
	const tmo1 = c.get('gpon', 'ploam', 'ploam_timeout_1');
	out.ploam_timeout_1 = (type(tmo1) == 'array') ? tmo1[0] : tmo1;
	return out;
}

function read_serial_setting(P) {
	const c = uci.cursor(P.uci_dir, P.tmp + '/.omci_assist_uci');
	const v = c.get('gpon', 'onu', 'nSerial');
	return (type(v) == 'string' && trim(v) != '') ? trim(v) : null;
}

const ACT_BY_NAME = {};
for (let k in ACT) ACT_BY_NAME[replace(k, /_/g, '')] = ACT[k];

function trace_dir(v) {
	if (v === 0 || v === 'down' || v === 'ds' || v === 'olt>onu' || v === 'olt->onu' || v === 'rx' || v === 'downstream')
		return 'down';
	if (v === 1 || v === 'up' || v === 'us' || v === 'onu>olt' || v === 'onu->olt' || v === 'tx' || v === 'upstream')
		return 'up';
	return null;
}

function trace_type(r) {
	for (let k in [ 'type', 'mt', 'msg_type', 'action', 'message_type' ]) {
		const v = r[k];
		if (type(v) == 'int')
			return v & 0x1f;
		if (type(v) == 'string') {
			const n = ACT_BY_NAME[lc(replace(v, /[^A-Za-z]/g, ''))];
			if (n != null)
				return n;
		}
	}
	return null;
}

function first_int(r, ks) {
	for (let k in ks)
		if (type(r[k]) == 'int')
			return r[k];
	return null;
}

// attributes -> { "<n>": number|string } (a decoded value, or its raw form)
function trace_attrs(a) {
	const out = {};
	const val = (v) => (type(v) == 'object') ? (v.value ?? v.decoded ?? v.raw ?? null) : v;
	if (type(a) == 'object') {
		for (let k in a)
			if (match(k, /^[0-9]+$/))
				out[k] = val(a[k]);
	}
	else if (type(a) == 'array') {
		for (let e in a) {
			if (type(e) != 'object') continue;
			const n = e.n ?? e.index ?? e.attr ?? e.number;
			if (type(n) == 'int')
				out['' + n] = val(e);
		}
	}
	return out;
}

// the messages the ring holds now, from omci_trace --json's header (ring.written = records ever written, ring.slots = its
// size, omci_trace.c); null without a header
function ring_held(d) {
	const w = dig(d, 'ring', 'written'), n = dig(d, 'ring', 'slots');
	if (type(w) != 'int' || w < 0)
		return null;
	return (type(n) == 'int' && n > 0 && n < w) ? n : w;
}

// the identity attributes a provider reads — ONU-G 1 vendor id, 2 version; ONU2-G 1 equipment id; software image 1
// version (both instances); sizes from omcid's own table (src/mib/me751.json)
const IDENT_READ = { '256': [ 1, 2 ], '257': [ 1 ], '7': [ 1 ] };

function trace_norm(text) {
	let d = null;
	const t = trim(text ?? '');
	if (t == '')
		return { available: false, reason: 'empty', records: [] };
	try { d = json(t); } catch (e) { d = null; }
	if (d == null) {                                   // JSON lines
		d = [];
		for (let l in split(t, '\n')) {
			l = trim(l);
			if (l == '') continue;
			let o = null;
			try { o = json(l); } catch (e) { o = null; }
			if (type(o) == 'object') push(d, o);
		}
	}
	// omci_trace prints the header even when recording is off (gpon.onu.omci_record 0): ring.enabled false, no records
	if (type(d) == 'object' && dig(d, 'ring', 'enabled') === false)
		return { available: false, reason: 'off', records: [], held: ring_held(d) };
	let recs = (type(d) == 'array') ? d : (type(d) == 'object') ? (d.records ?? d.messages ?? d.trace ?? []) : [];
	const out = [], ident = [];
	let i = 0, sorted = true, last = -1, used = 0;
	for (let r in recs) {
		i++;
		if (type(r) != 'object') continue;
		let dir = r.dir;
		if (dir !== 'down' && dir !== 'up') dir = trace_dir(r.dir ?? r.direction);
		let ty = r.type;
		ty = (type(ty) == 'int') ? (ty & 0x1f) : trace_type(r);
		let cls = r.class;
		if (type(cls) != 'int') cls = first_int(r, [ 'me_class', 'cls', 'me' ]);
		if (dir == null || ty == null || cls == null) continue;
		used++;
		let res = r.result;
		if (type(res) != 'int') res = first_int(r, [ 'rc' ]);
		// what the provider READ of the stick's identity — a successful Get answer of ONU-G / ONU2-G / software
		// image, or a MIB upload next answer uploading one of them: the attributes' raw bytes AS SENT (the recorder writes an
		// upstream message after the rules changed it), kept apart from the signature records
		if (dir == 'up' && (ty == ACT.get || ty == ACT.mib_upload_next) && (res == null || res == 0)) {
			const up = (ty == ACT.mib_upload_next) ? r.uploaded : null;
			const icls = up ? (type(up) == 'object' ? up.class : null) : cls;
			if (type(icls) == 'int' && IDENT_READ['' + icls] && type(r.attrs) == 'array') {
				const raw = {};
				for (let a in r.attrs)
					if (type(a) == 'object' && type(a.index) == 'int' && index(IDENT_READ['' + icls], a.index) >= 0 &&
					    type(a.raw) == 'string' && match(a.raw, /^([0-9a-f][0-9a-f])+$/))
						raw['' + a.index] = a.raw;
				if (length(keys(raw)))
					push(ident, { seq: type(r.seq) == 'int' ? r.seq : i, t: type(r.clock_s) == 'int' ? r.clock_s : null,
						cls: icls, inst: up ? (type(up.inst) == 'int' ? up.inst : null) : first_int(r, [ 'inst', 'instance' ]),
						raw: raw });
			}
		}
		const uni_create = ty == ACT.create && (cls == 47 || cls == 171);
		const tcont_set = ty == ACT.set && cls == 262;
		const set171 = ty == ACT.set && cls == 171;   // ext-VLAN tagging rows the OLT SETs, harvested for the ALCL multi-ME consolidation (trace_dec.c assist_sel keeps these byte-for-byte)
		if (dir == 'up' && !uni_create && (res == null || res == 0 || res == RES.busy))
			continue;
		let seq = r.seq;
		if (type(seq) != 'int') seq = first_int(r, [ 'n', 'index' ]) ?? i;
		if (seq < last) sorted = false;
		last = seq;
		let inst = r.inst;
		if (type(inst) != 'int') inst = first_int(r, [ 'instance', 'me_inst', 'entity' ]);
		let tm = r.clock_s;
		if (type(tm) != 'int') tm = first_int(r, [ 'time_s', 't', 'time' ]);
		const o = { seq: seq, t: tm, dir: dir, type: ty, cls: cls, inst: inst, result: res,
			attrs: (dir == 'down' && (uni_create || tcont_set || set171)) ? trace_attrs(r.attrs ?? r.attributes ?? r.values) : {} };
		// the transaction id (the OLT sending a request again with the same one = it did not take our answer) and a
		// downstream Get's attribute mask — reset_loop's trigger (omci_trace --json's own names; `tid` in older fixtures)
		o.tci = first_int(r, [ 'tci', 'tid' ]);
		if (dir == 'down' && ty == ACT.get)
			o.mask = (type(r.mask) == 'int') ? r.mask : null;
		push(out, o);
	}
	if (!sorted)
		sort(out, (a, b) => a.seq - b.seq);
	// records: the ones the signatures use; count: the readable ones read; held: what the ring holds (its header, else
	// what was read)
	return { available: true, reason: null, records: out, count: used, total: length(recs), held: ring_held(d) ?? length(recs),
		identity: ident };
}

// before O5 the records are not read (no signature needs them); only the ring's header is, so the report can say how many
// messages it holds: omci_trace --json --last 1 (one record printed; the header counts the ring). null when it cannot tell.
function read_ring_held(P) {
	if (!fs.stat(P.trace_ring) || !fs.stat(P.trace_cli))
		return null;
	const p = fs.popen(sprintf('timeout 8 %s --json --last 1 2>/dev/null', shellquote(P.trace_cli)), 'r');
	if (!p)
		return null;
	const out = p.read('all') ?? '';
	if (p.close() != 0)
		return null;
	let d = null;
	try { d = json(trim(out)); } catch (e) { d = null; }
	return (type(d) == 'object') ? ring_held(d) : null;
}

function trace_assist_doc(text) {
	let d = null;
	try { d = json(trim(text ?? '')); } catch (e) { d = null; }
	if (type(d) != 'object' || d.assist !== 1 || type(d.records) != 'array')
		return null;
	delete d.assist;
	return d;
}

function trace_start(P, opts, secs, last) {
	if (opts.no_trace)
		return { done: { available: false, reason: 'disabled', records: [] } };
	if (opts.trace) {
		const t = fs.readfile(opts.trace);
		return { done: (t == null) ? { available: false, reason: 'unreadable', records: [] } : trace_norm(t) };
	}
	if (!fs.stat(P.trace_cli))
		return { done: { available: false, reason: 'not-installed', records: [] } };
	// the newest TRACE_LAST records: the end of the MIB upload and what followed it (a bound on what the unit parses)
	const p = fs.popen(sprintf('timeout %d %s --assist --last %d 2>/dev/null', secs ?? TRACE_S, shellquote(P.trace_cli), last ?? TRACE_LAST), 'r');
	if (!p)
		return { done: { available: false, reason: 'not-started', records: [] } };
	return { p: p };
}

function trace_end(h) {
	if (h.done)
		return h.done;
	const out = h.p.read('all') ?? '';
	const rc = h.p.close();
	if (rc != 0)
		return { available: false, reason: (rc == 2) ? 'no-ring' : sprintf('rc-%d', rc), records: [] };
	return trace_assist_doc(out) ?? trace_norm(out);
}

// fw_guard.log (P0, src/fwguard/files/common.sh guard_log): "<epoch s> <what>" per line, the last 20
function read_guard_log(P) {
	const t = fs.readfile(P.guard_log);
	if (t == null)
		return null;
	const out = [];
	for (let l in split(t, '\n')) {
		const m = match(l, /^([0-9]+) (.+)$/);
		if (m)
			push(out, { time_s: int(m[1]), what: m[2] });
	}
	return out;
}

function read_state(P) {
	const d = readjson(P.state);
	if (type(d) != 'object')
		return { version: 1, fixes: {}, attempts: [], auto: {} };
	if (type(d.fixes) != 'object') d.fixes = {};
	if (type(d.attempts) != 'array') d.attempts = [];
	for (let k in keys(d.fixes))
		if (type(d.fixes[k]) != 'object' || type(d.fixes[k].kind) != 'string' || type(d.fixes[k].uci) != 'array')
			delete d.fixes[k];
	if (type(d.auto) != 'object') d.auto = {};
	for (let k in keys(d.auto))
		if (type(d.auto[k]) != 'object' || type(d.auto[k].outcome) != 'string' || type(d.auto[k].to) != 'string')
			delete d.auto[k];
	delete d.profile;
	delete d.remedies;      // the remedy trials' record went with the remedy table
	d.attempts = filter(d.attempts, (a) => type(a) == 'object' && type(a.time_s) == 'int');
	return d;
}

const TRIAL_TEXT = 'The change is a trial: it stays if the line stays up, otherwise it is undone.';
function trial_note(id, code) {
	return sprintf('Connection assistant: %s (%s)', id, code);
}
// an experiment record the assistant's fix started -> { id, code, experiment, time_s } | null (another program's, the API's)
function assistant_trial(e) {
	if (type(e) != 'object' || e.via !== 'module' || type(e.note) != 'string' || type(e.id) != 'string')
		return null;
	const m = match(e.note, /^Connection assistant: ([a-z0-9_.-]{1,44}) \(([a-z0-9_.]{1,44})\)$/);
	return m ? { id: m[1], code: m[2], experiment: e.id, time_s: (type(e.started_s) == 'int') ? e.started_s : null,
		changes: map(filter((type(e.changes) == 'array') ? e.changes : [], (c) => type(c) == 'object' && type(c.target) == 'string'),
			(c) => ({ target: c.target })) } : null;
}
// the journal's OPEN trial an assistant fix started -> as assistant_trial | null (none open, another's, unreadable; a trial being
// reverted is no longer applied)
function trial_of(P) {
	const e = readjson(P.agent_open);
	return (type(e) == 'object' && (e.state == 'applying' || e.state == 'trial')) ? assistant_trial(e) : null;
}

function read_uptime(P) {
	const t = fs.readfile(P.proc + '/uptime');
	const m = match(t ?? '', /^([0-9]+)(\.[0-9]+)?/);
	return m ? +(m[1] + (m[2] ?? '')) : null;
}

const BUS_S = 30;                       // a connection of this process's own: ubus's wait per call (omcid's policy.load included)
let BUS = null, BUS_DROPPED = false;   // (BUS_DROPPED: once per process — every entry point calls bus_use with the same opts)
function bus_use(opts) {
	if (type(opts) != 'object')
		return;
	if (opts.ubus)
		BUS = opts.ubus;
	else if (opts.ubus_own && !BUS_DROPPED) {
		BUS = null;
		BUS_DROPPED = true;
	}
}
function bus(P, opts) {
	bus_use(opts);
	if (BUS == null) {
		let U = null;
		try { U = require('ubus'); } catch (e) { U = null; }
		BUS = (U ? U.connect((type(opts) == 'object' ? opts.ubus_socket : null) ?? P.ubus_sock, BUS_S) : null) ?? false;
	}
	return BUS || null;
}

const LIVE_TAIL_N = 16;

// a document's text -> doc()'s wrapper { pid, updated_s, s } or null
function doc_text(t, tool) {
	let d = null;
	try { d = (type(t) == 'string') ? json(t) : null; } catch (e) { d = null; }
	if (type(d) != 'object' || d.schema != 'omci-ng/1' || d.tool != tool || type(d[tool]) != 'object')
		return null;
	return { pid: d.pid, updated_s: d.updated_s, s: d[tool] };
}

function live_api(P, opts) {
	const conn = bus(P, opts);
	if (!conn)
		return null;
	let out = null;
	const n = conn.call('omci_ngd', 'live', { watch: false });
	if (type(n) == 'object' && n.ok === true && type(n.seq) == 'int' && type(n.pid) == 'int') {
		const a = { since: (n.seq > LIVE_TAIL_N) ? n.seq - LIVE_TAIL_N : 0, watch: false };
		const r = conn.call('omci_ngd', 'live', a);
		if (type(r) == 'object' && r.ok === true && type(r.docs) == 'array')
			out = { live: doc_text(r.docs[0], 'live') };
	}
	return out;
}

const LIVE_IDS = [ 'uni.rx_kbps', 'uni.tx_kbps', 'uni.rx_pps', 'uni.tx_pps' ];
for (let i = 0; i < LIVE_GEM_IDS; i++)
	push(LIVE_IDS, sprintf('gem.%d.rx_kbps', i), sprintf('gem.%d.tx_kbps', i));

function read_live(P, now_s, rd, api) {
	const d = api ? api.live : null;
	const s = d ? d.s : null;
	if (!s || type(s.t) != 'array' || type(s.m) != 'object' || !alive(P, d.pid))
		return { state: 'no-sampler', age_s: null };
	const n = length(s.t), t_last = n ? s.t[n - 1] : null;
	const age = (type(d.updated_s) == 'int' && now_s != null) ? now_s - d.updated_s : null;
	if (age == null || age > LIVE_FRESH_S || age < -2 || type(t_last) != 'int' || now_s * 1000 - t_last > LIVE_FRESH_S * 1000)
		return { state: 'not-watched', age_s: (age != null) ? int(age) : null };
	// the window: samples at most LIVE_WINDOW_MS before the newest (a tier change may leave older SLOW-spaced ones)
	const keep = [];
	for (let i = 0; i < n; i++)
		if (type(s.t[i]) == 'int' && s.t[i] <= t_last && t_last - s.t[i] <= LIVE_WINDOW_MS)
			push(keep, i);
	const out = { state: 'fresh', age_s: int(age), t: map(keep, (i) => s.t[i]), m: {}, gem_in_use: null };
	for (let id in LIVE_IDS) {
		const col = s.m[id];
		out.m[id] = map(keep, (i) => (type(col) == 'array' && length(col) == n && type(col[i]) == 'int') ? col[i] : null);
	}
	// the inventory's GEM indices that ever counted a frame (the same daemon run only)
	const inv = doc(P.live_inv, 'live_inv', rd);
	if (inv && inv.pid == d.pid && type(inv.s.gem_in_use) == 'array')
		out.gem_in_use = filter(inv.s.gem_in_use, (x) => type(x) == 'int');
	return out;
}

// opts.gem_map: the GEM ports the chip was programmed with (rpcd's cached `omng qos_hw` answer, qos_hw.gem_ports[]: { id: the
// provider's GEM port ID, idx: the driver's index = the sampler's gem.<idx>, is_omci }) -> { '<port id>': idx } or null. The
// OMCI channel is left out; an ID listed twice with two indices is ambiguous and left out too.
function gem_map_of(list) {
	if (type(list) != 'array')
		return null;
	const m = {}, bad = {};
	for (let g in list) {
		if (type(g) != 'object' || type(g.id) != 'int' || g.id < 0 || g.id > 4095 || type(g.idx) != 'int' || g.idx < 0 || g.is_omci == 1)
			continue;
		const k = '' + g.id;
		if (m[k] != null && m[k] != g.idx)
			bad[k] = true;
		m[k] = g.idx;
	}
	for (let k in keys(bad))
		delete m[k];
	return length(keys(m)) ? m : null;
}


// a document usable for a verdict: present and its producer alive
function live(inp, k) {
	const d = inp[k];
	return (d && d.alive) ? d : null;
}

function omci_counts(inp) {
	const o = live(inp, 'omci_stats');
	return o ? o.s : null;
}

// the loop's count and window — the same as reg.flap's O5 returns
const RESET_LOOP_MIN = FLAP_MIN;
const RESET_LOOP_WINDOW_S = FLAP_WINDOW_S;

// O5 entries of the window (events.json timeline): the sessions, each started with a reset
function o5_entries(inp) {
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const ev = live(inp, 'events');
	if (!ev || type(ev.s.timeline) != 'array' || inp.now_s == null)
		return 0;
	let n = 0;
	for (let t in ev.s.timeline)
		if (type(t) == 'object' && t.state == 5 && t.previous != 5 && t.source == 'event' && type(t.mono_ms) == 'int' &&
		    inp.now_s * 1000 - t.mono_ms <= RESET_LOOP_WINDOW_S * 1000)
			n++;
	return n;
}

// the counters say the OLT restarts the set-up in a loop (collect reads the recording deeper then: TRACE_LAST_LOOP)
function loop_by_counters(inp) {
	const om = omci_counts(inp);
	const mr = num(dig(om, 'mib', 'resets')), lr = num(dig(om, 'mib', 'last_reset_s'));
	if (mr == null || lr == null || inp.now_s == null || inp.now_s - lr > RESET_LOOP_WINDOW_S)
		return 0;
	const n = o5_entries(inp);
	return (n < mr) ? n : mr;
}

let KEYS_CACHE = null;

function tsv_text(f) {
	if (f == null || f == '-' || f == '')
		return null;
	return replace(f, /\\(.)/g, (m, c) => (c == 'n') ? '\n' : (c == 'f') ? '\f' : (c == 't') ? '\t' : (c == 'r') ? '\r' : c);
}

// `config_onu keys` -> { rows: { key: row }, order: [ key ], bits: [ bit ] } | null. A row: effect, flags { word: true }, form, judge,
// kind, def ([ the default forms, null = absent ] | null), and for a row with a stage: label, stage, rescue, helps, tech,
// untested, suggest ([ codes ]). A bit (every one the table prints): bit, word, known, label, stage (null = none), helps, tech,
// untested, suggest
function keys_parse(text) {
	const lines = split(text ?? '', '\n');
	if (!match(lines[0] ?? '', /^omng-keys [0-9]+$/))
		return null;
	const rows = {}, order = [], bits = [];
	const codes = (f) => (f == null || f == '-' || f == '') ? [] : split(f, '|');
	for (let i = 1; i < length(lines); i++) {
		const c = split(lines[i], '\t');
		if (c[0] == 'bit' && length(c) >= 16) {
			push(bits, { bit: hex(substr(c[2], 2)), word: c[3], known: c[4] == '1', label: tsv_text(c[6]),
				stage: (c[11] == '-') ? null : c[11], helps: tsv_text(c[12]), tech: tsv_text(c[13]), untested: c[14] == '1',
				suggest: codes(c[15]) });
			continue;
		}
		if (index(c[0], '.') <= 0 || length(c) < 25)
			continue;
		const fl = {};
		for (let w in split(c[5], ','))
			if (w != '-' && w != '')
				fl[w] = true;
		const r = { key: c[0], effect: c[2], flags: fl, form: (c[6] == '-') ? null : c[6], kind: c[14], judge: c[16],
			def: (c[15] == '-') ? null : map(split(c[15], '|'), (x) => (x == '') ? null : x) };
		if (c[20] != '-') {
			r.label = tsv_text(c[18]);
			r.stage = c[20];
			r.rescue = c[19] == '1';
			r.helps = tsv_text(c[21]);
			r.tech = tsv_text(c[22]);
			r.untested = c[23] == '1';
			r.suggest = codes(c[24]);
		}
		rows[c[0]] = r;
		push(order, c[0]);
	}
	return length(order) ? { rows: rows, order: order, bits: bits } : null;
}

// keep: the caller's store of texts that are pure functions of files (opts.keep — rpcd's luci.gpon hands its RPC-CACHE:
// keep(name, paths, make) -> the text kept for those files, else make()'s): the parsed table is kept there as JSON, under the
// identity of config_onu and of this file (whose code parses it), so a process that loads this file again (rpcd after a restart
// or an idle sweep) neither starts config_onu nor parses its 129 KB again
function read_keys(P, keep) {
	const st = fs.stat(P.config_onu);
	if (!st)
		return null;
	const k = sprintf('%s/%d/%d/%d', P.config_onu, st.inode, st.mtime, st.size);
	if (KEYS_CACHE && KEYS_CACHE.k == k)
		return KEYS_CACHE.t;
	const load = function() {
		const p = fs.popen(sprintf('timeout 30 %s keys 2>/dev/null', shellquote(P.config_onu)), 'r');
		if (!p)
			return null;
		const out = p.read('all') ?? '';
		const rc = p.close();
		return (rc == 0 && substr(out, -1) == '\n') ? keys_parse(out) : null;   // (a table cut short is never kept)
	};
	let t = null;
	if (type(keep) == 'function') {
		const x = keep('assist_keys', [ P.config_onu, sourcepath(0) ], () => { const v = load(); return v ? sprintf('%J', v) : null; });
		try { t = (type(x) == 'string') ? json(x) : null; } catch (e) { t = null; }
	}
	else
		t = load();
	KEYS_CACHE = t ? { k: k, t: t } : null;
	return t;
}

// the stored values of the rows with a stage (a list option's items joined by a blank; null = absent) — UCI, as every reader
// takes them; never a credential (no secret row has a stage)
function read_rescue_values(P, K) {
	const out = {};
	if (!K)
		return out;
	const c = uci.cursor(P.uci_dir, P.tmp + '/.omci_assist_uci');
	for (let k in K.order) {
		const r = K.rows[k];
		if (!r.stage || r.flags.secret)
			continue;
		const p = split(k, '.');
		const v = c.get(p[0], p[1], p[2]);
		out[k] = (type(v) == 'array') ? join(' ', v) : v;
	}
	return out;
}

// the identity of the files read_rescue_values reads (each configuration a row with a stage lives in, and its changes in the
// cursor's save directory) — the last-resort list's inputs beyond fingerprint()'s, which names the gpon package alone; "" when
// the registry could not be read
// a registry row whose value identifies or authenticates this unit, by the registry's own marks: a credential (the flag secret, the
// judge credential) or a kind whose values are identity texts, serial numbers, passwords, addresses, the EEPROM's identity
// fields, the unit's or a profile's cells, or a profile's name
const PRIVATE_KINDS = { ident: true, serial: true, ploam: true, safe: true, mac: true, ipv4: true, a0: true, ucell: true, pcell: true,
	persona: true };
function value_private(r) {
	return type(r) == 'object' && (!!r.flags.secret || r.judge == 'credential' || !!PRIVATE_KINDS[r.kind]);
}

// does last-resort list `list` (rescue_list's) state a value of such a row? A keeper of the list (luci.gpon) keeps none that does
function rescue_holds_private(K, list) {
	for (let x in (type(list) == 'array') ? list : [])
		if (type(x) == 'object' && K && value_private(K.rows[x.key]) && type(x.state) == 'object' && x.state.value != null &&
		    x.state.value !== '')
			return true;
	return !K;
}

function rescue_fingerprint(P, K) {
	if (!K)
		return '';
	const pk = {};
	for (let k in K.order)
		if (K.rows[k].stage && !K.rows[k].flags.secret)
			pk[split(k, '.')[0]] = true;
	let out = '';
	for (let p in sort(keys(pk)))
		for (let f in [ P.uci_dir + '/' + p, P.tmp + '/.omci_assist_uci/' + p ]) {
			const st = fs.stat(f);
			out += st ? sprintf('%s %d/%d/%d;', f, st.inode, st.size, st.mtime) : f + ' -;';
		}
	return out;
}

function collect(opts) {
	opts = opts ?? {};
	const P = paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? '');
	const inp = { P: P, missing: [], stale: [] };
	const rd = (type(opts.read_json) == 'function') ? opts.read_json : null;   // the caller's document reader (doc())
	const want = [ [ 'ngd', 'omci_ngd' ], [ 'events', 'ngd_events' ], [ 'monitor', 'monitor' ], [ 'sfp', 'sfp_i2c' ] ];
	for (let w in want) {
		const d = doc(P[w[0]], w[1], rd);
		if (d == null)
			push(inp.missing, w[0]);
		else {
			d.alive = alive(P, d.pid);
			if (!d.alive)
				push(inp.stale, w[0]);
		}
		inp[w[0]] = d;
	}
	{
		const d = doc(P.oltreq, 'olt_requests', rd);
		if (d != null)
			d.alive = alive(P, d.pid);
		inp.oltreq = d;
	}
	// uboot_env.json: `state` ok | write_failed | copy_bad | unreadable; its writers are one-shot programs, so
	// it has no `alive`, and its absence is no missing input
	inp.uboot_env = doc(P.uboot_env, 'uboot_env', rd);
	{
		const d = doc(P.omci_stats, 'omci_stats', rd);
		if (d != null) {
			d.alive = alive(P, d.pid);
			if (!d.alive)
				push(inp.stale, 'omci_stats');
		}
		else
			push(inp.missing, 'omci_stats');
		inp.omci_stats = d;
	}
	{
		const d = doc(P.omcid_doc, 'omcid', rd);
		if (d != null)
			d.alive = alive(P, d.pid);
		inp.omcid = d;
	}
	{
		const d = doc(P.persona_doc, 'omcid', rd, 'persona');
		if (d != null)
			d.alive = alive(P, d.pid);
		inp.persona = d;
	}
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const st5 = dig(inp.events ? inp.events.s : null, 'ploam_state', 'current') ?? dig(inp.monitor ? inp.monitor.s : null, 'ploam', 'state');
	const want_trace = !(type(st5) == 'int' && st5 != 5 && !opts.trace);
	// while omcid's counters show the OLT restarting the set-up in a loop, the recording is read deeper (TRACE_LAST_LOOP:
	// two whole restart cycles — the trigger sits right before a reset, which the newest TRACE_LAST records rarely hold)
	inp.now_s = read_uptime(P);
	const deep = want_trace && loop_by_counters(inp) >= RESET_LOOP_MIN;
	const tr = want_trace ? trace_start(P, opts, TRACE_S, deep ? TRACE_LAST_LOOP : TRACE_LAST) : null;
	// rpcd's back-off after omcid did not answer it (opts.omcid_answering false): said in the inputs, so the
	// omcid.not_answering finding stays up through the back-off
	if (opts.omcid_answering === false)
		inp.omcid_answering = false;
	{
		const m = rd ? rd(opts.service_map ?? P.service_map) : readjson(opts.service_map ?? P.service_map);
		const ok = type(m) == 'object' && m.tool == 'service_map' && m.v == 1 && type(m.services) == 'array';
		inp.svcmap = ok ? m : null;
		if (!ok)
			push(inp.missing, 'service_map');
		else if (!opts.service_map && !(inp.omcid && inp.omcid.alive)) {
			inp.svcmap = null;
			push(inp.stale, 'service_map');
		}
	}
	if (!want_trace)
		inp.trace = { available: false, reason: 'not-registered', records: [], ring: fs.stat(P.trace_ring) != null,
			held: opts.no_trace ? null : read_ring_held(P) };
	else
		inp.trace = trace_end(tr);
	inp.guard_log = read_guard_log(P);
	inp.gpon = read_gpon(P);
	inp.serial_setting = read_serial_setting(P);         // personal, compared only
	inp.state = read_state(P);
	inp.trial = trial_of(P);                              // the journal's open trial of an identity fix
	inp.keys = read_keys(P, opts.keep);
	inp.rescue_values = read_rescue_values(P, inp.keys);
	inp.library = rd ? rd(P.library) : readjson(P.library);   // the device library's list (library_devices)
	inp.now_s = read_uptime(P);
	const la = live_api(P, opts);                     // omci_ngd's object
	inp.live = read_live(P, inp.now_s, rd, la);
	inp.gem_map = gem_map_of(opts.gem_map);
	// the wall clock the guard log's times are in (date +%s); a test pins it (OMCI_ASSIST_WALL_S) so documents compare
	inp.wall_s = opts.wall_s ?? (match(getenv('OMCI_ASSIST_WALL_S') ?? '', /^[0-9]+$/) ? int(getenv('OMCI_ASSIST_WALL_S')) : time());
	return inp;
}

// THE KEY OF events.json (omci_ngd's driver events): what this file reads of that document, as text — the PLOAM state (current,
// since_ms), the ONU-ID the GTC reports, every timeline entry (mono_ms, state, previous, source) and the PLOAM entries (the ring,
// then the kept entries: ploam_facts' order) of the types some reader here uses, with the members it uses. On a line in service
// omci_ngd rewrites the document every few seconds — its counters, its clock, the periodic PLOAM types merging into their
// entries — and an OLT re-sends Upstream_Overhead and Extended_Burst_Length every 10-20 s as new entries: none of that changes
// this text, so a kept diagnosis outlives those writes. ⚠ Every reader of events.json in this file is marked "named by
// events_key": a member read but not named here is served stale until the caller's age bound ends. Serial_Number_ONU's ident
// (this unit's serial) is never part of the key: its run's last_ms and count move with it.
// type -> 'all' (every entry: dir, mono_ms, onu_id, info), 'run' (and its last_ms, count: password_refused's answers, the serial
// sent), 'self' (as 'all', the entries addressed to this module alone: target=self — the readers take no other), 'last' (the last
// entry of the type in that order, its dir and info: find_header_clip's values)
const TARGET_SELF_RE = /target=self/;       // a PLOAM entry addressed to this module (omci_ngd's decode)
const EVENTS_KEY_PLOAM = { 'Serial_Number_ONU': 'run', 'Password': 'run', 'Assign_ONU-ID': 'self', 'Deactivate_ONU-ID': 'all',
	'Disable_Serial_Number': 'all', 'Assign_Alloc-ID': 'all', 'Upstream_Overhead': 'last', 'Extended_Burst_Length': 'last' };
function events_key(s) {
	if (type(s) != 'object')
		return 'none';
	const tl = [], pl = [], last = {};
	for (let t in (type(s.timeline) == 'array') ? s.timeline : [])
		if (type(t) == 'object')
			push(tl, [ t.mono_ms, t.state, t.previous, t.source ]);
	for (let r in [ 'ploam', 'ploam_kept' ])
		for (let e in (type(s[r]) == 'array') ? s[r] : []) {
			const how = (type(e) == 'object') ? EVENTS_KEY_PLOAM[e.name] : null;
			if (how == 'last')
				last[e.name] = [ e.dir, e.info ];
			else if (how == 'self' && !match(e.info ?? '', TARGET_SELF_RE))
				continue;
			else if (how != null)
				push(pl, (how == 'run') ? [ e.dir, e.name, e.mono_ms, e.onu_id, e.info, e.last_ms, e.count ]
				                        : [ e.dir, e.name, e.mono_ms, e.onu_id, e.info ]);
		}
	return sprintf('%J', [ dig(s, 'ploam_state', 'current'), dig(s, 'ploam_state', 'since_ms'), dig(s, 'gtc', 'onu_id'), tl, pl,
		last['Upstream_Overhead'], last['Extended_Burst_Length'] ]);
}

// THE IDENTITY OF collect()'s INPUTS that are files: every file it reads (its path, inode, size and mtime; "-" when absent) and,
// for each status document, whether the process it names still runs — the same diagnosis is due while this text is unchanged
// and the time-dependent inputs (the clock, omci_ngd's live samples, the two ticking documents below, the GEM map in opts) are
// the same. A caller that keeps a
// diagnosis keys it on this and bounds its age itself. No value of a file is read but a document's pid (from its envelope's head)
// and, of events.json, what events_key names
const FP_PID_RE = /"pid": *([0-9]+)/;
function fingerprint(opts) {
	opts = opts ?? {};
	const P = paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? '');
	const id = function(f) {
		const st = fs.stat(f);
		return st ? sprintf('%s %d/%d/%d', f, st.inode, st.size, st.mtime) : f + ' -';
	};
	// the two documents their writers rewrite every few seconds (the monitor's and the EEPROM daemon's samples) are
	// time-dependent inputs like the clock: keyed by their presence and their writer alone, their content bounded by the
	// caller's age limit — keyed by their stats they would end every kept diagnosis within seconds
	const ticking = {};
	ticking[P.monitor] = true;
	ticking[P.sfp] = true;
	let k = '';
	for (let f in [ P.ngd, P.events, P.monitor, P.sfp, P.oltreq, P.omci_stats, P.omcid_doc, P.persona_doc ]) {
		let head = null, what = null;
		if (f == P.events) {
			// (read whole: the members events_key names; a text that is no document keys as such)
			const t = fs.readfile(f);
			let d = null;
			try { d = (type(t) == 'string') ? json(t) : null; } catch (e) { d = null; }
			head = t;
			what = (t == null) ? f + ' -' : f + ' ' + events_key((type(d) == 'object') ? d.ngd_events : null);
		} else {
			const h = fs.open(f, 'r');
			head = h ? h.read(256) : null;
			if (h)
				h.close();
			what = ticking[f] ? f + (h ? ' +' : ' -') : id(f);
		}
		const m = match(substr(head ?? '', 0, 256), FP_PID_RE), pid = m ? int(m[1]) : null;
		k += what + ((pid != null && alive(P, pid)) ? sprintf(' %d;', pid) : ' -;');
	}
	for (let f in [ opts.service_map ?? P.service_map, P.uboot_env, P.live_inv, P.library, P.trace_ring, P.trace_cli, P.guard_log,
			P.uci_dir + '/gpon', '/tmp/.uci/gpon', P.tmp + '/.omci_assist_uci/gpon', P.state, P.agent_open, P.config_onu,
			P.root + '/etc/mibs', opts.trace ])
		if (f != null)
			k += id(f) + ';';
	return k;
}

// ======================================================================================================== the stages
function stage(id, st, code, facts, text) {
	return { id: id, state: st, code: code, facts: facts ?? {}, text: text };
}

// the input documents' producers (facts.programs of an `unknown` stage)
const PROGRAM_NAME = { monitor: 'monitor', sfp: 'sfp_i2c', ngd: 'omci_ngd', events: 'omci_ngd', omci_stats: 'omcid',
	service_map: 'omcid' };

function missing_reason(inp, keys) {
	const miss = [], dead = [];
	for (let k in keys) {
		if (index(inp.missing, k) >= 0) push(miss, k);
		else if (index(inp.stale, k) >= 0) push(dead, k);
	}
	return { missing: miss, not_running: dead, programs: uniq(map([ ...miss, ...dead ], (k) => PROGRAM_NAME[k] ?? k)) };
}

// the programs go into facts (missing / not_running: the input names; PROGRAM_NAME maps them), not into the sentence
function unknown_text(what, why) {
	return sprintf('The module cannot tell %s, because one of its status programs is not running. If this persists, restart the module.', what);
}

// ---------------------------------------------------------------------------------------------------- light
function stage_light(inp) {
	const mon = live(inp, 'monitor'), sfp = live(inp, 'sfp');
	if (!mon && !sfp) {
		const why = missing_reason(inp, [ 'monitor', 'sfp' ]);
		return stage('light', 'unknown', 'light.unknown', why, unknown_text('whether light arrives', why));
	}
	let los = mon ? dig(mon.s, 'optic', 'los') : null, los_src = 'monitor';
	if (los == null && sfp && type(dig(sfp.s, 'a2_110', 'rx_los')) == 'bool') {
		los = sfp.s.a2_110.rx_los;
		los_src = 'sfp_i2c';
	}
	let dbm = null, src = null;
	const d4 = dig(sfp ? sfp.s : null, 'ddm', 'raw', 4);
	const raw = mon ? num(dig(mon.s, 'optic', 'rx_power_raw')) : null;
	if (type(d4) == 'int' && d4 > 1) {
		dbm = round1(10.0 * log10(d4 / 10000.0));
		src = 'sfp_i2c';
	}
	else if (raw != null && raw > 0) {
		dbm = round1(10.0 * log10(raw / RSSI_MW_DIV));
		src = 'monitor';
	}
	const facts = { los: los, rx_dbm: dbm, rx_source: src, los_source: (los == null) ? null : los_src,
		low_dbm: LIGHT_LOW_DBM, high_dbm: LIGHT_HIGH_DBM };
	if (los === true)
		return stage('light', 'err', 'light.none', facts,
			'No light reaches the module. Check that the fibre is plugged in, clean and not sharply bent.');
	if (los == null) {
		const why = missing_reason(inp, [ 'monitor' ]);
		facts.missing = why.missing; facts.not_running = why.not_running; facts.programs = why.programs;
		return stage('light', 'unknown', 'light.unknown', facts, unknown_text('whether light arrives', why));
	}
	if (dbm != null && dbm < LIGHT_LOW_DBM)
		return stage('light', 'warn', 'light.low', facts,
			'The light from the fibre is weak. Clean both fibre ends and check the cable for sharp bends.');
	if (dbm != null && dbm > LIGHT_HIGH_DBM)
		return stage('light', 'warn', 'light.high', facts,
			'The light from the fibre is stronger than the module is made for. An optical attenuator between the fibre and the module brings it into range.');
	return stage('light', 'ok', 'light.ok', facts, 'Light from the OLT reaches the module.');
}

// ---------------------------------------------------------------------------------------------------- registered
// the PLOAM ring (newest first) -> the facts the registration signatures need
function ploam_facts(ev) {
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const ring = [];
	for (let k in [ 'ploam', 'ploam_kept' ])
		if (type(dig(ev, k)) == 'array')
			for (let e in ev[k])
				push(ring, e);
	const f = { sn_sent: false, assigned: false, onu_id: null, password: [], stops: [], ring: [] };
	for (let e in ring) {
		if (type(e) == 'object') push(f.ring, e);
		if (type(e) != 'object') continue;
		if (e.dir == 'us' && e.name == 'Serial_Number_ONU')
			f.sn_sent = true;
		if (e.dir == 'ds' && e.name == 'Assign_ONU-ID' && match(e.info ?? '', /target=self/)) {
			f.assigned = true;
			const m = match(e.info ?? '', /assign=([0-9]+)/);
			if (m && f.onu_id == null) f.onu_id = int(m[1]);
		}
		if (e.dir == 'us' && e.name == 'Password')
			push(f.password, { from: e.mono_ms, to: e.last_ms ?? e.mono_ms, count: e.count ?? 1 });
		if (e.dir == 'ds' && (e.name == 'Deactivate_ONU-ID' || e.name == 'Disable_Serial_Number'))
			push(f.stops, e);
	}
	const g = dig(ev, 'gtc', 'onu_id');
	if (f.onu_id == null && type(g) == 'int' && g < 255)
		f.onu_id = g;
	return f;
}

// is a downstream Deactivate / Disable addressed to us?
function stop_is_ours(e, onu_id) {
	if (e.name == 'Disable_Serial_Number')
		return !!match(e.info ?? '', /target=self/) || !!match(e.info ?? '', /ctrl=disable_all/);
	return e.onu_id == 255 || onu_id == null || e.onu_id == onu_id;
}

function loid_rejection(inp) {
	const la = inp.oltreq ? dig(inp.oltreq.s, 'logical_id_check') : null;
	const st = num(dig(la, 'status'));
	return (st == 2 || st == 3 || st == 4) ? { status: st, verdicts: num(dig(la, 'n')), last_s: num(dig(la, 'last_s')) } : null;
}

// reg.password: our upstream Password, then within PASSWORD_WINDOW_MS a Deactivate_ONU-ID / Disable_Serial_Number for
// us, and no O5 entry between the two
function password_refused(pf, timeline) {
	for (let s in pf.stops) {
		if (!stop_is_ours(s, pf.onu_id)) continue;
		const ts = s.mono_ms;
		for (let p in pf.password) {
			if (type(ts) != 'int' || type(p.to) != 'int' || ts < p.from || ts - p.to > PASSWORD_WINDOW_MS)
				continue;
			let o5 = false;
			for (let t in timeline)
				if (t.state == 5 && t.mono_ms >= p.from && t.mono_ms <= ts)
					o5 = true;
			if (!o5)
				return { stop: s.name, password_answers: p.count, gap_ms: ts - p.to };
		}
	}
	return null;
}

const CYCLE_TO1_MIN = 2;
function o2o3_cycle(timeline, now_s) {
	if (now_s == null) return null;
	let from = null, to1 = 0, attempts = 0;
	for (let t in timeline) {                       // newest first
		if (t.source != 'event' || (t.state != 2 && t.state != 3 && t.state != 4) || type(t.mono_ms) != 'int') break;
		from = t.mono_ms;
		if (t.previous == 3 && t.state == 2) to1++;
		if (t.state == 4) attempts++;
	}
	if (from == null || to1 < CYCLE_TO1_MIN || now_s * 1000 - from < SETTLE_S * 1000) return null;
	return { from_ms: from, secs: int(now_s - from / 1000.0), to1: to1, attempts: attempts };
}

// in the cycle: did the provider know this stick (an ONU-ID for us, or ranging reached, inside it) — and then send it away?
function cycle_known(pf, cyc) {
	let known = cyc.attempts > 0, stop = null;
	for (let e in pf.ring)
		if (type(e.mono_ms) == 'int' && e.mono_ms >= cyc.from_ms - PASSWORD_WINDOW_MS) {
			if (e.dir == 'ds' && match(e.info ?? '', /target=self/) && e.name == 'Assign_ONU-ID') known = true;
			if (e.dir == 'ds' && (e.name == 'Deactivate_ONU-ID' || e.name == 'Disable_Serial_Number') &&
			    stop_is_ours(e, pf.onu_id) && stop == null)
				stop = e.name;
		}
	return { known: known, stop: stop };
}

// rl: reset_loop's result or null
function stage_registered(inp, light, rl) {
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const ev = live(inp, 'events'), mon = live(inp, 'monitor');
	let st = ev ? dig(ev.s, 'ploam_state', 'current') : null;
	let src = 'events';
	if (st == null && mon) {
		st = dig(mon.s, 'ploam', 'state');
		src = 'monitor';
	}
	if (light.state == 'err')
		return stage('registered', 'wait', 'reg.wait_light', { state: st },
			'Registration can only start once light reaches the module.');
	if (type(st) != 'int') {
		const why = missing_reason(inp, [ 'events', 'monitor' ]);
		return stage('registered', 'unknown', 'reg.unknown', why, unknown_text('whether the OLT accepted it', why));
	}
	const since_ms = ev ? dig(ev.s, 'ploam_state', 'since_ms') : null;
	const dwell = (type(since_ms) == 'int' && inp.now_s != null) ? int(inp.now_s - since_ms / 1000.0) : null;
	const timeline = filter((ev && type(ev.s.timeline) == 'array') ? ev.s.timeline : [], (t) => type(t) == 'object');
	const pf = ploam_facts(ev ? ev.s : null);
	// leaves of O5 inside the window
	let leaves = 0;
	if (inp.now_s != null)
		for (let t in timeline)
			if (t.previous == 5 && t.state != 5 && t.source == 'event' && inp.now_s * 1000 - t.mono_ms <= FLAP_WINDOW_S * 1000)
				leaves++;
	const facts = { state: st, since_s: dwell, onu_id: pf.onu_id, source: src, o5_leaves_10min: leaves,
		serial_sent: pf.sn_sent, id_assigned: pf.assigned || st >= 4 };
	const settled = (dwell == null) || dwell >= SETTLE_S;
	if (st != 5) {
		const lr = loid_rejection(inp);
		if (lr) {
			facts.loid_status = lr.status;
			// the sentence follows the verdict — 3 names the password, 4 asks nothing to be entered (id.loid's fix)
			return stage('registered', 'err', 'reg.loid', facts,
				lr.status == 3 ? 'The OLT refused this module\'s LOID password. Enter the LOID password supplied by the operator.'
				: lr.status == 4 ? 'The OLT refused this module\'s LOID: another device already uses it. Disconnect the operator\'s own device.'
				: 'The OLT refused this module\'s LOID. Enter the LOID supplied by the operator.');
		}
		const pw = ev ? password_refused(pf, timeline) : null;
		if (pw) {
			facts.stop = pw.stop; facts.password_answers = pw.password_answers;
			return stage('registered', 'err', 'reg.password', facts,
				'The OLT refused this module\'s registration password. Enter the password supplied by the operator.');
		}
	}
	if (st == 7)
		return stage('registered', 'err', 'reg.disabled', facts,
			'The OLT has disabled this module. Check its serial number: the OLT accepts only the device it was set up for.');
	// the drops ARE the OLT restarting the set-up over one answer it rejects (reset_loop names it, omci.reset_loop says
	// what to do) — the same states as reg.flap, but not "check the fibre"
	if (leaves >= FLAP_MIN && rl) {
		facts.resets = rl.resets;
		return stage('registered', (st == 5) ? 'warn' : 'err', 'reg.reset_loop', facts,
			'The OLT accepts this module, then keeps restarting its set-up. The finding below names the answer it rejects.');
	}
	if (leaves >= FLAP_MIN)
		return stage('registered', (st == 5) ? 'warn' : 'err', 'reg.flap', facts,
			'The connection to the OLT keeps dropping and coming back. Check the fibre first, then the settings.');
	if (st == 5)
		return stage('registered', 'ok', 'reg.ok', facts, 'The OLT accepted this module.');
	if (st == 6)
		return stage('registered', 'warn', 'reg.lost', facts,
			'The module briefly lost the OLT\'s signal and is reconnecting. Check the fibre if this repeats.');
	const cyc = (st == 2 || st == 3 || st == 4) ? o2o3_cycle(timeline, inp.now_s) : null;
	if (cyc) {
		facts.cycles = cyc.to1; facts.cycling_s = cyc.secs;
		const k = cycle_known(pf, cyc);
		if (k.known) {
			facts.stop = k.stop;
			return stage('registered', 'err', 'reg.disabled', facts,
				'The OLT has disabled this module. Check its serial number: the OLT accepts only the device it was set up for.');
		}
		if (pf.sn_sent)
			return stage('registered', 'err', 'reg.no_id', facts,
				'The OLT does not recognise this module\'s serial number. Enter the serial number of the operator\'s own device.');
	}
	if (!settled || st == 0)
		return stage('registered', 'wait', 'reg.in_progress', facts,
			'The module is registering with the OLT. This normally takes less than a minute.');
	if (st == 3 && pf.sn_sent && !pf.assigned)
		return stage('registered', 'err', 'reg.no_id', facts,
			'The OLT does not recognise this module\'s serial number. Enter the serial number of the operator\'s own device.');
	if (st == 4)
		return stage('registered', 'err', 'reg.ranging', facts,
			'The OLT started to register this module but did not finish. Check the fibre, then restart the module.');
	return stage('registered', 'err', 'reg.o1o2', facts,
		'The module receives light, but the OLT does not respond. Check that the fibre goes to the correct port.');
}

// ---------------------------------------------------------------------------------------------------- omci
const IDENTITY_CLASSES = { '7': true, '256': true, '257': true };
// requests an OLT sends while it only looks (before provisioning): identity Gets, its own OLT-G Set, time, alarms
function looking_only(r) {
	if (r.type == ACT.get || r.type == ACT.get_all_alarms || r.type == ACT.get_all_alarms_next ||
	    r.type == ACT.synchronize_time || r.type == ACT.get_next)
		return true;
	return r.type == ACT.set && r.cls == 131;
}

// the recording after the last MIB upload: did the OLT only read, and did it read the identity?
function trace_stall(tr) {
	if (!tr.available || !length(tr.records))
		return null;
	let start = -1;
	for (let i = 0; i < length(tr.records); i++) {
		const r = tr.records[i];
		if (r.dir == 'down' && (r.type == ACT.mib_upload || r.type == ACT.mib_upload_next || r.type == ACT.mib_reset))
			start = i;
	}
	if (start < 0)
		return null;
	const reads = [], last = [];
	let creates = 0, other = 0;
	for (let i = start + 1; i < length(tr.records); i++) {
		const r = tr.records[i];
		if (r.dir != 'down') continue;
		push(last, { action: ACT_NAME[r.type] ?? ('' + r.type), class: r.cls });
		if (r.type == ACT.create) creates++;
		else if (!looking_only(r)) other++;
		if (r.type == ACT.get && IDENTITY_CLASSES['' + r.cls] && index(reads, r.cls) < 0)
			push(reads, r.cls);
	}
	return { creates: creates, other: other, identity_reads: sort(reads), last: slice(last, -6) };
}

// the error answers: the counters' last_errors (up, result not 0/6; omci_counts) + the recording's up responses
function errors_of(inp) {
	const out = [];
	for (let e in (dig(omci_counts(inp), 'last_errors') ?? [])) {
		if (type(e) != 'object' || e.direction != 'up' || e.result == 0 || e.result == RES.busy) continue;
		push(out, { direction: 'up', class: e.class, instance: e.instance, action: e.action, result: e.result, clock_s: e.clock_s, source: 'counters' });
	}
	return out;
}

// the recording's failed responses and the provider's creates (with their pointers)
function trace_errors(tr) {
	const out = [];
	if (!tr.available) return out;
	for (let r in tr.records)
		if (r.dir == 'up' && type(r.result) == 'int' && r.result != 0 && r.result != RES.busy)
			push(out, { direction: 'up', class: r.cls, instance: r.inst, action: r.type, result: r.result, clock_s: r.t, source: 'recording' });
	return out;
}

// one list: the recording's answers, plus the counters' answers the recording does not hold (the same answer is in both
// when both run: same class, instance, action, result and clock_s — both read the stats page's clock). These are the
// NEWEST individual answers (assist.json `refusals`); the verdict reads the set-up's (setup_errors below)
function merge_errors(counters, recorded) {
	const seen = {};
	const key = (e) => sprintf('%s/%s/%s/%s/%s', e.class, e.instance, e.action, e.result, e.clock_s);
	for (let e in recorded) seen[key(e)] = true;
	return [ ...recorded, ...filter(counters, (e) => !seen[key(e)]) ];
}

// the answers an entry stands for: a tally entry counts n of them (setup_errors), a single answer one
function cnt(e) {
	return (type(e.n) == 'int' && e.n > 0) ? e.n : 1;
}

function sum_n(list) {
	let s = 0;
	for (let e in list) s += cnt(e);
	return s;
}

const WRITE_ACT = { '4': true, '6': true, '8': true };     // Create / Delete / Set: what a set-up writes

function setup_errors(inp) {
	const tl = dig(omci_counts(inp), 'refused');
	if (type(tl) != 'object' || type(tl.items) != 'array')
		return null;
	const out = [], at = {};
	const key = (c, i, a, r) => sprintf('%s/%s/%s/%s', c, i, a, r);
	for (let x in tl.items) {
		if (type(x) != 'object' || type(x.class) != 'int' || type(x.action) != 'int' || type(x.result) != 'int' ||
		    x.result == 0 || x.result == RES.busy) continue;
		const e = { direction: 'up', class: x.class, instance: x.instance, action: x.action, result: x.result,
			n: (type(x.n) == 'int' && x.n > 0) ? x.n : 1, clock_s: x.last_s, first_s: x.first_s, source: 'tally' };
		at[key(e.class, e.instance, e.action, e.result)] = e;
		push(out, e);
	}
	if (!(tl.partial === true || (type(tl.lost) == 'int' && tl.lost > 0) || (type(tl.dropped) == 'int' && tl.dropped > 0)))
		return out;
	const tr = inp.trace;
	if (type(tr) != 'object' || !tr.available)
		return out;
	let start = 0;
	for (let i = 0; i < length(tr.records); i++)
		if (tr.records[i].dir == 'down' && tr.records[i].type == ACT.mib_reset) start = i;
	const rec = {};
	for (let i = 0; i < length(tr.records); i++) {
		const r = tr.records[i];
		if (r.dir != 'up' || type(r.result) != 'int' || r.result == 0 || r.result == RES.busy) continue;
		if (WRITE_ACT['' + r.type] && i < start) continue;
		const k = key(r.cls, r.inst, r.type, r.result);
		rec[k] = rec[k] ?? { direction: 'up', class: r.cls, instance: r.inst, action: r.type, result: r.result, n: 0,
			clock_s: r.t, first_s: r.t, source: 'recording' };
		rec[k].n++;
		rec[k].clock_s = r.t;
	}
	for (let k in keys(rec)) {
		if (at[k]) {
			if (rec[k].n > at[k].n) at[k].n = rec[k].n;
		}
		else
			push(out, rec[k]);
	}
	return out;
}

const STORED_ACT = { create: ACT.create, delete: ACT.delete, set: ACT.set, set_table: ACT.set_table, get: ACT.get,
		     get_next: ACT.get_next, get_current_data: ACT.get_current_data, get_current: ACT.get_current_data, test: ACT.test };
function persona_doc(inp) {
	const p = (inp.persona && inp.persona.alive) ? inp.persona.s : null;
	return (type(p) == 'object') ? p : null;
}
function in_force(inp, id) {
	const p = persona_doc(inp);
	for (let r in (p && type(p.cells) == 'array') ? p.cells : [])
		if (type(r) == 'object' && r.id == id)
			return (type(r.in_force) == 'object') ? r.in_force : null;
	return null;
}
// the answer rule in force — the row `unsupported` (`default` · `refuse` · `success`: what the module answers a request it cannot
// carry out); null = not known
function answer_rule(inp) {
	const v = dig(in_force(inp, 'unsupported'), 'value');
	return (type(v) == 'string') ? v : null;
}
// who gives the MIB template in force — the row `shape.template`'s `from`: `unit` (a template named in the settings, or the
// command line's) · `model` (the model's own text, or the module template it names) · `module` (the automatic one); null = not known
function template_from(inp) {
	const v = dig(in_force(inp, 'shape.template'), 'from');
	return (type(v) == 'string') ? v : null;
}
function stored_requests(inp) {
	const p = persona_doc(inp);
	const out = [];
	if (type(p) != 'object' || answer_rule(inp) != 'default' || type(p.accepted) != 'array')
		return out;
	const lr = num(dig(omci_counts(inp), 'mib', 'last_reset_s'));
	for (let a in p.accepted) {
		if (type(a) != 'object' || type(a['class']) != 'int' || type(a.instance) != 'int' || type(a.result) != 'int' ||
		    a.result == 0 || a.result == RES.busy || type(a.action) != 'string' || STORED_ACT[a.action] == null) continue;
		if (lr != null && type(a.last_s) == 'int' && a.last_s < lr) continue;
		push(out, { direction: 'up', class: a['class'], instance: a.instance, action: STORED_ACT[a.action], result: a.result,
			n: (type(a.count) == 'int' && a.count > 0) ? a.count : 1, source: 'stored', stored: true });
	}
	return out;
}

// the stored requests by class / instance / action — an answer 0 in the recording to one of them was no carried-out request
function stored_index(list) {
	const at = {};
	for (let e in (type(list) == 'array' ? list : []))
		at[sprintf('%d/%d/%d', e.class, e.instance, e.action)] = e;
	return at;
}

function stored_at(at, cls, inst, action) {
	return (type(at) == 'object' && type(cls) == 'int' && type(inst) == 'int') ? at[sprintf('%d/%d/%d', cls, inst, action)] : null;
}

function maker_of(c, olt_vendor) {
	const o = class_owner(c, olt_vendor);
	return (o == null || o == 'vendor-specific') ? null : o;
}

function maker_item(m) {
	return sprintf('It is %s %s-specific item. ', match(m, /^[AEIOU]/) ? 'an' : 'a', m);
}

function vendor_class(c) {
	return type(c) == 'int' && class_owner(c, null) != null;
}

const PM_NAME = /\bPM\b|performance[ -]monitoring|monitoring (history )?data/;

const OMCID_VENDOR_CLASSES = { '240': true, '241': true, '242': true, '243': true, '244': true, '245': true, '246': true,
	'247': true, '248': true, '249': true, '250': true, '251': true, '252': true, '253': true, '254': true, '255': true,
	'65282': true, '65528': true, '65529': true, '65530': true, '65531': true };
function pm_class(c) {
	const n = (type(c) == 'int') ? kb().g988_name(c) : null;
	return type(n) == 'string' && match(n, PM_NAME) != null;
}

const SERVICE_CLASSES = { '11': true, '45': true, '47': true, '78': true, '79': true, '84': true, '130': true, '134': true,
	'171': true, '262': true, '266': true, '268': true, '277': true, '278': true, '280': true, '281': true, '309': true,
	'310': true, '329': true };

function olt_of(inp) {
	const o = live(inp, 'ngd') ? dig(inp.ngd.s, 'olt') : null;
	if (type(o) != 'object' || !o.known)
		return { known: false, vendor_id: null, vendor_name: null, equipment_id: null, version: null };
	return { known: true, vendor_id: o.vendor_id, vendor_name: kb().vendor_name(o.vendor_id),
		equipment_id: o.equipment_id, version: o.olt_version };
}

// the services the OLT provisioned, from omcid's Service Map: the unicast ones, and the ones reaching the router
function map_services(inp, mc) {
	const m = inp.svcmap;
	return filter((m && type(m.services) == 'array') ? m.services : [],
		(x) => type(x) == 'object' && (mc == null || !!x.mc == mc));
}

function absent_dup(inp, same) {
	const out = { ids: {}, duplicates: [], vids: [], carried_by: [], since_s: null };
	const svcs = map_services(inp, false);
	const vid_ok = (v) => type(v) == 'int' && v >= 1 && v <= 4094;
	const ds = {}, us = {}, ds_any = [], us_any = [];
	const carry = (rows, at, any, id) => {
		for (let e in (type(rows) == 'array') ? rows : []) {
			if (type(e) != 'object' || e.router_vid == null) continue;
			if (e.olt_vid == 'any') push(any, id);
			else if (vid_ok(e.olt_vid)) {
				const k = '' + e.olt_vid;
				if (!at[k]) at[k] = [];
				push(at[k], id);
			}
		}
	};
	for (let x in svcs)
		if (x.role == 'unicast' && x.delivered == 'yes' && x.absent_uni !== true) {
			const id = '' + (x.id ?? '');
			carry(x.ds, ds, ds_any, id);
			carry(x.us, us, us_any, id);
		}
	const by = {};
	for (let x in svcs) {
		if (x.role != 'unicast' || x.delivered != 'no' || type(x.id) != 'string') continue;
		if (same ? (x.absent_uni === true || x.reason != 'same_vlan') : x.absent_uni !== true) continue;
		const p = x.plan, t = x.traffic;
		if (type(p) != 'object' || p.any !== false || type(p.vids) != 'array' || !length(p.vids) ||
		    length(filter(p.vids, (v) => !vid_ok(v))))
			continue;
		if (type(t) != 'object' || t.state != 'not_seen' || t.reason != null)
			continue;
		const gp = (type(x.gem_ports) == 'array') ? x.gem_ports : [];
		const up = !length(gp) || length(filter(gp, (g) => type(g) != 'object' || g.direction != 'down'));
		const via = {};
		let ok = true;
		for (let v in p.vids) {
			const d = [ ...(ds['' + v] ?? []), ...ds_any ], u = [ ...(us['' + v] ?? []), ...us_any ];
			if (!length(d) || (up && !length(u))) { ok = false; break; }
			for (let i in [ ...d, ...(up ? u : []) ])
				via[i] = true;
		}
		if (!ok) continue;
		out.ids[x.id] = true;
		push(out.duplicates, x.id);
		for (let v in p.vids)
			if (index(out.vids, v) < 0) push(out.vids, v);
		for (let i in keys(via))
			by[i] = true;
		if (type(t.since_s) == 'int' && (out.since_s == null || t.since_s < out.since_s))
			out.since_s = t.since_s;
	}
	out.duplicates = sort(out.duplicates);
	out.vids = sort(out.vids, (a, b) => a - b);
	out.carried_by = sort(keys(by));
	return out;
}

function internet_services(inp) {
	const same = absent_dup(inp, true).ids;
	return filter(map_services(inp, false), (x) => x.role != 'broadcast' && x.absent_uni !== true && !same[x.id] &&
		x.reason != 'owner_off');
}
function owner_off_services(inp) {
	return filter(map_services(inp, false), (x) => x.role != 'broadcast' && x.reason == 'owner_off');
}

function oem_who(p) {
	const a = (t) => (match(t, /^[AEIOUaeiou]/) ? 'an ' : 'a ') + t;
	if (type(p.label) == 'string' && p.label != '')
		return a(p.label);
	const m = dig(p, 'family', 'maker');
	return (type(m) == 'string' && m != '') ? a(m + ' device') : 'the device it presents to the OLT';
}
function oem_facts(inp) {
	const p = persona_doc(inp);
	if (!p)
		return null;
	const rows = [];
	let classes = false;
	for (let f in (type(p.facts) == 'array' ? p.facts : [])) {
		if (type(f) != 'object' || f.applied !== true) continue;
		if (f.kind == 'known_classes' || f.kind == 'absent_classes')
			classes = true;
		else if (f.kind == 'refusals' || f.kind == 'fixed_answers')
			for (let r in (type(f.rows) == 'array' ? f.rows : [])) {   // (omcid writes these two kinds' rows under `rows`)
				if (type(r) != 'object' || type(r['class']) != 'int') continue;
				if (f.kind == 'refusals' && type(r.actions) == 'array')
					push(rows, { 'class': r['class'], actions: r.actions, result: (type(r.result) == 'int') ? r.result : null,
						     instance: null });
				else if (f.kind == 'fixed_answers' && type(r.action) == 'string' && type(r.result) == 'int' && r.result != 0)
					push(rows, { 'class': r['class'], actions: [ r.action ], result: r.result,
						     instance: (type(r.instance) == 'int') ? r.instance : null });
			}
	}
	return { rows: rows, unsupported: answer_rule(inp), who: oem_who(p), classes: classes };
}

// the answer e (a refused answer) was the STOCK ONT's own — omcid answered as the device it presents does (omcid_accept.c:
// the stock ONT's facts keep omcid's answer): a refusal row in force names its class and action (with the row's own result
// where it states one), or — under the default policy with a class set in force — a PROBE (Get / Get next / Get current data
// / Test) answered "unknown item" (4) on a class omcid's policy does not except (2, 7, 256, 257): omcid_accept.c fake_probe
// answers every other probe of a missing ME as present, so that 4 is the class set's (the stock ONT lacks the class). Never a
// write by the class set alone (a 4 on a write may be a full store). -> 'row' | 'classes' | null
function oem_refuses(e, ctx) {
	const o = ctx.oem;
	if (!o || (e.direction != null && e.direction != 'up') || type(e.class) != 'int')
		return null;
	for (let r in o.rows)
		if (r['class'] == e.class && length(filter(r.actions, (w) => STORED_ACT[w] != null && STORED_ACT[w] == e.action)) &&
		    (r.result == null || r.result === e.result) && (r.instance == null || r.instance === e.instance))
			return 'row';
	const probe = e.action == ACT.get || e.action == ACT.get_next || e.action == ACT.get_current_data || e.action == ACT.test;
	if (o.unsupported == 'default' && o.classes && probe && e.result == RES.unknown_me && e.class != 2 && e.class != 7 &&
	    !IDENTITY_CLASSES['' + e.class])
		return 'classes';
	return null;
}

function refusal_context(inp) {
	const m = inp.svcmap;
	const ctx = { served: false, ports: {}, ports_known: false, unis: {}, olt_vendor: null, oem: oem_facts(inp) };
	const o = olt_of(inp);
	ctx.olt_vendor = (type(o) == 'object' && type(o.vendor_id) == 'string') ? o.vendor_id : null;
	if (!m)
		return ctx;
	// served = a unicast service the map does not call undelivered: a refusal is explained away only beside a service that works
	ctx.served = length(filter(map_services(inp, false), (x) => x.delivered != 'no')) > 0;
	const rp = m.router_point;
	if (type(rp) == 'object' && type(rp.class) == 'int' && type(rp.inst) == 'int')
		ctx.unis[rp.class + '/' + rp.inst] = true;
	const port = (v) => { if (type(v) == 'int') { ctx.ports['' + v] = true; ctx.ports_known = true; } };
	port(dig(m, 'lan', 'port'));
	for (let x in map_services(inp, null))
		port(dig(x, 'ani', 'me47'));
	const tr = inp.trace;
	if (type(tr) == 'object' && tr.available)
		for (let r in tr.records)
			if (r.dir == 'up' && r.type == ACT.create && r.cls == 47 && r.result == 0) port(r.inst);
	return ctx;
}

const REFUSAL_TEXT = {
	identity: 'The OLT requested this module\'s identity, and the module refused. The service was set up anyway, so it had no effect.',
	no_port: 'The module refused a filter for a port its services do not use. The service uses another port, so it had no effect.',
	vendor_probe: 'The module refused a query for an item of the OLT maker\'s own devices. Nothing depends on it, so it had no effect.',
	uni_probe: 'The module refused a query for a port its services do not use in its current port mode. The service uses the module\'s own port.',
	pm: 'The module refused a performance counter the services do not use. The service was set up anyway, so it had no effect.',
	outside: 'The OLT requested something that is not part of its services on this module. The services were set up anyway, so it had no effect.',
	other: 'The module refused this request. The message recording has the details.',
	// %s = the device the module answers as (oem_who)
	maker_refuses: 'The device this module answers as does not have this item either, so this has no effect. That device is %s.',
	maker_refuses_441: 'The OLT requested the module\'s restart history (item 441). The device this module answers as does not have it either, so this has no effect. That device is %s.'
};

const CARDED = { pm: true, outside: true };

function explain_refusal(e, ctx) {
	let why = 'other';
	const c = e.class, inst = e.instance;
	if (ctx.served && (e.direction == null || e.direction == 'up')) {
		if (IDENTITY_CLASSES['' + c] && e.result != RES.unknown_me)
			why = 'identity';
		else if (pm_class(c))
			why = 'pm';
		else if (c == 84 && e.action == ACT.create && type(inst) == 'int' && ctx.ports_known && !ctx.ports['' + inst])
			why = 'no_port';
		else if (e.result == RES.unknown_instance && vendor_class(c))
			why = 'vendor_probe';
		else if (e.result == RES.unknown_instance && (c == 11 || c == 329) && type(inst) == 'int' && !ctx.unis[c + '/' + inst] &&
		         !((inst & 0xff) == 1 && (inst >> 8) >= 1 && (inst >> 8) <= 0xfe))
			why = 'uni_probe';
		else if (type(c) == 'int' && c != 2 && !SERVICE_CLASSES['' + c] && !IDENTITY_CLASSES['' + c])
			why = 'outside';
	}
	if (oem_refuses(e, ctx)) {
		const who = ctx.oem.who;
		if (why == 'vendor_probe')
			return { meaning: why, harmless: true, maker_too: true,
				 text: REFUSAL_TEXT[why] + ((c == 247 && e.action == ACT.test)
					? ' ZTE\'s own devices do not run this test either.'
					: sprintf(' This module answers as %s, which answers the same way.', who)) };
		return { meaning: 'maker_refuses', harmless: true, maker_too: true,
			 text: sprintf((c == 441) ? REFUSAL_TEXT.maker_refuses_441 : REFUSAL_TEXT.maker_refuses, who) };
	}
	return { meaning: why, harmless: why != 'other', text: REFUSAL_TEXT[why] };
}

// list: answers as omci_stats.json last_errors writes them ({direction, class, instance, action, result, clock_s}) or as
// errors_of/trace_errors return them -> the same objects (copied) with meaning, harmless, text
function explain_refusals(list, inp) {
	const ctx = refusal_context(inp ?? {});
	return map(filter(type(list) == 'array' ? list : [], (e) => type(e) == 'object'), (e) => {
		const o = {};
		for (let k, v in e) o[k] = v;
		const x = explain_refusal(e, ctx);
		o.meaning = x.meaning;
		o.harmless = x.harmless;
		o.text = x.text;
		if (x.maker_too)
			o.maker_too = true;
		return o;
	});
}

function stage_omci(inp, reg, errs) {
	if (reg.state != 'ok' && !(reg.state == 'warn' && (reg.code == 'reg.flap' || reg.code == 'reg.reset_loop')))
		return stage('omci', 'wait', 'omci.wait_reg', {},
			'The OLT sends the configuration once the module is registered.');
	const ngd = live(inp, 'ngd');
	const om = omci_counts(inp);
	if (!om) {
		// no document, or a dead producer
		const why = missing_reason(inp, [ 'omci_stats' ]);
		return stage('omci', 'unknown', 'omci.unknown', why, unknown_text('what the OLT sends', why));
	}
	const now = inp.now_s;
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const ev = live(inp, 'events');
	const o5_ms = ev ? dig(ev.s, 'ploam_state', 'since_ms') : null;
	const o5_s = (type(o5_ms) == 'int') ? int(o5_ms / 1000) : null;
	const dwell = (o5_s != null && now != null) ? int(now - o5_s) : null;
	const last_s = num(dig(om, 'down', 'last_s')) ?? 0;
	const msgs = num(dig(om, 'down', 'messages')) ?? 0;
	const silence = (now != null && last_s > 0) ? int(now - last_s) : null;
	const olt_known = !!dig(ngd ? ngd.s : null, 'olt', 'known');
	const uploads = num(dig(om, 'mib', 'uploads')) ?? 0;
	const facts = { since_o5_s: dwell, messages_down: msgs, silence_s: silence, olt_known: olt_known, mib_uploads: uploads };
	// nothing since O5 (2 s resolution on last_s)
	if (msgs == 0 || last_s == 0 || (o5_s != null && last_s + 2 < o5_s)) {
		if (dwell == null || dwell >= OMCI_SILENT_S)
			return stage('omci', 'err', 'omci.silent', facts,
				'The module is registered, but the OLT sends it no configuration. If this lasts more than a few minutes, restart the module.');
		return stage('omci', 'wait', 'omci.in_progress', facts,
			'The operator is setting up this module. This can take a minute or two.');
	}
	// stalled: silent for a minute after only looking. The recording names what it read; without it, the counters show
	// that nothing was ever created (no GEM port, no bridge port)
	const ts = trace_stall(inp.trace);
	const me = dig(om, 'me') ?? {};
	const created = (num(dig(me, '268', 'create')) ?? 0) + (num(dig(me, '47', 'create')) ?? 0) + (num(dig(me, '266', 'create')) ?? 0);
	let stalled = false;
	if (silence != null && silence >= OMCI_SILENT_S) {
		if (ts)
			stalled = ts.creates == 0 && ts.other == 0;
		else
			stalled = created == 0 && uploads > 0;
	}
	facts.recording = !!ts;
	facts.identity_reads = ts ? ts.identity_reads : null;
	if (stalled)
		return stage('omci', 'err', 'omci.stalled', facts,
			'The OLT read this module\'s identity and then stopped. It probably checks for the identity of the operator\'s own device.');
	const made = ts ? ts.creates : created;
	if (uploads == 0 || (made == 0 && (silence == null || silence < OMCI_SILENT_S)))
		return stage('omci', 'wait', 'omci.in_progress', facts,
			'The operator is setting up this module. This can take a minute or two.');
	const stored = (type(inp.stored) == 'array') ? inp.stored : [];
	const all = errs;
	const bad = filter(all, (e) => e.action == ACT.create || e.action == ACT.delete || e.action == ACT.set);
	facts.errors = sum_n(all);
	facts.write_errors = sum_n(bad);
	facts.error_classes = sort(uniq(map(bad, (e) => e.class)));
	if (length(stored))
		facts.stored_writes = sum_n(stored);
	const rctx = refusal_context(inp);
	const harmless_x = (e, x) => x.harmless || (IDENTITY_CLASSES['' + e.class] && e.result != RES.unknown_me);
	const absorbed = made > 0 && length(bad) && length(filter(bad, (e) => !harmless_x(e, explain_refusal(e, rctx)))) == 0;
	facts.identity_refused = absorbed ? sort(uniq(map(filter(bad, (e) => IDENTITY_CLASSES['' + e.class]), (e) => e.class))) : [];
	facts.harmless_refused = absorbed ? facts.error_classes : [];
	if (length(bad) && !absorbed) {
		facts.refused_shown = sum_n(filter(all, (e) => { const x = explain_refusal(e, rctx); return !harmless_x(e, x) || CARDED[x.meaning]; }));
		return stage('omci', 'warn', 'omci.errors', facts,
			'The OLT requested some things this module could not do. The findings below say what to try.');
	}
	return stage('omci', 'ok', 'omci.ok', facts, 'The OLT is communicating with this module.');
}

// ---------------------------------------------------------------------------------------------------- service
// the stage is omcid's Service Map's DELIVERY verdicts, read as they are — no decode here. Each
// unicast service (one per ANI-side bridge port: its GEM ports, its VLANs at the router and at the OLT) carries `delivered`:
// yes = reachable from the router point both ways, unambiguous, no duplicate upstream; no = not (its `why` says what);
// unknown = the map cannot tell (outside R1-R7). A multicast service never sets the stage (the TV profile does not carry the
// internet). The facts carry the services as the page shows them.
const DELIVERED = { yes: true, no: true, unknown: true };

function service_facts(x) {
	const str = (v) => (type(v) == 'string') ? v : null;
	return { id: str(x.id) ?? ('' + (x.id ?? '')), role: str(x.role), gems: (type(x.gems) == 'array') ? filter(x.gems, (g) => type(g) == 'int') : [],
		delivered: (type(x.delivered) == 'string' && DELIVERED[x.delivered]) ? x.delivered : 'unknown', why: str(x.why),
		us: (type(x.us) == 'array') ? x.us : [], ds: (type(x.ds) == 'array') ? x.ds : [] };
}

function stage_service(inp, omci, findings) {
	if (omci.state == 'wait' || omci.state == 'err')
		return stage('service', 'wait', 'svc.wait_omci', {}, 'The internet service is set up after the OLT has sent its configuration.');
	const m = inp.svcmap;
	if (!m) {
		// no Service Map (omcid not running, or one too old to write it): never read "no service" from its absence
		const why = missing_reason(inp, [ 'service_map' ]);
		return stage('service', 'unknown', 'svc.unknown', why,
			'The module cannot tell which services the OLT provisioned, because the service overview is not available.');
	}
	const uc = map(internet_services(inp), service_facts);
	const vids = sort(uniq(filter(map(uc, (x) => (type(x.us[0]) == 'object' && type(x.us[0].router_vid) == 'int') ? x.us[0].router_vid : null),
		(v) => v != null)), (a, b) => a - b);
	const n = (d) => length(filter(uc, (x) => x.delivered == d));
	const facts = { services: uc, unicast: length(uc), delivered: n('yes'), not_delivered: n('no'), unclear: n('unknown'),
		multicast: length(map_services(inp, true)), vids: vids, router_point: m.router_point ?? null };
	if (!length(uc) && length(owner_off_services(inp)))
		return stage('service', 'warn', 'svc.owner_off', facts,
			'Every service the OLT set up is turned off in the module\'s settings, so none reaches the router.');
	if (!length(uc))
		return stage('service', 'err', 'svc.none', facts,
			'The operator has not set up an internet service on this module yet. The line may still be awaiting activation.');
	if (facts.not_delivered == length(uc))
		return stage('service', 'err', 'svc.not_delivered', facts,
			'The OLT set up its services, but none of them reaches the router. See the findings below.');
	if (facts.not_delivered > 0)
		return stage('service', 'warn', 'svc.partial', facts,
			'Some of the services the OLT set up do not reach the router. See the findings below.');
	for (let f in findings)
		if (f.stage == 'service' && f.severity != 'info' && !match(f.code, /^mc\./))
			return stage('service', 'warn', 'svc.settings', facts,
				'The service is set up, but the module\'s own settings need attention. See the findings below.');
	if (facts.delivered == 0)
		return stage('service', 'warn', 'svc.unclear', facts,
			'The OLT set up a service, but the module cannot tell yet whether it reaches the router.');
	return stage('service', 'ok', 'svc.ok', facts, 'The OLT provisioned an internet service on this module.');
}

function mean_int(vals) {
	const v = filter(vals, (x) => x != null);
	if (!length(v))
		return null;
	let sum = 0;
	for (let x in v) sum += x;
	// ucode divides integers as integers (truncating): round half up by hand (rates are >= 0)
	return int((sum * 2 + length(v)) / (length(v) * 2));
}

// per sample: the sum of the columns, null when any of them is null at that sample
function col_sum(cols, n) {
	const out = [];
	for (let i = 0; i < n; i++) {
		let s = 0;
		for (let c in cols) {
			if (c[i] == null) { s = null; break; }
			s += c[i];
		}
		push(out, s);
	}
	return out;
}

// one direction's "something moved" per sample from a frame rate and a bit rate (either may be null): a frame rate rounds to
// 0 below 0.5 frame/s while the bit rate of the same frames may not (and the reverse)
function col_flow(pps, kbps) {
	return map(pps, (p, i) => (p == null && kbps[i] == null) ? null : (p ?? 0) + (kbps[i] ?? 0));
}

// the verdict over the window: only samples where BOTH directions were read count
function live_verdict(t, down, up) {
	let n = 0, t0 = null, t1 = null, dmax = 0, umax = 0;
	for (let i = 0; i < length(t); i++) {
		if (down[i] == null || up[i] == null)
			continue;
		n++;
		if (t0 == null) t0 = t[i];
		t1 = t[i];
		if (down[i] > dmax) dmax = down[i];
		if (up[i] > umax) umax = up[i];
	}
	const span = (n > 0) ? t1 - t0 : 0;
	let v;
	if (!n) v = 'no-counters';
	else if (dmax > 0 && umax > 0) v = 'ok';
	else if (span < LIVE_MIN_SPAN_MS) v = 'few-samples';
	else v = (dmax == 0 && umax == 0) ? 'none' : (dmax > 0) ? 'down_only' : 'up_only';
	return { v: v, n: n, span_ms: span };
}

// one GEM port's columns: { idx, down, up, idle } — down/up null when it cannot be followed (no index for it, an index the
// sampler has no id for, or not read). An index the sampler did not read because it never counted a frame (not in the
// inventory's gem_in_use) while the port counters read fine is IDLE: zeros, not unknown.
function gem_cols(inp, port, port_read) {
	const L = inp.live, gm = inp.gem_map;
	const idx = (gm && port != null) ? gm['' + port] : null;
	const r = { idx: idx, down: null, up: null, idle: false };
	if (type(idx) != 'int' || idx >= LIVE_GEM_IDS)
		return r;
	const dn = L.m[sprintf('gem.%d.rx_kbps', idx)], up = L.m[sprintf('gem.%d.tx_kbps', idx)];
	if (length(filter(dn, (x) => x != null)) || length(filter(up, (x) => x != null))) {
		r.down = dn;
		r.up = up;
	}
	else if (type(L.gem_in_use) == 'array' && index(L.gem_in_use, idx) < 0 && port_read) {
		r.idle = true;
		r.down = map(L.t, () => 0);
		r.up = map(L.t, () => 0);
	}
	return r;
}

// the services with their live rates, summed over each one's GEM ports: [{ id, gem_ports, gem_indices, down, up, idle }] —
// down/up null when none of its GEM ports can be followed; a GEM port that cannot be followed is left out of the sum and
// named in `unfollowed`
function service_cols(inp, mine) {
	const L = inp.live, n = length(L.t);
	const port_read = length(filter(L.m['uni.rx_kbps'], (x) => x != null)) > 0;
	const out = [];
	for (let s in mine) {
		const cols = map(s.gems, (g) => ({ port: g, ...gem_cols(inp, g, port_read) }));
		const ok = filter(cols, (c) => c.down != null && c.up != null);
		push(out, { id: s.id, gem_ports: s.gems, gem_indices: map(cols, (c) => c.idx),
			unfollowed: map(filter(cols, (c) => c.down == null || c.up == null), (c) => c.port),
			idle: length(ok) > 0 && length(filter(ok, (c) => !c.idle)) == 0,
			down: length(ok) ? col_sum(map(ok, (c) => c.down), n) : null, up: length(ok) ? col_sum(map(ok, (c) => c.up), n) : null });
	}
	return out;
}

function traffic_text(v, source) {
	switch (v) {
	case 'ok':
		return (source == 'port')
			? 'Traffic passes between the router and the module in both directions. This page\'s own traffic counts too.'
			: 'Traffic passes in both directions.';
	case 'none':
		return 'No traffic passes yet. Check that the router is connected and uses the right VLAN settings.';
	case 'down_only':
		return 'Traffic arrives from the OLT, but nothing from the router is sent. Check the router\'s VLAN setting.';
	case 'up_only':
		return 'The router sends traffic, but nothing comes back from the OLT. Check the router\'s VLAN and login settings.';
	}
	return null;
}

const TRAFFIC_STATE = { ok: 'ok', none: 'err', down_only: 'warn', up_only: 'warn' };

function traffic_unknown(reason, facts) {
	facts = facts ?? {};
	facts.reason = reason;
	let text;
	if (reason == 'no-sampler') {
		facts.programs = [ 'omci_ngd' ];
		text = 'The module cannot count the traffic, because its traffic counter is not running.';
	}
	else if (reason == 'not-watched')
		text = 'The module counts traffic only while a monitoring page is open. Keep this page open for a few seconds.';
	else if (reason == 'few-samples')
		text = 'The module has only just started counting the traffic. Check again in a few seconds.';
	else
		text = 'The module cannot read its traffic counters right now. If the router is online, the service is working.';
	return stage('traffic', 'unknown', 'traffic.unknown', facts, text);
}

// the unicast services the traffic stage follows: the ones reaching the router (or that the map cannot judge), never one it
// says does not
function traffic_services(inp) {
	return filter(map(map_services(inp, false), service_facts), (x) => x.delivered != 'no' && length(x.gems));
}

function stage_traffic(inp, svc) {
	if (svc.state == 'wait' || svc.state == 'err')
		return stage('traffic', 'wait', 'traffic.wait_service', {}, 'Traffic can flow once the service is set up.');
	const L = inp.live ?? { state: 'no-sampler' };
	if (L.state != 'fresh')
		return traffic_unknown(L.state, { age_s: L.age_s });
	const n = length(L.t);
	const sv = service_cols(inp, traffic_services(inp));
	const followed = filter(sv, (r) => r.down != null && r.up != null);
	let source, down, up, facts;
	if (length(followed)) {
		source = 'service';
		down = col_sum(map(followed, (r) => r.down), n);
		up = col_sum(map(followed, (r) => r.up), n);
		facts = { source: source, down_kbps: mean_int(down), up_kbps: mean_int(up),
			services: map(sv, (r) => ({ id: r.id, gem_ports: r.gem_ports, gem_indices: r.gem_indices, unfollowed: r.unfollowed,
				idle: r.idle, down_kbps: (r.down != null) ? mean_int(r.down) : null, up_kbps: (r.up != null) ? mean_int(r.up) : null })) };
	}
	else {
		source = 'port';
		const dk = L.m['uni.tx_kbps'], uk = L.m['uni.rx_kbps'], dp = L.m['uni.tx_pps'], upp = L.m['uni.rx_pps'];
		down = col_flow(dp, dk);
		up = col_flow(upp, uk);
		facts = { source: source, down_kbps: mean_int(dk), up_kbps: mean_int(uk), down_pps: mean_int(dp), up_pps: mean_int(upp),
			includes_page: true };
	}
	const V = live_verdict(L.t, down, up);
	facts.samples = V.n;
	facts.window_s = int((V.span_ms + 500) / 1000);
	facts.age_s = L.age_s;
	if (V.v == 'few-samples' || V.v == 'no-counters')
		return traffic_unknown(V.v, facts);
	return stage('traffic', TRAFFIC_STATE[V.v], 'traffic.' + V.v, facts, traffic_text(V.v, source));
}

// ======================================================================================================== the findings
function evidence(code, facts, text) {
	return { code: code, facts: facts ?? {}, text: text };
}

function finding(id, severity, st, code, facts, text, detail, ev, fix) {
	return { id: id, severity: severity, stage: st, code: code, facts: facts ?? {}, text: text, detail: detail,
		evidence: ev ?? [], fix: fix ?? { tier: 0, kind: 'none', label_code: 'fix.none', label: null },
		applied: false };
}


const DECIDED_TEXT = 'The template chosen in the settings decides this; choose another template to change it.';
// who decides the port type when omcid does not read gpon.onu.uni_type: `template` (a MIB template named in the settings); null =
// the option is read, its fix may change it
function uni_type_decider(inp) {
	return (template_from(inp) == 'unit') ? 'template' : null;
}
// the value in force of a shape option — its row `shape.<opt>` (present, null included: `pon_slot` null = the
// template's, `ip_hosts` null under the base's own template while none are added) -> { v }: the port type its word, the slot and
// the IP hosts a number (the row holds the text an owner types: decimal); no row (no omcid document, an older omcid) -> null: the
// caller reads the option as stored
const SHAPE_NUMBER = { pon_slot: true, ip_hosts: true };
function shape_value(inp, opt) {
	const f = in_force(inp, 'shape.' + opt);
	if (!f)
		return null;
	if (!SHAPE_NUMBER[opt])
		return { v: f.value };
	return { v: (type(f.value) == 'string' && match(f.value, /^[0-9]{1,3}$/)) ? int(f.value) : null };
}

function stored_cost(inp, want) {
	const out = [];
	const dup = absent_dup(inp).ids;
	for (let x in map_services(inp, null)) {
		if (x.role == 'broadcast' || x.delivered != 'no' || x.absent_uni !== true || dup[x.id]) continue;
		if (type(x.plan) == 'object') {
			const pt = x.plan.point;
			if (type(pt) != 'object' || pt.present !== false || type(pt['class']) != 'int' || type(pt.inst) != 'int' ||
			    !want(pt['class'], pt.inst)) continue;
		}
		push(out, (type(x.id) == 'string') ? x.id : ('' + (x.id ?? '')));
	}
	return sort(out);
}

// the evidence line naming that cost (me.unknown_instance, me.uni_type)
function ev_lost(lost) {
	const n = length(lost);
	return evidence('ev.services_lost', { lost: lost },
		sprintf('%d service%s the OLT set up there do%s not reach the router.', n, n == 1 ? '' : 's', n == 1 ? 'es' : ''));
}

// OBSERVED two-way traffic on a service outranks a configuration inference. The service stage's warnings
// (svc.partial, svc.settings, svc.unclear) are what the module INFERS from the OLT's configuration; omci_ngd's per-GEM counters
// MEASURE what passes. "Observed" = what the traffic stage reads at source `service`: the FAST live window (inp.live: fresh —
// written <= LIVE_FRESH_S ago, i.e. while a page watches — at most LIVE_WINDOW_MS = 20 s of 1-s samples) on the GEM indices
// rpcd's GEM map gives ONE Service Map service's GEM ports (gem.<i>.rx_kbps down, tx_kbps up, summed), with a reading > 0 in BOTH
// directions within the window. The PORT's counters never count (they carry this page's own traffic), nor does a GEM port
// another service also lists. -> { group (the service id), gem_ports, down_kbps, up_kbps, samples, window_s } (the busiest) or null
function observed_two_way(inp, traffic) {
	if (traffic.state != 'ok' || !inp.svcmap || type(inp.live) != 'object' || inp.live.state != 'fresh')
		return null;
	const L = inp.live, n = length(L.t);
	const owner = {};
	for (let x in map_services(inp, null))
		for (let g in (type(x.gems) == 'array') ? x.gems : [])
			owner['' + g] = (owner['' + g] == null || owner['' + g] == x.id) ? x.id : '*shared*';
	let best = null;
	for (let r in filter(service_cols(inp, traffic_services(inp)), (r) => r.down != null && r.up != null)) {
		if (length(r.unfollowed) || length(filter(r.gem_ports, (p) => owner['' + p] != r.id)))
			continue;
		const V = live_verdict(L.t, r.down, r.up);
		if (V.v != 'ok')
			continue;
		const o = { group: r.id, gem_ports: sort([ ...r.gem_ports ], (a, b) => a - b), down_kbps: mean_int(r.down),
			up_kbps: mean_int(r.up), samples: V.n, window_s: int((V.span_ms + 500) / 1000) };
		if (best == null || o.down_kbps + o.up_kbps > best.down_kbps + best.up_kbps)
			best = o;
	}
	return best;
}

// the service stage after the traffic stage: a warning inferred from the configuration while that traffic is observed reads
// in service (svc.ok, + facts.observed and facts.outranked = the code it replaced); each finding that made the warning keeps
// its severity and gets the traffic as evidence (ev.service_traffic)
function service_after_traffic(inp, svc, traffic, findings) {
	if (svc.state != 'warn' || (svc.code != 'svc.partial' && svc.code != 'svc.settings' && svc.code != 'svc.unclear'))
		return svc;
	const o = observed_two_way(inp, traffic);
	if (!o)
		return svc;
	const ev = evidence('ev.service_traffic', { group: o.group, gem_ports: o.gem_ports, down_kbps: o.down_kbps, up_kbps: o.up_kbps,
		window_s: o.window_s }, sprintf('Traffic passes both ways on this service (%d kbit/s down, %d up).', o.down_kbps, o.up_kbps));
	for (let f in findings)
		if (f.stage == 'service' && f.severity != 'info' && !match(f.code, /^mc\./))
			push(f.evidence, ev);
	const facts = { ...svc.facts, observed: o, outranked: svc.code };
	return stage('service', 'ok', 'svc.ok', facts, 'The OLT provisioned an internet service on this module, and traffic passes on it both ways.');
}

const MC_SEEN_FRAMES = 1000;   // omcid_svc.c SVC_MC_SEEN_FRAMES: what `seen` needs (an arrival count is judged on the same scale)
function find_tv(m, out) {
	for (let s in (type(m.services) == 'array') ? m.services : []) {
		if (type(s) == 'object' && (s.mc || s.role == 'multicast') && s.reason == 'owner_off') {
			push(out, finding('mc.tv_off_' + (s.id ?? ''), 'info', 'service', 'mc.tv_off', { id: '' + (s.id ?? '') },
				'TV is turned off in the module\'s settings.',
				'The router does not receive the TV, and its channel requests are not passed on. Remove the setting to deliver it again.',
				[]));
			continue;
		}
		if (type(s) != 'object' || !(s.mc || s.role == 'multicast') || s.delivered != 'yes' || s.absent_uni === true ||
		    type(s.traffic) != 'object')
			continue;
		const t = s.traffic;
		const n = (v) => (type(v) == 'int' && v >= 0) ? v : null;
		const arr = n(t.arrived), ch = n(t.channels), fwd = n(t.forwarded);
		const facts = { id: '' + (s.id ?? ''), state: t.state, forwarded: fwd, arrived: arr, channels: ch,
			reason: (type(t.reason) == 'string') ? t.reason : null };
		const id = 'mc.tv_' + facts.id;
		if (t.state == 'unknown' && t.reason == 'read_failed')
			push(out, finding(id, 'info', 'service', 'mc.tv', facts, 'TV is set up for the router.',
				'The module cannot count the TV traffic on this service, so it cannot tell whether TV reaches the router.', []));
		else if (t.state != 'not_seen')
			continue;
		else if (arr != null && arr >= MC_SEEN_FRAMES && ch && fwd)
			push(out, finding(id, 'info', 'service', 'mc.tv', facts,
				'TV is set up for the router. Little TV traffic has reached it so far.',
				sprintf('The module holds %d channel%s for the router. Frames passed to it so far: %d, too few for a programme '
					+ 'being watched.', ch, ch == 1 ? '' : 's', fwd), []));
		else if (arr != null && arr >= MC_SEEN_FRAMES && ch)
			push(out, finding(id, 'warn', 'service', 'mc.tv', facts, 'TV is set up, but no TV traffic reaches the router.',
				sprintf('The module receives TV traffic and holds %d channel%s for the router. No TV traffic reaches the router.', ch,
					ch == 1 ? '' : 's'), []));
		else if (arr != null && arr >= MC_SEEN_FRAMES)
			push(out, finding(id, 'info', 'service', 'mc.tv', facts, 'TV is set up for the router. No TV traffic has reached it yet.',
				'Incoming TV traffic may include other subscribers\' channels. The module forwards a channel when the router '
				+ 'requests it. No request is active.', []));
		else
			push(out, finding(id, 'info', 'service', 'mc.tv', facts, 'TV is set up for the router. No TV traffic has reached it yet.',
				'The module forwards a channel when the router requests it.', []));
	}
}

const TVLAN_MAX = 16;   // omng_intent.c OMCID_INTENT_TR_MAX: the pairs gpon.onu.tvlan holds
function tvlan_remark(cur, r, v, p) {
	const keep = [];
	for (let g in split('' + (cur ?? ''), ',')) {
		g = trim(g);
		if (g == '')
			continue;
		const m = match(g, /^([^:]*):[ \t]*([0-9]+)[ \t]*(@[ \t]*[0-9]+)?$/);
		if (m && +m[2] == v && !match(m[1], /^[ \t]*x[ \t]*$/) && index(m[1], '.') < 0)
			continue;   // the owner's earlier pair for V (any router form, any priority): this one replaces it
		push(keep, g);
	}
	push(keep, sprintf('%d:%d@%d', r, v, p));
	return (length(keep) <= TVLAN_MAX) ? join(',', keep) : null;
}

function pbit_gap_finding(inp, s) {
	const g = (type(s.pbit_gap) == 'object') ? s.pbit_gap : {};
	const n = (x) => (type(x) == 'int') ? x : null;
	const v = n((type(s.delivery) == 'object') ? s.delivery.olt_vid : null);
	const r = (type(g.router_vid) == 'int' || g.router_vid == 'untagged') ? g.router_vid : null;
	const p = n(g.pbit), to = n(g.to_pbit);
	const slots = filter((type(g.slots) == 'array') ? g.slots : [], (b) => type(b) == 'int');
	const x = service_facts(s);
	const id = 'svc.pbit_gap_' + ((v != null) ? v : replace(x.id, /[^a-z0-9_.-]/g, '_'));
	const facts = { id: x.id, vid: v, router_vid: r, pbit: p, slots: slots, to_pbit: to, router_own: g.router_own === true };
	const on = (v != null) ? sprintf('on VLAN %d ', v) : '';
	const pw = (p != null) ? sprintf('priority %d', p) : 'a priority';
	let detail = (r === 'untagged') ? sprintf('The router sends this service untagged, and its upload leaves the module with %s.', pw)
		: facts.router_own ? sprintf('The router marks its upload %swith %s, and the module passes it so.', on, pw)
		: sprintf('The operator\'s own rule marks the upload %swith %s.', on, pw);
	detail += ' The operator set up no channel for that priority, so the upload is lost and the service cannot work.';
	const value = (v != null && type(r) == 'int' && to != null) ? tvlan_remark((inp.gpon ?? {}).tvlan, r, v, to) : null;
	let fix = null;
	if (value != null) {
		detail += sprintf(' The module can send it with priority %d, which has a channel. ', to) + TRIAL_TEXT;
		fix = { tier: 1, kind: 'uci', label_code: 'fix.remark_priority', label: sprintf('Send the upload with priority %d', to),
			uci: [ [ 'gpon', 'onu', 'tvlan', value ] ], effect: 'live', trial: true, risk: 'olt_sees' };
	}
	else if (!length(slots))
		detail += ' No priority of this service has a channel, so only the operator can add one.';
	else if (r === 'untagged' && v != null && to != null)
		detail += sprintf(' The module cannot change that priority. A router that sends it on VLAN %d with priority %d uses a channel.', v, to);
	return finding(id, 'warn', 'service', 'svc.pbit_gap', facts,
		'The OLT assigned no upstream channel for this service\'s priority.', detail,
		[ evidence('ev.service_map', { id: x.id, gems: x.gems },
			sprintf('Its data travels on %d channel%s from the OLT.', length(x.gems), length(x.gems) == 1 ? '' : 's')) ], fix);
}

function find_services(inp, out) {
	const m = inp.svcmap;
	if (!m)
		return;
	for (let x in map(owner_off_services(inp), service_facts))   // off by the owner's choice, said as such
		push(out, finding('svc.owner_off_' + x.id, 'info', 'service', 'svc.owner_off_one', { id: x.id, role: x.role, why: x.why },
			'A service the OLT set up is turned off in the module\'s settings.',
			'It does not reach the router, by that setting. Remove the setting to deliver it again.',
			[ evidence('ev.service_map', { id: x.id, gems: x.gems }, x.why ?? 'Turned off in the module\'s settings.') ]));
	for (let s in internet_services(inp))
		if (s.reason == 'pbit_gap')
			push(out, pbit_gap_finding(inp, s));
	for (let x in map(filter(internet_services(inp), (s) => s.reason != 'pbit_gap'), service_facts))
		if (x.delivered == 'no')
			push(out, finding('svc.not_delivered_' + x.id, 'warn', 'service', 'svc.not_delivered_one',
				{ id: x.id, role: x.role, gems: x.gems, why: x.why },
				'A service the OLT set up does not reach the router.',
				x.why ?? 'The module could not connect this service to the router.',
				[ evidence('ev.service_map', { id: x.id, gems: x.gems },
					sprintf('Its data travels on %d channel%s from the OLT.', length(x.gems), length(x.gems) == 1 ? '' : 's')) ]));
	{
		const pass = [];
		for (let s in (type(m.services) == 'array') ? m.services : [])
			if (type(s) == 'object' && s.delivered == 'yes' && type(s.rules) == 'array' && index(s.rules, 'R8') >= 0)
				for (let e in (type(s.us) == 'array') ? s.us : [])
					if (type(e) == 'object' && type(e.router_vid) == 'int' && e.router_vid === e.olt_vid && index(pass, e.router_vid) < 0)
						push(pass, e.router_vid);
		if (length(pass))
			push(out, finding('svc.vlans_passed', 'info', 'service', 'svc.vlans_passed', { vids: sort(pass, (a, b) => a - b) },
				sprintf('The operator\'s VLAN%s %s reach%s the router tagged, as they are.', length(pass) == 1 ? '' : 's',
					join(', ', map(sort(pass, (a, b) => a - b), (v) => '' + v)), length(pass) == 1 ? 'es' : ''),
				'A router that tags these VLANs itself (TV, phone) reaches them without any setting here.', []));
	}
	// the services the OLT also set up for a UNI this module does not have, which only duplicate what it
	// delivers (absent_dup: their VLANs carried by a delivered service, no frame on their GEM ports) — information, never the
	// stage's verdict; a frame on one of their GEM ports, or a VLAN no delivered service carries, makes it a loss again (the
	// stored-request findings' `lost`, me.uni_type / me.unknown_instance)
	{
		const d = absent_dup(inp);
		const n = length(d.duplicates), nv = length(d.vids);
		if (n)
			push(out, finding('svc.absent_uni_duplicate', 'info', 'service', 'svc.absent_uni_duplicate',
				{ duplicates: d.duplicates, vids: d.vids, carried_by: d.carried_by, since_s: d.since_s },
				(n == 1) ? 'The OLT also set up a service for an Ethernet port this module does not have.'
					: sprintf('The OLT also set up %d services for an Ethernet port this module does not have.', n),
				sprintf('%s %s %s reach%s the router through the services the module delivers. No traffic uses %s. No action is needed.',
					(n == 1) ? 'Its' : 'Their', (nv == 1) ? 'VLAN' : 'VLANs', join(', ', map(d.vids, (v) => '' + v)),
					(nv == 1) ? 'es' : '', (n == 1) ? 'it' : 'them'),
				[]));
	}
	// the services of a second bridge (the OLT set up two ports of its ONT model) whose VLANs the router already
	// gets from the router's bridge, no frame on their GEM ports (absent_dup's `same`) — information, never the stage's verdict
	{
		const d = absent_dup(inp, true);
		const n = length(d.duplicates), nv = length(d.vids);
		if (n)
			push(out, finding('svc.same_vlan', 'info', 'service', 'svc.same_vlan',
				{ duplicates: d.duplicates, vids: d.vids, carried_by: d.carried_by, since_s: d.since_s },
				(n == 1) ? 'The OLT also set up a service for another port of its device, with a VLAN the router already gets.'
					: sprintf('The OLT also set up %d services for another port of its device, with VLANs the router already gets.', n),
				sprintf('%s %s %s reach%s the router through the services the module delivers. No traffic uses %s. No action is needed.',
					(n == 1) ? 'Its' : 'Their', (nv == 1) ? 'VLAN' : 'VLANs', join(', ', map(d.vids, (v) => '' + v)),
					(nv == 1) ? 'es' : '', (n == 1) ? 'it' : 'them'),
				[]));
	}
	// who set what comes from the map's conflicts[].source (omcid's compiler decides it from the rule:
	// owner = R7, the owner's uvlan / tvlan / mgmt_vlan; module = R8, the module's own pass of the OLT's VLANs, and its own limits;
	// olt = the OLT's provisioning) — never from the rule here. The OLT's and the module's own rules are information (whether each
	// service still reaches the router is the service's own `delivered`, which sets the stage); a setting of the owner's that
	// cannot be applied is a warning. The engine's text stays in the facts only.
	let i = 0;
	for (let c in (type(m.conflicts) == 'array') ? m.conflicts : []) {
		if (type(c) != 'object') continue;
		const src = (c.source == 'olt' || c.source == 'owner' || c.source == 'module') ? c.source : null;
		const facts = { rule: c.rule ?? null, source: src, text: (type(c.text) == 'string') ? c.text : null };
		const id = sprintf('svc.conflict_%d', i++);
		if (src == 'olt')
			push(out, finding(id, 'info', 'service', 'svc.conflict', facts,
				'The OLT set up a VLAN rule that the module cannot place exactly as sent.',
				'This is the OLT\'s own rule, not a setting on this module. Each service\'s own line says whether it reaches the router.', []));
		else if (src == 'module')
			push(out, finding(id, 'info', 'service', 'svc.conflict', facts,
				'The module cannot apply a VLAN rule of its own.',
				'The module adds such rules itself, beyond what the OLT sent. It is not a setting on this module. Each service\'s own line says whether it reaches the router.', []));
		else if (src == 'owner')
			push(out, finding(id, 'warn', 'service', 'svc.conflict', facts,
				'A VLAN setting made on this module cannot be applied to the OLT\'s services.',
				'It is one of the internet, TV or management VLAN settings. The configuration page says why it is not in force.', []));
	}
	find_tv(m, out);
	const l = m.local;
	// omcid writes a boolean (true / false), null when the VLAN was not placed (conflicts[] says why); the old
	// string compare could never fire
	if (type(l) == 'object' && type(l.mgmt_vid) == 'int' && l.mgmt_delivered === false)
		push(out, finding('mgmt.not_delivered', 'warn', 'service', 'mgmt.not_delivered', { mgmt_vlan: l.mgmt_vid },
			'The configured management VLAN does not reach the module.',
			'None of the OLT\'s services carries that VLAN, so the module cannot receive it. Check the management VLAN setting.', []));
}


const RISK = { safe: 'Safe (only this module)', needs_info: 'Needs a value to be entered',
	reconnects: 'Visible to the OLT — the module re-registers',
	launch_power: 'Visible to the OLT — the module\'s launch power changes',
	olt_sees: 'Visible to the OLT — tried first, undone if the line goes down',
	untested: 'Not yet tried on a line' };
function risk_of(fix) {
	let r = 'safe';
	if (RISK[fix.risk] && fix.risk != 'untested') r = fix.risk;
	else if (fix.tier == 2) r = (fix.kind == 'ask') ? 'needs_info' : 'reconnects';
	return (r == 'safe' && fix.untested) ? 'untested' : r;
}



function alu_of(o) {
	if (type(o) != 'object' || o.vendor_id != 'ALCL')
		return null;
	let h = dig(o, 'raw', 'version');
	if (type(h) != 'string' || !match(h, /^([0-9a-fA-F][0-9a-fA-F]){2,14}$/)) {
		const t = o.version;
		if (type(t) != 'string' || t == '')
			return null;
		h = '';
		for (let i = 0; i < length(t) && length(h) < 28; ) {
			if (substr(t, i, 2) == '\\x' && match(substr(t, i + 2, 2), /^[0-9a-fA-F]{2}$/)) {
				h += substr(t, i + 2, 2);
				i += 4;
			} else {
				h += sprintf('%02x', ord(t, i));
				i++;
			}
		}
	}
	while (length(h) < 12)
		h += '00';
	const b = (i) => hex(substr(h, 2 * i, 2));
	const b0 = b(0), b1 = b(1), plat = b(4) * 256 + b(5);
	const platform = (plat == 1) ? 'fttu' : (plat == 2) ? 'isam' : null;
	const release = platform ? sprintf('%d.%d', b0, b1) : null;
	return { platform: platform, release: release, bytes: lc(substr(h, 0, 4)) };
}

// the OLT for assist.json: the Nokia OLT's ALU release (alu_of) added when its version names a platform (FTTU / ISAM)
function olt_out(o) {
	const a = alu_of(o);
	return (a && a.platform) ? { ...o, alu: { platform: a.platform, release: a.release, bytes: a.bytes } } : o;
}


// how many devices the library offers for the identity (library.json `devices[]`, written by omcid at each
// library load: the page's ONE picker, what `fix.choose_model` asks for); null = no list (omcid has not written it)
function library_devices(inp) {
	const l = inp.library;
	return (type(l) == 'object' && type(l.devices) == 'array') ? length(l.devices) : null;
}

function find_identity(inp, reg, omci, out) {
	if (reg.code == 'reg.no_id')
		push(out, finding('id.serial', 'err', 'registered', 'id.serial', { state: reg.facts.state },
			'The OLT does not recognise this module\'s serial number.',
			'Most operators only accept the device they registered for the line. Enter the serial number printed on the operator\'s own device.',
			[ evidence('ev.sn_no_id', { state: reg.facts.state, since_s: reg.facts.since_s },
				'The module sent its serial number, but the OLT never assigned it its number on the fibre (ONU-ID).') ],
			{ tier: 2, kind: 'ask', label_code: 'fix.enter_serial', label: 'Enter the serial number of the operator\'s device',
			  ask: [ 'nSerial' ], effect: 'reboot', observe_first: false }));
	if (reg.code == 'reg.no_id') {
		const on = (inp.gpon ?? {}).sn_power_cycling == '1';
		push(out, finding('reg.power_stepping', 'warn', 'registered', 'reg.power_stepping', { state: reg.facts.state, on: on },
			'The OLT may not receive this module at the power it requested.',
			on ? 'The module already alternates between full and reduced power. If the OLT still does not respond, check the fibre.'
			   : 'If the serial number is correct, the module can alternate between full and reduced power until the OLT responds.',
			[ evidence('ev.sn_no_id', { state: reg.facts.state, since_s: reg.facts.since_s },
				'The module sent its serial number, but the OLT never assigned it its number on the fibre (ONU-ID).') ],
			on ? null : { tier: 2, kind: 'uci', label_code: 'fix.sn_power_cycling', label: 'Try full and lower power in turn',
			  uci: [ [ 'gpon', 'onu', 'sn_power_cycling', '1' ] ], effect: 'live', observe_first: false,
			  counts_attempts: false, risk: 'launch_power' }));
	}
	if (reg.code == 'reg.password')
		push(out, finding('id.password', 'err', 'registered', 'id.password', { stop: reg.facts.stop },
			'The OLT rejected the registration password.',
			'Some operators check a password (also called PLOAM password, registration ID or SLID). Enter the one the operator supplied.',
			[ evidence('ev.password_then_stop', { stop: reg.facts.stop, answers: reg.facts.password_answers },
				'The OLT requested the password, then deregistered the module immediately after the response.') ],
			{ tier: 2, kind: 'ask', label_code: 'fix.enter_password', label: 'Enter the registration password',
			  ask: [ 'ploam_password' ], effect: 'reboot', observe_first: false }));
	if (omci.code == 'omci.stalled') {
		const reads = omci.facts.identity_reads;
		const ev = [ evidence('ev.stall', { silence_s: omci.facts.silence_s },
			'The OLT stopped sending configuration and has been silent for over a minute.') ];
		if (type(reads) == 'array' && length(reads))
			push(ev, evidence('ev.identity_reads', { classes: reads },
				'Just before it stopped, it read this module\'s make, model and software version.'));
		else if (!omci.facts.recording)
			push(ev, evidence('ev.no_recording', {}, 'No recording of the messages is available, so this is a likely cause, not a certain one.'));
		push(out, finding('id.olt_checks_identity', 'err', 'omci', 'id.olt_checks_identity',
			{ identity_reads: reads, recording: omci.facts.recording, devices: library_devices(inp) },
			'The OLT probably accepts only the make and model of the operator\'s own device.',
			'Choose the model of the operator\'s own device. Set values no listed model provides on the configuration ' +
			'page, under What the OLT sees. Each attempt is visible to the OLT. ' + TRIAL_TEXT,
			ev,
			{ tier: 2, kind: 'ask', label_code: 'fix.choose_model', label: 'Choose the model of the operator\'s device',
			  ask: [ 'persona' ], effect: 'reregister', observe_first: false }));
	}
}


const IDENT_CELLS = [ [ 'vendor_id', '256.1' ], [ 'ont_version', '256.2' ], [ 'equipment_id', '257.1' ],
		      [ 'sw_version_0', '7.0.1' ], [ 'sw_version_1', '7.1.1' ] ];
const IDENT_FIELDS = map(IDENT_CELLS, (c) => {
	const n = map(split(c[1], '.'), (x) => int(x));
	return { id: c[0], cls: n[0], inst: (length(n) == 3) ? n[1] : null, attr: n[length(n) - 1] };
});

function hex_bytes(h) {
	let out = '';
	for (let i = 0; i + 1 < length(h); i += 2)
		out += chr(hex(substr(h, i, 2)));
	return out;
}

// trailing zero bytes and spaces are padding (ident_pad decides which the stick uses)
function ident_trim(b) {
	let n = length(b);
	while (n > 0 && (ord(b, n - 1) == 0 || ord(b, n - 1) == 0x20)) n--;   // (no regex: a POSIX pattern cannot hold a NUL)
	return substr(b, 0, n);
}

// bytes -> printable text (the recorder's own rendering: \xHH for anything else, trailing zeros dropped)
function ident_text(b) {
	let out = '', n = length(b);
	while (n > 0 && ord(b, n - 1) == 0) n--;
	for (let i = 0; i < n; i++) {
		const c = ord(b, i);
		out += (c >= 0x20 && c < 0x7f && c != 0x5c) ? chr(c) : sprintf('\\x%02x', c);
	}
	return out;
}

function find_identity_sent(inp, out) {
	const tr = inp.trace;
	if (!tr || !tr.available || type(tr.identity) != 'array' || !length(tr.identity) || !persona_doc(inp))
		return;
	const g = inp.gpon;
	// the settings' last change in the recording's clock (CLOCK_MONOTONIC s ~ /proc/uptime): both clocks of the SAME moment
	const since = (type(g._mtime) == 'int' && inp.now_s != null) ? int(inp.now_s) - (time() - g._mtime) : null;
	if (since == null)
		return;
	const bad = [];
	for (let w in IDENT_FIELDS) {
		const f = in_force(inp, w.id);
		const val = f ? f.value : null;
		if (type(val) != 'string' || trim(val) == '' || type(f.hex) != 'string') continue;
		let rd = null;
		for (let r in tr.identity)
			if (r.cls == w.cls && (w.inst == null || r.inst == w.inst) && r.raw['' + w.attr] != null && type(r.t) == 'int' &&
			    r.t >= since && (rd == null || r.seq > rd.seq))
				rd = r;
		if (!rd) continue;
		const sent = hex_bytes(rd.raw['' + w.attr]);
		if (ident_trim(sent) == ident_trim(hex_bytes(f.hex))) continue;
		push(bad, { id: w.id, sent: ident_text(sent), setting: val, seq: rd.seq,
			    from: (type(f.from) == 'string') ? f.from : null });
	}
	if (!length(bad))
		return;
	push(out, finding('id.not_applied', 'warn', 'omci', 'id.not_applied',
		{ fields: map(bad, (b) => ({ id: b.id, sent: b.sent, setting: b.setting, seq: b.seq, from: b.from })) },
		'The OLT received a different identity than the configured one.',
		'The values sent to the OLT differ from the configured values. Restart the module. If the mismatch persists, report it from the PON Logger page.',
		map(bad, (b) => evidence('ev.identity_sent', { id: b.id, sent: b.sent, setting: b.setting },
			sprintf('The OLT read "%s", and the module presents "%s".', b.sent, b.setting)))));
}

function veip_pointer_refusals(inp) {
	const out = {};
	const st = stored_index(inp.stored);
	const tr = inp.trace;
	const rp = dig(inp.svcmap, 'router_point');
	if (!tr || !tr.available || type(rp) != 'object' || rp.class != 329 || type(rp.inst) != 'int') return out;
	const veips = { ['' + rp.inst]: true };
	for (let i = 0; i < length(tr.records); i++) {
		const r = tr.records[i];
		if (r.dir != 'down' || r.type != ACT.create || r.cls != 171 || r.attrs['1'] !== 10 || type(r.attrs['7']) != 'int') continue;
		const ptr = r.attrs['7'], slot = ptr >> 8;
		if ((ptr & 0xff) != 1 || slot < 1 || slot > 0xfe || veips['' + ptr]) continue;
		let res = null;
		for (let j = i + 1; j < length(tr.records); j++) {
			const u = tr.records[j];
			if (u.dir == 'up' && u.type == ACT.create && u.cls == 171 && u.inst == r.inst) { res = u.result; break; }
		}
		const o = out['' + slot] ?? { refused: 0, stored: 0 };
		if (res != null && res != 0 && res != RES.busy)
			o.refused++;
		else if (res === 0 && stored_at(st, 171, r.inst, ACT.create))
			o.stored++;
		else
			continue;
		out['' + slot] = o;
	}
	return out;
}

// gpon.onu.ip_hosts as omcid reads it (omcid_config.c: decimal 1..10, blanks around it; anything else
// is ignored = the template's one IP host) -> the IP hosts the stick offers now
const IP_HOSTS_MAX = 10;
function ip_hosts_setting(v) {
	const m = (v == null) ? null : match('' + v, /^[ \t]*\+?([0-9]+)[ \t\r\n]*$/);
	const n = m ? int(m[1]) : 1;
	return (n >= 1 && n <= IP_HOSTS_MAX) ? n : 1;
}

// gpon.onu.pon_slot as omcid reads it (omcid_config.c: a number 0..255 through the option validator; anything else is
// refused = the template's slot) -> the slot, or null
function slot_setting(v) {
	const m = (v == null) ? null : match('' + v, /^[ \t]*([0-9]+)[ \t\r\n]*$/);
	const n = m ? int(m[1]) : -1;
	return (n >= 0 && n <= 255) ? n : null;
}

function find_me(inp, out, errs, olt_vendor, omci_code, loop_cls) {
	const gpon = inp.gpon;
	const rctx = refusal_context(inp);
	const harmless = (e) => explain_refusal(e, rctx).harmless || (IDENTITY_CLASSES['' + e.class] && e.result != RES.unknown_me);
	const by = {};
	const p_rule = dig(rctx.oem, 'unsupported');
	for (let e in errs) {
		if (e.result != RES.unknown_me || e.class == 2 || e.class == 7) continue;
		const k = '' + e.class;
		by[k] = by[k] ?? { n: 0, writes: 0, actions: [], oem: true };
		by[k].n += cnt(e);
		if (explain_refusal(e, rctx).meaning != 'maker_refuses') by[k].oem = false;
		if (e.action == ACT.create || e.action == ACT.set || e.action == ACT.delete) by[k].writes += cnt(e);
		if (index(by[k].actions, ACT_NAME[e.action] ?? ('' + e.action)) < 0)
			push(by[k].actions, ACT_NAME[e.action] ?? ('' + e.action));
	}
	for (let k in sort(keys(by))) {
		const b = by[k], cls = int(k);
		if (b.n < 2 && b.writes < 1) continue;
		const id = 'me.unknown_class_' + k;
		// the class whose refusal restarts the OLT's set-up (reset_loop) is named by omci.reset_loop — one card per class
		if (loop_cls && loop_cls['' + cls]) continue;
		const g988 = kb().g988_name(cls);
		const meaning = b.oem ? 'maker_refuses' : explain_refusal({ direction: 'up', class: cls, result: RES.unknown_me }, rctx).meaning;
		const quiet = meaning == 'pm' || meaning == 'maker_refuses' || meaning == 'outside';
		const why = (meaning == 'maker_refuses') ? 'oem' : (p_rule == 'refuse') ? 'own' : 'other';
		const f = finding(id, quiet ? 'info' : 'warn', 'omci', 'me.unknown_class',
			{ class: cls, owner: class_owner(cls, olt_vendor), answers: b.n, actions: b.actions, g988_name: g988, harmless: quiet,
			  why: why, ...(meaning == 'maker_refuses' ? { maker_refuses: true } : {}) },
			// the title by `why` — under a strict persona the module's own firmware has no such item (true);
			// where the stock ONT in force refuses it, that device lacks it too (said so); otherwise (`other`: e.g. omcid's store was
			// full — no document tells it apart) only the answer is stated, never a cause the default policy made untrue
			(why == 'own') ? 'The OLT requests a feature this module does not have.' :
			(why == 'oem') ? sprintf('The OLT requests an item that %s does not have either.', rctx.oem.who) :
			'The module answered "unknown item" to a request of the OLT.',
			(meaning == 'maker_refuses') ? ((cls == 441) ? sprintf(REFUSAL_TEXT.maker_refuses_441, rctx.oem.who) :
				(g988 ? sprintf('It requested item %d (its standard name: "%s"). ', cls, g988) : sprintf('It requested item %d. ', cls)) +
				sprintf(REFUSAL_TEXT.maker_refuses, rctx.oem.who)) :
			(g988 ? sprintf('It requested item %d (its standard name: "%s"). ', cls, g988) : sprintf('It requested item %d. ', cls)) +
			// (a maker only: "vendor-specific" = the maker is not known — no sentence, never "vendor-specific-specific")
			(maker_of(cls, olt_vendor) ? maker_item(maker_of(cls, olt_vendor)) : '') +
			((why == 'own') ? 'The module answers as its own firmware does: it does not have it. ' : '') +
			(quiet ? 'The service does not depend on it.' :
			 'If the service does not work, download the message recording and send it with the report.'),
			[ evidence('ev.unknown_me', { class: cls, answers: b.n, actions: b.actions },
				sprintf('The module answered "unknown item" %d time%s.', b.n, b.n == 1 ? '' : 's')) ]);
		push(out, f);
	}
	// me.unknown_instance: result 5 on ME 11 / 329 instance 0xNN01 whose slot NN is not ours (ours: the Service Map's router point)
	const unis = {};
	{
		const rp = dig(inp.svcmap, 'router_point');
		if (type(rp) == 'object' && type(rp.inst) == 'int')
			unis['' + rp.inst] = true;
	}
	// slot -> { answered: refused answers, stored: requests omcid answered done and only stored, vp / vps: the VEIP
	// pointers of those }
	const slots = {};
	const slot_of = (s) => { if (!slots[s]) slots[s] = { answered: 0, stored: 0, vp: 0, vps: 0 }; return slots[s]; };
	// an extended VLAN ME (171) of association type 10 whose pointer names a VEIP the
	// stick does not have is refused (attributes 1 and 7) — the provider's VEIP at another slot: the same fix as above
	const vp = veip_pointer_refusals(inp);
	for (let s in keys(vp)) { slot_of(s).vp += vp[s].refused; slot_of(s).vps += vp[s].stored; }
	const stored = (type(inp.stored) == 'array') ? inp.stored : [];
	for (let e in [ ...errs, ...stored ]) {
		if (e.result != RES.unknown_instance || (e.class != 11 && e.class != 329) || type(e.instance) != 'int') continue;
		if ((e.instance & 0xff) != 1 || unis['' + e.instance]) continue;
		const slot = e.instance >> 8;
		if (slot < 1 || slot > 0xfe) continue;
		if (e.stored) slot_of('' + slot).stored += cnt(e);
		else slot_of('' + slot).answered += cnt(e);
	}
	const slot_now = shape_value(inp, 'pon_slot');
	const slot_cur = slot_now ? ((type(slot_now.v) == 'int') ? slot_now.v : null) : slot_setting(gpon.pon_slot);
	for (let s in sort(keys(slots))) {
		const slot = int(s), x = slots[s];
		const id = 'me.unknown_instance_slot' + s;
		// the stored requests count only where they cost a service the fix would deliver — one the OLT set up on a
		// port of this slot (0xNN01, ME 11 / 329) the module lacks; otherwise they are omcid.accepted's information
		const lost = (x.stored || x.vps) ? stored_cost(inp, (c, i) => (c == 11 || c == 329) && (i & 0xff) == 1 && (i >> 8) == slot)
						 : [];
		if (!length(lost)) { x.stored = 0; x.vps = 0; }
		if (!x.answered && !x.stored && !x.vp && !x.vps) continue;
		const ev = [];
		if (x.answered)
			push(ev, evidence('ev.unknown_instance', { slot: slot, answers: x.answered },
				sprintf('The module answered "unknown port" to requests for slot %d.', slot)));
		if (x.stored)
			push(ev, evidence('ev.unknown_instance_stored', { slot: slot, stored: x.stored },
				sprintf('The module stored the settings for a port in slot %d. It cannot apply them because that port is absent.', slot)));
		if (x.vp)
			push(ev, evidence('ev.veip_pointer', { slot: slot, refused: x.vp },
				sprintf('The module refused VLAN settings for a virtual port in slot %d (no such port here).', slot)));
		if (x.vps)
			push(ev, evidence('ev.veip_pointer_stored', { slot: slot, stored: x.vps },
				sprintf('The module stored the VLAN settings for a virtual port in slot %d. It cannot apply them because that port is absent.', slot)));
		if (length(lost))
			push(ev, ev_lost(lost));
		push(out, finding(id, 'warn', 'omci', 'me.unknown_instance',
			{ slot: slot, current: slot_cur, answers: x.answered + x.stored + x.vp + x.vps, stored: x.stored + x.vps,
			  ...(length(lost) ? { lost: lost } : {}) },
			'The OLT expects the Ethernet port in a different place on this module.',
			sprintf('Its configuration names port slot %d. The module can number its port the same way; the module then re-registers with the OLT. ', slot) + TRIAL_TEXT,
			ev,
			{ tier: 2, kind: 'uci', label_code: 'fix.set_slot', label: sprintf('Number the port as slot %d', slot),
			  uci: [ [ 'gpon', 'onu', 'pon_slot', '' + slot ] ], effect: 'reregister', observe_first: false }));
	}
	let ip_hosts = 0, ip_max = 0;
	if (olt_vendor == 'ZTEG')
		for (let e in errs) {
			if (e.result != RES.unknown_instance || e.class != 134 || type(e.instance) != 'int' || e.instance < 1) continue;
			ip_hosts += cnt(e);
			if (e.instance > ip_max) ip_max = e.instance;
		}
	if (ip_hosts > 0) {
		const ip_sh = shape_value(inp, 'ip_hosts');
		const ip_now = ip_sh ? ((type(ip_sh.v) == 'int') ? ip_sh.v : null) : ip_hosts_setting(gpon.ip_hosts);
		const ip_want = (ip_max + 1 > IP_HOSTS_MAX) ? IP_HOSTS_MAX : ip_max + 1;
		const ip_offer = (ip_now != null && ip_want > ip_now) ? ip_want : null;
		const ip_ev = [ evidence('ev.ip_hosts', { answers: ip_hosts, max_instance: ip_max },
			sprintf('The module answered "unknown" to %d request%s for another internet connection.', ip_hosts,
				ip_hosts == 1 ? '' : 's')) ];
		push(out, finding('me.ip_hosts', 'info', 'omci', 'me.ip_hosts',
			{ answers: ip_hosts, max_instance: ip_max, current: ip_now, offer: ip_offer },
			'The OLT provisions more internet connections than this module provides.',
			'This module passes the operator\'s connections through to the router, which handles them. The extra ones are not needed here.' +
			((ip_offer != null) ? ' ' + TRIAL_TEXT : ''),
			ip_ev,
			(ip_offer != null) ? { tier: 2, kind: 'uci', label_code: 'fix.set_ip_hosts', label: sprintf('Offer %d connections', ip_offer),
			  uci: [ [ 'gpon', 'onu', 'ip_hosts', '' + ip_offer ] ], effect: 'reregister', observe_first: false } : null));
	}
	const claimed = (e) => {
		if (e.result == RES.unknown_me && e.class != 2 && e.class != 7 && by['' + e.class] &&
		    (by['' + e.class].n >= 2 || by['' + e.class].writes >= 1)) return true;    // a me.unknown_class card
		if (e.result == RES.unknown_instance && (e.class == 11 || e.class == 329) && type(e.instance) == 'int' &&
		    (e.instance & 0xff) == 1 && !unis['' + e.instance] && (e.instance >> 8) >= 1 && (e.instance >> 8) <= 0xfe) return true;
		if (e.result == RES.unknown_instance && e.class == 134 && type(e.instance) == 'int' && e.instance >= 1 &&
		    olt_vendor == 'ZTEG') return true;
		return false;
	};
	const other = {};
	let all_harmless = true;
	for (let e in (omci_code == 'omci.errors' || omci_code == 'omci.ok') ? errs : []) {
		if (claimed(e)) continue;
		if (harmless(e) ? !CARDED[explain_refusal(e, rctx).meaning] : omci_code != 'omci.errors') continue;
		if (!harmless(e)) all_harmless = false;
		const k = '' + e.class;
		other[k] = other[k] ?? { reads: 0, writes: 0 };
		if (e.action == ACT.create || e.action == ACT.set || e.action == ACT.delete) other[k].writes += cnt(e);
		else other[k].reads += cnt(e);
	}
	const ok = sort(map(keys(other), (k) => int(k)));
	if (length(ok)) {
		let tr = 0, tw = 0;
		const classes = [], ev = [];
		for (let cls in ok) {
			const b = other['' + cls];
			const kind = pm_class(cls) ? 'pm' : 'other';
			const own = kind == 'other' && OMCID_VENDOR_CLASSES['' + cls] == true;
			tr += b.reads; tw += b.writes;
			const ce = { class: cls, kind: kind, reads: b.reads, writes: b.writes }, ef = { class: cls, kind: kind, reads: b.reads, writes: b.writes };
			if (own) ce.stick_item = ef.stick_item = true;
			push(classes, ce);
			// what was refused, never "a feature this module does not keep" — under omcid's default
			// policy a refusal no longer means the module lacks the item (an exception, a refusal row, a full store, strict)
			const nm = kind == 'pm' ? sprintf('A performance-monitoring counter (item %d)', cls) :
				own ? sprintf('An item this module uses for something else (item %d)', cls) : sprintf('Item %d', cls);
			const line = (b.reads && b.writes)
				? sprintf('%s: the module refused %d read%s and %d set-up request%s.', nm, b.reads, b.reads == 1 ? '' : 's', b.writes, b.writes == 1 ? '' : 's')
				: b.writes ? sprintf('%s: the module refused %d set-up request%s.', nm, b.writes, b.writes == 1 ? '' : 's')
				            : sprintf('%s: the module refused %d read%s.', nm, b.reads, b.reads == 1 ? '' : 's');
			push(ev, evidence('ev.other_refused', ef, line));
		}
		const n = tr + tw;
		const f = finding('omci.other_refused', 'info', 'omci', 'omci.other_refused',
			{ classes: classes, reads: tr, writes: tw, harmless: all_harmless },
			all_harmless ? sprintf('The module refused %d request%s the services do not use.', n, n == 1 ? '' : 's')
				     : sprintf('The module refused %d other request%s of the OLT.', n, n == 1 ? '' : 's'),
			all_harmless ? 'The internet service does not depend on them. No action is needed.'
				     : 'No other finding explains them. The message recording has the details.',
			ev,
			{ tier: 0, kind: 'none', label_code: 'fix.none', label: null });
		f.quiet = all_harmless;
		push(out, f);
	}
}


const RESET_TRIGGER_S = 30;         // the run-up is at most this long before its restart (DATA: 0-4 s in every recorded one)
const RESET_CHECK_MAX = 8;          // the check's items kept (DATA: 2 on the recorded lines — 373 and 350)
// the attribute numbers of an attribute mask (bit 15 = attribute 1)
function mask_attrs(m) {
	const out = [];
	if (type(m) == 'int')
		for (let i = 1; i <= 16; i++)
			if (m & (1 << (16 - i))) push(out, i);
	return out;
}

// how the answers to one request went, worst first: a refusal, re-sent (the same TCI), else answered
function reset_worse(a, b) {
	const rank = (x) => (x.result != null) ? 2 : (x.answer == 'repeated') ? 1 : 0;
	return rank(a) >= rank(b) ? a : b;
}

// the restarts the recording holds (oldest first), each with its trigger and check: [ { seq, t, trigger | null, check } ]
function reset_cycles(tr) {
	const out = [];
	if (type(tr) != 'object' || !tr.available || type(tr.records) != 'array')
		return out;
	const R = tr.records;
	let prev = -1, last_down = null;
	for (let i = 0; i < length(R); i++) {
		const r = R[i];
		if (r.dir != 'down') continue;
		const burst = r.type == ACT.mib_reset && last_down != null && last_down.type == ACT.mib_reset;
		last_down = r;
		if (r.type != ACT.mib_reset) continue;
		if (burst) { prev = i; continue; }               // the OLT re-sent the reset: the same restart
		// the cycle (prev, i): which TCIs were sent more than once, the refused answers, and the cycle's last write
		const sent = {}, refused_tci = {}, refused_key = {};
		let last_w = -1;
		for (let j = prev + 1; j < i; j++) {
			const x = R[j];
			if (x.dir == 'down' && type(x.tci) == 'int') {
				const k = sprintf('%d/%d/%d/%d', x.tci, x.type, x.cls, x.inst);
				sent[k] = (sent[k] ?? 0) + 1;
			}
			else if (x.dir == 'up' && type(x.result) == 'int' && RESET_ANSWER['' + x.result]) {
				if (type(x.tci) == 'int') refused_tci[x.tci] = x.result;
				refused_key[sprintf('%d/%d/%d', x.type, x.cls, x.inst)] = x.result;
			}
			if (x.dir == 'down' && x.cls != 2 && RESET_WRITE['' + x.type])
				last_w = j;
		}
		// one request's answer: { class, instance, action, mask, answer, result, sends }
		const item = (x) => {
			const sends = (type(x.tci) == 'int') ? (sent[sprintf('%d/%d/%d/%d', x.tci, x.type, x.cls, x.inst)] ?? 1) : 1;
			const res = (type(x.tci) == 'int' && refused_tci[x.tci] != null) ? refused_tci[x.tci]
				: (type(x.tci) != 'int') ? refused_key[sprintf('%d/%d/%d', x.type, x.cls, x.inst)] : null;
			return { class: x.cls, instance: x.inst, action: x.type, mask: (type(x.mask) == 'int') ? x.mask : null,
				answer: (res != null) ? RESET_ANSWER['' + res] : (sends > 1) ? 'repeated' : 'answered', result: res ?? null,
				sends: sends };
		};
		const near = (x) => !(type(r.t) == 'int' && type(x.t) == 'int' && r.t - x.t > RESET_TRIGGER_S);
		// the run-up's check, in the OLT's order (one item per request: class, instance, action, mask — its worst answer)
		const check = [], at = {};
		for (let j = last_w + 1 > prev + 1 ? last_w + 1 : prev + 1; j < i; j++) {
			const x = R[j];
			if (x.dir != 'down' || x.cls == 2 || !near(x)) continue;
			const it = item(x);
			if (it.answer == 'answered' && !vendor_class(x.cls)) continue;
			const k = sprintf('%d/%d/%d/%s', it.action, it.class, it.instance, '' + it.mask);
			if (at[k] != null) {
				const w = reset_worse(check[at[k]], it);
				w.sends = max(check[at[k]].sends, it.sends);
				check[at[k]] = w;
			}
			else {
				at[k] = length(check);
				push(check, it);
			}
		}
		let trig = null;
		for (let j = length(check) - 1; j >= 0 && trig == null; j--)
			if (check[j].answer != 'answered')
				trig = { ...check[j], basis: 'check' };
		if (trig == null && last_w >= 0 && near(R[last_w])) {
			const w = item(R[last_w]);
			if (w.answer != 'answered')
				trig = { ...w, basis: 'write' };
		}
		if (trig == null && length(check))
			trig = { ...check[length(check) - 1], basis: 'check' };
		push(out, { seq: r.seq, t: r.t, trigger: trig, check: check });
		prev = i;
	}
	return out;
}

// the trigger the counters name: the newest refused READ before the newest reset (omcid's last_errors, newest first) and how
// often it was refused (the tally's n — reads accumulate over omcid's instance — or, larger, its count in last_errors). Never a
// write: the counters cannot place it before or after the provisioning that followed it
function counters_trigger(om) {
	const lr = num(dig(om, 'mib', 'last_reset_s'));
	if (lr == null)
		return null;
	const le = filter(type(dig(om, 'last_errors')) == 'array' ? om.last_errors : [], (e) => type(e) == 'object' &&
		(e.direction == null || e.direction == 'up') && type(e.class) == 'int' && type(e.result) == 'int' && RESET_ANSWER['' + e.result]);
	let t = null;
	for (let e in le)
		if (RESET_READ['' + e.action] && type(e.clock_s) == 'int' && e.clock_s <= lr && lr - e.clock_s <= RESET_TRIGGER_S) { t = e; break; }
	if (!t)
		return null;
	const same = (x) => x.class == t.class && x.instance == t.instance && x.action == t.action && x.result == t.result;
	let n = length(filter(le, same));
	for (let x in (type(dig(om, 'refused', 'items')) == 'array' ? om.refused.items : []))
		if (type(x) == 'object' && same(x) && type(x.n) == 'int' && x.n > n) n = x.n;
	return { class: t.class, instance: t.instance, action: t.action, mask: null, answer: RESET_ANSWER['' + t.result],
		result: t.result, sends: null, basis: 'refused_read', answers: n };
}

function reset_loop(inp) {
	const now = inp.now_s;
	const cyc = filter(reset_cycles(inp.trace), (c) => now == null || c.t == null || now - c.t <= RESET_LOOP_WINDOW_S);
	const by_ctr = loop_by_counters(inp);
	const n = (length(cyc) > by_ctr) ? length(cyc) : by_ctr;
	if (n < RESET_LOOP_MIN)
		return null;
	const ct = counters_trigger(omci_counts(inp));
	const key = (t) => sprintf('%d/%d/%d/%s', t.class, t.instance, t.action, t.answer);
	const ikey = (t) => sprintf('%d/%d/%d/%s', t.action, t.class, t.instance, '' + t.mask);
	// the recorded trigger: the one before the most restarts (a tie: the newest), with the check of the newest such restart
	const seen = {};
	let rt = null, rc = null, before = 0;
	for (let c in cyc)
		if (c.trigger) {
			const k = key(c.trigger);
			seen[k] = (seen[k] ?? 0) + 1;
			if (seen[k] >= before) { rt = c.trigger; rc = c; before = seen[k]; }
		}
	const agree = rt && ct && ct.class == rt.class && ct.action == rt.action;
	let trig = null, check = [];
	if (rt && (before >= 2 || agree)) {
		trig = { ...rt, before_resets: before, answers: agree ? ct.answers : null };
		// the check: the items of that restart's run-up that ran before >= 2 restarts (or before the one, the counters agreeing)
		const runs = {};
		for (let c in cyc)
			for (let it in c.check)
				runs[ikey(it)] = (runs[ikey(it)] ?? 0) + 1;
		check = slice(filter(rc.check, (it) => runs[ikey(it)] >= ((before >= 2) ? 2 : 1)), -RESET_CHECK_MAX);
	}
	if (!trig && ct && ct.answers >= RESET_LOOP_MIN)
		trig = { ...ct, before_resets: null };
	if (!trig)
		return null;
	trig.attributes = mask_attrs(trig.mask);
	for (let it in check)
		it.attributes = mask_attrs(it.mask);
	return { resets: n, window_s: RESET_LOOP_WINDOW_S, source: (length(cyc) >= by_ctr) ? 'recording' : 'counters',
		mib_resets: num(dig(omci_counts(inp), 'mib', 'resets')), trigger: trig, check: check };
}

const RESET_VERB = { '9': 'reads', '8': 'sets', '4': 'creates', '6': 'deletes', '18': 'tests', '26': 'reads', '28': 'reads',
	'29': 'sets' };
const RESET_ANSWER_TEXT = {
	processing_error: ', and the module answers that it could not do it',
	not_supported: ', and the module answers that it does not support that request',
	parameter_error: ', and the module answers that the request is not valid',
	unknown_me: ', and the module answers that it does not have it',
	unknown_instance: ', and the module answers that it does not have that entry',
	attribute_failed: ', and the module refuses part of the request',
	repeated: ', rejects the module\'s answer and sends the request again',
	answered: ''
};

// "reads item 350 (attribute 7)" — one request of the loop, as the owner reads it
function reset_req(it) {
	const at = length(it.attributes) ? sprintf(' (attribute%s %s)', length(it.attributes) == 1 ? '' : 's', join(', ', it.attributes)) : '';
	return sprintf('%s item %d%s', RESET_VERB['' + it.action] ?? 'requests', it.class, at);
}

// the classes the loop's card names (the trigger's and its check's): no me.unknown_class card beside it -> { '<class>': true }
function loop_classes(rl) {
	const o = {};
	o['' + rl.trigger.class] = true;
	for (let it in rl.check)
		o['' + it.class] = true;
	return o;
}

function find_reset_loop(inp, out, rl, olt_vendor) {
	if (!rl)
		return;
	const t = rl.trigger, cls = t.class;
	const g988 = kb().g988_name(cls), maker = maker_of(cls, olt_vendor);
	let what = (t.answer == 'answered') ? sprintf('Each time, the OLT %s right before it restarts.', reset_req(t))
		: sprintf('Each time, the OLT %s%s.', reset_req(t), RESET_ANSWER_TEXT[t.answer] ?? '');
	if (t.basis == 'write')
		what = sprintf('Each time, the OLT stops after it %s%s.', reset_req(t), RESET_ANSWER_TEXT[t.answer] ?? '');
	// what the trigger is, then the check's other requests in the OLT's order (one sentence each)
	let also = '';
	for (let it in rl.check)
		if (!(it.class == cls && it.action == t.action && it.instance == t.instance && it.mask == t.mask))
			also += sprintf('It also %s%s. ', reset_req(it), RESET_ANSWER_TEXT[it.answer] ?? '');
	const detail = what + ' ' + (g988 ? sprintf('Its standard name is "%s". ', g988) : '') + (maker ? maker_item(maker) : '') +
		also + ((t.answer == 'answered') ? 'Download the message recording and send it with a report, so the answer it expects can be found.'
			: 'Download the message recording and send it with a report, so support for it can be added.');
	const ev = [ evidence('ev.reset_loop', { resets: rl.resets, window_s: rl.window_s, source: rl.source },
			sprintf('The OLT restarted the set-up %d times in the last %d minutes.', rl.resets, int(rl.window_s / 60))),
		evidence('ev.reset_trigger', { class: cls, action: ACT_NAME[t.action] ?? ('' + t.action), mask: t.mask, answer: t.answer,
			sends: t.sends, before_resets: t.before_resets, answers: t.answers, basis: t.basis },
			(t.before_resets != null && t.before_resets >= 2)
				? sprintf('It came right before %d of the recorded restarts.', t.before_resets)
				: (t.answer == 'repeated') ? 'It came right before the newest restart.'
				: sprintf('It came right before the newest restart, and the module refused it %d times.', t.answers ?? 1)) ];
	if (t.answer == 'repeated' && type(t.sends) == 'int')
		push(ev, evidence('ev.reset_resent', { class: cls, sends: t.sends },
			sprintf('The OLT sent that request %d times before giving up.', t.sends)));
	push(out, finding('omci.reset_loop', 'warn', 'omci', 'omci.reset_loop',
		{ class: cls, instance: t.instance, action: ACT_NAME[t.action] ?? ('' + t.action), mask: t.mask, attributes: t.attributes,
		  answer: t.answer, result: t.result, sends: t.sends, basis: t.basis, before_resets: t.before_resets, answers: t.answers,
		  check: map(rl.check, (it) => ({ class: it.class, instance: it.instance, action: ACT_NAME[it.action] ?? ('' + it.action),
			mask: it.mask, attributes: it.attributes, answer: it.answer, result: it.result, sends: it.sends,
			owner: class_owner(it.class, olt_vendor) })),
		  resets: rl.resets, window_s: rl.window_s, source: rl.source, mib_resets: rl.mib_resets,
		  owner: class_owner(cls, olt_vendor), g988_name: g988 },
		(t.answer == 'answered') ? 'The OLT keeps restarting this module\'s set-up right after one of its checks.'
			: 'The OLT keeps restarting this module\'s set-up because it rejects one of its answers.',
		detail, ev));
}

// the deactivation loop's window is the reset loop's (RESET_LOOP_WINDOW_S)
const DEACT_LOOP_WINDOW_S = FLAP_WINDOW_S;

function deact_loop(inp) {
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const ev = live(inp, 'events');
	if (!ev || inp.now_s == null)
		return null;
	const now_ms = inp.now_s * 1000, win_ms = DEACT_LOOP_WINDOW_S * 1000;
	const pf = ploam_facts(ev.s);
	const tl = filter(type(ev.s.timeline) == 'array' ? ev.s.timeline : [], (t) => type(t) == 'object' && type(t.mono_ms) == 'int');
	let n = 0, first_ms = null, last_ms = null;
	for (let s in pf.stops) {
		if (s.name != 'Deactivate_ONU-ID' || type(s.mono_ms) != 'int' || !stop_is_ours(s, pf.onu_id) || now_ms - s.mono_ms > win_ms)
			continue;
		if (length(filter(pf.password, (p) => type(p.to) == 'int' && s.mono_ms >= p.from && s.mono_ms - p.to <= PASSWORD_WINDOW_MS)))
			continue;
		if (!length(filter(tl, (t) => t.state == 5 && t.mono_ms < s.mono_ms && now_ms - t.mono_ms <= win_ms)))
			continue;
		n++;
		first_ms = (first_ms == null) ? s.mono_ms : min(first_ms, s.mono_ms);
		last_ms = (last_ms == null) ? s.mono_ms : max(last_ms, s.mono_ms);
	}
	if (!n)
		return null;
	const om = omci_counts(inp);
	let w = 0;
	for (let e in (type(dig(om, 'last_errors')) == 'array' ? om.last_errors : []))
		if (type(e) == 'object' && RESET_WRITE['' + e.action] && type(e.result) == 'int' && e.result != 0 &&
		    type(e.clock_s) == 'int' && inp.now_s - e.clock_s <= DEACT_LOOP_WINDOW_S)
			w++;
	for (let x in (type(dig(om, 'refused', 'items')) == 'array' ? om.refused.items : []))
		if (type(x) == 'object' && RESET_WRITE['' + x.action] && type(x.n) == 'int' && type(x.last_s) == 'int' &&
		    inp.now_s - x.last_s <= DEACT_LOOP_WINDOW_S && x.n > w)
			w = x.n;
	return { deactivations: n, refused_writes: w, first_ms: first_ms, last_ms: last_ms };
}

function routed_kind(inp, want) {
	const rp = dig(inp.svcmap, 'router_point');
	const cls = want == 'veip' ? 329 : 11;
	if (type(rp) != 'object' || rp.source != 'routed' || type(rp.plan) != 'array')
		return false;
	if (!length(filter(rp.plan, (p) => p.class == cls && p.present === false && p.services > 0)))
		return false;
	const dup = absent_dup(inp).ids;
	return !length(filter(map_services(inp, false), (x) => x.role == 'unicast' && x.absent_uni === true && !dup[x.id]));
}

function find_uni_type(inp, out) {
	const tr = inp.trace;
	if (!tr.available) return;
	const g = inp.gpon;
	const kind_of = (v) => (lc(v ?? '') == 'veip') ? 'veip' : 'pptp';
	const ut_sh = shape_value(inp, 'uni_type'), ut_by = uni_type_decider(inp);
	const ut_from = template_from(inp);
	const rpc = dig(inp.svcmap, 'router_point', 'class');
	const ours = (ut_sh && type(ut_sh.v) == 'string') ? kind_of(ut_sh.v) : (ut_from != 'unit' && ut_from != 'model') ?
		     kind_of(g.uni_type) : (rpc == 329) ? 'veip' : 'pptp';
	const st = stored_index(inp.stored);
	let want = null, ok = 0, failed = 0, stored = 0;
	for (let i = 0; i < length(tr.records); i++) {
		const r = tr.records[i];
		if (r.dir != 'down' || r.type != ACT.create || (r.cls != 47 && r.cls != 171)) continue;
		const a = (r.cls == 47) ? r.attrs['3'] : r.attrs['1'];
		if (type(a) != 'int') continue;
		const kind = (r.cls == 47) ? (a == 11 ? 'veip' : a == 1 ? 'pptp' : null) : (a == 10 ? 'veip' : a == 2 ? 'pptp' : null);
		if (kind == null || kind == ours) continue;
		want = kind;
		// its answer: the next upstream record of the same class and instance
		let res = null;
		for (let j = i + 1; j < length(tr.records); j++) {
			const u = tr.records[j];
			if (u.dir == 'up' && u.type == ACT.create && u.cls == r.cls && u.inst == r.inst) { res = u.result; break; }
		}
		if (res === 0 && stored_at(st, r.cls, r.inst, ACT.create)) stored++;
		else if (res == 0) ok++;
		else failed++;
	}
	if (want == null) return;
	const lost = stored ? stored_cost(inp, (c) => c == (want == 'veip' ? 329 : 11)) : [];
	if (!length(lost)) stored = 0;
	failed += stored;
	const words = { veip: 'a virtual port (as a router-type device has)', pptp: 'a physical Ethernet port' };
	const ev = [ evidence('ev.uni_pointer', { wants: want, has: ours, failed: failed, stored: stored, accepted: ok },
		sprintf('The OLT provisioned its service on %s.', words[want])) ];
	if (failed == 0) return;
	if (routed_kind(inp, want)) return;   // refused or stored, but omcid routes those services to the module's own port
	if (length(lost))
		push(ev, ev_lost(lost));
	push(out, finding('me.uni_type_' + want, 'warn', 'service', 'me.uni_type', { wants: want, has: ours, failed: failed, stored: stored,
			  ...(length(lost) ? { lost: lost } : {}), ...(ut_by ? { decided_by: ut_by } : {}) },
		'The OLT expects a different kind of port on this module.',
		ut_by ? 'With the fibre in, a wrong type can make the OLT drop the module\'s registration. ' + DECIDED_TEXT :
		sprintf('The module can present %s instead, and then re-registers. With the fibre in, a wrong type can make the OLT drop the module\'s registration. ',
			want == 'veip' ? 'a virtual port' : 'a physical Ethernet port') + TRIAL_TEXT,
		ev, ut_by ? null : { tier: 2, kind: 'uci', label_code: 'fix.set_uni_type', label: want == 'veip' ? 'Switch to the virtual port type (VEIP)' : 'Switch to the Ethernet port type (PPTP)',
		      uci: [ [ 'gpon', 'onu', 'uni_type', want ] ], effect: 'reregister', observe_first: false }));
}

function find_mgmt(inp, out) {
	const mv = trim('' + (inp.gpon.mgmt_vlan ?? ''));
	if (!(match(mv, /^[0-9]{1,4}$/) && int(mv) >= 1 && int(mv) <= 4094))
		return;
	push(out, finding('mgmt.vlan_local', 'info', 'service', 'mgmt.vlan_local', { mgmt_vlan: int(mv) },
		'The management VLAN stays on the module.',
		'A management VLAN is configured. The module requests an address on this VLAN. Its traffic stays on the module and does not reach the LAN. Clear the management VLAN setting to turn this off.',
		[ evidence('ev.mgmt_local', { mgmt_vlan: int(mv) },
			'A management VLAN is set, so the module keeps it and does not pass it to the LAN.') ]));
}

// what a blocked call would have done (the guard log's `what`: "mtd <args>" or "fw_setenv <name>" — common.sh guard_log;
// it never holds a value, so a validity flag's direction is not known and the words do not claim one)
const GUARD_KIND_TEXT = {
	image_write: 'Writing new software to the backup copy',
	image_valid: 'Changing whether the backup copy may start',
	image_version: 'Recording a new software version for the backup copy',
	image_commit: 'Making the new software the one that starts',
	calibration: 'Replacing the module\'s saved optical calibration',
	other: 'Another software change'
};

function guard_kind(what) {
	const w = split(trim(what ?? ''), /[ \t]+/);
	if (w[0] == 'mtd')
		return (w[1] == 'write') ? 'image_write' : 'other';
	if (w[0] != 'fw_setenv')
		return 'other';
	if (match(w[1] ?? '', /^image[0-9]_is_valid$/)) return 'image_valid';
	if (match(w[1] ?? '', /^image[0-9]_version$/)) return 'image_version';
	if (w[1] == 'committed_image') return 'image_commit';
	if (w[1] == 'goi_config') return 'calibration';
	return 'other';
}

// "28 minutes ago" from two readings of the same clock; null when it cannot tell
function ago_text(ago) {
	if (type(ago) != 'int' || ago < 0)
		return null;
	if (ago < 90) return 'a moment ago';
	if (ago < 5400) return sprintf('%d minutes ago', int((ago + 30) / 60));
	if (ago < 172800) return sprintf('%d hours ago', int((ago + 1800) / 3600));
	return sprintf('%d days ago', int((ago + 43200) / 86400));
}

// one evidence line per distinct kind, in the order the download did them (first occurrence), with how often and when last
function guard_evidence(log, wall_s) {
	const by = {}, order = [];
	for (let l in log) {
		const k = guard_kind(l.what);
		if (!by[k]) { by[k] = { kind: k, count: 0, first_time_s: l.time_s, last_time_s: l.time_s, what: l.what }; push(order, k); }
		by[k].count++;
		by[k].last_time_s = l.time_s;
		by[k].what = l.what;
	}
	return map(order, (k) => {
		const g = by[k];
		const ago = (type(wall_s) == 'int' && type(g.last_time_s) == 'int' && wall_s >= g.last_time_s) ? wall_s - g.last_time_s : null;
		const when = ago_text(ago);
		const times = (g.count > 1) ? sprintf('%d times', g.count) : null;
		const tail = join(', ', filter([ times, when ? ((g.count > 1) ? 'last ' + when : when) : null ], (x) => x != null));
		return evidence('ev.guard_blocked', { kind: k, count: g.count, first_time_s: g.first_time_s, last_time_s: g.last_time_s,
			ago_s: ago, time_s: g.last_time_s, what: g.what },
			GUARD_KIND_TEXT[k] + (tail != '' ? ' — ' + tail : '') + '.');
	});
}


function sn_norm(s) {
	if (type(s) != 'string') return null;
	s = trim(s);
	if (match(s, /^[0-9A-Fa-f]{16}$/)) {                  // 8 hex digits of the vendor id + 8 (config_onu get_device_info)
		let v = '';
		for (let i = 0; i < 8; i += 2) v += chr(hex(substr(s, i, 2)));
		s = v + substr(s, 8);
	}
	return (length(s) == 12) ? uc(s) : null;
}

// a normalised serial the boot can register (config_onu co_pure.c co_sn_boot_wire): 4 printable characters other than = * ? [,
// then 8 hex digits, and none of "-h", "/h", "-?" (the driver's CLI would print its usage instead)
function sn_usable(s) {
	if (type(s) != 'string' || !match(s, /^[!-~]{4}[0-9A-F]{8}$/) || match(substr(s, 0, 4), /[=*?\[]/))
		return false;
	return index(s, '-H') < 0 && index(s, '/H') < 0 && index(s, '-?') < 0;
}

const RANGING_LOOP_MIN = 2;
function find_ranging_loop(inp, out) {
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const ev = live(inp, 'events');
	if (!ev || type(ev.s.timeline) != 'array' || inp.now_s == null) return;
	const timeline = filter(ev.s.timeline, (t) => type(t) == 'object');
	const cyc = o2o3_cycle(timeline, inp.now_s);
	if (!cyc) return;
	const pf = ploam_facts(ev.s);
	if (cycle_known(pf, cyc).stop != null) return;   // explicit Deactivate / Disable: reg.disabled, not a ranging-timeout loop
	let loops = 0;
	for (let t in timeline)
		if (t.source == 'event' && type(t.mono_ms) == 'int' && t.mono_ms >= cyc.from_ms && t.previous == 4 && t.state == 2)
			loops++;
	if (loops < RANGING_LOOP_MIN) return;
	const g = inp.gpon ?? {};
	const cur = (type(g.ploam_timeout_1) == 'string' && match(g.ploam_timeout_1, /^[0-9]+$/)) ? int(g.ploam_timeout_1) : 11000;
	const raised = cur * 2;                          // the longer value an advanced user could try
	push(out, finding('reg.ranging_loop', 'info', 'registered', 'reg.ranging_loop',
		{ loops: loops, cycles: cyc.to1, cycling_s: cyc.secs, ploam_timeout_1_ms: cur, raise_ms: raised },
		'The OLT keeps starting this module\'s registration without completing it.',
		'Check the fibre and its length first. If the fibre and serial number are correct, registration may time out before the OLT completes it.',
		[ evidence('ev.ranging_loop', { loops: loops, secs: cyc.secs },
			sprintf('Registration started and stopped %d times in the last %d seconds.', loops, cyc.secs)) ]));
}

function ovh_map(info) {
	const o = {};
	for (let tok in split(info ?? '', ' ')) {
		const kv = split(tok, '=');
		if (length(kv) == 2 && match(kv[1], /^[0-9]+$/)) o[kv[0]] = int(kv[1]);
	}
	return o;
}
function find_header_clip(inp, out) {
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const ev = live(inp, 'events');
	if (!ev) return;
	let seen = false, g = 0, t1 = 0, t2 = 0, t3 = 0;
	for (let e in ploam_facts(ev.s).ring) {
		if (e.dir != 'ds') continue;
		if (e.name == 'Upstream_Overhead') {
			seen = true;
			const m = ovh_map(e.info);
			if (m.guard != null) g = m.guard;
			if (m.t1 != null) t1 = m.t1;
			if (m.t2 != null) t2 = m.t2;
		} else if (e.name == 'Extended_Burst_Length') {
			const m = ovh_map(e.info);
			if (m.t3_ranged != null) t3 = m.t3_ranged;
			else if (m.t3_preranged != null) t3 = m.t3_preranged;
		}
	}
	if (!seen) return;
	const bits = g + t1 + t2 + 8 * t3 + 24;
	if (bits <= 1024) return;
	push(out, finding('us.header_clip', 'info', 'registered', 'us.header_clip',
		{ bits: bits, guard: g, t1: t1, t2: t2, t3: t3 },
		'The OLT requested a longer upstream burst preamble than this module sends.',
		sprintf('The chip sends at most 1024 bits of burst preamble; the OLT requested %d. This module truncates it, exactly as the original firmware does. This is an OLT setting, not a module fault.', bits),
		[ evidence('ev.header_clip', { bits: bits },
			sprintf('The OLT requested a %d-bit upstream burst preamble; the limit is 1024.', bits)) ]));
}

function find_alloc_reorder(inp, out) {
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const ev = live(inp, 'events');
	if (!ev) return;
	const es = sort(filter(ploam_facts(ev.s).ring, (e) => type(e.mono_ms) == 'int'), (a, b) => a.mono_ms - b.mono_ms);
	const bound = { 'Deactivate_ONU-ID': true, 'Disable_Serial_Number': true, 'Assign_ONU-ID': true };
	let groups = [], cur = [];
	for (let e in es) {
		if (e.name == 'Assign_Alloc-ID') {
			const m = ovh_map(e.info);
			if (m.alloc != null) push(cur, m.alloc);
		} else if (bound[e.name] && length(cur) && (e.name != 'Assign_ONU-ID' || match(e.info ?? '', TARGET_SELF_RE))) {
			// (an Assign_ONU-ID ends a ranging of THIS module only: a neighbour's ranges another ONU — target=other — and an OLT
			// may send this module's Alloc-IDs again around it)
			push(groups, cur);
			cur = [];
		}
	}
	if (length(cur)) push(groups, cur);
	for (let i = 1; i < length(groups); i++) {
		const a = groups[i - 1], b = groups[i];
		if (length(a) < 2 || length(a) != length(b)) continue;
		const sa = sort([...a], (x, y) => x - y), sb = sort([...b], (x, y) => x - y);
		let same_set = true, reordered = false;
		for (let k = 0; k < length(sa); k++) if (sa[k] != sb[k]) same_set = false;
		for (let k = 0; k < length(a); k++) if (a[k] != b[k]) reordered = true;
		if (same_set && reordered) {
			push(out, finding('ploam.alloc_reorder', 'info', 'registered', 'ploam.alloc_reorder', { count: length(b) },
				'The OLT re-registered this module and set up its upstream channels in a different order.',
				'This module handles the new order the same way the original firmware does. If the upload stops working after a reconnection, report it from the PON Logger page.',
				[ evidence('ev.alloc_reorder', { count: length(b) },
					sprintf('The OLT re-sent %d upstream channels in a new order after a reconnection.', length(b))) ]));
			return;
		}
	}
}

function find_host_serial(inp, out) {
	const sfp = live(inp, 'sfp');
	const eeprom = sn_norm(dig(sfp ? sfp.s : null, 'identity', 'gpon_sn')), setting = sn_norm(inp.serial_setting);
	if (eeprom == null || setting == null || eeprom == setting || sn_usable(eeprom))
		return;                                      // a usable one becomes the setting (config_onu host_identity)
	let sent = null;
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	for (let e in ploam_facts(inp.events ? inp.events.s : null).ring)
		if (e.dir == 'us' && e.name == 'Serial_Number_ONU' && type(e.ident) == 'string' && (sent == null || (e.mono_ms ?? 0) > sent.t))
			sent = { t: e.mono_ms ?? 0, sn: sn_norm(e.ident) };
	if (!sent || sent.sn == null || sent.sn == eeprom)
		return;
	push(out, finding('id.host_serial', 'info', 'registered', 'id.host_serial', { setting_used: sent.sn == setting },
		'The router wrote a serial number into the module that the module cannot use.',
		'The router supplied an invalid serial number. The required format is 4 characters followed by 8 hex digits. The module continues to register with its configured serial number.',
		[ evidence('ev.host_serial', {}, 'The serial number the router wrote is not 4 characters followed by 8 hex digits.') ]));
}




function find_omcid(inp, out) {
	if (inp.omcid_answering !== false)
		return;
	push(out, finding('omcid.not_answering', 'warn', 'omci', 'omcid.not_answering', {},
		'The GPON service does not answer.',
		'The GPON service handles the settings from the OLT. The module restarts the service automatically. Check again in a minute. If the problem persists, restart the module.',
		[ evidence('ev.omcid_no_answer', {}, 'The GPON service gave no answer within 1.5 seconds.') ],
		{ tier: 0, kind: 'none', label_code: 'fix.none', label: null }));
}

function find_persona(inp, out) {
	const p = persona_doc(inp);
	if (!p || type(p.name) != 'string' || p.name == '' || template_from(inp) != 'model')
		return;
	const nd = [];
	for (let c in (type(p.not_delivered) == 'array' ? p.not_delivered : []))
		if (type(c) == 'object' && type(c['class']) == 'int')
			push(nd, { 'class': c['class'], name: type(c.name) == 'string' ? c.name : null });
	const acc = type(p.accepted_unapplied) == 'int' ? p.accepted_unapplied : 0;
	const label = type(p.label) == 'string' ? p.label : p.name;
	const ndn = map(nd, (c) => '' + c['class']);
	const f = finding('omcid.persona', 'info', 'omci', 'omcid.persona',
		{ name: p.name, label: label, unsupported: answer_rule(inp), not_delivered: nd, accepted: acc },
		sprintf('The module presents itself to the OLT as %s.', label),
		'The OLT sees that device\'s equipment.' +
		(length(ndn) ? sprintf(' It has set up equipment this module has no hardware for (item%s %s): kept, not delivered.',
			length(ndn) == 1 ? '' : 's', join(', ', ndn)) : '') +
		(acc ? sprintf(' The module answered %d request%s as that device does and keeps %s as sent.', acc, acc == 1 ? '' : 's',
			       acc == 1 ? 'it' : 'them') : ''),
		[],
		{ tier: 0, kind: 'none', label_code: 'fix.none', label: null });
	f.quiet = true;
	push(out, f);
}

function find_accepted(inp, out) {
	const p = persona_doc(inp);
	if (!p || answer_rule(inp) != 'default' || type(p.accepted_unapplied) != 'int' || p.accepted_unapplied < 1)
		return;
	const req = [], cls = [];
	for (let a in (type(p.accepted) == 'array' ? p.accepted : [])) {
		if (type(a) != 'object' || type(a['class']) != 'int' || type(a.instance) != 'int') continue;
		push(req, { 'class': a['class'], instance: a.instance, action: type(a.action) == 'string' ? a.action : null,
			    count: type(a.count) == 'int' ? a.count : 1 });
		if (index(cls, a['class']) < 0) push(cls, a['class']);
	}
	const n = p.accepted_unapplied;
	// the requests the record counts but no longer lists (its cap: 32 entries, the oldest gives way)
	let listed = 0, asked = 0;
	for (let r in req) listed += r.count;
	// of them, the probes answered as present (a read or a Test of an item nobody created)
	// (get_current: TRANSITIONAL, as STORED_ACT's)
	for (let r in req) if (r.action == 'get' || r.action == 'get_next' || r.action == 'get_current_data' || r.action == 'get_current' ||
			       r.action == 'test') asked += r.count;
	sort(cls);
	// the items by their G.988 name where the class is a standard one (kb.json g988_names), for the page; null otherwise
	const names = map(cls, (c) => ({ 'class': c, name: kb().g988_name(c) }));
	const w = n - asked;   // the writes (the record's unlisted ones count as writes)
	const pl = (k) => (k == 1) ? '' : 's';
	const f = finding('omcid.accepted', 'info', 'omci', 'omcid.accepted',
		{ accepted: n, unlisted: (n > listed) ? n - listed : 0, classes: cls, names: names, requests: req, ...(asked ? { asked: asked } : {}) },
		(w > 0) ? sprintf('The module keeps %d setting%s of the OLT as sent.', w, pl(w))
			: sprintf('The module answered %d of the OLT\'s question%s as present.', asked, pl(asked)),
		((w > 0) ? 'It answered the OLT that ' + (w == 1 ? 'it was' : 'they were') + ' done. A setting that keeps a service from the router is named in its own warning.' : '') +
		(asked ? sprintf('%sIt answered %d question%s about items nobody set up as present.', (w > 0) ? ' ' : '', asked, pl(asked)) : '') +
		(length(cls) ? ' Items: ' + join(', ', map(cls, (c) => '' + c)) + '.' : ''),
		[],
		{ tier: 0, kind: 'none', label_code: 'fix.none', label: null });
	f.quiet = true;
	push(out, f);
}

const ADVICE_KINDS = [ 'wan_vlan', 'wan_proto', 'dhcp_vendor_class', 'dhcp_client_id', 'wan_mac_gateway', 'igmp_version', 'mtu',
		       'igmp_proxy', 'tv_firewall', 'mld_version', 'igmp_snooping' ];
const ADVICE_VALUES = [ 'vid', 'tagged', 'proto', 'text', 'form', 'v', 'bytes', 'internet', 'net' ];   // a kind's own values
const ADVICE_RANK = { olt: 4, model: 3, maker: 2, provisional: 1 };
const TV_NET = { igmp: '224.0.0.0/4', mld: 'ff00::/8' };       // the TV ranges a firewall row opens (tv_firewall)
const ADVICE_PROTO = { dhcp: 'DHCP', pppoe: 'PPPoE', static: 'a fixed address' };
function advice_text(a) {
	const k = a.kind;
	if (k == 'wan_vlan' && type(a.vid) == 'int')
		return (a.tagged === false) ? 'The router\'s internet connection must not use a VLAN tag.'
			: sprintf('The router\'s internet connection must use VLAN %d.', a.vid);
	if (k == 'wan_proto' && ADVICE_PROTO[a.proto])
		return sprintf('The router\'s internet connection must use %s.', ADVICE_PROTO[a.proto]);
	if (k == 'dhcp_vendor_class' && type(a.text) == 'string' && a.text != '')
		return sprintf('The router must send the DHCP vendor class "%s".', a.text);
	if (k == 'dhcp_client_id' && (a.form == 'mac' || a.form == 'text'))
		return (a.form == 'mac') ? 'The router must send its MAC address as the DHCP client identifier.'
			: 'The router must send a DHCP client identifier.';
	if (k == 'wan_mac_gateway')
		return 'The router\'s internet connection must use the MAC address of the operator\'s own gateway.';
	if (k == 'mtu' && type(a.bytes) == 'int')
		return sprintf('The router\'s internet connection must use an MTU of %d bytes.', a.bytes);
	if (k == 'igmp_proxy')
		return 'The router must run a TV proxy (IGMP proxy) toward the LAN with the TV boxes. ' +
			(a.internet ? 'Its upstream side is the router\'s internet connection, which also carries the TV.'
			: (type(a.vid) == 'int') ? sprintf('Its upstream side is VLAN %d of the router\'s connection to the module.', a.vid)
			: (a.tagged === false) ? 'Its upstream side is the router\'s connection to the module, without a VLAN tag.'
			: 'Its upstream side is the router\'s connection to the module, on the VLANs the TV arrives on.');
	if (k == 'tv_firewall' && TV_NET[a.proto] && a.net == TV_NET[a.proto])
		return sprintf('The router\'s firewall must let TV in from the module\'s side (%s, and UDP to %s).',
			(a.proto == 'mld') ? 'MLD' : 'IGMP', a.net);
	if (k == 'igmp_version' && type(a.v) == 'int' && a.v >= 1 && a.v <= 3)
		return sprintf('For TV, the router must use version %d of the TV protocol (IGMP version %d).', a.v, a.v);
	if (k == 'mld_version' && (a.v == 1 || a.v == 2))
		return sprintf('For TV, the router must use version %d of the TV protocol (MLD version %d).', a.v, a.v);
	if (k == 'igmp_snooping')
		return 'The router\'s LAN switch and Wi-Fi should filter TV (IGMP snooping), so it does not flood every port.';
	return null;
}
function advice_rank(e) {
	const n = (type(e) == 'string') ? ADVICE_RANK[e] : null;
	return (type(n) == 'int') ? n : 0;
}
// the merge: rows in source order (the device's, then the line's); returns the plan's rows, each replaced one recorded
function router_plan(rows) {
	const top = {}, lead = {}, plan = [];
	for (let r in rows)
		if (top[r.kind] == null || advice_rank(r.evidence) > top[r.kind])
			top[r.kind] = advice_rank(r.evidence);
	for (let r in rows)
		if (advice_rank(r.evidence) == top[r.kind]) {
			push(plan, r);
			if (!lead[r.kind]) lead[r.kind] = r;
		}
	for (let r in rows)
		if (advice_rank(r.evidence) < top[r.kind]) {
			const x = { evidence: r.evidence };
			for (let k in ADVICE_VALUES)
				if (r[k] != null) x[k] = r[k];
			const w = lead[r.kind];
			w.replaces = [ ...(w.replaces ?? []), x ];
		}
	return plan;
}

// the OLT's provisioning of THIS line (evidence `olt`, lines null), from omcid's Service Map only, never from a device
// entry — today the TV rows of the map's multicast services `delivered` `yes` and not of a UNI
// the module lacks; the router VLAN = `router.vid`, else the first downstream / upstream entry's `router_vid`; the version =
// `igmp.version`, the multicast operations profile's attribute 1 (ME 309 / 65531). A later fact of the line joins here:
// igmp_proxy one per distinct router VLAN of the TV: vid (int, null = not one VLAN), tagged (false: the router gets the TV
// untagged), internet (a delivered internet service reaches the router in the same form: the proxy's upstream
// is the internet connection), services[] (the Service Map ids)
// tv_firewall one per protocol family: proto igmp (net 224.0.0.0/4) / mld (net ff00::/8) — let the joins' protocol and
// UDP to the TV range in from the WAN side
// igmp_version / mld_version one per distinct version the profiles ask (v; services[]); none without a profile
// igmp_snooping required false: recommended on the router's LAN, so TV does not flood every port
function svc_router_vid(s) {
	const r = dig(s, 'router', 'vid');
	if (r != null)
		return r;
	for (let e in (type(s.ds) == 'array') ? s.ds : [])
		if (type(e) == 'object' && e.router_vid != null)
			return e.router_vid;
	for (let e in (type(s.us) == 'array') ? s.us : [])
		if (type(e) == 'object' && e.router_vid != null)
			return e.router_vid;
	return null;
}
function line_advice(inp) {
	const tv = filter(map_services(inp, null), (s) => (s.mc || s.role == 'multicast') && s.delivered == 'yes' && s.absent_uni !== true);
	if (!length(tv))
		return [];
	// the forms the internet reaches the router in (a delivered service of purpose internet: its router side both ways)
	const inet = {};
	for (let s in internet_services(inp))
		if (s.delivered == 'yes' && s.purpose == 'internet') {
			inet['' + svc_router_vid(s)] = true;
			for (let e in [ ...((type(s.us) == 'array') ? s.us : []), ...((type(s.ds) == 'array') ? s.ds : []) ])
				if (type(e) == 'object' && e.router_vid != null && e.router_vid != 'any')
					inet['' + e.router_vid] = true;
		}
	const proxies = [], versions = [], families = [];
	for (let s in tv) {
		const id = '' + (s.id ?? '');
		const r = svc_router_vid(s);
		const key = (type(r) == 'int' || r == 'untagged') ? '' + r : '*';
		let p = filter(proxies, (x) => x.key == key)[0];
		if (!p) {
			p = { key: key, kind: 'igmp_proxy', required: true, evidence: 'olt', lines: null,
			      vid: (type(r) == 'int') ? r : null, tagged: (type(r) == 'int') ? true : (r == 'untagged') ? false : null,
			      internet: key != '*' && !!inet[key], services: [] };
			push(proxies, p);
		}
		push(p.services, id);
		const v0 = dig(s, 'igmp', 'version'), v = (type(v0) == 'int') ? v0 : null;
		const fam = (v == 16 || v == 17) ? 'mld' : 'igmp';
		if (index(families, fam) < 0) push(families, fam);
		if (v != null && ((v >= 1 && v <= 3) || v == 16 || v == 17)) {
			const kind = (fam == 'mld') ? 'mld_version' : 'igmp_version', vv = (fam == 'mld') ? v - 15 : v;
			let x = filter(versions, (y) => y.kind == kind && y.v == vv)[0];
			if (!x) {
				x = { kind: kind, required: true, evidence: 'olt', lines: null, v: vv, services: [] };
				push(versions, x);
			}
			push(x.services, id);
		}
	}
	const rows = [];
	for (let p in proxies) { delete p.key; push(rows, p); }
	for (let f in families)
		push(rows, { kind: 'tv_firewall', required: true, evidence: 'olt', lines: null, proto: f, net: TV_NET[f] });
	for (let x in versions) push(rows, x);
	push(rows, { kind: 'igmp_snooping', required: false, evidence: 'olt', lines: null });
	return rows;
}

// line_in: the OLT's configuration is in (omci stage ok / warn), so the line's provisioning is a source
function find_router_advice(inp, out, line_in) {
	const p = persona_doc(inp);
	const rows = [];
	let unknown = 0;
	for (let a in (p && type(p.router_advice) == 'array') ? p.router_advice : []) {
		const t = (type(a) == 'object' && index(ADVICE_KINDS, a.kind) >= 0) ? advice_text(a) : null;
		if (!t) { unknown++; continue; }
		const it = { kind: a.kind, required: a.required !== false, evidence: (type(a.evidence) == 'string') ? a.evidence : null,
			     lines: (type(a.lines) == 'int') ? a.lines : null };
		for (let k in ADVICE_VALUES)
			if (a[k] != null) it[k] = a[k];
		push(rows, it);
	}
	if (line_in)
		for (let r in line_advice(inp)) push(rows, r);
	if (!length(rows))
		return;
	const items = router_plan(rows);
	const said = map(items, (it) => advice_text(it) + (it.required ? '' : ' It may not be needed.') +
		((it.evidence == 'provisional') ? ' This is not yet confirmed.' : ''));
	const label = (p && type(p.label) == 'string' && p.label != '') ? p.label : null;
	push(out, finding('router.advice', 'info', 'service', 'router.advice',
		{ device: (p && type(p.name) == 'string') ? p.name : null, label: label, advice: items, unknown: unknown },
		'The router needs settings of its own on this line.',
		join(' ', said) + ' The module cannot check the router.',
		[],
		{ tier: 0, kind: 'none', label_code: 'fix.none', label: null }));
}

function find_persona_table(inp, out) {
	const t = dig(persona_doc(inp), 'base', 'table');
	if (type(t) != 'object' || type(t.device) != 'string')
		return;
	push(out, finding('id.persona_unusable', 'warn', 'omci', 'id.persona_unusable',
		{ device: t.device, error: (type(t.error) == 'string') ? t.error : null },
		sprintf('The module cannot answer as a %s.', t.device),
		'A file of its device library could not be read, so the OLT gets no device profile. Installing the firmware again ' +
		'restores the file.',
		[],
		{ tier: 0, kind: 'none', label_code: 'fix.none', label: null }));
}

const REFUSED_CAUSE = { driver: 'the hardware had no room for it', memory: 'the module was short of memory',
			mib_full: 'the module had no room for another item' };
function find_refused(inp, out) {
	const p = persona_doc(inp);
	if (!p || type(p.refused) != 'array')
		return;
	const lr = num(dig(omci_counts(inp), 'mib', 'last_reset_s'));
	const items = [];
	for (let r in p.refused) {
		if (type(r) != 'object' || type(r['class']) != 'int' || type(r.instance) != 'int') continue;
		if (lr != null && type(r.last_s) == 'int' && r.last_s < lr) continue;
		push(items, { 'class': r['class'], name: type(r.name) == 'string' ? r.name : kb().g988_name(r['class']),
			      instance: r.instance, action: type(r.action) == 'string' ? r.action : null,
			      cause: type(r.cause) == 'string' ? r.cause : null,
			      count: (type(r.count) == 'int' && r.count > 0) ? r.count : 1 });
	}
	const n = length(items);
	if (!n)
		return;
	push(out, finding('omcid.refused', 'warn', 'omci', 'omcid.refused', { refused: n, items: items },
		sprintf('The module could not carry out %d request%s from the OLT.', n, n == 1 ? '' : 's'),
		join(' ', map(items, (i) => sprintf('%s (item %d, instance 0x%04x): %s.', i.name ?? 'An item', i['class'], i.instance,
						    REFUSED_CAUSE[i.cause] ?? 'it could not be carried out'))) +
		(n == 1 ? ' The service that needs it is not delivered.' : ' The services that need them are not delivered.'),
		[],
		{ tier: 0, kind: 'none', label_code: 'fix.none', label: null }));
}

// THE BOOT LOADER SETTINGS' COPIES (uboot_env.json `state`; `ok` says nothing): of no connection stage, so
// `stage` is null, and no fix — nothing the assistant could set repairs a flash block. A board that keeps ONE copy (a single entry
// in `copies`) must not be restarted once a write failed: what is there may not start it again
const BOOT_SETTINGS = {
	copy_bad: { severity: 'warn', text: 'Only one good copy of the boot settings is left',
		detail: 'The second copy is damaged and could not be written again. Nothing is lost: the module uses the good one. Make a backup now (System > Backup / Flash Firmware), keep it on a PC, and do not switch or resize the boot slots.' },
	write_failed: { severity: 'warn', text: 'A change could not be stored in the boot settings',
		detail: 'The flash did not take the last write; the module keeps running on the copy it has. Make a backup now (System > Backup / Flash Firmware) and keep it on a PC. Then restart the module once. If this message comes back, do not switch or resize the boot slots, and send us a PON Logger report.' },
	write_failed_one: { severity: 'err', text: 'A change could not be stored in the boot settings',
		detail: 'This module keeps its boot settings only once, and the flash did not take the last write. Do not restart or unplug it. Make a backup now (System > Backup / Flash Firmware), keep it on a PC, then send us a PON Logger report.' },
	unreadable: { severity: 'err', text: 'The boot settings cannot be read',
		detail: 'Do not restart or unplug the module: it may not start again. Make a backup now (System > Backup / Flash Firmware), then send us a PON Logger report.' }
};
function find_boot_settings(inp, out) {
	const u = inp.uboot_env ? inp.uboot_env.s : null, state = dig(u, 'state');
	const copies = (type(dig(u, 'copies')) == 'array') ? length(u.copies) : null;
	if (type(state) != 'string')
		return;
	const w = BOOT_SETTINGS[(state == 'write_failed' && copies == 1) ? 'write_failed_one' : state];
	if (w)
		push(out, finding('fw.boot_settings', w.severity, null, 'fw.boot_settings', { state: state, copies: copies }, w.text, w.detail));
}

function find_guard(inp, out) {
	const g = inp.gpon;
	const log = inp.guard_log;
	if (type(log) == 'array' && length(log)) {
		const last = log[length(log) - 1];
		push(out, finding('fw.push_blocked', 'info', 'omci', 'fw.push_blocked', { count: length(log), last_time_s: last.time_s },
			'The operator tried to install its own software on this module. The module blocked it.',
			'Nothing was written: the module keeps its software and its backup copy. No action is needed.',
			guard_evidence(log, inp.wall_s),
			{ tier: 0, kind: 'none', label_code: 'fix.none', label: null }));
	}
	if (g.olt_fw_guard == '0')
		push(out, finding('fw.guard_off', 'warn', 'omci', 'fw.guard_off', {},
			'Firmware protection is switched off.',
			'The module still never installs the operator\'s firmware; only this extra safety net is off. Switching it back on takes effect at once.',
			[ evidence('ev.guard_setting', { olt_fw_guard: '0' }, 'The protection setting is off.') ],
			{ tier: 0, kind: 'uci', label_code: 'fix.guard_on', label: 'Switch the protection back on',
			  uci: [ [ 'gpon', 'onu', 'olt_fw_guard', '1' ] ], effect: 'live', observe_first: false }));
}

const RC_TEXT = {
	'158': 'run commands on this module (ONU remote debug, ME 158)',
	'245': 'reset this module to factory defaults (ME 245, on HSGQ equipment)',
	'65437': 'open a command line on this module (Huawei\'s transparent channel, ME 65437)'
};
function rc_text(cls) {
	return RC_TEXT[cls] ?? sprintf('reach a remote-control entry (ME %s)', cls);
}
// omcid's ME 158 record as one remote-control item {class 158, the newest instance, Set, n = every Set since omcid
// started, first / newest time}: the same shape as omci_ngd's items (omcid's up_s is the same CLOCK_MONOTONIC second)
function oltreq_rc_item(inp) {
	const o = inp.oltreq ? inp.oltreq.s : null;
	const n = num(dig(o, 'counts', 'remote_debug_sets'));
	const last = dig(o, 'remote_debug', 'last');
	if (!n || type(last) != 'object')
		return null;
	let first_s = last.up_s;
	for (let e in (dig(o, 'recent') ?? []))
		if (type(e) == 'object' && e.kind == 'remote_debug' && type(e.up_s) == 'int' && e.up_s < first_s)
			first_s = e.up_s;
	return { class: 158, instance: last.instance, action: 8, n: n, first_s: first_s, last_s: last.up_s, olt: null };
}

// the OLT rejected the LOID (loid_rejection above) — what to enter, by the OLT's own verdict: 2 the LOID (and its
// password, if the operator uses one), 3 the password that belongs to the LOID, 4 nothing to type (another ONU holds the LOID)
function find_loid(inp, out) {
	const lr = loid_rejection(inp);
	if (!lr)
		return;
	const ev = [ evidence('ev.loid_verdict', { status: lr.status, verdicts: lr.verdicts, last_s: lr.last_s },
		lr.status == 2 ? 'The OLT checked the LOID and reported it as unknown.'
		: lr.status == 3 ? 'The OLT checked the LOID and reported that its password is wrong.'
		: 'The OLT checked the LOID and reported that another device already uses it.') ];
	if (lr.status == 4) {
		push(out, finding('id.loid', 'err', 'registered', 'id.loid', { status: lr.status },
			'Another device on this fibre uses the same LOID.',
			'The OLT already has another device registered with this LOID. Disconnect the operator\'s own device: the OLT accepts one device per LOID.',
			ev, { tier: 0, kind: 'none', label_code: 'fix.none', label: null }));
		return;
	}
	push(out, finding('id.loid', 'err', 'registered', 'id.loid', { status: lr.status },
		lr.status == 2 ? 'The OLT does not recognise this module\'s LOID.' : 'The OLT rejected the LOID password.',
		lr.status == 2 ? 'If the operator checks the LOID, enter the LOID of the supplied device. Enter its password if the operator uses one.'
		               : 'The OLT recognises the LOID, but the password does not match. Enter the password for this LOID.',
		ev,
		lr.status == 2
			? { tier: 2, kind: 'ask', label_code: 'fix.enter_loid', label: 'Enter the LOID', ask: [ 'omci_loid', 'omci_lpwd' ],
			    optional: [ 'omci_lpwd' ], effect: 'reregister', observe_first: false }
			: { tier: 2, kind: 'ask', label_code: 'fix.enter_loid_password', label: 'Enter the LOID password', ask: [ 'omci_lpwd' ],
			    effect: 'reregister', observe_first: false }));
}

function find_remote_control(inp, out) {
	const orc = inp.oltreq ? dig(inp.oltreq.s, 'remote_control') : null;
	const rc0 = (type(orc) == 'object') ? orc : null;
	const r158 = oltreq_rc_item(inp);
	const rc = { watching: type(rc0) == 'object' ? rc0.watching : false, items: [] };
	if (type(rc0) == 'object' && type(rc0.items) == 'array')
		for (let it in rc0.items)
			push(rc.items, it);
	if (r158)
		push(rc.items, r158);
	if (!length(rc.items))
		return;
	const now = inp.now_s;
	const ev = [];
	let last_s = 0;
	for (let it in rc.items) {
		if (type(it) != 'object')
			continue;
		const cls = '' + it.class;
		const ago = (type(now) == 'int' && type(it.last_s) == 'int' && now >= it.last_s) ? now - it.last_s : null;
		if (type(it.last_s) == 'int' && it.last_s > last_s) last_s = it.last_s;
		push(ev, evidence('ev.remote_control', { class: it.class, instance: it.instance, action: it.action,
			count: it.n, first_s: it.first_s, last_s: it.last_s, ago_s: ago, olt: it.olt },
			sprintf('The OLT tried to %s%s.', rc_text(cls),
				(type(it.n) == 'int' && it.n > 1) ? sprintf(' (%d times)', it.n) : '')));
	}
	if (!length(ev))
		return;
	// the newest attempt's words, for the card title; the classes tried, deduplicated in first-seen order
	const seen = {}, kinds = [];
	for (let it in rc.items)
		if (type(it) == 'object' && !seen['' + it.class]) { seen['' + it.class] = true; push(kinds, '' + it.class); }
	push(out, finding('olt.remote_control', 'warn', 'omci', 'olt.remote_control',
		{ classes: kinds, count: length(rc.items), watching: !!rc.watching, last_s: last_s ? last_s : null },
		'The OLT tried to take remote control of this module.',
		'The module answered so that the OLT detects no fault, but it ran nothing and changed nothing. '
		+ 'The attempt is listed here for the record.',
		ev,
		{ tier: 0, kind: 'none', label_code: 'fix.none', label: null }));
}

const LADDER = { light: 'light', registered: 'registered', omci: 'olt', service: 'service', traffic: 'traffic' };
// the first step of the ladder that is not ok (null = all ok, or no stage known)
function rescue_stuck(stages) {
	for (let s in (type(stages) == 'array') ? stages : [])
		if (type(s) == 'object' && s.state != 'ok')
			return LADDER[s.id] ?? null;
	return null;
}

const SOURCE_BY = { uci: 'you', unit: 'you', profile: 'you', persona: 'model', model: 'model', family: 'model', auto: 'module',
	module: 'module', line: 'auto' };

function omcc_presented(om) {
	const p = dig(om, 's', 'omcc_version', 'presented');
	return (type(p) == 'int') ? p : dig(om, 's', 'omcc_version', 'value');
}

// the value in force of an option omcid resolves, and whose it is: { value, from } | null (the stored option only)
function rescue_in_force(inp, key) {
	const opt = split(key, '.')[2];
	if (key == 'gpon.onu.omcc_version') {
		const om = live(inp, 'omcid'), v = omcc_presented(om), o = dig(om, 's', 'omcc_version');
		// (`module`: no layer states a version, the OLT reads the one omcid runs — whose that is, `source` says)
		const from = (o?.presented_from && o.presented_from != 'module') ? o.presented_from : o?.source;
		return (type(v) == 'int') ? { value: '' + v, from: from } : null;
	}
	const f = (substr(key, 0, 9) == 'gpon.onu.') ? in_force(inp, 'shape.' + opt) : null;
	return f ? { value: (f.value == null) ? null : '' + f.value, from: f.from } : null;
}

function rescue_iop_trial(P) {
	const e = readjson(P.agent_open);
	if (type(e) != 'object' || (e.state != 'applying' && e.state != 'trial') || type(e.id) != 'string' || type(e.note) != 'string')
		return null;
	const m = match(e.note, /^import (x_[a-z0-9_]*_c([0-9a-f]{1,2}))$/);
	return m ? { experiment: e.id, name: m[1], mask: hex(m[2]) } : null;
}

// the IOP mask in force: { value (int), from } | null
function rescue_iop(inp) {
	const o = dig(live(inp, 'omcid'), 's', 'iop_mask');
	return (type(o) == 'object' && type(o.value) == 'int') ? { value: o.value, from: o.source } : null;
}

// the option keys an assistant record of a fix or its open trial changed -> { key: true }
function module_keys(inp) {
	const out = {};
	for (let id, r in (inp.state && inp.state.fixes) ?? {})
		for (let c in (type(r.uci) == 'array') ? r.uci : [])
			if (type(c) == 'array' && length(c) >= 3)
				out[c[0] + '.' + c[1] + '.' + c[2]] = true;
	for (let c in (inp.trial && type(inp.trial.changes) == 'array') ? inp.trial.changes : [])
		if (type(c) == 'object' && type(c.target) == 'string' && substr(c.target, 0, 4) == 'uci:')
			out[substr(c.target, 4)] = true;
	return out;
}

const AUTO_CODE = 'reg.deact_omcc', AUTO_ID = 'auto.deact_omcc', AUTO_KEY = 'gpon.onu.omcc_version', LEARN_KEY = 'gpon.onu.omcc_learned';
function auto_rec(inp) {
	const r = dig(inp.state, 'auto', AUTO_CODE);
	return (type(r) == 'object' && type(r.outcome) == 'string' && type(r.to) == 'string') ? r : null;
}
// omcid's learned OMCC version as it reports it (omcid.json omcc_version.learned) | null = none stored / no live omcid
function learned_of(inp) {
	const l = dig(live(inp, 'omcid'), 's', 'omcc_version', 'learned');
	return (type(l) == 'object' && type(l.state) == 'string') ? l : null;
}
// the learned version IN FORCE (omcid presents and runs it): { to, was (int|null), for } | null
function auto_in_force(inp) {
	const l = learned_of(inp);
	if (!l || l.state != 'in_force' || dig(live(inp, 'omcid'), 's', 'omcc_version', 'source') != 'line')
		return null;
	return { to: '' + l.value, was: (l.was != null && match('' + l.was, /^[0-9]+$/)) ? int(l.was) : null, for: l['for'] };
}
function omcc_owner(inp) {
	const f = in_force(inp, 'omcc');
	const from = (type(f) == 'object' && type(f.from) == 'string') ? f.from :
		(dig(live(inp, 'omcid'), 's', 'omcc_version', 'source') == 'uci') ? 'unit' : null;
	return from == 'unit' || from == 'profile' || dig(learned_of(inp), 'state') == 'owner';
}

// a row's control (the contract's `control`): its kind and form -> { type: flag | choice | number | text, choices?, min?, max? }
function rescue_control(r, P) {
	const f = r.form ?? '', a = split(f, ':');
	if (r.kind == 'flag')
		return { type: 'flag' };
	if (a[0] == 'enum' || a[0] == 'enumi')
		return { type: 'choice', choices: map(split(a[1] ?? '', '|'), (w) => ({ value: w, label: w })) };
	if (a[0] == 'omcc')
		return { type: 'choice', choices: map(split(a[1] ?? '', ','), (w) => ({ value: w, label: w })) };
	if (r.key == 'gpon.onu.mib_file') {
		const n = sort(filter(fs.lsdir(P.root + '/etc/mibs') ?? [], (x) => match(x, /\.ini$/)));
		if (length(n))
			return { type: 'choice', choices: map(n, (w) => ({ value: w, label: w })) };
	}
	if (a[0] == 'uint' || a[0] == 'num')
		return { type: 'number', min: int(a[1] ?? 0), max: int(a[2] ?? 0) };
	return { type: 'text' };
}

function rescue_list(inp, findings) {
	const K = inp.keys;
	if (!K)
		return [];
	const sug = {};
	for (let f in (type(findings) == 'array') ? findings : [])
		if (type(f) == 'object' && type(f.fix) == 'object' && f.fix.kind == 'uci')
			for (let p in (type(f.fix.uci) == 'array') ? f.fix.uci : [])
				if (type(p) == 'array' && length(p) >= 4 && !sug[p[0] + '.' + p[1] + '.' + p[2]])
					sug[p[0] + '.' + p[1] + '.' + p[2]] = { finding: f.code, id: f.id, value: p[3], applied: !!f.applied };
	const mine = module_keys(inp), vals = inp.rescue_values ?? {};
	const out = [];
	for (let k in K.order) {
		const r = K.rows[k];
		if (!r.stage || (!r.rescue && !sug[k]))
			continue;
		const stored = vals[k];
		const set = stored != null && !(r.def ? (index(r.def, stored) >= 0) : false);
		const f = rescue_in_force(inp, k);
		const dflt = r.def ? (filter(r.def, (x) => x != null)[0] ?? null) : null;
		let by = null;
		const au = (k == AUTO_KEY) ? auto_in_force(inp) : null;
		if (au)
			by = 'auto';
		else if (set)
			by = mine[k] ? 'module' : 'you';
		else if (f && f.from && f.value != null && f.value != dflt)
			by = SOURCE_BY[f.from] ?? null;
		out[length(out)] = { key: k, stage: r.stage, title: r.label, helps: r.helps, detail: r.tech, untested: r.untested,
			state: { value: (stored != null) ? stored : f ? f.value : dflt, default: dflt, set: set, by: by,
				...(au ? { chosen: { code: AUTO_CODE, id: AUTO_ID, was: au.was } } : {}) },
			control: rescue_control(r, inp.P), restarts_line: r.effect == 'reregister' || !!r.flags.olt,
			suggested: sug[k] ? { finding: sug[k].finding, id: sug[k].id, value: sug[k].value } : null };
	}
	const iop = rescue_iop(inp), lt = inp.P ? rescue_iop_trial(inp.P) : null;
	for (let b in K.bits) {
		if (!b.known || !b.stage)
			continue;
		const on = lt ? !!(lt.mask & b.bit) : iop ? !!(iop.value & b.bit) : false;
		out[length(out)] = { key: sprintf('iop:0x%02x', b.bit), stage: b.stage, title: b.label, helps: b.helps, detail: b.tech,
			untested: b.untested, state: { value: on, default: false, set: on,
				by: on ? (lt ? 'module' : (SOURCE_BY[iop.from] ?? null)) : null },
			control: { type: 'flag' }, restarts_line: true, suggested: null };
	}
	return out;
}

// what a report's summary line says of THE LIST (assist.json `last_resort`, the logger's INDEX.txt last_resort=): the settings
// not at their default and who set each — every one is a case the automation missed. The keys only: no value (a value may be
// personal, the key never is)
function last_resort_of(list) {
	const set = filter(list, (x) => x.state.set || x.state.by == 'auto');
	return { line: length(set) ? join('; ', map(set, (x) => sprintf('%s (%s)', x.key, x.state.by ?? 'unknown'))) : 'none',
		settings: map(set, (x) => ({ key: x.key, by: x.state.by })) };
}

// the last-resort list's light inputs (luci.gpon rescue_get with its cached diagnosis: no recording, no live samples) — the
// registry, the stored values, omcid's two documents, the assistant's records and the journal's open trial
function rescue_inputs(opts) {
	opts = opts ?? {};
	const P = paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? '');
	const rd = (type(opts.read_json) == 'function') ? opts.read_json : null;
	const inp = { P: P };
	const od = doc(P.omcid_doc, 'omcid', rd);
	if (od != null)
		od.alive = alive(P, od.pid);
	inp.omcid = od;
	const pd = doc(P.persona_doc, 'omcid', rd, 'persona');
	if (pd != null)
		pd.alive = alive(P, pd.pid);
	inp.persona = pd;
	inp.state = read_state(P);
	inp.trial = trial_of(P);
	inp.keys = read_keys(P, opts.keep);
	inp.rescue_values = read_rescue_values(P, inp.keys);
	return inp;
}

const UNTESTED_NOTE = 'Last-resort option: not yet confirmed to help on any line.';
function mark_untested(inp, findings) {
	const K = inp.keys;
	if (!K)
		return;
	for (let f in findings) {
		if (f.fix.kind != 'uci')
			continue;
		for (let p in (type(f.fix.uci) == 'array') ? f.fix.uci : []) {
			const r = K.rows[p[0] + '.' + p[1] + '.' + p[2]];
			if (r && r.stage && r.untested) {
				f.fix.untested = true;
				f.fix.note = UNTESTED_NOTE;
			}
		}
	}
}

const DEACT_OMCC_WANT = 128;
function auto_tried(inp) {
	const r = auto_rec(inp);
	if (!r || (r.outcome != 'reverted' && r.outcome != 'failed'))
		return [];
	return [ evidence('ev.auto_tried', { outcome: r.outcome },
		'The module already tried protocol version 128 by itself on this line: the OLT kept switching it off then too.') ];
}
function find_deact_omcc(inp, out, dl) {
	if (!dl || dl.deactivations < FLAP_MIN || dl.last_ms == null)
		return;
	const om = live(inp, 'omcid');
	const omcc = omcc_presented(om);
	if (type(omcc) != 'int' || omcc == DEACT_OMCC_WANT)
		return;
	const o = olt_of(inp);
	const olt_v = o.known ? o.vendor_id : dig(om, 's', 'td_unit', 'olt_vendor');
	const own = dig(in_force(inp, 'vendor_id'), 'value') ?? dig(om, 's', 'identity', 'vendor_id');
	const up = dig(om, 's', 'mib_state', 'upload', 'last_mono_ms');
	const resets = dig(om, 's', 'mib_state', 'resets', 'olt');
	if (olt_v != 'HWTC' || own != 'HWTC' || type(up) != 'int' || up <= 0 ||
	    (up > dl.last_ms && !(type(resets) == 'int' && resets >= FLAP_MIN)))
		return;
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const st = dig(live(inp, 'events'), 's', 'ploam_state', 'current');
	push(out, finding('reg.deact_omcc', (st == 5) ? 'warn' : 'err', 'registered', 'reg.deact_omcc',
		{ deactivations: dl.deactivations, omcc: omcc, want: DEACT_OMCC_WANT, olt_vendor: olt_v, presented_vendor: own },
		'The OLT switches this module off again and again shortly after it registers.',
		sprintf('Huawei OLTs do this when a module presents itself as a Huawei device with another protocol version than ' +
			'%d. The module reports %d now; it can report %d and then re-registers with the OLT. ', DEACT_OMCC_WANT, omcc,
			DEACT_OMCC_WANT) + TRIAL_TEXT,
		[ evidence('ev.deactivations', { deactivations: dl.deactivations },
			sprintf('The OLT switched the module off %d times in the last 10 minutes, each time after it had registered.',
				dl.deactivations)),
		  evidence('ev.omcc_version', { omcc: omcc },
			sprintf('The module reports protocol version %d to a Huawei OLT while presenting itself as a Huawei device.', omcc)),
		  ...auto_tried(inp) ],
		{ tier: 2, kind: 'uci', label_code: 'fix.set_omcc', label: sprintf('Report protocol version %d', DEACT_OMCC_WANT),
		  uci: [ [ 'gpon', 'onu', 'omcc_version', '' + DEACT_OMCC_WANT ] ], effect: 'reregister', observe_first: false }));
}

function find_deact_loop(inp, out, dl) {
	if (!dl || dl.deactivations < FLAP_MIN || length(filter(out, (f) => f.code == 'reg.deact_omcc')))
		return;
	// (events.json: a member read here is named by events_key, the key of a kept diagnosis)
	const st = dig(live(inp, 'events'), 's', 'ploam_state', 'current');
	push(out, finding('reg.deact_loop', (st == 5) ? 'warn' : 'err', 'registered', 'reg.deact_loop',
		{ deactivations: dl.deactivations, refused_writes: dl.refused_writes },
		'The OLT switches this module off again and again shortly after it registers.',
		'Each time the OLT sends the module its own message to stop. The fibre and the light are not the cause. ' +
		'The OLT does not say why, and the services it sets up last only seconds.',
		[ evidence('ev.deactivations', { deactivations: dl.deactivations },
			sprintf('The OLT switched the module off %d times in the last 10 minutes, each time after it had registered.',
				dl.deactivations)),
		  ...auto_tried(inp) ]));
}

const VALUE_PERSONAL = { 'gpon.onu.olt_fw_version': true };
function fix_change(inp, r) {
	const c = (type(r.uci) == 'array' && type(r.uci[0]) == 'array' && length(r.uci[0]) >= 5) ? r.uci[0] : null;
	if (!c)
		return {};
	const key = c[0] + '.' + c[1] + '.' + c[2];
	const row = inp.keys ? inp.keys.rows[key] : null;
	if (!row || !row.stage || row.flags.secret || VALUE_PERSONAL[key])
		return { key: key };
	return { key: key, from: (c[3] == null) ? null : '' + c[3], to: (c[4] == null) ? null : '' + c[4] };
}
function applied_fixes(inp) {
	const out = [];
	for (let id in sort(keys(inp.state.fixes))) {
		const r = inp.state.fixes[id];
		push(out, { id: id, code: r.code, kind: r.kind, tier: r.tier, time_s: r.time_s, mode: r.mode ?? 'apply', ...fix_change(inp, r) });
	}
	const t = inp.trial;
	if (t && !inp.state.fixes[t.id]) {
		const k = (type(t.changes) == 'array' && length(t.changes) && substr(t.changes[0].target, 0, 4) == 'uci:') ?
			substr(t.changes[0].target, 4) : null;
		push(out, { id: t.id, code: t.code, kind: 'trial', tier: 2, time_s: t.time_s, mode: 'trial', ...(k ? { key: k } : {}) });
	}
	const au = auto_in_force(inp);
	if (au) {
		// (one entry: while its trial still runs, the trial's own entry gives way to it)
		const i = index(map(out, (x) => x.id), AUTO_ID);
		const rec = auto_rec(inp);
		if (i >= 0)
			splice(out, i, 1);
		push(out, { id: AUTO_ID, code: AUTO_CODE, kind: 'auto', tier: 2, time_s: rec ? (rec.time_s ?? null) : null, mode: 'auto',
			by: 'module', key: LEARN_KEY, to: au.to, was: au.was });
	}
	return out;
}

// inputs.missing as the page shows it (every input's absence counts: no input is optional now that recipe.json is gone)
function expected_missing(inp) {
	return inp.missing;
}

function diagnose(inp) {
	const light = stage_light(inp);
	// a MIB-reset loop and its trigger (null: none) — before the stages: the registered stage names it instead of a flap
	const rl = reset_loop(inp);
	const reg = stage_registered(inp, light, rl);
	const answers = merge_errors(errors_of(inp), trace_errors(inp.trace));
	const errs = setup_errors(inp) ?? answers;
	inp.stored = stored_requests(inp);                 // the requests omcid answered done and only stored
	const omci = stage_omci(inp, reg, errs);
	const findings = [];
	const o = olt_of(inp);
	const olt_vendor = (type(o) == 'object' && type(o.vendor_id) == 'string') ? o.vendor_id : null;
	find_identity(inp, reg, omci, findings);
	if (omci.state != 'wait' && omci.state != 'unknown') {
		find_me(inp, findings, errs, olt_vendor, omci.code, rl ? loop_classes(rl) : null);
		find_identity_sent(inp, findings);
	}
	if (omci.state == 'ok' || omci.state == 'warn') {
		find_uni_type(inp, findings);
		find_services(inp, findings);                  // the Service Map's delivery verdicts and conflicts
		find_mgmt(inp, findings);
	}
	find_reset_loop(inp, findings, rl, olt_vendor);
	const dl = deact_loop(inp);                        // the deactivation loop (assist.json `loops`)
	find_deact_omcc(inp, findings, dl);
	find_deact_loop(inp, findings, dl);
	find_host_serial(inp, findings);
	find_ranging_loop(inp, findings);
	find_header_clip(inp, findings);
	find_alloc_reorder(inp, findings);
	find_omcid(inp, findings);
	find_persona(inp, findings);                       // answering the OLT as an OEM device
	find_accepted(inp, findings);                      // the default policy's requests answered done, not carried out
	find_refused(inp, findings);                       // the writes the module drives and could not fit
	find_persona_table(inp, findings);                 // the device in force could not be used (its OEM table)
	find_router_advice(inp, findings, omci.state == 'ok' || omci.state == 'warn');   // the router plan: shown, never applied
	find_boot_settings(inp, findings);
	find_guard(inp, findings);
	find_loid(inp, findings);                     // the OLT rejected the LOID (its own verdict)
	find_remote_control(inp, findings);           // an OLT tried a remote-control ME
	const svc0 = stage_service(inp, omci, findings);
	const traffic = stage_traffic(inp, svc0);
	const svc = service_after_traffic(inp, svc0, traffic, findings);       // observed traffic outranks
	mark_untested(inp, findings);
	// applied: the state file has a record of the fix, or the journal's open trial names it (an identity fix: mode `trial`)
	const af = applied_fixes(inp);
	const byid = {};
	for (let a in af) byid[a.id] = a;
	if (byid[AUTO_ID] && !byid[AUTO_CODE])
		byid[AUTO_CODE] = byid[AUTO_ID];
	for (let f in findings) {
		const a = byid[f.id];
		f.applied = !!a;
		if (a)
			f.applied_mode = a.mode;
		f.fix.risk = (f.fix.kind == 'none') ? null : risk_of(f.fix);
		f.fix.tier_label = (f.fix.risk == null) ? null : RISK[f.fix.risk];
	}
	const sev = { err: 0, warn: 1, info: 2 };
	sort(findings, (a, b) => (sev[a.severity] - sev[b.severity]) || ((a.id < b.id) ? -1 : (a.id > b.id) ? 1 : 0));
	const log = inp.guard_log;
	const rf = explain_refusals([ ...reverse(filter(answers, (e) => e.source == 'recording')), ...filter(answers, (e) => e.source != 'recording') ], inp);
	for (let i = 0; i < length(rf); i++) rf[i].n = i;
	sort(rf, (a, b) => ((b.clock_s ?? -1) - (a.clock_s ?? -1)) || (a.n - b.n));
	for (let e in rf) delete e.n;
	return {
		version: VERSION,
		time_s: (inp.now_s != null) ? int(inp.now_s) : null,
		stages: [ light, reg, omci, svc, traffic ],
		olt: olt_out(o),               // + alu, a Nokia OLT's ALU release and platform
		findings: findings,
		applied_fixes: af,
		refusals: slice(rf, 0, REFUSALS_MAX),
		guard: { enabled: inp.gpon.olt_fw_guard != '0', blocked: (type(log) == 'array') ? log : [] },
		// available: a recording exists (the page offers its download); held: the messages the ring holds (its header;
		// null when unknown); records: the messages the diagnosis read (null when it did not read them: before O5 no
		// signature needs them, reason says why)
		recording: { available: !!(inp.trace.available || inp.trace.ring), held: inp.trace.held ?? null,
			records: inp.trace.available ? (inp.trace.count ?? 0) : null, reason: inp.trace.available ? null : inp.trace.reason },
		inputs: { missing: expected_missing(inp), not_running: inp.stale },
		// the line's loops, present when it shows one — a reset loop (omci.reset_loop) or a deactivation loop
		...((rl || dl) ? { loops: { reset_loop: !!rl, deactivations: dl ? dl.deactivations : 0,
			refused_writes: dl ? dl.refused_writes : 0 } } : {}),
		...(inp.keys ? { last_resort: last_resort_of(rescue_list(inp, findings)) } : {})
	};
}

function run(opts) {
	let inp = null;
	try {
		inp = collect(opts);
		return diagnose(inp);
	} catch (e) {
		const pre = { light: 'light', registered: 'reg', omci: 'omci', service: 'svc', traffic: 'traffic' };
		const st = map([ 'light', 'registered', 'omci', 'service', 'traffic' ], (id) => stage(id, 'unknown', pre[id] + '.internal', {},
			'The assistant could not read the module\'s state. Please report this.'));
		return { version: VERSION, time_s: null, stages: st, olt: null, findings: [], applied_fixes: [],
			guard: { enabled: true, blocked: [] }, recording: { available: false, records: null, reason: 'error' },
			inputs: { missing: inp ? inp.missing : [], not_running: inp ? inp.stale : [] }, refusals: [],
			error: sprintf('%s', e.message ?? e) };
	}
}

// the names an importer reads (luci.gpon: run, fingerprint, paths, explain_refusals, use_kb; fixes.uc and omci_assist: the
// rest; the tests' drivers: trace_norm, trace_assist_doc)
return {
	paths: paths, collect: collect, diagnose: diagnose, run: run, fingerprint: fingerprint, events_key: events_key, use_kb: use_kb,
	bus_use: bus_use, bus: bus,
	explain_refusals: explain_refusals,
	readjson: readjson, read_state: read_state, trial_of: trial_of, trial_note: trial_note, assistant_trial: assistant_trial, shellquote: shellquote, alive: alive, dig: dig, read_uptime: read_uptime,
	read_keys: read_keys, keys_parse: keys_parse, rescue_list: rescue_list, rescue_fingerprint: rescue_fingerprint, rescue_holds_private: rescue_holds_private, rescue_stuck: rescue_stuck, rescue_inputs: rescue_inputs, rescue_iop_trial: rescue_iop_trial,
	last_resort_of: last_resort_of,
	olt_of: olt_of,
	auto_rec: auto_rec, auto_in_force: auto_in_force, learned_of: learned_of, omcc_owner: omcc_owner, deact_loop: deact_loop,
	omcc_presented: omcc_presented,
	in_force: in_force, live: live, AUTO_CODE: AUTO_CODE, AUTO_ID: AUTO_ID, AUTO_KEY: AUTO_KEY, LEARN_KEY: LEARN_KEY,
	FLAP_MIN: FLAP_MIN,
	// fixes.uc's attempt rule reads the OLT's rejections with the registration stage's own readers (one copy); its identity ask
	// fills a device's label values from library.json
	ploam_facts: ploam_facts, stop_is_ours: stop_is_ours, PASSWORD_WINDOW_MS: PASSWORD_WINDOW_MS,
	trace_norm: trace_norm, trace_assist_doc: trace_assist_doc
};
