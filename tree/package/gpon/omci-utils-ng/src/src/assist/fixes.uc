// SPDX-License-Identifier: GPL-2.0-only
'use strict';

const fs = require('fs');
const uci = require('uci');
const DIR = sourcepath(0, true);
const D = loadfile(DIR + '/diagnose.uc')();

const CREDENTIAL = { ploam_password: true, omci_lpwd: true, omci_loid: true, nPassword: true };

const DAY_S = 86400;
const ACCEPTED_ACK = 5;                  // OLT-accepted re-registrations: 4 free per 24 h, the 5th needs i_understand
const REFUSED_WARN = 2, REFUSED_ACK = 3; // OLT-refused ones: the one that could be the 2nd warns, the 3rd needs i_understand
const COOLDOWN_S = 600;                  // an AUTOMATED attempt waits for the previous one's outcome, or this long
const HELD_S = 60;                       // accepted = an O5 held this long, with the OLT's OMCI in it (ag_timer.c AG_SETTLE_S)
// a credential trial reverts after this many CONSECUTIVE rejections with no acceptance between them: one more than the most a
// correct credential has met (DATA: a Nokia OLT can reject a correct password for up to 3 discovery windows after the ONU
// has left the PON, then admit it); a CTC OLT rejecting a wrong one every ~10 s reaches it in ~40 s
const REJECT_K = 4;

function shown(opt, v) {
	return CREDENTIAL[opt] ? '(hidden)' : v;
}

// ---------------------------------------------------------------------------------------------- plumbing
function sh(cmd, secs) {
	const p = fs.popen(sprintf('timeout %d sh -c %s', secs ?? 10, D.shellquote(cmd)), 'r');
	if (!p)
		return { rc: -1, out: '' };
	const out = p.read('all') ?? '';
	return { rc: p.close(), out: out };
}

function key_check(P, pairs) {
	const out = { refused: {}, unknown: {}, error: null }, lines = [];
	for (let p in pairs) {
		const k = p[0] + '.' + p[1] + '.' + p[2];
		for (let v in (type(p[3]) == 'array') ? map(p[3], (x) => '' + x) : [ (p[3] == null) ? '' : '' + p[3] ]) {
			if (index(v, '\n') >= 0) {
				out.refused[k] = 'a value holds a line break';
				continue;
			}
			push(lines, k + '=' + v + '\n');
		}
	}
	if (!length(lines))
		return out;
	const dir = fs.mkdtemp(P.tmp + '/omci_keys.XXXXXX');
	if (!dir) {
		out.error = 'no temporary directory for the option validator';
		return out;
	}
	const batch = dir + '/batch';
	fs.writefile(batch, join('', lines));
	fs.chmod(batch, 0600);
	const r = sh(sprintf('%s key_check <%s', D.shellquote(P.config_onu), D.shellquote(batch)), 30);
	fs.unlink(batch);
	fs.rmdir(dir);
	if (r.rc != 0 && r.rc != 1) {
		out.error = sprintf('the option validator could not run (config_onu key_check, exit %d)', r.rc);
		return out;
	}
	for (let l in split(r.out, '\n')) {
		const f = split(l, '\t');
		if (length(f) >= 3 && (f[0] == 'refused' || f[0] == 'unknown'))
			out[f[0]][f[1]] = join('\t', slice(f, 2));
	}
	return out;
}

// an ask's typed values ([opt, value] in gpon.onu) through key_check: the PLOAM password is typed in its TEXT notation (spaces and
// symbols included; ploam_in_notation stores it in the unit's), so the batch names that format. -> null, or { option, error }
function ask_refusal(P, vals) {
	const pairs = map(vals, (x) => [ 'gpon', 'onu', x[0], x[1] ]);
	if (length(filter(vals, (x) => x[0] == 'ploam_password')))
		unshift(pairs, [ 'gpon', 'onu', 'ploam_password_fmt', 'text' ]);
	const r = key_check(P, pairs);
	if (r.error)
		return { option: null, error: r.error };
	for (let x in vals) {
		const k = 'gpon.onu.' + x[0];
		if (r.refused[k])
			return { option: x[0], error: r.refused[k] };
		if (r.unknown[k])
			return { option: x[0], error: k + ': not an option the module knows' };
	}
	return null;
}

function logline(P, msg) {
	if (fs.stat(P.logger))
		sh(sprintf('%s -t omci_assist %s', D.shellquote(P.logger), D.shellquote(msg)), 3);
}

function bus_use(opts) {
	D.bus_use(opts);
}
// -> { reply, status } (status 0 = answered; a reply null with status 0 = an answer without data, e.g. procd's event)
function bus_call(P, obj, method, args) {
	const c = D.bus(P);
	if (!c)
		return { reply: null, status: -1 };
	const r = c.call(obj, method, args ?? {});
	return { reply: r, status: (r == null) ? (c.error(true) ?? 0) : 0 };
}

function mkdir_p(path) {
	let cur = '';
	for (let part in split(path, '/')) {
		if (part == '') continue;
		cur += '/' + part;
		if (!fs.stat(cur))
			fs.mkdir(cur, 0755);
	}
	return fs.stat(path) != null;
}

// one assistant action at a time (the page and the CLI can both call): an atomic mkdir, taken over 60 s after its stamp — the file
// `up` in it, the kernel's uptime in s when it was taken (agent.uc lock_keeper renews it while a long command runs). Never the wall
// clock: the first clock set after a start jumps by years, and a lock held then would look abandoned
function lock_up() {
	return int(split(fs.readfile('/proc/uptime') ?? '0', '.')[0]);
}

function unlock(P) {
	// (once more when the keeper's stamp fell between the two)
	for (let i = 0; i < 3; i++) {
		fs.unlink(P.lock + '/up');
		if (fs.rmdir(P.lock))
			return;
	}
}

function lock(P) {
	mkdir_p(P.run);
	let bare = 0;                                   // (looks in a row that found no stamp: its holder died before writing it)
	for (let i = 0; i < 50; i++) {
		if (fs.mkdir(P.lock, 0700)) {
			if (fs.writefile(P.lock + '/up', '' + lock_up()) != null)
				return true;
			unlock(P);
			return false;
		}
		const t = trim(fs.readfile(P.lock + '/up') ?? '');
		bare = (t == '') ? bare + 1 : 0;
		if (bare > 20 || (t != '' && lock_up() - int(t) > 60)) {
			unlock(P);
			bare = 0;
			continue;
		}
		sleep(100);
	}
	return false;
}

// path replaced by text WHOLE, or left as it was (false: the caller's to say). The close is part of the write: a short text is
// still in the stream's buffer, so on a full flash f.write answers its length and the close is what fails
function write_atomic(path, text, mode) {
	const tmp = sprintf('%s.tmp.%d', path, time());
	const f = fs.open(tmp, 'w');
	if (!f)
		return false;
	fs.chmod(tmp, mode);
	const n = f.write(text), closed = f.close();
	if (n != length(text) || !closed || !fs.rename(tmp, path)) {
		fs.unlink(tmp);
		return false;
	}
	return true;
}

// the uptime (CLOCK_MONOTONIC s, the recording's clock) as an integer, or null
function up_now(P) {
	const u = D.read_uptime(P);
	return (u == null) ? null : int(u);
}

// an attempt inside the last 24 h of the wall clock (time(): t and now are both time() seconds); a time AFTER now (the
// clock jumped back, no NTP yet) counts too — the safe side
function in_window(t, now) {
	return type(t) == 'int' && (t > now || now - t < DAY_S);
}

function state_save(P, st) {
	st.version = 1;
	// keep the attempts of the last 24 h and never more than 20
	st.attempts = slice(filter(st.attempts, (a) => in_window(a.time_s, time())), -20);
	return mkdir_p(substr(P.state, 0, rindex(P.state, '/'))) && write_atomic(P.state, sprintf('%J\n', st), 0600);
}

function attempts_24h(st) {
	const now = time();
	return length(filter(st.attempts, (a) => in_window(a.time_s, now)));
}

function line_state(P) {
	const m = D.readjson(P.monitor);
	const mon = (type(m) == 'object' && D.alive(P, m.pid) && type(m.monitor) == 'object') ? m.monitor : null;
	return { ploam: (mon && type(mon.ploam) == 'object' && type(mon.ploam.state) == 'int') ? mon.ploam.state : null,
		los: (mon && type(mon.optic) == 'object' && type(mon.optic.los) == 'bool') ? mon.optic.los : null };
}

