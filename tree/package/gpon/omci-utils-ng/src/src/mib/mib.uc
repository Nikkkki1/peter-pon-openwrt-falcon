// SPDX-License-Identifier: GPL-2.0-only
'use strict';

const fs = require('fs');
const digest = require('digest');

const VERSION = 1;
const DIR = sourcepath(0, true);
const DEF = {
	trace: '/usr/sbin/omci_trace', cache: '/var/run/omci-ng/mib.json',
	lock: '/var/run/omci-ng/mib.lock', ngd: '/var/run/omci-ng/ngd.json', proc: '/proc',
	omcid_doc: '/var/run/omci-ng/omcid.json', service_map: '/var/run/omci-ng/service_map.json',
	persona_doc: '/var/run/omci-ng/persona.json',
	omci_stats: '/var/run/omci-ng/omci_stats.json',
};
const HISTORY_MAX = 24;                  // per ME, newest first (the count of all is history_total)
const LOCK_STALE_S = 300;                // a lock older than this (or whose pid is gone) is a crashed build's
const SECRET_ALL = { '65530': true, '148': true, '250': true, '65296': true, '65317': true, '65323': true, '65349': true };
const SECRET_ATTRS = { '256': { '3': true, '10': true, '11': true }, '247': { '10': true }, '6': { '3': true } };
const DIAG = {
	'2': true, '5': { '4': true, '5': true }, '6': { '3': true, '4': true, '9': true },
	'7': { '1': true, '5': true, '6': true }, '11': true,
	'24': true, '45': true, '46': { '1': true, '3': true }, '47': { '10': true }, '48': { '1': true }, '51': true, '52': true,
	'78': true, '79': true, '83': true, '84': true, '89': true, '130': true, '133': true, '136': true, '158': { '2': true, '3': true },
	'160': true, '171': true,
	'131': { '2': true, '3': true, '4': true, '5': true, '6': true, '7': true, '8': true, '9': true, '10': true, '11': true, '12': true,
		'13': true, '14': true, '15': true, '16': true },
	'256': { '2': true, '3': true, '10': true, '11': true }, '257': { '1': true, '3': true }, '262': true, '263': true,
	'264': true, '266': true, '267': true, '268': true, '272': true, '273': true, '274': true, '276': true, '277': true, '278': true,
	'280': true, '281': { '9': true, '10': true, '11': true, '12': true, '13': true, '14': true, '15': true, '16': true },
	'297': true, '309': { '11': true }, '310': true,
	'311': { '5': true, '6': true, '7': true, '8': true, '9': true, '10': true, '11': true, '12': true, '13': true, '14': true,
		'15': true, '16': true },
	'312': true, '321': true, '322': true, '329': { '3': true }, '334': true, '336': true, '341': true, '425': true,
	'65529': { '1': true } };

function attr_decode(a) {
	if (a.data != null || a.rows != null) return null;
	return a.bad ?? 'no value in the dump';
}

const API_TIMEOUT_S = 10;               // a connection this module opens itself (a CLI): ubus's wait per call
const API_RESTARTS = 3;                 // a paged dump whose MIB moved between pages ("changed"): restarted at most this often
const API_BUSY_RETRIES = 3;             // omcid's request queue was full ("busy"): asked again after 50 / 100 / 150 ms
const API_QUIET_MS = 15000;
// libubus statuses that mean "omcid's API is not there": 3 no such method, 4 no object `omcid` (not running), 10 connection
// failed (no ubusd); -1 = no connection at all (the MIB viewer reports them as "omcid is not running")
const API_ABSENT = { '3': true, '4': true, '10': true, '-1': true };

// opts.ubus: an open connection of the caller's (rpcd's luci.gpon, the assistant's); opts.ubus_socket (tests).
// -> { conn, calls, pages } or null (no ubusd)
function api_open(opts) {
	opts = opts ?? {};
	let conn = opts.ubus;
	if (!conn) {
		let U = null;
		try { U = require('ubus'); } catch (e) { U = null; }
		conn = U ? U.connect(opts.ubus_socket, API_TIMEOUT_S) : null;
	}
	return conn ? { conn, calls: 0, pages: 0, own: !opts.ubus } : null;
}

// one call -> { reply } | { status, error }; "busy" is asked again (API_BUSY_RETRIES)
function api_call(api, method, args) {
	for (let k = 0; ; k++) {
		api.calls++;
		let r = api.conn.call('omcid', method, args ?? {});
		if (r == null) {
			let st = api.conn.error(true) ?? -1;
			return { status: st, error: sprintf('ubus status %d', st) };
		}
		if (type(r) == 'object' && r.ok === false && r.error == 'busy' && k < API_BUSY_RETRIES) {
			sleep(50 * (k + 1));
			continue;
		}
		return { reply: r };
	}
}

// a failed api_call's answer: the API is not there (omcid not running, no ubusd)
function api_absent(r) { return r.reply == null && !!API_ABSENT['' + (r.status ?? -1)]; }

// the reason a call gave no usable reply, in English
function api_why(method, r) {
	if (r.reply == null) return sprintf('omcid %s: %s', method, r.status == 7 ? 'no answer (ubus timeout)' : r.error);
	return sprintf('omcid %s: %s%s', method, r.reply.error ?? 'refused', r.reply.detail ? ' (' + r.reply.detail + ')' : '');
}

// the whole MIB (or args.classes) through mib.dump's pages, restarted when the MIB moved between pages -> { gen, seq,
// data_sync, omcc, me_count, mes: [ME, md's order], classes: { "<c>": meta } } or { error, changed? }
function api_dump(api, args) {
	for (let t = 0; t <= API_RESTARTS; t++) {
		let out = null, cur = null, restart = false;
		for (;;) {
			let a = {};
			for (let k, v in (args ?? {})) a[k] = v;
			if (cur) a.cursor = cur;
			let r = api_call(api, 'mib.dump', a);
			if (r.reply == null) return { error: api_why('mib.dump', r) };
			let p = r.reply;
			if (p.ok !== true) {
				if (p.error == 'changed') { restart = true; break; }
				return { error: api_why('mib.dump', r) };
			}
			api.pages++;
			out ??= { gen: p.gen, seq: p.seq, data_sync: p.data_sync, omcc: p.omcc, me_count: p.me_count, mes: [], classes: {} };
			for (let m in (p.mes ?? [])) push(out.mes, m);
			for (let c, v in (p.classes ?? {})) out.classes[c] = v;
			cur = p.next;
			if (!cur) return out;
		}
		if (!restart) break;
	}
	return { error: sprintf('omcid mib.dump: the MIB changed during the dump %d times in a row', API_RESTARTS + 1), changed: true };
}

// memo: the caller's, one object per dump: the class of the ME before this one and its attributes by number (a dump lists a
// class's instances together, so one class is all it holds)
function me_from_dump(me, classes, memo) {
	let cl = classes[me.class] ?? {};
	if (memo.cls !== me.class) {
		memo.cls = me.class;
		memo.meta = {};
		for (let d in (cl.attrs ?? [])) memo.meta[d.n] = d;
	}
	let r = { cls: me.class, inst: me.inst, name: cl.name, attrs: {}, api: true, upload: me.upload, alarms: me.alarms };
	for (let n, v in (me.attrs ?? {})) {
		let d = memo.meta[n], a = { raw: v.raw, rows_hex: v.rows };
		if (d) { a.name = d.name; a.size = d.size; a.type = d.fmt; a.props = d.props; }
		if (!d || d.size == null) a.bad = sprintf('attribute %s: no class metadata in the dump', n);
		else if (v.error != null) a.bad = v.error;
		else if (v.rows != null) a.rows = map(v.rows, (x) => hexdec(x));
		else if (v.raw != null) a.data = hexdec(v.raw);
		else a.bad = 'no value in the dump';
		if (a.data == null && a.rows == null && a.bad == null) a.bad = 'not hex in the dump';
		r.attrs[int(n)] = a;
	}
	return r;
}

const M = { api_open: api_open, api_call: api_call, api_absent: api_absent, api_why: api_why, api_dump: api_dump,
	me_from_dump: me_from_dump, attr_decode: attr_decode, API_QUIET_MS: API_QUIET_MS };
function model() { return M; }


function P(opts, k) { return (opts.root ?? '') + (opts[k] ?? DEF[k]); }
function uptime_s() { let u = fs.readfile('/proc/uptime'); return u ? int(split(u, '.')[0]) : null; }
function rdjson(p) { let t = fs.readfile(p); if (!t) return null; try { return json(t); } catch (e) { return null; } }

