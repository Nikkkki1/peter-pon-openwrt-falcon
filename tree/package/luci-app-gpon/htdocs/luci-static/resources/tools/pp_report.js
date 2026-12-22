// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require rpc';
'require fs';
'require request';
'require tools.gpon as gpon';
'require tools.pp_theme as ppt';
'require tools.pp_foreign as ppf';


const callGhStatus = rpc.declare({ object: 'luci.gpon', method: 'gh_status' });
const callGhPrefill = rpc.declare({ object: 'luci.gpon', method: 'gh_prefill' });
const callGhReachable = rpc.declare({ object: 'luci.gpon', method: 'gh_reachable', params: [ 'timeout_s' ] });
const callGhPreview = rpc.declare({ object: 'luci.gpon', method: 'gh_preview',
	params: [ 'kind', 'comment', 'details', 'report', 'device', 'model_report', 'original_is_model', 'session', 'sealed' ] });
const callGhConsent = rpc.declare({ object: 'luci.gpon', method: 'gh_consent', params: [ 'kind' ] });
const callGhLoginStart = rpc.declare({ object: 'luci.gpon', method: 'gh_login_start' });
const callGhLoginPoll = rpc.declare({ object: 'luci.gpon', method: 'gh_login_poll' });
const callGhLogout = rpc.declare({ object: 'luci.gpon', method: 'gh_logout' });
const callGhSend = rpc.declare({ object: 'luci.gpon', method: 'gh_send',
	params: [ 'action', 'kind', 'comment', 'details', 'report', 'consent', 'device', 'model_report', 'original_is_model', 'session', 'sealed' ] });
const callForeignPut = rpc.declare({ object: 'luci.gpon', method: 'foreign_put', params: [ 'id', 'seq', 'frames', 'dir' ] });
const callForeignDone = rpc.declare({ object: 'luci.gpon', method: 'foreign_done', params: [ 'id' ] });
const callForeignSeal = rpc.declare({ object: 'luci.gpon', method: 'foreign_seal' });
const callModelReport = rpc.declare({ object: 'omci.agent', method: 'model_report', params: [ 'args' ] });

const FOREIGN_UPLOAD = '/tmp/omci-ng-foreign.upload';   /* the one file the ACL lets the page write */
const CHUNK = 256;                                        /* frames a foreign_put takes */
const SEAL_MAX = 2 * 1024 * 1024;                         /* what gh_issue seal takes */

function selectText(node) {
	const rg = document.createRange();
	rg.selectNodeContents(node);
	const sel = window.getSelection();
	sel.removeAllRanges();
	sel.addRange(rg);
}

function copyButton(text, node, label) {
	return E('button', { 'class': 'btn gpa-btn cbi-button-action', 'click': function() {
		const done = function() { gpon.notify(true, _('Copied')); };
		if (navigator.clipboard && window.isSecureContext)
			return navigator.clipboard.writeText(text).then(done, function() { selectText(node); });
		selectText(node);
		try { if (document.execCommand('copy')) done(); } catch (e) {}
	} }, [ gpon.icon('copy', 18), label || _('Copy') ]);
}

function fmtKB(kb) {
	if (kb == null || isNaN(kb))
		return _('unknown');
	return (kb >= 1024) ? '%.1f MB'.format(kb / 1024) : '%d KB'.format(kb);
}

function reportLine(a, r) {
	if (!a || !a.report)
		return '';
	if (r.report)
		return E('p', { 'class': 'gpa-small gpa-muted' }, [ _('The logger report goes in the secret gist. Its index says: %s.').format(r.report.personal_data || '?') ]);
	return gpon.notice('warn', E('p', {}, [ _('The logger report is left out: %s.').format(r.report_note || _('no reason was given')) ]));
}

function injectStyle() {
	ppt.css('ppr', [
		'.ppr-row { display:block; margin:.3em 0 }',
		'.ppr-field { margin:.5em 0 }',
		'.ppr-pre { white-space:pre-wrap; max-height:22em; overflow:auto }',
		'.ppr-acts { margin:.6em 0 }',
		'.ppr-code { font-size:1.4em; letter-spacing:.1em }',
		/* a form's own validation, under the control it is about, in the theme's error colour (never a page banner) */
		'.ppr-err { color:var(--pp-err-fg, var(--error-color-high, #c62828)); font-size:92%; margin:.2em 0 }',
		'.ppr-err:empty { display:none }',
		/* the folded card: its body flush with the title, as an open card's */
		'details.gpa-details.ppr-fold { margin:0 } details.gpa-details.ppr-fold > .gpa-details-body { padding:.4em 0 0 }'
	]);
}