function olt_sees(line) {
	return line.ploam == null || line.ploam != 1;
}

function boot_now(P) {
	return trim(fs.readfile(P.boot_id) ?? '');
}

// a status document's section while its writer runs, else null
function live_section(P, path, tool) {
	const d = D.readjson(path);
	return (type(d) == 'object' && d.schema == 'omci-ng/1' && d.tool == tool && type(d[tool]) == 'object' && D.alive(P, d.pid)) ?
		d[tool] : null;
}

// what the line did, as the judgement reads it: omci_ngd's PLOAM timeline of this boot (O-state changes, OLDEST first; null = no
// record), omcid's last downstream OMCI message (omci_stats.json down.last_s, CLOCK_MONOTONIC s; null = none), now, the boot
function line_record(P) {
	const ev = live_section(P, P.events, 'ngd_events');
	const os = live_section(P, P.omci_stats, 'omci_stats');
	const oq = live_section(P, P.oltreq, 'olt_requests');
	const la = oq ? oq.logical_id_check : null;
	let tl = null;
	if (ev && type(ev.timeline) == 'array') {
		tl = filter(ev.timeline, (t) => type(t) == 'object' && t.source == 'event' && type(t.mono_ms) == 'int' && type(t.state) == 'int');
		sort(tl, (a, b) => a.mono_ms - b.mono_ms);
	}
	const last = (os && type(os.down) == 'object' && type(os.down.last_s) == 'int' && os.down.last_s > 0) ? os.down.last_s : null;
	const up = D.read_uptime(P);
	// the OLT's rejections, oldest first, each { mono_ms }: a stop for us after our Password (diagnose.uc ploam_facts / stop_is_ours)
	let rej = null;
	if (ev) {
		const pf = D.ploam_facts(ev);
		rej = [];
		for (let st in pf.stops) {
			if (type(st.mono_ms) != 'int' || !D.stop_is_ours(st, pf.onu_id))
				continue;
			for (let pw in pf.password)
				if (type(pw.from) == 'int' && st.mono_ms >= pw.from && st.mono_ms - (pw.to ?? pw.from) <= D.PASSWORD_WINDOW_MS) {
					push(rej, { mono_ms: st.mono_ms, pw_ms: pw.from });
					break;
				}
		}
		sort(rej, (a, b) => a.mono_ms - b.mono_ms);
	}
	const loid = (type(la) == 'object' && (la.status == 2 || la.status == 3 || la.status == 4) && type(la.last_s) == 'int') ?
		la.last_s * 1000 : null;
	return { timeline: tl, rejections: rej, loid_ms: loid, omci_s: last, now_ms: (up == null) ? null : int(up * 1000),
		boot: boot_now(P) };
}

// the attempt's age in s: on this boot's monotonic clock when it was made on this boot, else the wall clock (never below 0)
function attempt_age_s(a, L) {
	if (a.boot == L.boot && type(a.up_ms) == 'int' && L.now_ms != null)
		return max(0, int((L.now_ms - a.up_ms) / 1000));
	return max(0, time() - a.time_s);
}

// the judgement's start for an attempt: { from (ms), tl (the timeline from it, oldest first) } — the attempt, or the module's own
// leave after it (down to O0 / O1): what came before is the previous session's. An attempt of an earlier boot: this whole boot
function judged_from(a, L) {
	let from = (a.boot == L.boot) ? a.up_ms : 0;
	let tl = filter(L.timeline, (t) => t.mono_ms > from);
	for (let i = 0; i < length(tl); i++)
		if (tl[i].state <= 1) {
			from = tl[i].mono_ms - 1;
			tl = slice(tl, i);
			break;
		}
	return { from: from, tl: tl };
}

// the O5 sessions of tl that were ACCEPTED (held HELD_S with the OLT's OMCI in them), each { from, to (null: still on) }
function accepted_sessions(L, tl) {
	const out = [];
	for (let i = 0; i < length(tl); i++) {
		const t = tl[i];
		if (t.state != 5 || t.previous == 5)
			continue;
		const end = (i + 1 < length(tl)) ? tl[i + 1].mono_ms : null;
		const held = ((end ?? L.now_ms ?? t.mono_ms) - t.mono_ms) >= HELD_S * 1000;
		const omci = L.omci_s != null && L.omci_s * 1000 + 999 >= t.mono_ms && (end == null || L.omci_s * 1000 <= end + 999);
		if (held && omci)
			push(out, { from: t.mono_ms, to: end });
	}
	return out;
}

// every real rejection in (from, to] (ms), oldest first: the OLT turning our Password down, its LOID verdict, O7
function rejections(L, from, to, tl) {
	const out = [];
	for (let r in (L.rejections ?? []))
		if (r.mono_ms > from && r.pw_ms > from && (to == null || r.mono_ms <= to))
			push(out, r.mono_ms);
	if (L.loid_ms != null && L.loid_ms > from && (to == null || L.loid_ms <= to))
		push(out, L.loid_ms);
	for (let x in tl)
		if (x.state == 7 && (to == null || x.mono_ms <= to))
			push(out, x.mono_ms);
	sort(out, (a, b) => a - b);
	return out;
}

// one attempt's outcome: accepted | refused | pending | unknown (the rule's comment above)
function attempt_outcome(a, L) {
	if (a.outcome == 'accepted' || a.outcome == 'refused')
		return a.outcome;
	const late = attempt_age_s(a, L) >= COOLDOWN_S;
	if (type(a.boot) != 'string' || type(a.up_ms) != 'int' || L.timeline == null)
		return late ? 'unknown' : 'pending';
	const j = judged_from(a, L);
	const wend = j.from + COOLDOWN_S * 1000;
	if (length(filter(accepted_sessions(L, j.tl), (x) => x.from <= wend)))
		return 'accepted';
	if (!late)
		return 'pending';
	return length(rejections(L, j.from, wend, j.tl)) ? 'refused' : 'unknown';
}

// store every outcome now known on its record -> true when one was stored
function attempt_resolve(st, L) {
	let changed = false;
	for (let a in st.attempts) {
		if (a.outcome == 'accepted' || a.outcome == 'refused')
			continue;
		const o = attempt_outcome(a, L);
		if (o == 'accepted' || o == 'refused') {
			a.outcome = o;
			a.outcome_s = time();
			changed = true;
		}
	}
	return changed;
}

// the last 24 h by outcome; accepted counts the pending and the unknown ones too (an attempt counts as accepted until the OLT
// rejects it)
function attempt_counts(st, L) {
	const now = time();
	const c = { n: 0, accepted: 0, refused: 0, pending: 0, unknown: 0 };
	for (let a in st.attempts) {
		if (!in_window(a.time_s, now))
			continue;
		c.n++;
		c[attempt_outcome(a, L)]++;
	}
	return c;
}

// seconds the next automated attempt still waits (0 = none): the newest attempt's outcome not known as accepted, younger than
// COOLDOWN_S — unless this attempt takes back that refused change (undo_of = its id)
function cooldown_left(st, L, undo_of) {
	const now = time();
	let last = null;
	for (let a in st.attempts)
		if (in_window(a.time_s, now))
			last = a;
	if (last == null)
		return 0;
	const o = attempt_outcome(last, L);
	if (o == 'accepted' || (o == 'refused' && undo_of != null && last.id == undo_of))
		return 0;
	return max(0, COOLDOWN_S - attempt_age_s(last, L));
}