// the per-attribute part of the rule as the document publishes it: { class: [attributes] } (ONU-G, ZTE's 247, the
// circuit pack 6)
function secret_attrs() {
	let out = {};
	for (let c in keys(SECRET_ATTRS))
		out[c] = sort(map(keys(SECRET_ATTRS[c]), (x) => int(x)), (a, b) => a - b);
	return out;
}
function is_secret(c, n) { return !!(SECRET_ALL[c] || (SECRET_ATTRS[c] && SECRET_ATTRS[c][n])); }
function attr_class(c, n) {
	if (is_secret(c, n)) return 'personal';
	let d = DIAG[c];
	return (d === true || (d && !d[n])) ? 'diagnostic' : 'personal';
}

// a byte string -> its text: up to the first NUL, trailing spaces cut, a non-printable byte as '?'; '' -> null
function ascii(b) {
	let s = '', z = index(b, chr(0));
	if (z >= 0) b = substr(b, 0, z);                 // up to the first NUL (most identity strings are padded with them)
	for (let i = 0; i < length(b); i++) {
		let x = ord(b, i);
		if (x == 0) break;
		s += (x >= 32 && x < 127) ? chr(x) : '?';
	}
	s = rtrim(s, ' ');
	return length(s) ? s : null;
}

// the decoded value of an attribute (a = attr_decode'd): an integer (size 1/2/4 printed as an integer; SINT signed), a text
// (STR: omcid's own type), else null (the page decodes the bytes: raw is always there)
function value_of(a, raw) {
	if (a.rows != null) return null;
	let sz = a.size;
	if (index(a.props, 'P') < 0 && (sz == 1 || sz == 2 || sz == 4)) {
		let n = int(raw, 16);                        // raw = hexenc(a.data): the big-endian integer's own digits
		if (a.type == 'SINT' && n >= 2 ** (8 * sz - 1)) n -= 2 ** (8 * sz);
		return n;
	}
	if (a.type == 'STR') return ascii(a.data);
	return null;
}

function key_api_text(parts) {
	return sprintf('g%d.%d:%s', parts.gen, parts.seq, substr(parts.ours ?? '', 0, 8));
}
function local_mes(opts) {
	let sm = rdjson(P(opts, 'service_map')), out = {};
	for (let o in ((sm && type(sm.overlay) == 'array') ? sm.overlay : []))
		if (type(o) == 'object' && o.op == 'local' && type(o['class']) == 'int' && type(o.inst) == 'int')
			out[o['class'] + '/' + o.inst] = (type(o.rule) == 'string') ? o.rule : '';
	return out;
}

function key_api(opts, ctx, st) {
	let local = local_mes(opts);
	let ours = join(',', sort(keys(local))) + '|';
	let ngd = rdjson(P(opts, 'ngd')), ns = (ngd && ngd.omci_ngd) ? ngd.omci_ngd.state : null;
	if (type(st.quiet_ms) == 'int' && st.quiet_ms < model().API_QUIET_MS) {
		ctx.settling = true;
		ctx.settle_ms = model().API_QUIET_MS - st.quiet_ms;
		return { error: 'omcid\'s MIB was reset moments ago: not read until it has been quiet for 15 s', settling: true,
			settle_ms: ctx.settle_ms, ctx, api: true };
	}
	let parts = { mib_sync: st.data_sync, resets: ns ? ns.resets : null, ours: digest.md5(ours), gen: st.gen, seq: st.seq };
	return { key: key_api_text(parts), parts, ctx, api: true, local, iphost: (type(st.iphost) == 'int') ? st.iphost : null };
}

function key(opts, ctx) {
	opts = opts ?? {};
	let m = model();
	ctx = ctx ?? {};
	if (!exists(ctx, 'api')) ctx.api = m.api_open(opts);
	if (!ctx.api)
		return { error: 'no connection to ubus (ubusd is not running)', ctx, api: true };
	let s = m.api_call(ctx.api, 'mib.state', {});
	if (s.reply && s.reply.ok === true) return key_api(opts, ctx, s.reply);
	return { error: m.api_absent(s) ? 'omcid is not running (no omcid object on ubus)' : m.api_why('mib.state', s), ctx, api: true };
}

// ================================================================================================================
// one build at a time: a lock DIRECTORY (mkdir is atomic) holding the builder's pid
// ================================================================================================================
function lock_pid(opts) {
	let d = P(opts, 'lock'), st = fs.stat(d);
	if (!st) return null;
	let pid = int(trim(fs.readfile(d + '/pid') ?? ''));
	let now = time();
	// liveness of the builder is a property of the PROCESS: the real /proc, whatever sandbox root the files have
	if (type(pid) == 'int' && pid > 0 && fs.stat('/proc/' + pid) && now - st.mtime < LOCK_STALE_S) return pid;
	return 0;                                                      // stale (or being created this instant: pid not written yet)
}

function lock_take(opts) {
	let d = P(opts, 'lock'), sl = rindex(d, '/');
	if (sl > 0) fs.mkdir(substr(d, 0, sl));
	for (let tries = 0; tries < 2; tries++) {
		if (fs.mkdir(d)) {
			let pf = fs.open(d + '/pid', 'w');
			if (pf) { pf.write(sprintf('%d\n', opts.pid ?? 0)); pf.close(); }
			return true;
		}
		let st = fs.stat(d);
		// the pid is written right after the mkdir: a lock without one younger than 10 s is a build that is starting
		let pid = int(trim(fs.readfile(d + '/pid') ?? ''));
		if (st && (type(pid) != 'int' || pid <= 0) && time() - st.mtime < 10) return false;
		if (lock_pid(opts)) return false;
		fs.unlink(d + '/pid');
		fs.rmdir(d);
	}
	return false;
}

function lock_drop(opts) {
	let d = P(opts, 'lock');
	fs.unlink(d + '/pid');
	fs.rmdir(d);
}

// ================================================================================================================
// the MIB template: "<class> <inst> <attr 1> … <attr 16>" per line ('#' comments; a leading "?" = present but hidden from the
// MIB upload); numbers 0x… hex, 0… octal, else decimal; strings: "…" or '…' as one token, \s = space, \0 = NUL, \xNN = a byte
// (the conventions the vendor files state in their header, e.g. etc/mibs/data_1v_8q.ini)
// ================================================================================================================
function tpl_tokens(l) {
	if (index(l, '"') < 0 && index(l, "'") < 0) {
		// the common line: no quotes — split on blanks (native), cut at a comment
		let h = index(l, '#');
		if (h >= 0) l = substr(l, 0, h);
		return filter(split(replace(replace(l, '\t', ' '), '\r', ''), ' '), (w) => length(w) > 0);
	}
	let out = [], cur = '', q = null, have = false;
	for (let i = 0; i < length(l); i++) {
		let c = substr(l, i, 1);
		if (q != null) {
			if (c == q) { q = null; continue; }
			cur += c;
			continue;
		}
		if (c == '"' || c == "'") { q = c; have = true; continue; }
		if (c == '#') break;
		if (c == ' ' || c == '\t' || c == '\r') {
			if (have) push(out, cur);
			cur = ''; have = false;
			continue;
		}
		cur += c; have = true;
	}
	if (have) push(out, cur);
	return out;
}

const DIGITS = { '16': '0123456789abcdefABCDEF', '10': '0123456789', '8': '01234567' };
function all_in(s, set) {
	for (let i = 0; i < length(s); i++) if (index(set, substr(s, i, 1)) < 0) return false;
	return length(s) > 0;
}
// a template number (0x… hex, 0… octal, else decimal, optionally negative) -> int, else null (a string token). Memoized: a
// template repeats the same few dozen tokens hundreds of times (72 priority-queue lines), and this runs on the unit's CPU
let tpl_num_seen = {}, tpl_bytes_seen = {};
function tpl_num_parse(t) {
	let neg = substr(t, 0, 1) == '-';
	if (neg) t = substr(t, 1);
	let base = 10, d = t;
	if (substr(t, 0, 2) == '0x' || substr(t, 0, 2) == '0X') { base = 16; d = substr(t, 2); }
	else if (length(t) > 1 && substr(t, 0, 1) == '0') { base = 8; d = substr(t, 1); }
	if (!all_in(d, DIGITS[base])) return null;
	if (base == 16 && length(d) > 13) return 0;                 // wider than an int: tpl_bytes reads its digits
	let v = int(d, base);
	return (type(v) == 'int') ? (neg ? -v : v) : null;
}

function tpl_num(t) {
	if (exists(tpl_num_seen, t)) return tpl_num_seen[t];
	return (tpl_num_seen[t] = tpl_num_parse(t));
}

