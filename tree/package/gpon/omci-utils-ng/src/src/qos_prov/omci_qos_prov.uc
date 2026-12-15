#!/usr/bin/ucode
// SPDX-License-Identifier: GPL-2.0-only
'use strict';

const fs = require('fs');
const LIB = getenv('OMCI_QOS_PROV_LIB') ?? '/usr/share/omci-ng/assist/qos_prov.uc';     // the environment: tests only
const QP = loadfile(LIB)();

let fmt = 'text', mib_path = null, mib_text = null, trace_text = null, hw_path = null, no_hw = false, iop = null, root = '';
let omng = '/usr/sbin/omng', a = ARGV, i = 0;
function usage(msg) {
	warn((msg ? 'omci_qos_prov: ' + msg + '\n' : '') +
		'usage: omci_qos_prov [--json | --text] [--mib PATH | --mib-text PATH] [--trace-text PATH] [--qos-hw PATH | --no-hw]\n' +
		'                     [--iop-mask N]   (tests: [--root DIR] [--omng PATH])\n');
	exit(3);
}
function need(o) { if (i >= length(a) || !length(a[i])) usage(o + ' needs a value'); return a[i++]; }
while (i < length(a)) {
	let o = a[i++];
	if (o == '--json') fmt = 'json';
	else if (o == '--text') fmt = 'text';
	else if (o == '--mib') mib_path = need(o);
	else if (o == '--mib-text') mib_text = need(o);
	else if (o == '--trace-text') trace_text = need(o);
	else if (o == '--qos-hw') hw_path = need(o);
	else if (o == '--no-hw') no_hw = true;
	else if (o == '--root') root = need(o);
	else if (o == '--omng') omng = need(o);
	else if (o == '--iop-mask') {
		let s = need(o), n = match(s, /^0[xX][0-9a-fA-F]+$/) ? hex(s) : (match(s, /^[0-9]+$/) ? int(s) : null);
		if (n == null) usage('--iop-mask takes a number');
		iop = n;
	}
	else if (o == '-h' || o == '--help') usage();
	else usage('unknown argument ' + o);
}
if (mib_path != null && mib_text != null) usage('--mib and --mib-text exclude each other');
if (hw_path != null && no_hw) usage('--qos-hw and --no-hw exclude each other');

function rd(p) { return fs.readfile(p); }
function uptime_s() { let u = rd(root + '/proc/uptime'); return u ? int(split(u, '.')[0]) : 0; }


// the words of process pid's command line when that process is an omcid, else null
function omcid_argv(pid) {
	let c = rd(root + '/proc/' + pid + '/cmdline');
	if (!c) return null;
	let v = split(rtrim(c, chr(0)), chr(0));
	return (length(v) && match(v[0], /(^|\/)omcid$/)) ? v : null;
}

// an omcid's mask from its command line: its last `-i N`, else 0 (only -i sets the mask at the start)
function argv_iop(v) {
	let r = null;
	for (let k = 1; k + 1 < length(v); k++)
		if (v[k] == '-i') {
			let s = v[k + 1];
			r = match(s, /^0[xX][0-9a-fA-F]+$/) ? hex(s) : (match(s, /^[0-9]+$/) ? int(s) : null);
		}
	return r ?? 0;
}

// the running omcid's mask: the document's when the pid it names is a running omcid (that one process looked at), else the first
// omcid /proc lists (its document's mask when the document names it, else its command line's); null when no omcid runs
function omcid_iop() {
	let t = rd(root + '/var/run/omci-ng/omcid.json'), d = null;
	if (t) try { d = json(t); } catch (e) { d = null; }
	let o = (type(d) == 'object' && d.tool == 'omcid' && type(d.pid) == 'int' && type(d.omcid) == 'object') ? d.omcid : null;
	let v = o ? omcid_argv(d.pid) : null;
	if (v)
		return QP.iop_from_omcid(o) ?? argv_iop(v);
	let dir = fs.opendir(root + '/proc');
	if (!dir) return null;
	let e, r = null;
	while ((e = dir.read()) != null) {
		if (!match(e, /^[0-9]+$/) || !(v = omcid_argv(e))) continue;
		r = (o && d.pid == int(e)) ? QP.iop_from_omcid(o) : null;
		if (r == null) r = argv_iop(v);
		break;
	}
	dir.close();
	return r;
}

let view;
if (mib_text != null) view = QP.mib_from_text(rd(mib_text) ?? '');
else {
	// the document's TEXT one ME at a time (the same view as the whole parse, what rpcd's qos_prov_get reads); only a document
	// that is not a MIB is parsed whole again, to tell text that is not JSON (unreadable) from a JSON of another shape
	let t = rd(root + (mib_path ?? '/var/run/omci-ng/mib.json'));
	view = t ? QP.mib_from_doc_text(t) : QP.mib_from_doc(null);
	if (!t) view.error = 'mib:absent';
	else if (view.error == 'mib:shape') {
		let d = null;
		try { d = json(t); } catch (e) { d = null; }
		if (d == null) view.error = 'mib:unreadable';
	}
}
let tr = trace_text != null ? QP.trace_from_text(rd(trace_text) ?? '') : null;
if (iop == null) iop = omcid_iop();

let hw = null, hw_err = null;
if (hw_path != null) {
	let t = rd(hw_path);
	if (t) try { hw = json(t); } catch (e) { hw = null; }
	if (hw == null) hw_err = 'qos_hw:unreadable';
}
else if (!no_hw && view.complete) {
	let ids = [];
	for (let k, me in view.me['268'] ?? {}) if (type(me.a['1']) == 'int') push(ids, me.a['1']);
	ids = sort(ids, (x, y) => x - y);
	let cmd = sprintf('timeout 20 %s qos_hw %s 2>/dev/null', omng,
			  length(ids) ? '--gem-ids ' + join(',', slice(ids, 0, 64)) : '--gem-max 0');
	let p = fs.popen(cmd, 'r');
	if (p) {
		let t = p.read('all'); p.close();
		if (t) try { hw = json(t); } catch (e) { hw = null; }
	}
	if (hw == null) hw_err = 'qos_hw:failed';
}

let S = QP.join({ mib: view, qos_hw: hw, iop_mask: iop, trace: tr });
if (hw_err) push(S.errors, hw_err);
let self = int(fs.readlink('/proc/self') ?? '');
if (fmt == 'json') print(sprintf('%J', QP.document(S, type(self) == 'int' ? self : 0, uptime_s())), '\n');
else print(QP.text(S));
exit(S.complete ? 0 : 2);