// MAY THIS RE-REGISTRATION GO AHEAD NOW. o: { what: 'apply' | 'undo', automated, undo_of, ack }. The outcomes now known are stored
// (and saved: every caller holds the shared lock). -> { n, accepted, refused, pending, unknown (the counts before this one),
// limit: null | 'accepted' | 'refused' | 'cooldown' (what needs the acknowledgement; null when o.ack passed it), retry_in_s (the
// cool-down's seconds left, else null), warning }. An undo is never held back by a count, only by the cool-down
function attempt_gate(P, st, o) {
	const L = line_record(P);
	if (attempt_resolve(st, L))
		state_save(P, st);
	const c = attempt_counts(st, L);
	const acc = c.accepted + c.pending + c.unknown, ref = c.refused;
	let limit = null;
	if (o.what != 'undo' && ref + 1 >= REFUSED_ACK)
		limit = 'refused';
	else if (o.what != 'undo' && acc + 1 >= ACCEPTED_ACK)
		limit = 'accepted';
	const cd = o.automated ? cooldown_left(st, L, o.undo_of) : 0;
	if (limit == null && cd > 0)
		limit = 'cooldown';
	let warning = (ref + 1 >= REFUSED_WARN) ?
		sprintf('the OLT refused %d re-registration%s of this module in the last 24 hours; some operators block a line after %d refused attempts',
			ref, (ref == 1) ? '' : 's', REFUSED_ACK) : null;
	if (limit != null && o.ack) {
		warning = (warning ? warning + '; ' : '') + ((limit == 'cooldown') ?
			'acknowledged: the OLT had not finished with the previous re-registration' :
			sprintf('acknowledged past the limit (%d accepted, %d refused in 24 hours)', acc, ref));
		limit = null;
	}
	return { n: c.n, accepted: c.accepted, refused: c.refused, pending: c.pending, unknown: c.unknown, limit: limit,
		retry_in_s: (cd > 0) ? cd : null, warning: warning };
}

function attempt_record(P, id, what, by) {
	const up = D.read_uptime(P);
	const r = { time_s: time(), id: id, what: what, up_ms: (up == null) ? null : int(up * 1000), boot: boot_now(P) };
	if (by == 'assistant' || by == 'agent')
		r.by = by;
	return r;
}

// an apply (or an action) that re-registers: pushed on st.attempts when the OLT sees it (true), else rec.apply_uncounted = true
function attempt_apply(P, st, id, rec, by) {
	if (olt_sees(line_state(P))) {
		push(st.attempts, attempt_record(P, id, 'apply', by));
		return true;
	}
	if (rec)
		rec.apply_uncounted = true;
	return false;
}

// the undo of such a change: counted when the OLT sees it, after the apply it did not see (true = something was counted)
function attempt_undo(P, st, id, rec, by) {
	if (!olt_sees(line_state(P)))
		return false;
	if (rec && rec.apply_uncounted) {
		push(st.attempts, attempt_record(P, id, 'apply', by));
		rec.apply_uncounted = false;
	}
	push(st.attempts, attempt_record(P, id, 'undo', by));
	return true;
}

function attempt_mark(st, id, outcome) {
	for (let i = length(st.attempts) - 1; i >= 0; i--) {
		const a = st.attempts[i];
		if (a.id != id)
			continue;
		if (a.outcome == 'accepted' || a.outcome == 'refused')
			return false;
		a.outcome = outcome;
		a.outcome_s = time();
		return true;
	}
	return false;
}

function attempt_rejections(P, st, id) {
	const L = line_record(P);
	for (let i = length(st.attempts) - 1; i >= 0; i--) {
		const a = st.attempts[i];
		if (a.id != id || a.what != 'apply')
			continue;
		if (type(a.up_ms) != 'int' || L.timeline == null)
			return 0;
		const j = judged_from(a, L);
		let from = j.from;
		for (let x in accepted_sessions(L, j.tl))
			from = max(from, x.to ?? (L.now_ms ?? x.from));
		return length(rejections(L, from, null, filter(j.tl, (t) => t.mono_ms > from)));
	}
	return 0;
}

// the attempt list as a report carries it (omci_assist --json `attempts`, the logger's assist.json): every attempt of the last
// 24 h, oldest first, with its outcome judged now (read only: nothing stored)
function attempt_list(P) {
	const st = D.read_state(P);
	const L = line_record(P);
	const now = time();
	return map(filter(st.attempts, (a) => in_window(a.time_s, now)), (a) => ({ time_s: a.time_s, age_s: attempt_age_s(a, L),
		by: (a.by == 'assistant' || a.by == 'agent') ? a.by : (substr('' + a.id, 0, 6) == 'agent:') ? 'agent' : 'assistant', id: a.id, what: a.what ?? 'apply',
		outcome: attempt_outcome(a, L) }));
}

// ---------------------------------------------------------------------------------------------- uci
function uci_cursor(P) {
	// a private delta directory: only OUR changes are committed, never a change someone left uncommitted in /tmp/.uci
	const dd = fs.mkdtemp(P.tmp + '/omci_assist_uci.XXXXXX');
	return { c: uci.cursor(P.uci_dir, dd), dd: dd };
}

function uci_done(cu) {
	for (let e in (fs.lsdir(cu.dd) ?? []))
		fs.unlink(cu.dd + '/' + e);
	fs.rmdir(cu.dd);
}

function uci_get(c, cfg, sec, opt) {
	const v = c.get(cfg, sec, opt);
	return (type(v) == 'array') ? join(' ', v) : v;
}

// the typed (text) password in the notation the unit already stores it in (gpon.onu.ploam_password_fmt): hex = the same 10
// bytes as 20 hex digits (the text padded with 0x00) — so an ask never changes the notation option, and undo puts back
// exactly the value it replaced
function ploam_in_notation(P, v) {
	const cu = uci_cursor(P);
	const f = uci_get(cu.c, 'gpon', 'onu', 'ploam_password_fmt');
	uci_done(cu);
	if (f != 'hex')
		return v;
	let h = '';
	for (let i = 0; i < 10; i++)
		h += sprintf('%02x', i < length(v) ? ord(v, i) : 0);
	return h;
}

// set every [cfg, sec, opt, value] (null = delete), commit each package, then the config.change event per package
function uci_write(P, changes) {
	const cu = uci_cursor(P);
	const pkgs = {};
	let ok = true;
	for (let ch in changes) {
		if (ch[3] == null)
			cu.c.delete(ch[0], ch[1], ch[2]);
		else if (!cu.c.set(ch[0], ch[1], ch[2], ch[3]))
			ok = false;
		pkgs[ch[0]] = true;
	}
	for (let p in keys(pkgs))
		if (!cu.c.commit(p))
			ok = false;
	uci_done(cu);
	if (!ok)
		return { ok: false, error: 'a uci set or commit failed' };
	let ev = 0;
	for (let p in sort(keys(pkgs)))
		if (bus_call(P, 'service', 'event', { type: 'config.change', data: { package: p } }).status == 0)
			ev++;
	return { ok: true, announced: ev == length(keys(pkgs)) };
}

// true when every [cfg, sec, opt, value] already holds that value (a value equal to the stored one is no change)
function unchanged(P, pairs) {
	const cu = uci_cursor(P);
	let same = true;
	for (let p in pairs)
		if (uci_get(cu.c, p[0], p[1], p[2]) !== p[3])
			same = false;
	uci_done(cu);
	return same;
}

// the typed values of an ask (opts.values) against an applied ask's record: at least one, each an option the record set,
// valid, and (in the unit's notation) equal to the value the unit holds now
function same_values(P, rec, vals) {
	const mine = {};
	for (let c in (rec.uci ?? []))
		mine[c[2]] = c;
	const pairs = [], typed = [];
	for (let k, v in (vals ?? {})) {
		if (v == null || v === '')
			continue;
		if (!mine[k] || type(v) != 'string')
			return false;
		push(typed, [ k, v ]);
		push(pairs, [ mine[k][0], mine[k][1], k, (k == 'ploam_password') ? ploam_in_notation(P, v) : v ]);
	}
	return length(pairs) > 0 && ask_refusal(P, typed) == null && unchanged(P, pairs);
}

// ---------------------------------------------------------------------------------------------- apply / undo
// the assistant's attempt-limit text (the owner reads it on the Connection page or the command line; the agent API words its own
// for an AI reader, agent.uc's door table): what the gate found, then how to go on
function attempt_refusal_text(g) {
	if (g.limit == 'cooldown')
		return sprintf('the OLT has not finished with the previous re-registration (its outcome is not known yet): wait %d s, or ' +
			'confirm with --i-understand', g.retry_in_s);
	if (g.limit == 'refused')
		return sprintf('the OLT refused %d re-registrations of this module in the last 24 hours; some operators block a line after ' +
			'%d refused attempts. Confirm with --i-understand', g.refused, REFUSED_ACK);
	return sprintf('the module re-registered %d times in the last 24 hours without the OLT rejecting it; %d are free, more look ' +
		'like a module that keeps re-registering. Confirm with --i-understand', g.accepted + g.pending + g.unknown, ACCEPTED_ACK - 1);
}