// one template token as <size> bytes (hex digits), or null when it cannot be (reported as not compared)
function tpl_bytes_conv(t, size, fmt) {
	let is_num = fmt != 'STR' && tpl_num(t) != null;
	let px = substr(t, 0, 2);
	if (is_num && (px == '0x' || px == '0X') && length(t) - 2 > 13) {
		// a hex number wider than an int (an 8-byte attribute, OLT-G's 14-byte time of day: 0x00…00): its digits are the bytes,
		// right-aligned like a number's — leading zeros beyond the attribute dropped, the rest zero-padded on the left
		let d = lc(substr(t, 2));
		while (length(d) > 2 * size && substr(d, 0, 1) == '0') d = substr(d, 1);
		if (length(d) > 2 * size) return null;                  // a value the attribute cannot hold
		while (length(d) < 2 * size) d = '0' + d;
		return d;
	}
	if (is_num) {
		let v = tpl_num(t);
		if (v == null) return null;
		if (v < 0) v += 2 ** (8 * size);
		if (v < 0 || (size < 7 && v >= 2 ** (8 * size))) return null;
		let h = '';
		for (let i = 0; i < size; i++) { h = sprintf('%02x', v % 256) + h; v = int(v / 256); }
		return h;
	}
	let h = '', n = 0;
	for (let i = 0; i < length(t) && n < size; i++) {
		let c = substr(t, i, 1);
		if (c == '\\' && i + 1 < length(t)) {
			let e = substr(t, i + 1, 1);
			if (e == 's') { h += '20'; i++; n++; continue; }
			if (e == '0') { h += '00'; i++; n++; continue; }
			if (e == 'x' && i + 3 < length(t) && all_in(substr(t, i + 2, 2), DIGITS['16'])) {   // \xHH: two hex digits
				h += sprintf('%02x', int(substr(t, i + 2, 2), 16)); i += 3; n++; continue;
			}
		}
		h += sprintf('%02x', ord(c, 0)); n++;
	}
	while (n < size) { h += '00'; n++; }
	return h;
}

function omcid_running(opts) {
	let pd = P(opts, 'proc'), d = rdjson(P(opts, 'omcid_doc'));
	let ok = type(d) == 'object' && d.tool == 'omcid' && type(d.pid) == 'int' && type(d.omcid) == 'object';
	let is_omcid = (pid) => {
		let a = split(fs.readfile(pd + '/' + pid + '/cmdline') ?? '', '\u0000'), a0 = a[0] ?? '';
		return (a0 == 'omcid' || substr(a0, -6) == '/omcid') && index(a, '-h') < 0;
	};
	if (ok && d.pid > 0 && is_omcid(d.pid)) return { pid: d.pid, doc: d.omcid };
	for (let e in (fs.lsdir(pd) ?? [])) {
		let pid = int(e);
		if (type(pid) != 'int' || sprintf('%d', pid) != e || !is_omcid(pid)) continue;
		return { pid, doc: null };                                          // (a document of another pid: not this omcid's)
	}
	return null;
}

function omcid_template(opts, om) {
	if (opts.template != null) return { path: opts.template, edits: null };     // test seam: a path
	if (om == null) return null;                                                // omcid not running
	let m = om.doc ? om.doc.mib : null;
	if (type(m) == 'object' && type(m.path) == 'string' && m.path != '')
		return { path: m.path, edits: (type(m.edits) == 'object') ? m.edits : null };
	return '';
}

const STORE_ACTS = { create: true, set: true, set_table: true };
function stored_mes(opts, om) {
	let out = {};
	let pd = om ? rdjson(P(opts, 'persona_doc')) : null;
	let p = (type(pd) == 'object' && pd.tool == 'omcid' && pd.pid == om.pid && type(pd.persona) == 'object') ? pd.persona : null;
	if (type(p) != 'object' || type(p.accepted) != 'array') return out;
	let st = rdjson(P(opts, 'omci_stats')), lr = (type(st) == 'object' && type(st.omci_stats) == 'object' &&
		type(st.omci_stats.mib) == 'object' && type(st.omci_stats.mib.last_reset_s) == 'int') ? st.omci_stats.mib.last_reset_s : null;
	for (let a in p.accepted) {
		if (type(a) != 'object' || type(a['class']) != 'int' || type(a.instance) != 'int' || !STORE_ACTS[a.action]) continue;
		if (lr != null && type(a.last_s) == 'int' && a.last_s < lr) continue;
		let k = a['class'] + '/' + a.instance, x = out[k];
		if (!x) x = out[k] = { 'class': a['class'], inst: a.instance, actions: [], count: 0 };
		if (index(x.actions, a.action) < 0) push(x.actions, a.action);
		x.count += (type(a.count) == 'int' && a.count > 0) ? a.count : 1;
	}
	return out;
}

// omcid's transform stage, as its document records it: ids moved, then attribute bytes (structure + identity)
function apply_edits(mes, ed) {
	let out = mes;
	if (type(ed.moved) == 'array' && length(ed.moved)) {
		let to = {};
		for (let m in ed.moved)
			if (type(m) == 'object') to[m['class'] + '/' + m.from] = m['class'] + '/' + m.to;
		out = {};
		for (let k, v in mes) out[to[k] ?? k] = v;
	}
	for (let lst in [ ed.values, ed.identity ])
		if (type(lst) == 'array')
			for (let v in lst) {
				let k = (type(v) == 'object') ? v['class'] + '/' + v.instance : null;
				if (k && out[k] && type(v.hex) == 'string') out[k].vals[v.attr] = v.hex;
			}
	// the instances the stage ADDED (gpon.onu.ip_hosts: ME 134 1.. N-1) are the build's own lines,
	// uploaded, every attribute zero — a `134 k` line with no attribute
	if (type(ed.added) == 'array')
		for (let v in ed.added) {
			let k = (type(v) == 'object' && type(v['class']) == 'int' && type(v.instance) == 'int') ? v['class'] + '/' + v.instance : null;
			if (k && !out[k]) out[k] = { hidden: false, vals: {} };
		}
	return out;
}

function read_template(opts, tbl, om) {
	let tm = omcid_template(opts, om), path = (type(tm) == 'object') ? tm.path : tm;
	let t = { path: path, readable: false, entries: 0, hidden: 0, error: null };
	let mes = {};
	if (path == null) { t.error = 'omcid is not running'; return [ t, mes ]; }
	if (path == '') { t.error = 'omcid has not published its template yet (omcid.json)'; return [ t, mes ]; }
	let txt = fs.readfile((opts.root ?? '') + path);
	if (txt == null) { t.error = 'cannot read ' + path; return [ t, mes ]; }
	t.readable = true;
	for (let l in split(txt, '\n')) {
		let w = tpl_tokens(l);
		if (!length(w)) continue;
		let hidden = false;
		if (w[0] == '?') { hidden = true; w = slice(w, 1); }
		if (length(w) < 2) continue;
		let c = tpl_num(w[0]), i = tpl_num(w[1]);
		if (c == null || i == null) continue;
		let d = tbl[c], vals = {};
		if (d) {
			// per class, once (kept on the table entry, which lives as long as the module): each attribute's memo-key suffix,
			// null for a table (a table is never in a template line)
			let ks = d._tpl_ks;
			if (!ks) ks = d._tpl_ks = map(d.attrs, (a) => index(a[2], 'T') >= 0 ? null : '|' + a[1] + '|' + a[3]);
			for (let k = 2; k < length(w) && k - 2 < length(ks); k++) {
				let x = ks[k - 2];
				if (x == null) continue;
				let tk = w[k] + x;
				if (exists(tpl_bytes_seen, tk)) { vals[k - 1] = tpl_bytes_seen[tk]; continue; }
				let a = d.attrs[k - 2];
				vals[k - 1] = tpl_bytes_seen[tk] = tpl_bytes_conv(w[k], a[1], a[3]);
			}
		}
		mes[c + '/' + i] = { hidden, vals };
		t.entries++;
		if (hidden) t.hidden++;
	}
	if (type(tm) == 'object' && tm.edits)
		mes = apply_edits(mes, tm.edits);
	return [ t, mes ];
}

const TYPES = { 'Create': 4, 'Delete': 6, 'Set': 8, 'Get': 9, 'Get all alarms': 11, 'Get all alarms next': 12, 'MIB upload': 13,
	'MIB upload next': 14, 'MIB reset': 15, 'Alarm': 16, 'Attribute value change': 17, 'Test': 18, 'Start software download': 19,
	'Download section': 20, 'End software download': 21, 'Activate software': 22, 'Commit software': 23, 'Synchronize time': 24,
	'Reboot': 25, 'Get next': 26, 'Test result': 27, 'Get current data': 28, 'Set table': 29 };