/* model_report's ready.why (omci-utils-ng ag_model.c: one of three conditions), in the page's words; another text as the module wrote it */
function notReady(why) {
	return { 'the line is not in O5': _('Now: the line is not in operation.'),
		'the line has not been in O5 for an hour yet': _('Now: the line has been in operation for less than an hour.'),
		'no internet service is delivered': _('Now: no internet service is delivered.') }[why] || String(why);
}

function worksSentence(doc, label, ans) {
	const n = (Array.isArray(doc.services) ? doc.services : []).filter(function(x) { return x && x.delivered === 'yes'; }).length;
	const h = (doc.line && typeof doc.line.hours_o5 === 'number') ? doc.line.hours_o5 : 0;
	return _('%s works on this line: %s, %s.').format(label, N_(n, '%d service delivered', '%d services delivered').format(n),
		N_(h, '%d hour in service', '%d hours in service').format(h)) + ' ' +
		_('The operator\'s own ONT is this model: %s.').format({ yes: _('yes'), no: _('no') }[ans] || _('I don\'t know'));
}

/* the form's lead, per kind */
function leadText(k) {
	if (k === 'model_works')
		return _('Tell the project that this ONT model works on this line. The issue is public: it carries the model, the OLT\'s maker, the services and the counts shown below — no serial number, password or address.');
	if (k === 'model_data')
		return _('Send what the original ONT recorded, to improve this model. The module removes serial numbers, passwords and addresses before it is sent.');
	return _('Report a problem or suggest a feature on the project\'s GitHub page. The issue is public. Personal data stays out of it and of the logger report.');
}

/* what pp_foreign recognised, in words: the format and its messages */
function recognised(x) {
	const c = x.frames.length + x.cut;
	const what = { pcap: _('Packet capture'), ptin_buga: _('PT Inovação log'), bcm_omcid: _('Broadcom omcid log'),
		omci_trace: _('OMCI recording'), hex: _('OMCI messages in hex') }[x.format] || x.format;
	return N_(c, '%s: %d message', '%s: %d messages').format(what, c);
}