function refuse(id, code, error, extra) {
	const r = { ok: false, id: id, code: code, error: error };
	for (let k in (extra ?? {})) r[k] = extra[k];
	return r;
}

function find(doc, id) {
	for (let f in doc.findings)
		if (f.id == id)
			return f;
	return null;
}

function apply_uci(P, st, id, f, fix, pairs, opts) {
	const cu = uci_cursor(P);
	const changes = [];
	for (let p in pairs)
		push(changes, [ p[0], p[1], p[2], uci_get(cu.c, p[0], p[1], p[2]), p[3] ]);
	uci_done(cu);
	const rec = { code: f.code, kind: fix.kind, tier: fix.tier, time_s: time(), mode: 'apply', uci: changes,
		effect: fix.effect ?? 'live', up_s: up_now(P) };
	if (fix.counts_attempts === false)
		rec.counts_attempts = false;
	if (opts.apply_uncounted)
		rec.apply_uncounted = true;                 // (the attempt rule: the OLT did not see this apply; its undo counts it)
	// the record (with the previous values) is on disk BEFORE the first write: a crash leaves an undoable state
	st.fixes[id] = rec;
	if (!state_save(P, st))
		return refuse(id, 'write-failed', 'cannot write ' + P.state);
	const w = uci_write(P, map(changes, (c) => [ c[0], c[1], c[2], c[4] ]));
	if (!w.ok) {
		// back to what was there before this apply
		uci_write(P, map(changes, (c) => [ c[0], c[1], c[2], c[3] ]));
		delete st.fixes[id];
		state_save(P, st);
		return refuse(id, 'write-failed', 'cannot write /etc/config/' + changes[0][0]);
	}
	logline(P, sprintf('fix %s applied: %s', id, join(', ', map(changes, (c) => sprintf('%s.%s.%s', c[0], c[1], c[2])))));
	return { ok: true, id: id, code: 'applied', mode: 'apply', announced: w.announced, effect: rec.effect,
		changes: map(changes, (c) => ({ option: sprintf('%s.%s.%s', c[0], c[1], c[2]), from: shown(c[2], c[3]), to: shown(c[2], c[4]) })) };
}

function identity_options(P) {
	const K = D.read_keys(P);
	if (!K)
		return null;
	const out = {};
	for (let k in K.order)
		if (K.rows[k].flags.olt)
			out[k] = true;
	return out;
}

// the refusal's words when the journal is not installed (no-trials): an owner reads them on the Connection page and in
// omci_assist's answer — no package or mechanism name
const NO_TRIALS = 'this firmware has no trial mechanism';

// the journal's write verb as a child (the C applet's knobs: OMNG_AGENT_LIB its directory, OMNG_AGENT_UCODE its interpreter) ->
// its one-line answer | null (it is not installed: the package omci-utils-ng-assist ships it with this file)
function journal(P, args) {
	const prog = (getenv('OMNG_AGENT_LIB') ?? '/usr/share/omci-ng/agent') + '/agent.uc';
	if (!fs.stat(prog))
		return null;
	const env = 'OMCI_ASSIST_LIB=' + D.shellquote(DIR) + (P.root ? ' OMNG_AGENT_ROOT=' + D.shellquote(P.root) +
		' OMNG_PROFILE_ROOT=' + D.shellquote(P.root) : '');
	const r = sh(sprintf('env %s %s %s %s --json', env, D.shellquote(getenv('OMNG_AGENT_UCODE') ?? '/usr/bin/ucode'),
		D.shellquote(prog), join(' ', map(args, (a) => D.shellquote(a)))), 120);
	let d = null;
	try { d = json(trim(r.out)); } catch (e) { d = null; }
	return (type(d) == 'object') ? d : { ok: false, code: 'trial-failed', error: sprintf('the trial gave no answer (exit %d)', r.rc) };
}

// the journal's refusal as this file's result (the page reads `code`; every one carries the journal's own reason)
const JOURNAL_CODES = { 'experiment-open': true, 'attempt-limit': true, 'busy': true };
function journal_refusal(id, j) {
	const extra = {};
	for (let k in [ 'attempts_24h', 'limit', 'retry_in_s' ])
		if (j[k] != null) extra[k] = j[k];
	return refuse(id, JOURNAL_CODES[j.code] ? j.code : 'trial-failed',
		(type(j.error) == 'string' && j.error != '') ? j.error : 'the trial did not start', extra);
}

// what a change of the journal's changed, as this file's answers name it: an option or a U-Boot variable by its name alone,
// anything else (profile:NAME) by the journal's whole target
function changed(c) {
	return replace('' + c.target, /^(uci|env):/, '');
}

// an identity fix's ONE write, on trial — kept if the line holds; a fix with keep_if_held false (the link to the router: the
// option table's judge `host`) only by the owner's Keep, made over the new link, else reverted at its deadline
function apply_trial(P, id, f, fix, pairs, warning) {
	const words = map(pairs, (p) => sprintf('uci:%s.%s.%s=%s', p[0], p[1], p[2], p[3] ?? ''));   // ('' = the option removed)
	const keep = (fix.keep_if_held === false) ? [] : [ '--keep-if-held' ];
	// (--i-understand: the attempt rule passed in apply_locked a moment ago — with the owner's confirmation where it asked for one)
	const j = journal(P, [ 'try', ...words, ...keep, '--note', D.trial_note(id, f.code), '--i-understand' ]);
	if (!j)
		return refuse(id, 'no-trials', NO_TRIALS + ': nothing was changed');
	if (j.ok !== true)
		return journal_refusal(id, j);
	const changes = map(j.changes ?? [], (c) => ({ option: changed(c), from: c.from, to: c.to }));
	if (j.code == 'unchanged')
		return { ok: true, id: id, code: 'unchanged', mode: 'trial', effect: null, changes: [], tier: fix.tier,
			attempts_24h: j.attempts_24h ?? 0 };
	logline(P, sprintf('fix %s on trial as %s: %s', id, j.id, join(', ', map(changes, (c) => c.option))));
	const res = { ok: true, id: id, code: 'applied', mode: 'trial', experiment: j.id, revert_in_s: j.trial?.revert_in_s ?? null,
		effect: fix.effect ?? 'live', changes: changes, tier: fix.tier, attempts_24h: j.attempts_24h ?? 0 };
	if (warning ?? j.warning)
		res.warning = warning ?? j.warning;
	return res;
}

// the undo of an identity fix on trial: the journal's revert of it — the owner's own action, counted and never held back, as this
// file's undo always was (--i-understand: the journal's cool-down holds an automated revert, never the owner's)
function undo_trial(P, id, t, opts) {
	const j = journal(P, [ 'revert', t.experiment, ...(opts.force ? [ '--force' ] : []), '--i-understand' ]);
	if (!j)
		return refuse(id, 'no-trials', NO_TRIALS);
	if (j.ok !== true)
		return journal_refusal(id, j);
	logline(P, sprintf('fix %s undone: the trial %s reverted', id, t.experiment));
	return { ok: true, id: id, code: 'undone', experiment: t.experiment,
		changes: map(j.restored ?? [], (c) => ({ option: changed(c), from: c.from, to: c.to })),
		kept: map(j.kept ?? [], (c) => ({ option: changed(c), why: c.why })) };
}

// the owner's Keep or Undo of a trial (the pages' trial bar, the ONT Profile page's "Keep this profile"): the journal's confirm or
// revert of experiment id, as the person — what `omng agent confirm|revert ID` does, run here as the module's own child, so the
// agent API's switch is not asked (it gates the API's callers, never the owner). Everything else is the journal's own: its lock,
// the id it must name, and for an Undo the OLT would see, its cool-down (no --i-understand: a refusal, attempt-limit, carries
// its own words). verb: confirm | revert, id: E<number> -> the journal's answer ({ ok, code, id, error?, rc, … })
function trial_end(verb, id, opts) {
	opts = opts ?? {};
	bus_use(opts);
	if ((verb != 'confirm' && verb != 'revert') || type(id) != 'string' || !match(id, /^E[0-9]{1,6}$/))
		return { ...refuse(null, 'usage', 'confirm or revert, and an experiment id (E and a number)'), rc: 2 };
	const j = journal(D.paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? ''), [ verb, id ]);
	return j ?? { ...refuse(id, 'no-trials', NO_TRIALS), rc: 6 };
}

