#!/usr/bin/ucode
// SPDX-License-Identifier: GPL-2.0-only
'use strict';
const LIB = getenv('OMCI_ASSIST_LIB') ?? '/usr/share/omci-ng/assist';
if (index(ARGV, '-h') < 0 && index(ARGV, '--help') < 0)
	loadfile(LIB + '/mem_admit.uc')()('omci_assist');

const F = loadfile(LIB + '/fixes.uc')();
const D = F.D;                                     // (diagnose.uc once — fixes.uc loads it)

function usage() {
	warn('usage: omci_assist [--json] [--root DIR] [--service-map FILE] [--trace FILE | --no-trace]\n' +
	     '       omci_assist apply <id> [--set OPT=VALUE]... [--i-understand]\n' +
	     '       omci_assist undo <id> [--force]\n' +
	     '       omci_assist explain <id>\n' +
	     '       omci_assist rescue [--json] | rescue try KEY=VALUE [--i-understand] | rescue undo KEY [--force]\n' +
	     '       omci_assist auto [--json]\n');
	exit(2);
}

const o = { verb: 'report', id: null, json: false, values: {}, i_understand: false, force: false };
const args = [ ...ARGV ];
for (let i = 0; i < length(args); i++) {
	const a = args[i];
	if (a == '-h' || a == '--help') {
		print('usage: omci_assist [--json] [--root DIR] [--service-map FILE] [--trace FILE | --no-trace]\n' +
		      '       omci_assist apply <id> [--set OPT=VALUE]... [--i-understand]\n' +
		      '       omci_assist undo <id> [--force]\n' +
		      '       omci_assist explain <id>\n' +
		      '       omci_assist rescue [--json] | rescue try KEY=VALUE [--i-understand] | rescue undo KEY [--force]\n' +
		      '       omci_assist auto [--json]\n' +
		      'The Connection Assistant: what works on the line and what to try. Exit: 0 done, 1 refused or failed, 2 usage.\n');
		exit(0);
	}
	if (a == '--json') o.json = true;
	else if (a == '--i-understand') o.i_understand = true;
	else if (a == '--force') o.force = true;
	else if (a == '--no-trace') o.no_trace = true;
	else if (a == '--root' || a == '--service-map' || a == '--trace' || a == '--set') {
		if (i + 1 >= length(args)) usage();
		const v = args[++i];
		if (a == '--set') {
			const m = match(v, /^([A-Za-z_][A-Za-z0-9_]*)=(.*)$/);      // (a digit after the first character: omcid_version2, E1)
			if (!m) usage();
			o.values[m[1]] = m[2];
		}
		else if (a == '--service-map') o.service_map = v;
		else o[substr(a, 2)] = v;
	}
	else if (substr(a, 0, 1) == '-') usage();
	else if (o.verb == 'report' && (a == 'apply' || a == 'undo' || a == 'explain' || a == 'rescue' || a == 'auto')) o.verb = a;
	else if (o.verb == 'rescue' && o.sub == null && (a == 'try' || a == 'undo')) o.sub = a;
	else if (o.verb != 'report' && o.verb != 'auto' && (o.verb != 'rescue' || o.sub != null) && o.id == null) o.id = a;
	else usage();
}
if (o.verb != 'report' && o.verb != 'auto' && (o.verb != 'rescue' || o.sub != null) && o.id == null)
	usage();

const ropts = { root: o.root, service_map: o.service_map, trace: o.trace, no_trace: o.no_trace };

// ------------------------------------------------------------------------------------------------ the text report
const MARK = { ok: ' ok ', warn: 'WARN', err: 'FAIL', wait: 'wait', unknown: ' ?? ' };
const STAGE_NAME = { light: 'Light', registered: 'Registered', omci: 'OLT messages', service: 'Service set up', traffic: 'Traffic' };
const SEV = { err: 'problem', warn: 'warning', info: 'note' };

function wrap(text, indent, width) {
	const out = [];
	let line = '';
	for (let w in split(text ?? '', /[ ]+/)) {
		if (line != '' && length(line) + 1 + length(w) > width) {
			push(out, line);
			line = w;
		}
		else line = (line == '') ? w : line + ' ' + w;
	}
	if (line != '') push(out, line);
	return join('\n' + indent, out);
}

// the recording line: what the ring holds, and whether (and why not) the diagnosis read it
const REC_WHY = { 'not-registered': 'the module is not registered yet; the diagnosis reads them from registration on',
	off: 'recording is switched off', disabled: 'reading it was switched off for this run', empty: 'it is empty',
	'no-ring': 'no recording ring', 'not-installed': 'omci_trace is not installed', unreadable: 'it could not be read' };