const RESULTS = [ 'success', 'processing error', 'not supported', 'parameter error', 'unknown ME', 'unknown ME instance',
	'device busy', 'instance exists', null, 'attribute(s) failed or unknown' ];

// the number right after <key> in <l>, up to the next blank (or <w> characters when given): native calls only — this runs
// for every line of a 1023-record recording on the unit's CPU
function num_after(l, key, base, w) {
	let p = index(l, key);
	if (p < 0) return null;
	p += length(key);
	let s;
	if (w) s = substr(l, p, w);
	else { let e = index(substr(l, p, 24), ' '); s = (e < 0) ? substr(l, p, 24) : substr(l, p, e); }
	if (substr(s, -1) == 's' && base == 10) s = substr(s, 0, length(s) - 1);       // "t=37s"
	let v = int(s, base);
	return (type(v) == 'int' && length(s)) ? v : null;
}

function rec_line(l) {
	let sp = index(l, ' ');
	if (sp < 2) return null;
	let seq = int(substr(l, 1, sp - 1));
	if (type(seq) != 'int') return null;
	let r = { seq, t: num_after(l, ' t=', 10), dir: (index(l, 's up ONU>OLT ') > 0) ? 'up' : 'down',
		cls: num_after(l, ' class ', 10), inst: num_after(l, ' inst 0x', 16, 4), result: num_after(l, ' result ', 10),
		mask: num_after(l, ' mask 0x', 16, 4), tci: num_after(l, ' tci=0x', 16, 4), attrs: [] };
	let tp = index(l, ' tci=0x'), cp = index(l, ' class ');
	if (tp < 0 || cp < 0 || r.cls == null || r.inst == null) return null;
	let words = substr(l, tp + 12, cp - tp - 12);
	r.kind = 'other';
	for (let k in [ ' request', ' response', ' (AR+AK)' ])
		if (substr(words, -length(k)) == k) { words = substr(words, 0, length(words) - length(k)); r.kind = trim(k); break; }
	r.type = words;
	r.action = TYPES[words];
	r.upload = index(l, ' uploads ME ') > 0;
	r.injected = index(l, '[not sent: the answer') > 0;
	r.secret = substr(l, -9) == ' [secret]';
	r.masked = index(l, ' [masked]') > 0;
	return r;
}

// one record into the recording's EVENTS (called once the record is whole, i.e. its attribute lines read): a request is kept
// pending by its TCI until its response, an answer with no request is the ONU's own or ours (injected), anything else from the
// ONU stands alone
function pair(st, r) {
	if (r.upload) return;
	if (r.dir == 'down' && r.kind == 'request') {
		let e = { seq: r.seq, t: r.t, type: r.type, action: r.action, class: r.cls, inst: r.inst, mask: r.mask, from: 'olt',
			result: null, attrs: r.attrs, secret: r.secret };
		st.pend[r.tci] = e;
		push(st.events, e);
	} else if (r.dir == 'up' && r.kind == 'response') {
		let e = st.pend[r.tci];
		if (e && !r.injected && e.class == r.cls && e.inst == r.inst) {
			e.result = r.result;
			e.rseq = r.seq;
			if (length(r.attrs)) e.reply = r.attrs;
			delete st.pend[r.tci];
		} else {
			push(st.events, { seq: r.seq, t: r.t, type: r.type, action: r.action, class: r.cls, inst: r.inst, mask: r.mask,
				from: r.injected ? 'ours' : 'unpaired', result: r.result, attrs: r.attrs, secret: r.secret });
		}
	} else if (r.dir == 'up') {
		push(st.events, { seq: r.seq, t: r.t, type: r.type, action: r.action, class: r.cls, inst: r.inst, mask: r.mask,
			from: 'onu', result: null, attrs: r.attrs, secret: r.secret });
	}
}

function read_recording(opts) {
	let fresh = () => ({ available: false, error: null, shown: null, written: null, held: null, on: null, reset_seq: null,
		reset_t: null, complete: false, first_seq: null, last_seq: null });
	let out = fresh(), st = { pend: {}, events: [] }, last = null;
	let take = (l) => {
		let c0 = substr(l, 0, 1);
		if (c0 == '#' && substr(l, 1, 1) != ' ') {
			if (last) { pair(st, last); last = null; }
			if (index(l, ' uploads ME ') > 0) return;                         // the MIB upload's 2 records per ME: not history
			let r = rec_line(l);
			if (!r) return;
			last = r;
			if (out.first_seq == null) out.first_seq = r.seq;
			out.last_seq = r.seq;
			if (r.action == 15 && r.dir == 'down' && r.cls == 2) { out.reset_seq = r.seq; out.reset_t = r.t; }
			return;
		}
		if (substr(l, 0, 13) == '# omci_trace:') {
			out.shown = num_after(l, 'omci_trace: ', 10);
			out.written = num_after(l, 'shown, ', 10);
			out.held = num_after(l, 'holds the last ', 10);
			out.on = index(l, 'recording ON') > 0;
			return;
		}
		// (any other line leaves the record open: only the next record line ends it, as when the whole text was split)
		if (last && substr(l, 0, 11) == '      attr ') {
			let s = substr(l, 11), sec = substr(s, -9) == ' [secret]';
			if (sec) s = substr(s, 0, length(s) - 9);
			let sp = index(s, ' '), n = int(sp > 0 ? substr(s, 0, sp) : s);
			push(last.attrs, { n: (type(n) == 'int') ? n : null, text: sp > 0 ? substr(s, sp + 1) : '', secret: sec });
		}
	};
	let txt = opts.trace_text;                                              // test seam: the CLI's text
	if (txt == null) {
		let bin = opts.trace ?? DEF.trace;
		if (!fs.stat(bin)) { out.error = 'not installed'; return [ out, [] ]; }
		let p = fs.popen(sprintf("timeout 20 '%s' </dev/null 2>/dev/null; echo \"@@mib_trace@@$?\"", bin), 'r');
		if (!p) { out.error = 'cannot run omci_trace'; return [ out, [] ]; }
		let rc = null;
		for (let l = p.read('line'); l != null && length(l); l = p.read('line')) {
			if (substr(l, -1) == '\n') l = substr(l, 0, length(l) - 1);
			let m = index(l, '@@mib_trace@@');
			if (m >= 0) {
				rc = int(trim(substr(l, m + 13)));
				if (m > 0) take(substr(l, 0, m));
				break;
			}
			take(l);
		}
		p.close();
		if (rc != 0) {
			out = fresh();
			out.error = (rc == 2) ? 'no recording (omci_trace rc 2)' : sprintf('omci_trace rc %d', rc);
			return [ out, [] ];
		}
	} else {
		for (let l in split(txt, '\n')) take(l);
	}
	if (last) pair(st, last);
	out.available = true;
	out.complete = out.reset_seq != null || (out.written != null && out.held != null && out.written <= out.held && out.on === true);
	return [ out, st.events ];
}

const PTR = {
	'47': [ [ 1, 45 ], [ 4, 'tp47' ], [ 11, 280 ], [ 12, 280 ] ],
	'130': [ [ 1, 'tp130' ], [ 2, 266 ], [ 3, 266 ], [ 4, 266 ], [ 5, 266 ], [ 6, 266 ], [ 7, 266 ], [ 8, 266 ], [ 9, 266 ] ],
	'171': [ [ 7, 'assoc171' ] ],
	'266': [ [ 1, 268 ], [ 3, 'svc266' ], [ 7, 272 ] ],
	'281': [ [ 1, 268 ] ],
	'268': [ [ 2, 262 ], [ 4, 'us268' ], [ 5, 280 ], [ 7, 277 ], [ 9, 280 ] ],
	'277': [ [ 6, 'rp277' ], [ 7, 278 ] ],
	'278': [ [ 1, 262 ], [ 2, 278 ] ],
	'310': [ [ 2, 309 ] ],
	'136': [ [ 4, 134 ] ],
	'329': [ [ 4, 136 ] ],
	'24': [ [ 2, 273 ] ], '51': [ [ 2, 273 ] ], '52': [ [ 2, 273 ] ], '89': [ [ 2, 273 ] ], '321': [ [ 2, 273 ] ],
	'322': [ [ 2, 273 ] ], '341': [ [ 2, 273 ] ], '267': [ [ 2, 273 ] ], '276': [ [ 2, 273 ] ], '312': [ [ 2, 273 ] ],
};
const SAME_ID = { '84': [ 47 ], '48': [ 47 ], '49': [ 47 ], '50': [ 47 ], '79': [ 47 ], '52': [ 47 ], '46': [ 45 ], '51': [ 45 ],
	'341': [ 268 ], '267': [ 268 ], '264': [ 11, 329 ], '24': [ 11 ], '89': [ 11 ], '321': [ 47 ], '322': [ 47 ], '312': [ 263 ] };