function apply_locked(P, id, opts) {
	bus_use(opts);
	const st = D.read_state(P);
	const rec = st.fixes[id];
	// an applied ask fix given again exactly the values the unit holds is no change (a success); other values
	// still need an undo first
	if (rec && rec.kind == 'ask' && same_values(P, rec, opts.values))
		return { ok: true, id: id, code: 'unchanged', mode: 'apply', effect: null, changes: [], tier: rec.tier,
			attempts_24h: attempts_24h(st) };
	if (rec)
		return refuse(id, 'already-applied', 'this fix is already applied; undo it first');
	const tr = D.trial_of(P);
	if (tr && tr.id == id)
		return refuse(id, 'already-applied', sprintf('this fix is on trial (%s); undo it first', tr.experiment));
	const doc = opts.doc ?? D.run({ root: P.root, service_map: opts.service_map, trace: opts.trace, no_trace: opts.no_trace });
	const f = find(doc, id);
	if (!f)
		return refuse(id, 'unknown-id', 'no current finding has this id');
	const fix = f.fix;
	if (fix.kind == 'none')
		return refuse(id, 'no-fix', 'this finding has no fix to apply');
	let pairs = null, warning = null;
	if (fix.kind == 'ask') {
		pairs = [];
		const typed = [];
		const vals = opts.values ?? {};
		const optional = {};
		for (let k in (fix.optional ?? [])) optional[k] = true;
		for (let k in fix.ask) {
			const v = vals[k];
			if ((v == null || v === '') && optional[k])
				continue;                           // an optional field left empty: not changed
			if (type(v) != 'string' || v == '')
				return refuse(id, 'needs-values', sprintf('this fix needs a value for %s', k), { ask: fix.ask });
			push(typed, [ k, v ]);
			push(pairs, [ 'gpon', 'onu', k, (k == 'ploam_password') ? ploam_in_notation(P, v) : v ]);
		}
		// every typed value through THE option validator, in one batch (the first refused one, in the ask's order, is named)
		const bad = length(typed) ? ask_refusal(P, typed) : null;
		if (bad)
			return bad.option ? refuse(id, 'bad-value', bad.error, { option: bad.option }) : refuse(id, 'internal', bad.error);
		if (length(pairs) && unchanged(P, pairs))
			return { ok: true, id: id, code: 'unchanged', mode: 'apply', effect: null, changes: [], tier: fix.tier,
				attempts_24h: attempts_24h(st) };
	}
	else if (fix.kind == 'uci') {
		pairs = fix.uci;
		if (!length(pairs))
			return refuse(id, 'no-fix', 'nothing to change');
	}
	else
		return refuse(id, 'bad-fix', 'unknown fix kind ' + fix.kind);
	// whether the fix writes an identity value (the journal's trial, below) — read before anything is judged or written
	const idn = identity_options(P);
	if (idn == null)
		return refuse(id, 'keys-unreadable', 'the option table could not be read, so this change cannot be judged: nothing was changed');
	const ident = fix.trial === true || length(filter(pairs, (p) => idn[p[0] + '.' + p[1] + '.' + p[2]])) > 0;
	// tier 2: identity / re-ranging. Every apply is an attempt the provider sees — unless the fix says nothing reaches the
	// provider (counts_attempts false: reg.power_stepping)
	const rereg = fix.tier == 2 && fix.counts_attempts !== false;
	// (the attempt rule above: counted only where the OLT sees it — then the gate applies; an assistant fix is AUTOMATED: the
	// cool-down holds it too)
	const counted = rereg && olt_sees(line_state(P));
	if (counted) {
		const g = attempt_gate(P, st, { what: 'apply', automated: true, undo_of: null, ack: !!opts.i_understand });
		if (g.limit)
			return refuse(id, 'attempt-limit', attempt_refusal_text(g), { attempts_24h: g.n, limit: g.limit, retry_in_s: g.retry_in_s });
		warning = g.warning;
	}
	// an identity value: the journal's trial, after the lock is given back (the journal takes the same lock). The attempt rule
	// was judged here, in the assistant's words (the journal's refusal is worded for an AI agent); the journal records the
	// attempt itself
	if (ident)
		return { trial: { f: f, fix: fix, pairs: pairs, warning: warning } };
	const mark = {};
	const pushed = rereg && attempt_apply(P, st, id, mark);
	const res = apply_uci(P, st, id, f, fix, pairs, { ...opts, apply_uncounted: !!mark.apply_uncounted });
	if (!res.ok && pushed) {
		// nothing reached the provider: the attempt is taken back
		const s2 = D.read_state(P);
		s2.attempts = filter(s2.attempts, (a) => !(a.id == id && a.what == 'apply' && a.time_s == st.attempts[length(st.attempts) - 1].time_s));
		state_save(P, s2);
	}
	res.tier = fix.tier;
	res.attempts_24h = attempts_24h(D.read_state(P));
	if (warning && res.ok)
		res.warning = warning;
	return res;
}

function undo_locked(P, id, opts) {
	bus_use(opts);
	const st = D.read_state(P);
	const rec = st.fixes[id];
	if (!rec) {
		const tr = D.trial_of(P);
		return (tr && tr.id == id) ? { trial: tr } : refuse(id, 'not-applied', 'this fix is not applied');
	}
	let warning = null;
	if (rec.tier == 2 && rec.counts_attempts !== false && olt_sees(line_state(P))) {
		// the owner's own undo: counted, never held back (no cool-down: automated: false); its warning is the gate's
		warning = attempt_gate(P, st, { what: 'undo', automated: false, undo_of: id, ack: false }).warning;
		attempt_undo(P, st, id, rec);
	}
	const cu = uci_cursor(P);
	const changed = [];
	for (let c in rec.uci)
		if (uci_get(cu.c, c[0], c[1], c[2]) != c[4])
			push(changed, sprintf('%s.%s.%s', c[0], c[1], c[2]));
	uci_done(cu);
	if (length(changed) && !opts.force)
		return refuse(id, 'changed-since', sprintf('changed since the fix was applied: %s (use --force to restore anyway)', join(', ', changed)),
			{ options: changed });
	const w = uci_write(P, map(rec.uci, (c) => [ c[0], c[1], c[2], c[3] ]));
	if (!w.ok)
		return refuse(id, 'write-failed', 'cannot write /etc/config/' + rec.uci[0][0]);
	delete st.fixes[id];
	state_save(P, st);
	logline(P, sprintf('fix %s undone: %s', id, join(', ', map(rec.uci, (c) => sprintf('%s.%s.%s', c[0], c[1], c[2])))));
	return { ok: true, id: id, code: 'undone', announced: w.announced, effect: rec.effect, warning: warning,
		changes: map(rec.uci, (c) => ({ option: sprintf('%s.%s.%s', c[0], c[1], c[2]), from: shown(c[2], c[4]), to: shown(c[2], c[3]) })) };
}

function auto_line(inp) {
	const om = D.live(inp, 'omcid');
	const o = D.olt_of(inp);
	const pd = (inp.persona && inp.persona.alive) ? inp.persona.s : null;
	const v = D.in_force(inp, 'vendor_id');
	const ev = D.live(inp, 'events');
	const ps = ev ? ev.s.ploam_state : null;
	return { omcc: om ? D.omcc_presented(om) : null,
		olt: o.known ? o.vendor_id : (om ? D.dig(om.s, 'td_unit', 'olt_vendor') : null),
		vendor: (type(v) == 'object' && type(v.value) == 'string') ? v.value : (om ? D.dig(om.s, 'identity', 'vendor_id') : null),
		persona: (type(pd) == 'object' && type(pd.name) == 'string') ? pd.name : null,
		ploam: (type(ps) == 'object') ? ps.current : null,
		since_ms: (type(ps) == 'object' && type(ps.since_ms) == 'int') ? ps.since_ms : null };
}

const LEARN_OPTS = [ 'omcc_learned', 'omcc_learned_for', 'omcc_learned_was' ];
function learned_stored(P) {
	const cu = uci_cursor(P);
	const v = uci_get(cu.c, 'gpon', 'onu', 'omcc_learned');
	uci_done(cu);
	return v;
}