function recording_text(r) {
	const why = REC_WHY[r.reason] ?? r.reason ?? '?';
	const held = (type(r.held) == 'int') ? sprintf('%d message(s) held', r.held) : null;
	if (r.records != null)
		return sprintf('%s; the diagnosis read %d', held ?? 'available', r.records);
	if (r.available || held != null)
		return sprintf('%s; not read (%s)', held ?? 'available', why);
	return sprintf('not available (%s)', why);
}

function report(doc) {
	let s = 'Connection assistant\n\n';
	for (let st in doc.stages) {
		let extra = '';
		if (st.id == 'light' && st.facts.rx_dbm != null) extra = sprintf(' (%.1f dBm)', st.facts.rx_dbm);
		s += sprintf('  [%s] %-15s %s%s\n', MARK[st.state] ?? st.state, STAGE_NAME[st.id] ?? st.id,
			wrap(st.text, '                         ', 90), extra);
	}
	const olt = doc.olt ?? {};
	if (olt.vendor_id)
		s += sprintf('\nThe OLT: %s%s%s\n', olt.vendor_name ? olt.vendor_name + ' (' + olt.vendor_id + ')' : olt.vendor_id,
			olt.equipment_id ? ', model ' + olt.equipment_id : '', olt.version ? ', version ' + olt.version : '');
	const cards = filter(doc.findings, (f) => !f.quiet), quiet = filter(doc.findings, (f) => f.quiet);
	if (!length(cards))
		s += '\nNo findings.\n';
	else
		s += '\nFindings:\n';
	let n = 0;
	for (let f in cards) {
		n++;
		s += sprintf('\n %d. [%s] %s\n', n, SEV[f.severity] ?? f.severity, wrap(f.text, '    ', 100));
		s += '    ' + wrap(f.detail, '    ', 100) + '\n';
		for (let e in f.evidence)
			s += '    - ' + wrap(e.text, '      ', 98) + '\n';
		if (f.fix.kind != 'none') {
			s += sprintf('    Fix: %s — %s%s\n', f.fix.label, f.fix.tier_label, f.applied ? ' — APPLIED' : '');
			if (f.applied)
				s += sprintf('         omci_assist undo %s\n', f.id);
			else if (f.fix.kind == 'ask')
				s += sprintf('         omci_assist apply %s %s\n', f.id, join(' ', map(f.fix.ask, (k) => '--set ' + k + '=...')));
			else
				s += sprintf('         omci_assist apply %s\n', f.id);
		}
		s += sprintf('    (id %s)\n', f.id);
	}
	if (length(quiet)) {
		s += '\nFor experts:\n';
		for (let f in quiet)
			s += '  - ' + wrap(f.text + (f.detail ? ' ' + f.detail : ''), '    ', 100) + '\n';
	}
	const shown = {};
	for (let f in doc.findings) shown[f.id] = true;
	for (let a in doc.applied_fixes)
		if (!shown[a.id])
			s += sprintf('\nApplied earlier: %s — omci_assist undo %s\n', a.id, a.id);
	// the re-registrations the assistant and the agent API made (the attempt rule, fixes.uc), each with the OLT's verdict
	const at = (type(doc.attempts) == 'array') ? doc.attempts : [];
	if (length(at)) {
		const by = {};
		for (let a in at) by[a.outcome] = (by[a.outcome] ?? 0) + 1;
		s += sprintf('\nRe-registrations in the last 24 hours: %d (%s)\n', length(at),
			join(', ', map(filter([ 'accepted', 'refused', 'pending', 'unknown' ], (k) => by[k]), (k) => sprintf('%d %s', by[k], k))));
	}
	s += sprintf('\nFirmware protection: %s', doc.guard.enabled ? 'on' : 'OFF');
	if (length(doc.guard.blocked))
		s += sprintf(', %d blocked write(s)', length(doc.guard.blocked));
	s += sprintf('\nRecording: %s\n', recording_text(doc.recording));
	const rf = (type(doc.refusals) == 'array') ? doc.refusals : [];
	if (length(rf)) {
		s += sprintf('Refused answers: %d (%d harmless), newest first\n', length(rf), length(filter(rf, (e) => e.harmless)));
		for (let e in rf)
			s += sprintf('  ME %s #%s action %s -> result %s: %s%s\n', e.class, e.instance, e.action, e.result,
				e.harmless ? 'harmless — ' : '', wrap(e.text, '    ', 96));
	}
	if (length(doc.inputs.missing) || length(doc.inputs.not_running))
		s += sprintf('Inputs missing: %s%s\n', join(', ', doc.inputs.missing),
			length(doc.inputs.not_running) ? '; producer not running: ' + join(', ', doc.inputs.not_running) : '');
	return s;
}