const TP47 = { '1': 11, '3': 130, '4': 134, '5': 266, '6': 281, '11': 329 };     // 9.3.4 attr 3 (model.uc TP47)
const TP130 = { '1': 11, '2': 134, '7': 329 };                                    // 9.3.10 attr 13 (model.uc TP130)
const ASSOC171 = { '0': 47, '1': 130, '2': 11, '3': 134, '5': 266, '6': 281, '10': 329 };   // 9.3.13 attr 1 (model.uc ASSOC171)
const SVC266 = { '1': 45, '5': 130, '6': 45 };      // 9.2.4 attr 2 -> attr 3 (6, downstream broadcast, on a bridge: INFERENCE)

const MES_MARK = '\u0001mes\u0001', HIST_MARK = '\u0001history\u0001';

function arr_text(items) { return length(items) ? '[ ' + join(', ', items) + ' ]' : '[ ]'; }

// t (an object's %J text in which `key` holds `mark`) with that value replaced by the text `with`
function splice(t, key, mark, with) {
	let pat = sprintf('"%s": %J', key, mark), p = index(t, pat);
	if (p < 0) die(sprintf('mib.uc: splice: no %s marker', key));
	return sprintf('%s"%s": %s%s', substr(t, 0, p), key, with, substr(t, p + length(pat)));
}

// the whole document's text: the envelope (`head`, its mib.mes ignored) with the ME list's text `mes_raw` in mib.mes' place
function doc_text(head, mes_raw) {
	let s = head.mib, keep = s.mes;
	s.mes = MES_MARK;
	let t = sprintf('%J', head);
	s.mes = keep;
	return splice(t, 'mes', MES_MARK, mes_raw);
}

// a document's text -> { head: the envelope with mib.mes = [], mes_raw: the ME list's text } or null (not a document)
function doc_parts(txt) {
	if (type(txt) != 'string') return null;
	let a = index(txt, '"mes": ['), b = index(txt, '], "links": [');
	if (a < 0 || b < a + 7) return null;
	let head = null;
	try { head = json(sprintf('%s"mes": [ ]%s', substr(txt, 0, a), substr(txt, b + 1))); } catch (e) { return null; }
	if (type(head) != 'object' || type(head.mib) != 'object') return null;
	return { head, mes_raw: substr(txt, a + 7, b + 1 - (a + 7)) };
}

// the ME list's text -> the text of each ME object
function mes_items(raw) {
	let body = trim(raw);
	if (length(body) < 4) return [];                                        // "[ ]"
	let parts = split(substr(body, 2, length(body) - 4), '}, { "class": '), n = length(parts);
	for (let k = 0; k < n; k++)
		parts[k] = (k ? '{ "class": ' : '') + parts[k] + (k < n - 1 ? '}' : '');
	return parts;
}

// what produce() hands its caller: the document's text (no trailing newline) and the flags the CLI's exit code needs
function result(head, mes_raw) {
	let s = head.mib ?? {};
	return { text: (mes_raw != null) ? doc_text(head, mes_raw) : sprintf('%J', head),
		status: { complete: !!s.complete, cached: !!s.cached, busy: !!s.busy, settling: !!s.settling } };
}

function write_doc(path, text) {
	if (!path) return true;
	let sl = rindex(path, '/');
	if (sl > 0) fs.mkdir(substr(path, 0, sl));
	let tmp = path + '.tmp', f = fs.open(tmp, 'w', 0600);
	if (!f) return false;
	if (!fs.chmod(tmp, 0600)) { f.close(); fs.unlink(tmp); return false; }
	// (the close is part of the write: what is still in the stream's buffer reaches the file system there)
	let ok = f.write(text) == length(text) && f.write('\n') == 1;
	ok = f.close() && ok;
	if (!ok || !fs.rename(tmp, path)) { fs.unlink(tmp); return false; }
	return true;
}

// the cache file's document SPLIT (doc_parts), or null
function cached_parts(opts, path) {
	if (!path) return null;
	let t = fs.readfile((opts.root ?? '') + path);
	return t ? doc_parts(t) : null;
}

// the cache file's document WITHOUT its ME list (mes = []), or null: what `omci_mib --key` compares
function cached(opts) {
	opts = opts ?? {};
	let c = cached_parts(opts, exists(opts, 'cache') ? opts.cache : DEF.cache);
	return c ? c.head : null;
}

function envelope(sec, opts) {
	let up = uptime_s();
	return { schema: 'omci-ng/1', tool: 'mib', version: sprintf('omci-utils-ng mib %d', VERSION), pid: opts.pid ?? 0, mib: sec,
		uptime_s: up, updated_s: up };
}

let TBL = null;
function table(opts) {
	if (opts.table_doc) return opts.table_doc;
	if (TBL == null) {
		let t = rdjson(DIR + '/me751.json');
		TBL = { classes: {}, g988_only: (t && t.g988_only) ? t.g988_only : {} };
		for (let k, v in ((t && t.classes) ?? {})) TBL.classes[k] = v;
	}
	return TBL;
}

const SHOWN_PROPS = 'RWSN';
const SHOWN_RX = regexp('[' + SHOWN_PROPS + ']', 'g');
function layout_props(p) { return (type(p) == 'string') ? replace(p, SHOWN_RX, '-') : p; }

// one attribute line of the recording, with its data class (a line the recorder marked [secret] is secret whatever the class)
function hline(c, a) {
	let o = { n: a.n, text: a.text, 'class': (a.n != null) ? attr_class(c, a.n) : 'personal' };
	if (a.secret) { o.secret = true; o['class'] = 'personal'; }
	return o;
}

// what reading the MIB cost: the API's calls / pages
function read_costs(sec, ctx) {
	sec.source = 'ubus';
	if (ctx.api) {
		sec.api_calls = ctx.api.calls;
		sec.api_pages = ctx.api.pages;
	}
}

// The MIB is settling (mib.state's quiet_ms: a MIB reset less than 15 s ago). Nothing is written; the previous complete document
// is served marked (cached, stale, settling, settle_ms) — the page keeps showing it with its age — or, with none, an incomplete
// one whose `settling` error says why. pon_watch / LuCI read `settling` (omci_mib exit 5).
function settling_doc(opts, sec, err, ctx, cache_path) {
	let ms = ctx.settle_ms ?? 0;
	let old = cached_parts(opts, cache_path), oh = old ? old.head : null;
	if (oh && oh.mib.version == VERSION && oh.mib.complete) {
		oh.mib.cached = true;
		oh.mib.stale = true;
		oh.mib.settling = true;
		oh.mib.settle_ms = ms;
		return result(oh, old.mes_raw);
	}
	sec.settling = true;
	sec.settle_ms = ms;
	err('settling', null, null, sprintf('omcid\'s MIB was reset moments ago and the OLT is setting it up again: not read ' +
		'until it has been quiet for 15 s (in %d ms)', ms));
	read_costs(sec, ctx);
	return result(envelope(sec, opts));
}

function read_api(opts, m, ctx, k) {
	let d = m.api_dump(ctx.api, {});
	if (d.error) return d;
	k.parts.gen = d.gen;
	k.parts.seq = d.seq;
	k.parts.mib_sync = d.data_sync;
	k.key = key_api_text(k.parts);
	let rows = [], recs = {}, mes = d.mes;
	d.mes = null;
	for (let k = 0; k < length(mes); k++) {
		let me = mes[k];
		mes[k] = null;
		push(rows, [ me.class, me.inst ]);
		// kept as its JSON text until its turn (an ME as ucode objects is ~10 x its text)
		recs[me.class + '/' + me.inst] = { rc: 0, dump: sprintf('%J', me), upload: me.upload != 'no', alarms: me.alarms };
	}
	return { rows, recs, classes: d.classes, me_count: d.me_count };
}

// the attributes the links (and sec.omcc / sec.tm_option, and the origin of a bridge port) read from an ME after the pass:
// PTR's, the type selectors of the resolvers below, ONU2-G's OMCC version, ONU-G's traffic management option
let NEED = {};
function need_of(c) {
	if (NEED[c]) return NEED[c];
	let x = {};
	for (let pr in (PTR[c] ?? [])) x[pr[0]] = true;
	if (c == 47) { x[1] = true; x[3] = true; x[4] = true; }             // tp47 (3); the bridge port origin (1, 3, 4)
	if (c == 130) x[13] = true;                                         // tp130
	if (c == 171 || c == 310) x[1] = true;                              // assoc171; ME 310's SAME_ID
	if (c == 266) x[2] = true;                                          // svc266
	if (c == 256) x[4] = true;                                          // sec.tm_option
	if (c == 257) x[2] = true;                                          // sec.omcc
	return (NEED[c] = keys(x));
}