// the learned version given back through the journal: a permanent change removing the module's own options (the owner's are
// never touched: there is nothing of his to restore)
function auto_give_back(P, rec, why) {
	const j = journal(P, [ 'try', ...map(LEARN_OPTS, (o) => sprintf('uci:gpon.onu.%s=', o)), '--permanent', '--note',
		D.trial_note(D.AUTO_ID, D.AUTO_CODE), '--i-understand' ]);
	if (!j)
		return refuse(D.AUTO_ID, 'no-trials', NO_TRIALS);
	if (j.ok !== true)
		return journal_refusal(D.AUTO_ID, j);
	logline(P, sprintf('the module gave back its OMCC version %s (%s)', rec.to, why));
	return { ok: true, id: D.AUTO_ID, code: 'undone', changes: map(j.changes ?? [], (c) => ({ option: changed(c), from: c.from, to: c.to })) };
}

function auto_save(P, code, rec) {
	const st = D.read_state(P);
	st.auto[code] = rec;
	return state_save(P, st);
}

// the owner's Undo of the module's own choice: the journal's revert while its trial runs, else the learned options removed by the
// journal; the record says `undone` (never tried again for this line state)
function auto_undo(P, opts) {
	const st = D.read_state(P), rec = st.auto[D.AUTO_CODE];
	if (!rec || (rec.outcome != 'trial' && rec.outcome != 'kept') || learned_stored(P) == null)
		return refuse(D.AUTO_ID, 'not-applied', 'the module has not changed this setting by itself');
	const t = D.trial_of(P);
	const r = (t && t.experiment == rec.experiment) ? undo_trial(P, D.AUTO_ID, t, opts) : auto_give_back(P, rec, 'the owner\'s Undo');
	if (r.ok && lock(P)) {
		const s2 = D.read_state(P);
		if (s2.auto[D.AUTO_CODE]) {
			s2.auto[D.AUTO_CODE].outcome = 'undone';
			s2.auto[D.AUTO_CODE].why = 'the owner\'s Undo';
			s2.auto[D.AUTO_CODE].given_s = time();
			state_save(P, s2);
		}
		unlock(P);
	}
	return r;
}

function apply(id, opts) {
	opts = opts ?? {};
	bus_use(opts);
	const P = D.paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? '');
	if (type(id) != 'string' || !match(id, /^[a-z0-9_.-]{1,44}$/))
		return refuse(id, 'bad-id', 'not a finding id');
	if (!lock(P))
		return refuse(id, 'busy', 'another assistant action is running');
	let res = null;
	try {
		res = apply_locked(P, id, opts);
	} catch (e) {
		res = refuse(id, 'internal', 'the assistant failed: ' + e.message);
	}
	unlock(P);
	if (res && res.trial)
		try {
			res = apply_trial(P, id, res.trial.f, res.trial.fix, res.trial.pairs, res.trial.warning);
		} catch (e) {
			res = refuse(id, 'internal', 'the assistant failed: ' + e.message);
		}
	return res;
}

function undo(id, opts) {
	opts = opts ?? {};
	bus_use(opts);
	const P = D.paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? '');
	if (type(id) != 'string' || !match(id, /^[a-z0-9_.-]{1,44}$/))
		return refuse(id, 'bad-id', 'not a finding id');
	const ar = D.read_state(P).auto[D.AUTO_CODE];
	if (id == D.AUTO_ID || (id == D.AUTO_CODE && D.trial_of(P)?.id != D.AUTO_CODE && ar && (ar.outcome == 'trial' || ar.outcome == 'kept')))
		return auto_undo(P, opts);
	if (!lock(P))
		return refuse(id, 'busy', 'another assistant action is running');
	let res = null;
	try {
		res = undo_locked(P, id, opts);
	} catch (e) {
		res = refuse(id, 'internal', 'the assistant failed: ' + e.message);
	}
	unlock(P);
	if (res && res.trial)
		try {
			res = undo_trial(P, id, res.trial, opts);
		} catch (e) {
			res = refuse(id, 'internal', 'the assistant failed: ' + e.message);
		}
	return res;
}


const AUTO_HOLD_S = HELD_S;            // "in O5 and holding": O5 for the attempt rule's minute
const AUTO_SPENT = { reverted: true, failed: true, undone: true };   // (dropped: another line state — its return may try again)

function auto(opts) {
	opts = opts ?? {};
	bus_use(opts);
	const P = D.paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? '');
	const inp = opts.inp ?? D.collect({ root: P.root, service_map: opts.service_map, trace: opts.trace, no_trace: opts.no_trace });
	const doc = opts.doc ?? D.diagnose(inp);
	const code = D.AUTO_CODE, boot = boot_now(P), up = D.read_uptime(P);
	const now_ms = (up == null) ? null : int(up * 1000);
	const L = auto_line(inp);
	if (!lock(P))
		return refuse(D.AUTO_ID, 'busy', 'another assistant action is running');
	let give = null, fire = null, res = { ok: true, id: D.AUTO_ID, code: 'nothing', why: 'no repair applies' };
	try {
		const st = D.read_state(P);
		let rec = st.auto[code] ?? null;
		const stored = learned_stored(P);
		const was = rec ? rec.outcome : null;
		// 1. an earlier record: the trial's end (the learned option kept or undone by the journal)
		if (rec && rec.outcome == 'trial') {
			const t = D.trial_of(P);
			if (!(t && t.experiment == rec.experiment))
				rec.outcome = (stored === rec.to) ? 'kept' : 'reverted';
		}
		if (rec && rec.outcome == 'kept' && stored !== rec.to) {
			rec.outcome = 'undone';                 // (removed since by other means: the owner's Undo through the journal)
			rec.why = 'the learned version is gone';
		}
		// 2. the expiries of the module's kept choice
		if (rec && rec.outcome == 'kept') {
			const dl = D.deact_loop(inp);
			const since = (rec.boot == boot) ? (rec.up_ms ?? 0) : 0;
			if (L.olt != null && rec.olt != null && L.olt != rec.olt)
				give = [ 'dropped', 'the OLT is another maker\'s' ];
			else if ((L.vendor != null && rec.vendor != null && L.vendor != rec.vendor) ||
			         (L.persona != null && rec.persona != null && L.persona != rec.persona))
				give = [ 'dropped', 'the identity changed' ];
			else if (L.omcc == int(rec.to) && dl && dl.deactivations >= D.FLAP_MIN && type(dl.first_ms) == 'int' && dl.first_ms > since)
				give = [ 'failed', sprintf('the OLT kept switching the module off at version %s too', rec.to) ];
			if (give) {
				rec.outcome = give[0];
				rec.why = give[1];
				rec.given_s = time();
			}
		}
		if (rec && rec.outcome != was) {
			st.auto[code] = rec;
			state_save(P, st);
		}
		// 3. the repair
		const f = filter(doc.findings ?? [], (x) => x.code == code)[0] ?? null;
		let no = null;
		if (give)
			no = null;
		else if (!f)
			no = 'no deactivation loop of this kind on the line';
		else if (f.applied)
			no = 'the finding\'s fix is applied already';
		else if (D.omcc_owner(inp))
			no = 'the OMCC version in force is the owner\'s own: the finding keeps offering it';
		else if (L.ploam == 5 && L.since_ms != null && now_ms != null && now_ms - L.since_ms >= AUTO_HOLD_S * 1000)
			no = 'the line is in O5 and holding';
		else if (rec && AUTO_SPENT[rec.outcome] && rec.olt == L.olt && rec.vendor == L.vendor && rec.persona == L.persona &&
		         rec.was == L.omcc)
			no = sprintf('the module tried it on this line before (%s)', rec.outcome);
		else if (rec && rec.tried_boot == boot)
			no = 'the module tried once in this boot already';
		if (!give && f && no == null) {
			rec = { key: D.LEARN_KEY, to: '' + f.fix.uci[0][3], was: L.omcc, olt: L.olt, vendor: L.vendor,
				persona: L.persona, boot: boot, up_ms: now_ms, time_s: time(), experiment: null, outcome: 'pending',
				why: sprintf('the OLT kept switching the module off at version %d', L.omcc), deactivations: f.facts.deactivations };
			st.auto[code] = rec;
			if (!state_save(P, st))
				res = refuse(D.AUTO_ID, 'write-failed', 'cannot write ' + P.state);
			else
				fire = { f: f, rec: rec };
		}
		else if (!give)
			res.why = no ?? res.why;
	} catch (e) {
		res = refuse(D.AUTO_ID, 'internal', 'the assistant failed: ' + e.message);
	}
	unlock(P);
	if (give) {
		const st2 = D.read_state(P), rec = st2.auto[code];
		const g = auto_give_back(P, rec, rec.why);
		logline(P, sprintf('auto: OMCC %s given back: %s', rec.to, rec.why));
		return { ok: g.ok, id: D.AUTO_ID, code: g.ok ? 'expired' : g.code, why: rec.why, error: g.ok ? null : g.error, record: rec };
	}
	if (!fire)
		return res;
	// the click's own path (no acknowledgement: the attempt rule and its cool-down hold an automated try) — of the module's OWN fix:
	// the finding's words, its own id, the learned options (an option the table flags `olt`: the journal's trial)
	const rec = fire.rec;
	const own = { ...fire.f, id: D.AUTO_ID, applied: false,
		fix: { ...fire.f.fix, uci: [ [ 'gpon', 'onu', 'omcc_learned', rec.to ], [ 'gpon', 'onu', 'omcc_learned_for', rec.persona ?? '-' ],
			[ 'gpon', 'onu', 'omcc_learned_was', '' + rec.was ] ] } };
	const a = apply(D.AUTO_ID, { root: P.root, doc: { findings: [ own ] }, ubus: opts.ubus });
	if (a.ok && a.code == 'applied') {
		rec.outcome = 'trial';
		rec.experiment = a.experiment ?? null;
		rec.tried_boot = boot;
	}
	else {
		rec.outcome = 'not-started';
		rec.why = sprintf('%s: %s', a.code, a.error ?? 'nothing was changed');
	}
	if (lock(P)) {
		auto_save(P, code, rec);
		unlock(P);
	}
	logline(P, sprintf('auto: %s — OMCC %s learned for the OLT\'s deactivation loop at %s: %s', D.AUTO_ID, rec.to, '' + rec.was, a.code));
	return { ok: a.ok && a.code == 'applied', id: D.AUTO_ID, code: (a.ok && a.code == 'applied') ? 'tried' : 'refused',
		why: rec.why, error: (a.ok && a.code == 'applied') ? null : (a.error ?? a.code), record: rec, apply: a };
}