function result_text(r) {
	if (!r.ok)
		return sprintf('omci_assist: %s refused (%s): %s\n', r.id ?? '?', r.code, r.error);
	let s = sprintf('%s: %s', r.id, r.code);
	if (r.code == 'unchanged')
		s += ' — the module already holds these values: nothing was changed';
	s += '\n';
	for (let c in (r.changes ?? []))
		s += sprintf('  %s: %s -> %s\n', c.option, c.from ?? '(not set)', c.to ?? '(not set)');
	if (r.effect == 'reregister') s += '  The module re-registers with the OLT now; the GPON service keeps running.\n';
	if (r.effect == 'reboot') s += '  The change takes effect after the next restart of the module.\n';
	if (r.warning) s += '  Warning: ' + r.warning + '\n';
	return s;
}

// ------------------------------------------------------------------------------------------------ the verbs
if (o.verb == 'report') {
	const doc = D.run(ropts);
	// the attempt list with each outcome (the logger packs this document as assist.json — the ledger reaches every
	// report). Judged now by THE attempt rule (fixes.uc attempt_list), read only
	doc.attempts = F.attempt_list(D.paths(o.root ?? getenv('OMCI_ASSIST_ROOT') ?? ''));
	print(o.json ? sprintf('%.J\n', doc) : report(doc));
	exit(0);
}
if (o.verb == 'explain') {
	const doc = D.run(ropts);
	const x = F.explain(o.id, doc);
	if (!x) {
		warn(sprintf('omci_assist: no current finding has the id %s\n', o.id));
		exit(1);
	}
	if (o.json) {
		print(sprintf('%.J\n', x));
		exit(0);
	}
	const f = x.finding;
	let s = sprintf('%s\n\n%s\n\nEvidence:\n', f.text, wrap(f.detail, '', 100));
	for (let e in f.evidence)
		s += '  - ' + wrap(e.text, '    ', 98) + (length(keys(e.facts)) ? sprintf('  %J', e.facts) : '') + '\n';
	s += sprintf('\nDetails: code %s, facts %J\n', f.code, f.facts);
	if (f.fix.kind == 'none')
		s += '\nThere is nothing to apply for this finding.\n';
	else {
		s += sprintf('\nFix: %s\nRisk: %s\n', f.fix.label, f.fix.tier_label);
		for (let c in x.changes) s += '  ' + c + '\n';
		s += sprintf('\nApply: omci_assist apply %s%s\n', f.id, f.fix.kind == 'ask' ? ' ' + join(' ', map(f.fix.ask, (k) => '--set ' + k + '=...')) : '');
	}
	print(s);
	exit(0);
}
if (o.verb == 'auto') {
	const x = F.auto(ropts);
	print(o.json ? sprintf('%.J\n', x) : sprintf('auto: %s — %s\n', x.code, x.error ?? x.why ?? ''));
	exit((x.ok || x.code == 'refused') ? 0 : 1);
}
if (o.verb == 'rescue' && o.sub == null) {
	const x = F.rescue_get(ropts);
	if (o.json)
		print(sprintf('%.J\n', x));
	else {
		let t = sprintf('Last-resort settings (the line is stuck at: %s)\n', x.stuck ?? 'nothing — every step is ok');
		for (let r in x.settings)
			t += sprintf('  %-10s %-40s %s%s%s\n', r.stage, r.key, (r.state.value == null) ? '(not set)' : '' + r.state.value,
				r.state.by ? ' (set by ' + r.state.by + ')' : '', r.suggested ? sprintf('  <- suggested by %s: %s', r.suggested.finding,
				'' + r.suggested.value) : '') + (r.untested ? '             not yet tried on a line\n' : '');
		print(t);
	}
	exit(x.error ? 1 : 0);
}
let r = null;
if (o.verb == 'rescue') {
	const m = (o.sub == 'try') ? match(o.id, /^([^=]+)=(.*)$/) : null;
	if (o.sub == 'try' && !m)
		usage();
	r = (o.sub == 'try') ? F.rescue_try(m[1], m[2], { ...ropts, i_understand: o.i_understand })
		: F.rescue_undo(o.id, { ...ropts, force: o.force });
}
else r = (o.verb == 'apply')
	? F.apply(o.id, { root: o.root, service_map: o.service_map, trace: o.trace, no_trace: o.no_trace, values: o.values,
		i_understand: o.i_understand })
	: F.undo(o.id, { root: o.root, force: o.force });
if (o.json)
	print(sprintf('%.J\n', r));
else if (r.ok)
	print(result_text(r));
else
	warn(result_text(r));
exit(r.ok ? 0 : 1);