function build_locked(opts, m, ctx, k, sec, err, cache_path) {
	let errors = sec.errors, t0 = opts._t0;
	let ph = { pipe: 0, template: 0, recording: 0, parse: 0, template_diff: 0, history: 0, links: 0 }, pt = clock(true);
	let ms = (a, b) => int((b[0] - a[0]) * 1000 + (b[1] - a[1]) / 1000000);
	let lap = (name) => { let n = clock(true); ph[name] += ms(pt, n); pt = n; };
	let rows, replies, dclasses = null;
	{
		let a = read_api(opts, m, ctx, k);
		if (a.error) {
			err(a.changed ? 'api.changed' : 'api.dump', null, null, a.error);
			read_costs(sec, ctx);
			return result(envelope(sec, opts));
		}
		sec.cache_key = k.key;
		sec.key = k.parts;
		sec.mib_sync = k.parts.mib_sync;
		sec.me_count = a.me_count;
		rows = a.rows;
		replies = a.recs;
		dclasses = a.classes;
	}
	let T = table(opts), tbl = {};
	for (let c, v in T.classes) tbl[c] = v;
	// one dumped ME -> its record (model.uc's adapter)
	let meta_memo = {}, rec_of = (r) => m.me_from_dump(json(r.dump), dclasses, meta_memo);
	let own = {}, added = {};
	for (let c, v in dclasses) {
		let t = tbl[c];
		if (v.layout === 0) { own[c] = true; delete tbl[c]; }
		else if (v.layout == 2 && t && t.a4) tbl[c] = { name: t.name, g988: t.g988, flags: t.flags, attrs: t.a4 };
		for (let n in (v.added ?? [])) added[c + '/' + n] = true;
	}

	lap('pipe');
	let om = omcid_running(opts);
	let tr = read_template(opts, tbl, om), tpl = tr[0], tplmes = tr[1];
	lap('template');
	let rr = read_recording(opts), rec = rr[0], events = rr[1];
	rr = null;
	lap('recording');
	let ours = { bridge_port: null, ds_split: [] };
	sec.template = tpl;
	sec.ours = ours;

	// every ME of the MIB ("c/i" -> true), whether or not its reply could be read: the links, the refusals' ghosts
	let mes = {};
	for (let r in rows) mes[r[0] + '/' + r[1]] = true;

	// ---- the recording: what the OLT and we created, the OLT's refusals (requests and responses were paired as they were read)
	let after = (e) => rec.reset_seq == null || e.seq > rec.reset_seq;
	let olt_created = {}, ours_created = {}, refused = {};
	for (let e in events) {
		let kk = e.class + '/' + e.inst;
		if (after(e) && e.action == 4 && e.from == 'olt' && (e.result === 0 || (e.result == null && mes[kk]))) olt_created[kk] = e.seq;
		if (after(e) && e.action == 4 && e.from == 'ours' && e.result === 0) ours_created[kk] = e.seq;
		if (after(e) && e.from == 'olt' && e.result != null && e.result != 0) {
			let rk = sprintf('%d/%d/%d/%d', e.action ?? -1, e.class, e.inst, e.result);
			let x = refused[rk];
			if (!x) {
				x = refused[rk] = { type: e.type, action: e.action, class: e.class, inst: e.inst, result: e.result,
					result_name: RESULTS[e.result] ?? null, count: 0, first_seq: e.seq, last_seq: e.seq, last_t: e.t, exists: !!mes[kk],
					mask: e.mask };
				push(sec.refused, x);
			}
			x.count++;
			x.last_seq = e.seq;
			x.last_t = e.t;
		}
	}
	// ---- history per ME, newest first: each kept entry already as its JSON text (the events are released before the pass)
	let hist = {};
	for (let i = length(events) - 1; i >= 0; i--) {
		let e = events[i], kk = e.class + '/' + e.inst;
		if (!mes[kk]) continue;
		let x = hist[kk];
		if (!x) x = hist[kk] = { n: 0, t: [] };
		x.n++;
		if (length(x.t) < HISTORY_MAX) {
			let h = { seq: e.seq, t: e.t, type: e.type, from: e.from, result: e.result, result_name: (e.result != null) ? (RESULTS[e.result] ?? null) : null,
				mask: e.mask, attrs: map(e.attrs, (a) => hline(e.class, a)) };
			if (e.secret) h.secret = true;
			if (e.reply) h.reply = map(e.reply, (a) => hline(e.class, a));
			push(x.t, sprintf('%J', h));
		}
	}
	rec.events = length(events);
	sec.recording = rec;
	events = null;
	lap('history');

	let items = [], order = [], idx = {}, attr_memo = {}, val_memo = {}, memo_cls = null, td_ms = 0, local = k.local ?? {};
	let counts = { template: 0, olt: 0, ours: 0, onu: 0, unknown: 0 };
	let cur = null, cur_kk = null;
	// the value (an integer, or null) of attribute n of ME c/i: the ME being processed, or what the pass kept of an earlier one
	let V = (c, i, n) => {
		let kk = c + '/' + i, x = (kk == cur_kk) ? cur : idx[kk];
		if (kk == cur_kk) return (x && x.attrs[n] && x.attrs[n].v != null) ? x.attrs[n].v : null;
		return (x && x[n] != null) ? x[n] : null;
	};
	let parse_me = (me, rep, c, i, d) => {
		if (!rep) { me.error = 'not in the dump'; err('me.gone', c, i, me.error); return; }
		let p = rec_of(rep);
		if (p.cls != c || p.inst != i) { me.error = sprintf('dump record is for %d/%d', p.cls, p.inst); err('parse.meg', c, i, me.error); return; }
		// the dump's own fields (meg prints its "Upload = …" / "Alarms = …" lines from the same record)
		me.upload = rep.upload;
		if (rep.alarms != null && length(rep.alarms)) me.alarms = rep.alarms;
		for (let n, a in p.attrs) {
			// (memo key: the dumped value's hex, rows or error)
			let cn = c + '/' + n, vk = cn + '\n' + (a.raw ?? (a.rows_hex ? join(',', a.rows_hex) : '!' + a.bad));
			let hit = val_memo[vk];
			if (hit) { me.attrs[n] = hit; continue; }
			let why = m.attr_decode(a), o = {};
			if (why) {
				o.error = why;
				err('parse.value', c, i, sprintf('attribute %s: %s', n, why));
			} else if (a.rows != null) {
				o.rows = a.rows_hex ?? map(a.rows, (x) => hexenc(x));
			} else {
				o.raw = a.raw ?? hexenc(a.data);
				o.v = value_of(a, o.raw);
			}
			// per class + attribute, once: its data class, the secret mark, and whether the omcid table says the LAYOUT meg printed
			// (layout_props: the letters the identity decides are left out of the comparison; `props` keeps meg's word for the class
			// row below)
			let memo = attr_memo[cn];
			if (!memo) {
				let td = d ? d.attrs[int(n) - 1] : null;
				memo = attr_memo[cn] = { cls: attr_class(c, n), secret: is_secret(c, n), hdr: null, props: null };
				if (a.size != null && td && td[0] == a.name && td[1] == a.size && td[3] == a.type &&
				    layout_props(td[2]) == layout_props(a.props)) {
					memo.props = a.props;
				} else if (a.size != null) {
					memo.hdr = { name: a.name, size: a.size, props: a.props, fmt: a.type };
					// (an attribute the identity appended is its own: meg's header is its layout, no row of omcid's to judge it by)
					if (d && !added[cn]) err('layout.table', c, i, sprintf('attribute %s: meg prints "%s" %d b %s %s, the omcid table says %s', n, a.name,
						a.size, a.type, a.props, td ? sprintf('"%s" %d b %s %s', td[0], td[1], td[3], td[2]) : 'nothing'));
				}
			}
			o['class'] = memo.cls;
			if (memo.secret) o.secret = true;
			if (memo.hdr) o.hdr = memo.hdr;
			me.attrs[n] = o;
			if (!why) val_memo[vk] = o;
		}
		if (!sec.classes[c]) {
			sec.classes[c] = d ? { name: d.name, g988: d.g988, flags: d.flags,
				attrs: map(d.attrs, (x, j) => ({ n: j + 1, name: x[0], size: x[1], props: x[2], fmt: x[3], printed: false })) }
				: { name: p.name, g988: T.g988_only[c] ?? null, flags: null, attrs: [] };
			if (!d && !own[c]) err('table.class', c, i, sprintf('class %d is not in omcid\'s table (me751.json)', c));
		}
		// a printed attribute of omcid's layout: the class row shows the letters meg printed — what the OLT is shown
		for (let n in keys(me.attrs)) {
			let ca = sec.classes[c].attrs[int(n) - 1], mm = attr_memo[c + '/' + n];
			if (!ca) continue;
			ca.printed = true;
			if (mm && mm.props != null) ca.props = mm.props;
		}
	};
	for (let r in rows) {
		let c = r[0], i = r[1], kk = c + '/' + i;
		let me = { class: c, inst: i, origin: null, upload: true, alarms: null, attrs: {}, error: null, template: null, history: [],
			history_total: 0 };
		push(order, r);
		if (c !== memo_cls) { val_memo = {}; memo_cls = c; }
		cur = me;
		cur_kk = kk;
		parse_me(me, replies[kk], c, i, tbl[c]);
		delete replies[kk];

		// ---- template values that differ from the MIB (only for a template ME; the page's "compare with the template")
		let tq = clock(true);
		let te = tplmes[kk];
		if (te) {
			let diff = {};
			for (let n, h in te.vals) {
				let a = me.attrs[n];
				if (!a || a.raw == null || h === a.raw) continue;                  // the common case first: the same bytes
				let dc = { raw: h, 'class': a['class'] };                            // the live value's class (attr_class's)
				if (a.secret) dc.secret = true;
				if (h == null) dc.unconverted = true;                                 // a template value this reader cannot convert
				diff[n] = dc;
			}
			me.template = { hidden: te.hidden, diff };
		}
		td_ms += ms(tq, clock(true));

		// ---- its history (the recording's entries, newest first)
		let hx = hist[kk];
		if (hx) {
			me.history_total = hx.n;
			if (length(hx.t)) me.history = HIST_MARK;
		}

		// ---- its origin (the column a troubleshooter needs most)
		let o = null, why = null;
		if (local[kk] != null) { o = 'ours'; why = 'made by the module, never sent to the OLT' + (length(local[kk]) ? ' (' + local[kk] + ')' : ''); }
		else if (ours_created[kk] != null) { o = 'ours'; why = sprintf('recording #%d', ours_created[kk]); }
		else if (olt_created[kk] != null) { o = 'olt'; why = sprintf('recording #%d', olt_created[kk]); }
		else if (tplmes[kk]) { o = 'template'; why = tpl.path; }
		else if (tpl.readable && rec.available && rec.complete) { o = 'onu'; why = 'not in the template, not created by the OLT or by us'; }
		else { o = 'unknown'; why = !tpl.readable ? 'the template could not be read' : !rec.available ? 'no OMCI recording' :
			'the recording does not reach back to the last MIB reset'; }
		me.origin = o;
		me.origin_why = why;
		counts[o]++;

		// ---- what the links read later, then the ME's text
		let keep = {};
		for (let n in need_of(c)) { let v = V(c, i, n); if (v != null) keep[n] = v; }
		idx[kk] = keep;
		let t = sprintf('%J', me);
		if (me.history === HIST_MARK) t = splice(t, 'history', HIST_MARK, arr_text(hx.t));
		push(items, t);
		delete hist[kk];
		cur = null;
		cur_kk = null;
	}
	replies = null;
	hist = null;
	lap('parse');
	ph.parse -= td_ms;
	ph.template_diff += td_ms;
	sec.counts = counts;
	// ---- identity bits the page and the decoders need
	sec.omcc = V(257, 0, 2);
	sec.tm_option = V(256, 0, 4);

	// ---- links (G.988 pointers + same-id belonging): [from class, from inst, attr (0 = same id), to class, to inst, exists]
	// exists: 1 the ME is in the MIB · 2 it is not, and omcid STORED it (stored_mes: answered done, never applied) —
	// not a dangling pointer · 0 a dangling pointer
	let L = sec.links, stored = stored_mes(opts, om);
	let link = (me, n, to, ti, nullable) => {
		if (ti == null || ti == 0xffff) return;
		let tk = to + '/' + ti, ex = mes[tk] ? 1 : stored[tk] ? 2 : 0;
		if (!ex && ti == 0 && nullable !== false) return;
		push(L, [ me.class, me.inst, n, to, ti, ex ]);
	};
	for (let r in order) {
		let c = r[0], i = r[1], me = { class: c, inst: i };
		for (let pr in (PTR[c] ?? [])) {
			let n = pr[0], v = V(c, i, n);
			if (v == null) continue;
			let to = pr[1];
			if (to == 'tp47') to = TP47[V(c, i, 3)];
			else if (to == 'tp130') to = (V(c, i, 13) ? TP130[V(c, i, 13)] : null);
			else if (to == 'assoc171') to = ASSOC171[V(c, i, 1)];
			else if (to == 'svc266') to = SVC266[V(c, i, 2)];
			else if (to == 'us268') to = (sec.tm_option == 1) ? 262 : 277;
			else if (to == 'rp277') {
				let id = int(v / 65536);
				if (i & 0x8000) link(me, n, 262, id);
				else if (id != 0 && id != 0xffff) link(me, n, mes['329/' + id] ? 329 : 11, id, false);
				continue;
			}
			if (to != null) link(me, n, to, v);
		}
		let same = SAME_ID[c];
		if (c == 310) same = (V(c, i, 1) == 1) ? [ 130 ] : [ 47 ];
		if (same) {
			let hit = null, kept = null;
			for (let s in same) if (mes[s + '/' + i]) { hit = s; break; }
			if (hit == null) for (let s in same) if (stored[s + '/' + i]) { kept = s; break; }
			push(L, [ c, i, 0, hit ?? kept ?? same[0], i, hit != null ? 1 : kept != null ? 2 : 0 ]);
		}
	}
	// the instances omcid stored that the MIB does not hold (the page words them: answered done, not applied)
	for (let k in sort(keys(stored), (a, b) => (stored[a]['class'] - stored[b]['class']) || (stored[a].inst - stored[b].inst)))
		if (!mes[k]) push(sec.stored, stored[k]);
	// a refused request on an ME that does not exist: the page draws it as a ghost
	for (let x in sec.refused) x.exists = !!mes[x.class + '/' + x.inst];

	sec.complete = true;
	read_costs(sec, ctx);
	lap('links');
	sec.phase_ms = ph;
	sec.build_ms = int((clock(true)[0] - t0[0]) * 1000 + (clock(true)[1] - t0[1]) / 1000000);
	let head = envelope(sec, opts), mes_raw = arr_text(items);
	items = null;
	let res = result(head, mes_raw);
	// the document, then its key beside it (`<cache>.key`): rpcd compares the key without parsing the document
	if (cache_path && !(write_doc((opts.root ?? '') + cache_path, res.text) &&
	    fs.writefile((opts.root ?? '') + cache_path + '.key', k.key + '\n') != null)) {
		err('cache.write', null, null, 'cannot write ' + cache_path);
		res = result(head, mes_raw);                     // (the printed document says so; the file could not be written)
	}
	return res;
}