const RESCUE_CODE = 'rescue.setting';
function rescue_id(key) {
	return 'rescue.' + replace(split(key, '.')[2] ?? '', /[^a-z0-9_]/g, '_');
}

// opts: { root, doc (a diagnosis to reuse: rpcd's cached assist.json), read_json, … } -> { stuck, settings } | { error }
function rescue_get(opts) {
	opts = opts ?? {};
	bus_use(opts);
	let doc = opts.doc, inp = null;
	if (type(doc) == 'object' && type(doc.findings) == 'array')
		inp = D.rescue_inputs(opts);
	else {
		inp = D.collect(opts);
		doc = D.diagnose(inp);
	}
	if (!inp.keys)
		return { error: 'keys-unreadable', stuck: D.rescue_stuck(doc.stages), settings: [] };
	return { stuck: D.rescue_stuck(doc.stages), settings: D.rescue_list(inp, doc.findings) };
}

// the list's row of key (as rescue_get lists it now) + the diagnosis it was read with -> { row, doc } | { error }. opts.doc: a
// diagnosis to read it with (as apply() takes one: rpcd's, a test's), else one is run now
function rescue_row(key, opts) {
	const given = type(opts.doc) == 'object' && type(opts.doc.findings) == 'array';
	// an IOP bit's row reads only the light inputs (D.rescue_list: no finding proposes one) and its callers use only the row:
	// no diagnosis is run for it
	const iop = substr(key, 0, 4) == 'iop:';
	const inp = (given || iop) ? D.rescue_inputs(opts) : D.collect(opts);
	const doc = given ? opts.doc : iop ? { findings: [] } : D.diagnose(inp);
	if (!inp.keys)
		return { error: refuse(null, 'keys-unreadable', 'the option table could not be read: nothing was changed') };
	for (let r in D.rescue_list(inp, doc.findings))
		if (r.key == key)
			return { row: r, doc: doc, inp: inp };
	return { error: refuse(null, 'unknown-setting', 'not a last-resort setting the module lists now') };
}

// a value as the setting's control takes it -> the stored text ('' = the default: the option removed) | null (refused)
function rescue_text(row, value) {
	if (value == null || value === '')
		return '';
	if (row.control.type == 'flag')
		return (value === true || value === 1 || value === '1') ? '1' : (value === false || value === 0 || value === '0') ? '0' : null;
	if (type(value) == 'int')
		return '' + value;
	return (type(value) == 'string') ? value : null;
}

function iop_write(P, x, bit, on, opts) {
	const id = sprintf('rescue.iop_0x%02x', bit);
	if (!!x.row.state.value == on)
		return { ok: true, id: id, code: 'unchanged', mode: 'trial', effect: null, changes: [] };
	// the trial is built from the profile in force: the custom profile gpon.onu.persona names (persona.base.profile: the owner's own values
	// stay in the trial), else the model (persona.name)
	const pd = D.readjson(P.persona_doc);
	const p = (type(pd) == 'object' && type(pd.persona) == 'object') ? pd.persona : null;
	const cp = (p && type(p.base) == 'object' && type(p.base.profile) == 'object') ? p.base.profile.name : null;
	const name = (type(cp) == 'string' && cp != '') ? cp : (p && type(p.name) == 'string' && p.name != '') ? p.name : null;
	if (!p)
		return refuse(id, 'no-model', 'the model in force is not known (the GPON service does not run): nothing was changed');
	if (!name || !match(name, /^[a-z][a-z0-9_]{0,39}$/))
		return refuse(id, 'no-model', 'no model or custom profile is in force, so there is none to change: nothing was changed');
	if (olt_sees(line_state(P))) {
		if (!lock(P))
			return refuse(id, 'busy', 'another assistant action is running');
		let g = null;
		try { g = attempt_gate(P, D.read_state(P), { what: 'apply', automated: true, undo_of: null, ack: !!opts.i_understand }); }
		catch (e) { g = null; }
		unlock(P);
		if (!g)
			return refuse(id, 'internal', 'the attempt rule could not be judged: nothing was changed');
		if (g.limit)
			return refuse(id, 'attempt-limit', attempt_refusal_text(g), { attempts_24h: g.n, limit: g.limit, retry_in_s: g.retry_in_s });
	}
	const omng =(P.root ? 'OMNG_PROFILE_ROOT=' + D.shellquote(P.root) + ' ' : '') + D.shellquote(P.root + '/usr/sbin/omng');
	const d = sh(sprintf('%s profile doc %s --json', omng, D.shellquote(name)), 30);
	let a = null;
	try { a = json(trim(d.out)); } catch (e) { a = null; }
	let doc = null;
	try { doc = (type(a) == 'object' && a.ok === true && type(a.text) == 'string') ? json(a.text) : null; } catch (e) { doc = null; }
	if (type(doc) != 'object' || type(doc.device) != 'object' || type(doc.model) != 'object')
		return refuse(id, 'no-model', 'the model in force could not be read as a profile: nothing was changed');
	const m0 = (type(doc.model.iop_mask) == 'int') ? doc.model.iop_mask : 0;
	const m1 = on ? (m0 | bit) : (m0 & ~bit);
	if (m1 == 0)
		delete doc.model.iop_mask;
	else
		doc.model.iop_mask = m1;
	// the custom profile's name: the model's, without an earlier switch suffix, + _c and the mask (x_ + at most 38) — the name
	// diagnose.uc rescue_iop_trial knows this list's trial by
	const stem = replace(replace(name, /^x_/, ''), /_c[0-9a-f]+$/, '');
	doc.device.name = substr('x_' + substr(stem, 0, 30) + sprintf('_c%x', m1), 0, 40);
	const dir = fs.mkdtemp(P.tmp + '/omci_rescue.XXXXXX');
	if (!dir)
		return refuse(id, 'internal', 'no temporary directory');
	const file = dir + '/profile.json';
	fs.writefile(file, sprintf('%J', doc));
	const r = sh(sprintf('%s profile import %s --json', omng, D.shellquote(file)), 150);
	fs.unlink(file);
	fs.rmdir(dir);
	let j = null;
	try { j = json(trim(r.out)); } catch (e) { j = null; }
	if (type(j) != 'object')
		return refuse(id, 'trial-failed', sprintf('the profile could not be tried (exit %d)', r.rc));
	if (j.ok !== true)
		return refuse(id, (type(j.code) == 'string') ? j.code : 'trial-failed',
			(type(j.error) == 'string' && j.error != '') ? j.error : 'the profile was refused');
	logline(P, sprintf('setting %s %s: tried as the custom profile %s', sprintf('iop:0x%02x', bit), on ? 'on' : 'off', doc.device.name));
	return { ok: true, id: id, code: 'applied', mode: 'trial', experiment: j.experiment ?? j.id ?? null,
		revert_in_s: j.revert_in_s ?? null, effect: 'reregister', profile: doc.device.name,
		changes: [ { option: 'gpon.onu.persona', from: name, to: doc.device.name } ] };
}