function form(o) {
	injectStyle();
	o = o || {};
	const inp = function(ph) { return E('input', { 'type': 'text', 'class': 'cbi-input-text', 'placeholder': ph, 'maxlength': 80 }); };
	const g = {
		kind: E('select', { 'class': 'cbi-input-select' }, [
			E('option', { 'value': 'bug' }, [ _('A problem') ]), E('option', { 'value': 'suggestion' }, [ _('A suggestion') ]),
			E('option', { 'value': 'model_works', 'disabled': true }, [ _('It works on my line') ]),
			E('option', { 'value': 'model_data', 'disabled': true }, [ _('Data from my original ONT') ]) ]),
		comment: E('textarea', { 'class': 'cbi-input-textarea', 'rows': 5, 'maxlength': 4000, 'style': 'width:100%',
			'placeholder': _('What happens, and what you expected instead.') }),
		country: inp(_('Country')), isp: inp(_('Operator')), ont: inp(_('The operator\'s ONT')), olt: inp(_('OLT maker')),
		report: E('input', { 'type': 'checkbox', 'checked': true }),
		original: E('select', { 'class': 'cbi-input-select' }, [ E('option', { 'value': 'unknown' }, [ _('I don\'t know') ]),
			E('option', { 'value': 'yes' }, [ _('Yes') ]), E('option', { 'value': 'no' }, [ _('No') ]) ]),
		file: E('input', { 'type': 'file' }),
		sealed: E('input', { 'type': 'checkbox' }),
		consent: E('input', { 'type': 'checkbox', 'disabled': true, 'data-agree': '' }), consentText: E('span'),
		acct: E('p', { 'class': 'gpa-small gpa-muted' }),
		works: E('div'), data: E('div'), fileOut: E('div', { 'aria-live': 'polite' }), worksOut: E('div', { 'aria-live': 'polite' }),
		lead: E('p'), out: E('div'),
		sendBtn: E('button', { 'class': 'btn cbi-button-action', 'click': function() { return send(); } }, [ _('Send') ]),
		netLine: E('p', { 'class': 'gpa-small gpa-muted', 'aria-live': 'polite' }), missing: E('span')
	};
	/* the form's own validation messages, each under its control */
	const err = { comment: null, file: null, seal: null, consent: null, works: null };
	Object.keys(err).forEach(function(k) { err[k] = E('div', { 'class': 'ppr-err', 'data-err': k, 'aria-live': 'assertive' }); });
	const say = function(k, text) { ppt.content(err[k], text ? [ text ] : []); return false; };
	const quiet = function() { Object.keys(err).forEach(function(k) { say(k, ''); }); };
	const st = { device: o.device || null, label: o.label || null, doc: null, x: null, bytes: null, name: null };
	const row = function(box, text) { return E('label', { 'class': 'ppr-row' }, [ box, ' ', text ]); };
	const words = E('div', {}, [ E('div', { 'class': 'ppr-field' }, [ g.comment, err.comment ]),
		gpon.details(_('Line details (optional)'), [
			E('p', { 'class': 'gpa-small gpa-muted' }, [ _('They help find similar lines; leave a field empty if unsure. They are never written in the public issue text.') ]),
			g.country, ' ', g.isp, ' ', g.ont, ' ', g.olt ]),
		row(g.report, _('Attach the logger report (personal data removed)')) ]);
	ppt.content(g.works, [ E('label', { 'class': 'ppr-row' }, [ _('Is the operator\'s own ONT this model?'), ' ', g.original ]), g.worksOut, err.works ]);
	ppt.content(g.data, [ E('div', { 'class': 'ppr-field' }, [ g.file, err.file ]), g.fileOut ]);
	const sealRow = row(g.sealed, _('Send it sealed'));

	const kind = function() { return g.kind.value; };
	const show = function() {
		const k = kind(), model = (k === 'model_works' || k === 'model_data');
		words.style.display = model ? 'none' : '';
		g.works.style.display = (k === 'model_works') ? '' : 'none';
		g.data.style.display = (k === 'model_data') ? '' : 'none';
		ppt.content(g.lead, leadText(k));
		ppt.content(g.out, '');
		quiet();
		agreement(k);
		if (k === 'model_works')
			works();
	};
	/* the agreement, re-asked and un-ticked at every change of the kind or of the way. The module's own way: the module's sentence
	   for this kind (gh_issue consent --kind: what the module posts). The browser way: the module posts nothing — the sentence says
	   what the owner himself publishes. Shown once the way is known, in one replacement. */
	const agreement = function(k) {
		g.consent.checked = false;
		g.consent.disabled = true;
		ppt.content(g.consentText, '');
		return Promise.all([ L.resolveDefault(callGhConsent(k), null), net.p ]).then(function(rs) {
			const r = rs[0];
			if (kind() !== k)
				return;
			net.agreed = net.online;
			if (!net.online) {
				ppt.content(g.consentText, _('This is posted from this browser, under the GitHub login used there. The issue is public, and so is a file attached to it.'));
				g.consent.disabled = false;
				return;
			}
			const t = (r && r.ok && r.text) ? String(r.text) : '';
			if (!t)
				return say('consent', _('Could not retrieve the agreement for this report (%s).').format((r && (r.error || r.code)) || _('unknown error')));
			ppt.content(g.consentText, t.charAt(0).toUpperCase() + t.slice(1) + '.');
			g.consent.disabled = false;
		});
	};
	g.kind.addEventListener('change', function() { g.report.checked = (this.value === 'bug'); show(); });
	g.original.addEventListener('change', function() { works(); });
	g.file.addEventListener('change', function() { readFile(); });
	g.comment.addEventListener('input', function() { say('comment', ''); });
	g.sealed.addEventListener('change', function() { say('seal', ''); });
	g.consent.addEventListener('change', function() { say('consent', ''); });

	/* the model in force (the model kinds' device): given by the page, else profile_get's persona */
	const device = function() {
		if (st.device)
			return Promise.resolve(st.device);
		return gpon.profileGet(null).then(function(r) {
			const pe = r && r.persona;
			st.device = (pe && pe.name && pe.name !== 'generic') ? String(pe.name) : null;
			st.label = st.label || (st.device ? String(pe.label || pe.oem || pe.name) : null);
			return st.device;
		});
	};
	device().then(function(d) {
		g.kind.querySelectorAll('option[value^="model_"]').forEach(function(op) { op.disabled = !d; });
		if (o.kind && (d || (o.kind !== 'model_works' && o.kind !== 'model_data')))
			g.kind.value = o.kind;
		show();
		/* (a file already read by the page — the profile editor's door 1: the same file, read again here) */
		if (o.file && g.kind.value === 'model_data')
			readFile(o.file);
	});

	/* It works on my line: the document the module would post (omci.agent model_report), its readiness, and the text shown */
	const works = function() {
		const ans = g.original.value;
		ppt.content(g.worksOut, E('p', { 'class': 'spinning' }, [ _('Reading what the module would send…') ]));
		return L.resolveDefault(callModelReport([ '--original', ans ]), null).then(function(doc) {
			if (kind() !== 'model_works' || g.original.value !== ans)
				return;
			/* (the document as `omng agent model_report --json` prints it: rpcd's exit code `rc` is not part of it) */
			st.doc = (doc && typeof doc === 'object' && doc.ready && typeof doc.ready === 'object') ? Object.assign({}, doc) : null;
			if (!st.doc)
				return ppt.content(g.worksOut, gpon.notice('warn', E('p', {}, [ _('The module could not make the report.') ])));
			delete st.doc.rc;
			if (st.doc.ready.ok !== true)
				return ppt.content(g.worksOut, gpon.notice('info', [ E('p', {}, [ _('It can be sent once the line has been in operation for an hour with an internet service delivered.') ]),
					st.doc.ready.why ? E('p', { 'class': 'gpa-small' }, [ notReady(st.doc.ready.why) ]) : '' ]));
			return preview(g.worksOut);
		});
	};

	/* Data from my original ONT: the file read here */
	const readFile = function(f0) {
		const f = f0 || (g.file.files && g.file.files[0]);
		st.x = null; st.bytes = null; st.name = null; g.sealed.checked = false;
		ppt.content(g.out, '');   /* (a result or preview of another file is not this one's) */
		say('file', ''); say('seal', '');
		if (!f)
			return ppt.content(g.fileOut, '');
		const rd = new FileReader();
		rd.onload = function() {
			st.bytes = new Uint8Array(rd.result);
			st.name = f.name;
			st.x = ppf.extract(st.bytes);
			if (st.x.format)
				return ppt.content(g.fileOut, [ E('p', {}, [ recognised(st.x) ]),
					E('p', { 'class': 'gpa-small gpa-muted' }, [ _('It is sent without serial numbers, passwords and addresses.') ]),
					st.x.cut ? E('p', { 'class': 'gpa-small gpa-muted' }, [ N_(st.x.cut, 'The last %d message is not sent: the module takes at most %d.',
						'The last %d messages are not sent: the module takes at most %d.').format(st.x.cut, ppf.MAX_FRAMES) ]) : '' ]);
			ppt.content(g.fileOut, [ E('p', {}, [ _('The module could not read this file. It can be sent sealed: only the project can open it.') ]) ].concat(
				st.bytes.length > SEAL_MAX ? E('p', { 'class': 'gpa-small gpa-muted' }, [ _('This file is too large to be sealed (at most 2 MB).') ]) : [ sealRow, err.seal ]));
		};
		rd.readAsArrayBuffer(f);
	};

	const args = function() {
		const v = function(n) { return String(n.value || '').trim(); }, k = kind();
		if (k === 'model_works')
			return { kind: k, comment: '', device: st.device, original_is_model: g.original.value, model_report: st.doc };
		if (k === 'model_data')
			return { kind: k, comment: '', device: st.device, session: !!(st.x && st.x.format), sealed: !!(st.x && !st.x.format && g.sealed.checked) };
		return { kind: k, comment: v(g.comment), report: !!g.report.checked,
			details: { country: v(g.country), isp: v(g.isp), ont: v(g.ont), olt_maker: v(g.olt) } };
	};
	const callPreview = function(a) {
		return L.resolveDefault(callGhPreview(a.kind, a.comment, a.details, a.report, a.device, a.model_report, a.original_is_model,
			a.session, a.sealed), null);
	};
	const callSend = function(action, a, consent) {
		return L.resolveDefault(callGhSend(action, a.kind, a.comment, a.details, a.report, consent, a.device, a.model_report,
			a.original_is_model, a.session, a.sealed), null);
	};

	const account = function() {
		return L.resolveDefault(callGhStatus(), {}).then(function(s) {
			if (!s || !s.logged_in)
				return ppt.content(g.acct, '');
			ppt.content(g.acct, [ _('Signed in to GitHub as %s.').format(s.account || '?'), ' ',
				E('a', { 'href': '#', 'click': function(ev) { ev.preventDefault(); return logout(); } }, [ _('Sign out') ]) ]);
		});
	};
	const logout = function() {
		return L.resolveDefault(callGhLogout(), {}).then(function(r) {
			ppt.content(g.out, gpon.notice('info', E('p', {}, [ _('Signed out on this module. To remove its access on GitHub too, open '),
				E('a', { 'href': (r && r.revoke_url) || 'https://github.com/settings/applications', 'target': '_blank', 'rel': 'noopener' }, [ _('GitHub\'s authorised applications') ]), '.' ])));
			return account();
		});
	};

	const preview = function(into) {
		const a = args(), out = into || g.out;
		if (a.kind !== 'model_works' && a.kind !== 'model_data' && !a.comment) return say('comment', _('Write what happens first.'));
		return callPreview(a).then(function(r) {
			if (!r || !r.ok)
				return ppt.content(out, gpon.notice('warn', E('p', {}, [ _('The preview failed: %s').format((r && (r.error || r.code)) || _('unknown error')) ])));
			ppt.content(out, [ (a.kind === 'model_works' && st.doc) ? E('p', { 'data-sentence': '' }, [ worksSentence(st.doc, st.label || st.device, a.original_is_model) ]) : '',
				E('p', { 'class': 'gpa-small gpa-muted' }, [ _('The public issue:') ]),
				E('pre', { 'class': 'ppr-pre' }, [ (r.title || '') + '\n\n' + (r.body || '') ]),
				r.gist ? E('p', { 'class': 'gpa-small gpa-muted' }, [ _('The secret gist: %d files, %s.').format((r.gist.files || []).length, fmtKB(Math.ceil((r.gist.bytes || 0) / 1024))) ]) : '',
				reportLine(a, r) ]);
		});
	};

	/* model_data: the file's messages to the module (in order, a chunk per run of one direction), then its export; or the file
	   uploaded and sealed. -> Promise(true: ready to send | false: said why) */
	const prepare = function(a) {
		if (a.kind !== 'model_data')
			return Promise.resolve(true);
		if (a.session) {
			const id = 'p' + Date.now().toString(36), runs = [];
			st.x.frames.forEach(function(h, i) {
				const d = st.x.dirs[i] || null, last = runs[runs.length - 1];
				if (last && last.dir === d && last.frames.length < CHUNK) last.frames.push(h);
				else runs.push({ dir: d, frames: [ h ] });
			});
			ppt.content(g.out, E('p', { 'class': 'spinning' }, [ _('Handing the messages to the module…') ]));
			let p = Promise.resolve({ ok: true });
			runs.forEach(function(r, seq) {
				p = p.then(function(prev) {
					return (prev && prev.ok) ? L.resolveDefault(callForeignPut(id, seq, r.frames, r.dir), null) : prev;
				});
			});
			return p.then(function(r) {
				return (r && r.ok) ? L.resolveDefault(callForeignDone(id), null) : r;
			}).then(function(r) {
				if (r && r.ok)
					return true;
				ppt.content(g.out, gpon.notice('err', E('p', {}, [ _('The module did not take the file: %s').format((r && (r.error || r.code)) || _('unknown error')) ])));
				return false;
			});
		}
		ppt.content(g.out, E('p', { 'class': 'spinning' }, [ _('Sealing the file on the module…') ]));
		const fd = new FormData();
		fd.append('sessionid', rpc.getSessionID());
		fd.append('filename', FOREIGN_UPLOAD);
		fd.append('filedata', new Blob([ st.bytes ]), st.name || 'file');
		return request.post(L.env.cgi_base + '/cgi-upload', fd).then(function() {
			return L.resolveDefault(callForeignSeal(), null);
		}, function() { return null; }).then(function(r) {
			if (r && r.ok)
				return true;
			ppt.content(g.out, gpon.notice('err', E('p', {}, [ _('The module could not seal the file: %s').format((r && (r.error || r.code)) || _('unknown error')) ])));
			return false;
		});
	};

	/* THE MODULE'S OWN INTERNET ACCESS, learned once as the form opens (gh_reachable asks the two hosts the module's own way
	   uses) and again on "Check again": one calm line under the form, the Send button's label, and the fold that says how to
	   give the module access. Online: the module posts itself. Not online: the owner finishes in this browser. */
	const net = { online: false, done: false, re: null };
	const missingText = function(re) {
		const m = re && re.missing;
		if (m === 'route')
			return _('Missing now: a default route (the module has no gateway).');
		if (m === 'dns')
			return _('Missing now: a name server (the module cannot look up github.com).');
		return _('Missing now: an answer from GitHub.') + ((re && re.why) ? ' (' + re.why + ')' : '');
	};
	const checkNet = function() {
		net.done = false;
		ppt.content(g.netLine, E('span', { 'class': 'spinning' }, [ _('Checking whether the module has internet access…') ]));
		net.p = L.resolveDefault(callGhReachable(6), null).then(function(re) {
			net.re = re;
			net.online = !!(re && re.reachable);
			net.done = true;
			ppt.content(g.netLine, net.online ? _('The module posts this itself, after a GitHub sign-in.')
				: _('The module has no internet access. Complete the submission in this browser.'));
			ppt.content(g.sendBtn, net.online ? _('Send') : _('Continue in this browser'));
			ppt.content(g.missing, net.online ? '' : missingText(re));
			g.access.style.display = net.online ? 'none' : '';
			/* "Check again" changed the way: the agreement shown is the other way's */
			if (net.agreed !== undefined && net.agreed !== net.online)
				agreement(kind());
		});
		return net.p;
	};

	const send = function() {
		const a = args();
		quiet();
		/* every check of the form says its word under its control, all at once (nothing is sent while one holds) */
		let bad = false;
		if (a.kind !== 'model_works' && a.kind !== 'model_data' && !a.comment) bad = !say('comment', _('Write what happens first.'));
		if (a.kind === 'model_works' && !(st.doc && st.doc.ready && st.doc.ready.ok === true))
			bad = !say('works', _('It can be sent once the line has been in operation for an hour with an internet service delivered.'));
		if (a.kind === 'model_data' && !st.x) bad = !say('file', _('Choose a file first.'));
		if (a.kind === 'model_data' && st.x && !st.x.format && !a.sealed)
			bad = !say('seal', _('Tick "Send it sealed" to send a file the module cannot read.'));
		if (!g.consent.checked) bad = !say('consent', _('Tick the agreement to publish first.'));
		if (bad)
			return;
		return prepare(a).then(function(ok) {
			if (!ok)
				return;
			return net.p.then(function() {
				if (!net.online)
					return browser(a, null);
				return L.resolveDefault(callGhStatus(), {}).then(function(s) {
					return (s && s.logged_in) ? submit(a) : login(a);
				});
			});
		});
	};

	const busy = function() {
		return ppt.content(g.out, gpon.notice('warn', E('p', {}, [ _('Another report from this module is being sent. Wait a moment, then press the button again.') ])));
	};

	/* EVERY FAILURE OF THE MODULE'S OWN WAY — the sign-in not starting, a poll, the post — goes on in the browser way, its reason in
	   one line (gh_issue links a gist it already posted instead of offering the file again) */
	const login = function(a) {
		return L.resolveDefault(callGhLoginStart(), {}).then(function(r) {
			if (!r || r.code !== 'login-pending')
				return browser(a, _('GitHub sign-in could not start: %s').format((r && (r.error || r.code)) || _('no answer')));
			const code = E('code', { 'class': 'ppr-code' }, [ r.user_code ]);
			ppt.content(g.out, gpon.notice('info', [ E('p', {}, [ _('Sign in to GitHub once so the module can post under that account: open '),
				E('a', { 'href': r.verification_uri, 'target': '_blank', 'rel': 'noopener' }, [ r.verification_uri ]), _(' and enter this code:') ]),
				E('p', {}, [ code, ' ', copyButton(r.user_code, code) ]),
				E('p', { 'class': 'gpa-small gpa-muted spinning' }, [ _('Waiting for GitHub…') ]) ]));
			const until = Date.now() + (r.expires_in_s || 900) * 1000;
			const step = function(wait) {
				window.setTimeout(function() {
					L.resolveDefault(callGhLoginPoll(), {}).then(function(p) {
						if (p && p.code === 'logged-in') { account(); return submit(a); }
						if (p && p.code === 'login-pending' && Date.now() < until) return step(p.wait_s || p.interval_s || 5);
						browser(a, (p && p.code === 'login-denied') ? _('GitHub sign-in was declined.')
							: (p && p.code === 'login-expired') || (p && p.code === 'login-pending') ? _('GitHub sign-in expired.')
							: _('GitHub sign-in failed: %s').format((p && (p.error || p.code)) || _('no answer')));
					});
				}, Math.max(1, wait) * 1000);
			};
			step(r.wait_s || r.interval_s || 5);
		});
	};

	/* gh_issue's send in the background (gh_send, then gh_status.job until it ends) -> Promise(its answer, or its refusal) */
	const run = function(action, a) {
		return callSend(action, a, true).then(function(r) {
			if (!r || !r.ok)
				return r || { ok: false, code: 'failed', error: _('the module did not answer') };
			const wait = function() {
				return L.resolveDefault(callGhStatus(), {}).then(function(s) {
					const j = (s && s.job) || {};
					if (j.running) return new Promise(function(ok) { window.setTimeout(ok, 2000); }).then(wait);
					return j.result || { ok: false, code: 'stopped' };
				});
			};
			return wait();
		});
	};

	const link = function(u, t) { return E('a', { 'href': u, 'target': '_blank', 'rel': 'noopener' }, [ t ]); };

	const submit = function(a) {
		ppt.content(g.out, E('p', { 'class': 'spinning' }, [ _('Sending to GitHub…') ]));
		return run('submit', a).then(function(r) {
			if (r.code === 'not-logged-in')
				return login(a);
			if (r.code === 'busy')
				return busy();
			if (r.code === 'posted' || r.code === 'already-posted') {
				const leftOut = !!(a.report && !r.report && !(r.gist && r.gist.reused));
				return ppt.content(g.out, gpon.notice(r.code === 'posted' && leftOut ? 'warn' : 'ok', E('p', {}, [ r.code !== 'posted' ? _('This was already sent a moment ago. ')
					: leftOut ? _('Sent without the logger\'s report: %s. ').format(r.report_note || _('no reason was given')) : _('Sent. Thank you. '),
					r.issue ? link(r.issue.url, _('Issue #%d').format(r.issue.number)) : '' ].concat(
					r.gist ? [ ' · ', link(r.gist.url, _('secret gist')) ] : []))));
			}
			if (r.code === 'login-expired')
				account();
			return browser(a, r.code === 'login-expired' ? _('The GitHub sign-in is no longer valid.')
				: r.code === 'stopped' ? _('The send stopped before it finished.') : (r.error || r.code || _('unknown error')));
		});
	};

	/* copy a text where the browser allows it (a secure page: the clipboard; a plain http page: a selection and copy) */
	const copyText = function(text) {
		if (navigator.clipboard && window.isSecureContext)
			return navigator.clipboard.writeText(text).catch(function() {});
		const ta = E('textarea', { 'readonly': '', 'style': 'position:fixed;top:0;left:0;opacity:0' }, [ text ]);
		document.body.appendChild(ta);
		ta.select();
		try { document.execCommand('copy'); } catch (e) {}
		ta.remove();
	};
	const tick = function(btn, label) { btn.classList.add('ppr-done'); ppt.content(btn, [ gpon.icon('check', 18), label ]); };

	/* a file of the browser way, downloaded from the module (cgi-io; acl.d grants exactly these paths) */
	const download = function(f, btn, label) {
		return fs.read_direct(f.path, 'blob').then(function(blob) {
			const url = URL.createObjectURL(blob);
			const el = E('a', { 'href': url, 'download': f.name, 'style': 'display:none' });
			document.body.appendChild(el);
			el.click();
			el.remove();
			window.setTimeout(function() { URL.revokeObjectURL(url); }, 10000);
			tick(btn, label);
		}, function(err) {
			gpon.notify(false, _('The file could not be downloaded: %s').format(err.message || err));
		});
	};

	/* THE BROWSER WAY: gh_issue fallback — the new-issue address with everything filled in, the one file to drag into it when the
	   report has one, a part too long for the address copied as GitHub opens. why: the module's own way's failure, or null */
	const browser = function(a, why) {
		ppt.content(g.out, E('p', { 'class': 'spinning' }, [ _('Preparing the issue for this browser…') ]));
		return run('fallback', a).then(function(r) {
			if (r.code === 'busy')
				return busy();
			if (r.code !== 'fallback' || !r.new_issue_url)
				return ppt.content(g.out, gpon.notice('err', E('p', {}, [ _('The issue could not be prepared: %s').format(r.error || r.code || _('unknown error')) ])));
			const files = Array.isArray(r.files) ? r.files : [];
			const names = { country: _('the country'), isp: _('the operator'), ont: _('the operator\'s ONT'), olt_maker: _('the OLT maker') };
			const notIn = (r.details_left_out || []).map(function(k) { return names[k] || k; });
			const pre = r.paste ? E('pre', { 'class': 'ppr-pre' }, [ r.paste ]) : null;
			const openLabel = _('Open on GitHub');
			const toGitHub = E('a', { 'class': 'btn gpa-btn cbi-button-action', 'href': r.new_issue_url, 'target': '_blank', 'rel': 'noopener',
				'click': function() { if (r.paste) copyText(r.paste); tick(this, openLabel); } }, [ gpon.icon('link', 18), openLabel ]);
			const dls = files.map(function(f) {
				const label = (f.name === 'pon_report.tgz') ? _('Download the report') : _('Download the file');
				const b = E('button', { 'class': 'btn gpa-btn cbi-button', 'click': function() { return download(f, b, label); } }, [ gpon.icon('download', 18), label ]);
				return b;
			});
			ppt.content(g.out, gpon.notice('info', [
				why ? E('p', { 'class': 'gpa-small' }, [ _('The module could not post it itself: %s').format(why) ]) : '',
				E('div', { 'class': 'ppr-acts' }, dls.concat([ toGitHub ]).reduce(function(l, n) { return l.length ? l.concat([ ' ', n ]) : [ n ]; }, [])),
				E('p', {}, [ files.length ? _('Drag the downloaded file into the issue\'s text box, then submit the issue. The file becomes public with it.') : _('Submit the issue there.') ]),
				pre ? E('p', { 'class': 'gpa-small' }, [ _('The text is too long for the GitHub address. Opening GitHub copies the text. Paste it where indicated in the issue.') ]) : '',
				pre ? gpon.details(_('The text to paste'), [ pre, copyButton(r.paste, pre) ]) : '',
				(a.report && !r.report && !r.gist && (a.kind === 'bug' || a.kind === 'suggestion'))
					? E('p', { 'class': 'gpa-small gpa-muted' }, [ _('The logger report is left out: %s.').format(r.report_note || _('no reason was given')) ]) : '',
				notIn.length ? E('p', { 'class': 'gpa-small gpa-muted' }, [ _('Not included: %s. Add them in the issue if you wish.').format(notIn.join(', ')) ]) : ''
			]));
		});
	};

	L.resolveDefault(callGhPrefill(), {}).then(function(p) {
		if (p && p.ont && !g.ont.value) g.ont.value = String(p.ont);
		if (p && p.olt_maker && !g.olt.value) g.olt.value = String(p.olt_maker);
	});
	account();
	ppt.content(g.lead, leadText(g.kind.value));
	/* how to give the module internet access: shown while it has none (the same text is in the guide) */
	g.access = gpon.details(_('How to give the module internet access'), [
		E('p', { 'aria-live': 'polite' }, [ g.missing ]),
		E('ol', {}, [
			E('li', {}, [ _('On the router: give it an address on the module\'s management network, and allow that network out to the internet.') ]),
			E('li', {}, [ _('On the module: Network › Interfaces › LCT › Edit. Set that router address as the IPv4 gateway, and under Advanced Settings a DNS server (for example, the same address).') ]) ]),
		E('button', { 'class': 'btn gpa-btn cbi-button', 'click': function() { return checkNet(); } }, [ gpon.icon('refresh', 18), _('Check again') ]) ]);
	g.access.style.display = 'none';
	checkNet();
	const kids = [
		g.lead,
		g.kind, words, g.works, g.data,
		row(g.consent, g.consentText), err.consent,
		E('div', { 'class': 'ppr-acts' }, [
			E('button', { 'class': 'btn cbi-button', 'click': function() { return preview(); } }, [ _('Preview') ]), ' ',
			g.sendBtn ]),
		g.netLine, g.access,
		g.acct, g.out
	];
	if (o.bare)   /* (in a dialog: its title is the card's) */
		return E('div', { 'data-report-form': '' }, kids);
	return E('section', { 'class': 'gpa-card gpa-s-info' + (o.cls ? ' ' + o.cls : ''), 'data-report-form': '' }, [
		E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('talk', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('Report to the project') ]) ]) ].concat(kids));
}