// -> { text: the document's JSON (no trailing newline), status: { complete, cached, busy, settling } }
function produce(opts) {
	opts = opts ?? {};
	let m = model(), ctx = {};
	opts._t0 = clock(true);
	let cache_path = exists(opts, 'cache') ? opts.cache : DEF.cache;
	let errors = [], err = (code, c, i, text) => push(errors, { code, class: c, inst: i, text });
	let sec = { version: VERSION, complete: false, cached: false, stale: false, built_s: uptime_s(), build_ms: null,
		cache_key: null, key: null, mib_sync: null, me_count: null, omcc: null, tm_option: null, iphost: null,
		template: null, recording: null, ours: null, counts: {}, secret_rule: { all: sort(map(keys(SECRET_ALL), (x) => int(x)),
		(a, b) => a - b), attrs: secret_attrs() }, classes: {}, mes: [], links: [], refused: [], stored: [], errors };
	let k = key(opts, ctx);
	if (k.settling) return settling_doc(opts, sec, err, ctx, cache_path);
	if (k.error) {
		err('api.state', null, null, k.error);
		read_costs(sec, ctx);
		return result(envelope(sec, opts));
	}
	sec.cache_key = k.key;
	sec.key = k.parts;
	sec.mib_sync = k.parts.mib_sync;
	sec.iphost = k.iphost;
	if (!opts.force && cache_path) {
		let old = cached_parts(opts, cache_path), oh = old ? old.head : null;
		if (oh && oh.mib.version == VERSION && oh.mib.complete && oh.mib.cache_key == k.key) {
			oh.mib.cached = true;
			return result(oh, old.mes_raw);
		}
	}
	if (opts.lock !== false && !lock_take(opts)) {
		sec.busy = true;
		err('busy', null, null, 'another build is running');
		read_costs(sec, ctx);
		return result(envelope(sec, opts));
	}
	let r;
	try { r = build_locked(opts, m, ctx, k, sec, err, cache_path); }
	catch (e) { if (opts.lock !== false) lock_drop(opts); die(e); }
	if (opts.lock !== false) lock_drop(opts);
	return r;
}