function iop_undo(P, bit, opts) {
	const id = sprintf('rescue.iop_0x%02x', bit);
	const t = D.rescue_iop_trial(P);
	if (!t || !(t.mask & bit))
		return refuse(id, 'not-applied', 'this switch is not on trial from this list: nothing to undo (a try of off switches it off)');
	const j = journal(P, [ 'revert', t.experiment, ...(opts.force ? [ '--force' ] : []), '--i-understand' ]);
	if (!j)
		return refuse(id, 'no-trials', NO_TRIALS);
	if (j.ok !== true)
		return journal_refusal(id, j);
	logline(P, sprintf('setting %s undone: the trial %s of the custom profile %s reverted', sprintf('iop:0x%02x', bit), t.experiment, t.name));
	return { ok: true, id: id, code: 'undone', experiment: t.experiment, profile: t.name,
		changes: map(j.restored ?? [], (c) => ({ option: changed(c), from: c.from, to: c.to })) };
}

function rescue_try(key, value, opts) {
	opts = opts ?? {};
	bus_use(opts);
	if (type(key) != 'string' || !match(key, /^([a-z_]+\.[a-z_]+\.[a-z0-9_]+|iop:0x[0-9a-f]{2})$/))
		return refuse(null, 'bad-key', 'not a setting name');
	const P = D.paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? '');
	const x = rescue_row(key, opts);
	if (x.error)
		return x.error;
	if (substr(key, 0, 4) == 'iop:')
		return iop_write(P, x, hex(substr(key, 6)), value === true || value === 1 || value === '1', opts);   // ('' = the default: off)
	const v = rescue_text(x.row, value);
	if (v == null)
		return refuse(null, 'bad-value', 'not a value this setting takes');
	const p = split(key, '.');
	// the finding's own fix when one proposes this key with this value: THE same fix, the same record
	const s = x.row.suggested;
	if (s && '' + s.value === v)
		return apply(s.id, { ...opts, doc: x.doc });
	const id = rescue_id(key);
	// the value the unit already stores (the option absent for '' ): no change — nothing written, recorded or counted, as an
	// ask's `unchanged`
	if ((x.inp.rescue_values[key] ?? '') === v)
		return { ok: true, id: id, code: 'unchanged', mode: 'apply', effect: null, changes: [], tier: x.row.restarts_line ? 2 : 1 };
	const f = { id: id, severity: 'info', stage: x.row.stage, code: RESCUE_CODE, facts: { key: key }, applied: false,
		text: x.row.helps, detail: x.row.detail, evidence: [],
		fix: { tier: x.row.restarts_line ? 2 : 1, kind: 'uci', label_code: 'fix.rescue', label: x.row.title,
			uci: [ [ p[0], p[1], p[2], (v === '') ? null : v ] ], effect: x.row.restarts_line ? 'reregister' : 'live' } };
	if (x.inp.keys?.rows?.[key]?.judge == 'host') {
		f.fix.trial = true;
		f.fix.keep_if_held = false;
	}
	// (every value through THE option validator before anything is judged: a fix made here carries no value the module chose)
	if (v !== '') {
		const r = key_check(P, [ [ p[0], p[1], p[2], v ] ]);
		if (r.error)
			return refuse(id, 'internal', r.error);
		if (r.refused[key])
			return refuse(id, 'bad-value', r.refused[key], { option: key });
	}
	return apply(id, { ...opts, doc: { findings: [ ...x.doc.findings, f ] } });
}

// the fix that set key: the assistant's record or its open trial naming it -> its id | null
function rescue_fix_of(P, key) {
	const st = D.read_state(P);
	const ar = st.auto[D.AUTO_CODE];
	if (key == D.AUTO_KEY && ar && (ar.outcome == 'trial' || ar.outcome == 'kept') && learned_stored(P) != null)
		return D.AUTO_ID;
	for (let id in sort(keys(st.fixes)))
		for (let c in st.fixes[id].uci)
			if (c[0] + '.' + c[1] + '.' + c[2] == key)
				return id;
	const t = D.trial_of(P);
	if (t && length(filter(t.changes ?? [], (c) => c.target == 'uci:' + key)))
		return t.id;
	return null;
}

function rescue_undo(key, opts) {
	opts = opts ?? {};
	bus_use(opts);
	if (type(key) != 'string' || !match(key, /^([a-z_]+\.[a-z_]+\.[a-z0-9_]+|iop:0x[0-9a-f]{2})$/))
		return refuse(null, 'bad-key', 'not a setting name');
	const P = D.paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? '');
	if (substr(key, 0, 4) == 'iop:') {
		const x = rescue_row(key, opts);
		return x.error ?? iop_undo(P, hex(substr(key, 6)), opts);
	}
	const id = rescue_fix_of(P, key);
	if (!id)
		return refuse(null, 'not-applied', 'this setting was not changed here: nothing to undo');
	return undo(id, opts);
}

function explain(id, doc) {
	const f = find(doc, id);
	if (!f)
		return null;
	const fix = f.fix;
	const out = { finding: f, changes: [] };
	const uci_text = (p) => (p[3] == null) ? sprintf('delete %s.%s.%s', p[0], p[1], p[2])
		: sprintf('set %s.%s.%s = %s', p[0], p[1], p[2], shown(p[2], p[3]));
	if (fix.kind == 'uci')
		for (let p in fix.uci)
			push(out.changes, uci_text(p));
	else if (fix.kind == 'ask') {
		for (let k in fix.ask)
			push(out.changes, sprintf('set gpon.onu.%s = <value>%s', k, index(fix.optional ?? [], k) >= 0 ? ' (optional)' : ''));
	}
	return out;
}

// the API (omci_assist, luci.gpon's assist_apply / assist_undo, the tests)
return { apply: apply, undo: undo, explain: explain, key_check: key_check, D: D,
	// the owner's Keep / Undo of a trial (luci.gpon trial_confirm / trial_revert)
	trial_end: trial_end,
	rescue_get: rescue_get, rescue_try: rescue_try, rescue_undo: rescue_undo, rescue_id: rescue_id,
	auto: auto, AUTO_HOLD_S: AUTO_HOLD_S, lock: lock, unlock: unlock, state_save: state_save,
	write_atomic: write_atomic, mkdir_p: mkdir_p, logline: logline, bus_use: bus_use, bus_call: bus_call, uci_write: uci_write,
	shown: shown, CREDENTIAL: CREDENTIAL,
	// the agent API (src/agent/agent.uc) acts through the same rails
	uci_cursor: uci_cursor, uci_done: uci_done, attempts_24h: attempts_24h,
	// the attempt rule (one copy, above): its numbers, the gate, the records, the list a report carries
	ACCEPTED_ACK: ACCEPTED_ACK, REFUSED_WARN: REFUSED_WARN, REFUSED_ACK: REFUSED_ACK, COOLDOWN_S: COOLDOWN_S, HELD_S: HELD_S, REJECT_K: REJECT_K,
	line_state: line_state, olt_sees: olt_sees, attempt_gate: attempt_gate, attempt_apply: attempt_apply,
	attempt_undo: attempt_undo, attempt_mark: attempt_mark, attempt_rejections: attempt_rejections, attempt_list: attempt_list };