/* the card closed: its title is the opener (a disclosure), and the form — with its reads of the module — is made the first time it
   opens; closing and opening again keeps the same form, filled in as it was */
function folded(o) {
	injectStyle();
	o = o || {};
	const d = gpon.details([ gpon.icon('talk', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('Report to the project') ]) ], [], { 'class': 'ppr-fold' });
	d.firstChild.classList.add('gpa-card-head');      /* the title as every card's: its icon in the card's colour */
	let made = false;
	d.addEventListener('toggle', function() {
		if (!d.open || made)
			return;
		made = true;
		ppt.content(d.lastChild, form(Object.assign({}, o, { bare: true })));
	});
	return E('section', { 'class': 'gpa-card gpa-s-info' + (o.cls ? ' ' + o.cls : '') }, [ d ]);
}

function open(o) {
	o = o || {};
	return gpon.dialog({ title: _('Report to the project'), wide: true, opener: o.opener || null, body: [ form(Object.assign({}, o, { bare: true })) ],
		actions: [ { label: _('Close'), cancel: true } ] });
}

/* the project's repository OWNER/REPO (gh_status: the "How to" pages of pp_fidelity's asks) -> Promise(string | null) */
function repo() {
	return L.resolveDefault(callGhStatus(), null).then(function(s) {
		return (s && typeof s.repo === 'string' && /^[\w.-]+\/[\w.-]+$/.test(s.repo)) ? s.repo : null;
	});
}

return baseclass.extend({
	card: form,
	folded: folded,
	open: open,
	repo: repo,
	copyButton: copyButton,
	fmtKB: fmtKB
});