// the document as an OBJECT (the whole MIB in ucode objects: ~10 x its text — the CLI and rpcd use produce()'s text instead)
function build(opts) {
	return json(produce(opts).text);
}

function copy(x) { return json(sprintf('%J', x)); }

// the recording's attribute lines of a shared copy: those of an attribute not classed diagnostic, or marked [secret] by the
// recorder, reduced to their name
function mask_lines(c, lines) {
	return map(lines ?? [], (a) => (a.secret || a['class'] != 'diagnostic') ?
		(a.secret ? { n: a.n, text: replace(a.text, / = .*$/, ' = [masked]'), 'class': a['class'], secret: true, masked: true }
		          : { n: a.n, text: replace(a.text, / = .*$/, ' = [masked]'), 'class': a['class'], masked: true }) : a);
}

function share_me(me) {
	for (let n, a in me.attrs) {
		if (a['class'] == 'diagnostic' && !a.secret) continue;
		if (exists(a, 'raw')) a.raw = null;
		if (exists(a, 'v')) a.v = null;
		if (exists(a, 'rows')) a.rows = null;
		a.masked = true;
	}
	if (me.template && me.template.diff)
		for (let n, x in me.template.diff) if (x['class'] != 'diagnostic' || x.secret) { x.raw = null; x.masked = true; }
	for (let h in me.history) {
		h.attrs = mask_lines(me.class, h.attrs);
		if (h.reply) h.reply = mask_lines(me.class, h.reply);
	}
}

// the SHARED copy: every secret attribute and every attribute not classed diagnostic (personal: identity strings, addresses, the
// LOID) blanked — value, raw bytes, rows and the template's value — and the recording's attribute lines of those attributes (or
// marked [secret] by the recorder) reduced to their name. An object -> an object; a text -> a text (null: not a document)
function share(doc) {
	if (type(doc) == 'string') {
		let d = doc_parts(doc);
		if (!d) return null;
		let items = mes_items(d.mes_raw);
		d.mes_raw = null;
		for (let k = 0; k < length(items); k++) {
			let me = json(items[k]);
			share_me(me);
			items[k] = sprintf('%J', me);
		}
		d.head.mib.shared = true;
		return doc_text(d.head, arr_text(items));
	}
	let d = copy(doc), s = d.mib;
	if (!s) return d;
	for (let me in (s.mes ?? [])) share_me(me);
	s.shared = true;
	return d;
}

// a document (object or text) -> [ its mib section, a function calling fn(me) for every ME in order ] or null
function view(doc) {
	if (type(doc) == 'string') {
		let d = doc_parts(doc);
		if (!d) return null;
		let raw = d.mes_raw;
		return [ d.head, (fn) => { for (let t in mes_items(raw)) fn(json(t)); } ];
	}
	return [ doc, (fn) => { for (let me in ((doc.mib ?? {}).mes ?? [])) fn(me); } ];
}

// the ME LIST only: class, instance, origin, upload, whether it has an error / a refusal — no attribute value, no history
function list(doc) {
	let v = view(doc);
	if (!v) return null;
	doc = v[0];
	let s = doc.mib ?? {}, out = [];
	v[1]((me) => push(out, { class: me.class, inst: me.inst, origin: me.origin, upload: me.upload, error: me.error != null }));
	return { schema: doc.schema, tool: 'mib', version: doc.version, pid: doc.pid,
		mib: { version: s.version, list_only: true, complete: s.complete, mib_sync: s.mib_sync, me_count: s.me_count, counts: s.counts,
			mes: out, refused: map(s.refused ?? [], (x) => ({ type: x.type, class: x.class, inst: x.inst, result: x.result, count: x.count,
			exists: x.exists })), errors: map(s.errors ?? [], (e) => ({ code: e.code, class: e.class, inst: e.inst })) },
		uptime_s: doc.uptime_s, updated_s: doc.updated_s };
}

// ================================================================================================================
// English text (the CLI; the page's text export)
// ================================================================================================================
function text(doc) {
	let v = view(doc);
	if (!v) return null;
	let s = v[0].mib ?? {}, o = [];
	let say = (x) => push(o, x);
	if (!s.complete) {
		say('The MIB could not be read: ' + join('; ', map(s.errors ?? [], (e) => e.text)));
		return join('\n', o) + '\n';
	}
	say(sprintf('MIB: %d managed entities, MIB data sync %s%s%s', s.me_count ?? 0, s.mib_sync ?? '?', s.cached ? ' (cached)' : '',
		s.shared ? ' — SHARED COPY: credentials and identity values masked' : ''));
	if (s.settling)
		say(sprintf('MIB reset moments ago: this is the previous reading; omcid is read again once its MIB has been quiet for 15 s (in %d ms)',
			s.settle_ms ?? 0));
	let c = s.counts ?? {};
	say(sprintf('Origin: template %d, OLT %d, ours %d, omcid %d, unknown %d', c.template ?? 0, c.olt ?? 0, c.ours ?? 0, c.onu ?? 0, c.unknown ?? 0));
	if (s.template) say(sprintf('Template: %s%s', s.template.path ?? '?', s.template.readable ? '' : ' (' + (s.template.error ?? 'not read') + ')'));
	if (s.recording) say(sprintf('OMCI recording: %s', s.recording.available ? sprintf('%d messages%s', s.recording.events ?? 0,
		s.recording.complete ? '' : ', does not reach back to the last MIB reset') : (s.recording.error ?? 'not available')));
	for (let r in (s.refused ?? []))
		say(sprintf('Refused: %s on ME %d 0x%04x -> %d (%s)%s%s', r.type, r.class, r.inst, r.result, r.result_name ?? '?',
			r.count > 1 ? sprintf(', %d times', r.count) : '', r.exists ? '' : ', no such ME'));
	for (let l in (s.links ?? [])) if (!l[5])
		say(sprintf('Dangling: ME %d 0x%04x %s points at ME %d 0x%04x, which is not in the MIB', l[0], l[1],
			l[2] ? sprintf('attribute %d', l[2]) : '(same id)', l[3], l[4]));
	for (let x in (s.stored ?? []))
		say(sprintf('Stored: ME %d 0x%04x — the OLT\'s %s, answered done and kept by omcid, not applied (not in the MIB)', x.class,
			x.inst, join(' / ', x.actions ?? [])));
	v[1]((me) => {
		let cl = (s.classes ?? {})[me.class] ?? {};
		say('');
		say(sprintf('ME %d (%s) instance %d (0x%04x) — %s%s%s', me.class, cl.g988 ?? cl.name ?? '?', me.inst, me.inst, me.origin,
			me.upload ? '' : ', hidden from the MIB upload', me.error ? ', ' + me.error : ''));
		for (let n in sort(map(keys(me.attrs), (x) => int(x)), (a, b) => a - b)) {
			let a = me.attrs[n], ca = (cl.attrs ?? [])[n - 1] ?? {}, val;
			if (a.masked) val = '[masked]';
			else if (a.error) val = 'unreadable: ' + a.error;
			else if (a.rows) val = length(a.rows) ? join(' | ', a.rows) : '(empty table)';
			else val = a.raw + ((a.v != null) ? sprintf(' = %s', a.v) : '');
			say(sprintf('  %2d %-25s %s%s', n, ca.name ?? '?', val, a.secret ? ' [secret]' : ''));
		}
		for (let h in me.history)
			say(sprintf('  #%d t=%ss %s %s%s%s', h.seq, h.t ?? '?', h.from, h.type, h.mask != null ? sprintf(' mask 0x%04x', h.mask) : '',
				h.result != null ? sprintf(' -> %d (%s)', h.result, h.result_name ?? '?') : ''));
	});
	if (length(s.errors ?? [])) { say(''); for (let e in s.errors) say(sprintf('Problem (%s%s): %s', e.code,
		e.class != null ? sprintf(', ME %d %d', e.class, e.inst) : '', e.text)); }
	return join('\n', o) + '\n';
}

// the names an importer reads (omci_mib, rpcd's luci.gpon, the tests' drivers)
return {
	produce, build, key, share, list, text, cached,
	building: (opts) => lock_pid(opts ?? {}) || null,
};
