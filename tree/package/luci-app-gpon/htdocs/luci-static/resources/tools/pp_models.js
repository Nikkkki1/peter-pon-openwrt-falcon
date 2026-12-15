// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require tools.gpon as gpon';
'require tools.pp_theme as ppt';
'require tools.pp_fidelity as ppfid';


let libCache = null;   /* { key, p } */

function libKey(persona) {
	const l = (persona && persona.library) || {};
	return [ l.devices, l.stacks ].concat((Array.isArray(l.local) ? l.local : []).map(function(x) { return x && x.name; })).join('|');
}

function forget() {
	libCache = null;
}

function library(persona) {
	const key = libKey(persona);
	if (libCache && libCache.key === key)
		return libCache.p;
	const p = L.resolveDefault(gpon.callProfileLibrary(), { error: 'unreadable' }).then(function(a) {
		/* the module hands the document over as its text (doc), parsed here; else its { error } */
		let r = { error: (a && a.error) || 'unreadable' };
		if (a && typeof a.doc === 'string') {
			try { r = JSON.parse(a.doc); } catch (e) { r = { error: 'unreadable' }; }
		}
		const ok = r && Array.isArray(r.devices);
		if (!ok && libCache && libCache.p === p)
			libCache = null;
		return ok ? r : { error: (r && r.error) || 'unreadable' };
	});
	libCache = { key: key, p: p };
	return p;
}

/* MODELS-PURE BEGIN */
const EV_RANK = { model: 0, maker: 1, provisional: 2 };

/* a model's name as the lists show it; a profile installed on this module from a file says so (its label can be the shipped
 * model's it was made from) */
function devLabel(d) {
	const t = String((d && (d.label || d.name)) || '');
	return (d && d.installed === true) ? _('%s (custom)').format(t) : t;
}

/* a model's name with its service point in parentheses ("Nokia G-010G-R (VEIP)"); the name alone when none is stated */
function withSp(t, sp) { return sp ? String(t) + ' (' + sp + ')' : String(t); }

function makerOf(vid, makers) {
	const m = (vid && makers) ? makers[vid] : null;
	return (m && m.name) ? String(m.name) : vid ? String(vid) : null;
}

/* the labels' common start, cut at a word (a cut inside a word goes back to the last blank), its trailing dashes / brackets off */
function commonTitle(labels) {
	if (!labels.length)
		return '';
	let p = labels[0];
	labels.forEach(function(l) {
		let i = 0;
		while (i < p.length && i < l.length && p.charAt(i) === l.charAt(i))
			i++;
		p = p.slice(0, i);
	});
	const alnum = /[0-9A-Za-zÀ-￿]/;
	const midWord = p.length && alnum.test(p.charAt(p.length - 1)) &&
		labels.some(function(l) { return l.length > p.length && alnum.test(l.charAt(p.length)); });
	if (midWord)
		p = p.slice(0, Math.max(0, p.search(/\s\S*$/)));
	p = p.replace(/[\s—–\-(,:·]+$/, '');
	return (p.length >= 3) ? p : labels[0];
}

function evRank(d) { const r = EV_RANK[d && d.grade]; return (r == null) ? 3 : r; }

function spOf(d) {
	const c = (d && d.service_point && typeof d.service_point === 'object') ? d.service_point['class'] : null;
	return (c === 329) ? 'VEIP' : (c === 11) ? 'PPTP' : null;
}

/* the value of an entry's cell `id` where the model states one */
function cellOf(d, id) {
	const c = (d && Array.isArray(d.cells)) ? d.cells.filter(function(x) { return x && x.id === id; })[0] : null;
	return (c && c.state === 'value' && c.value != null && c.value !== '') ? String(c.value) : null;
}

/* the best version of a row: the strongest evidence, then the most lines */
function bestOf(devs) {
	return devs.slice().sort(function(a, b) { return evRank(a) - evRank(b) || (+b.lines || 0) - (+a.lines || 0); })[0];
}

/* what tells a row's versions apart: the label after the title, else the fields that differ (versions, operators) */
function versionText(row, d) {
	let t = devLabel(d);
	if (row.title && t.indexOf(row.title) === 0)
		t = t.slice(row.title.length);
	t = t.replace(/^[\s—–\-(,:·]+/, '');
	if (/^[^(]*\)$/.test(t))
		t = t.slice(0, -1);
	if (t)
		return t;
	const lv = function(x, k) { return cellOf(x, k) || ''; };
	const ops = function(x) { return (Array.isArray(x.operators) ? x.operators : []).join(', '); };
	const parts = [];
	[ 'ont_version', 'sw_version_0', 'sw_version_1' ].forEach(function(k) {
		if (row.devices.some(function(o) { return lv(o, k) !== lv(d, k); }) && lv(d, k))
			parts.push(lv(d, k));
	});
	if (row.devices.some(function(o) { return ops(o) !== ops(d); }) && ops(d))
		parts.push(ops(d));
	return parts.join(' · ') || String(d.name);
}

function models(lib) {
	const makers = (lib && lib.makers && typeof lib.makers === 'object') ? lib.makers : {};
	const rows = [], byKey = {};
	((lib && Array.isArray(lib.devices)) ? lib.devices : []).forEach(function(d) {
		if (!d || !d.name)
			return;
		const eid = cellOf(d, 'equipment_id'), vid = cellOf(d, 'vendor_id');
		const key = eid ? 'm:' + (vid || '') + '\u0001' + eid : 'd:' + d.name;
		let r = byKey[key];
		if (!r) {
			r = byKey[key] = { key: key, vid: vid, eid: eid, local: false, devices: [] };
			rows.push(r);
		}
		r.devices.push(d);
	});
	rows.forEach(function(r) {
		r.title = (r.devices.length > 1) ? commonTitle(r.devices.map(devLabel)) : devLabel(r.devices[0]);
		r.maker = makerOf(r.vid, makers);
		r.best = bestOf(r.devices);
		r.lines = Math.max.apply(null, r.devices.map(function(d) { return +d.lines || 0; }));
		r.versions = (r.devices.length > 1) ? r.devices.map(function(d) { return { name: String(d.name), text: versionText(r, d) }; }) : null;
		const sps = r.devices.map(spOf);
		r.sp = (sps[0] && sps.every(function(x) { return x === sps[0]; })) ? sps[0] : null;
		const gs = r.devices.map(function(d) { return +d.g || 0; }), ls = r.devices.map(function(d) { return d.l; });
		r.mark = ppfid.mark(Math.max.apply(null, gs), (ls.indexOf('matched') >= 0) ? 'matched' : (ls.indexOf('runs') >= 0) ? 'runs' : null);
	});
	return rows;
}

function byStrength(a, b) {
	return evRank(a.best) - evRank(b.best) || b.lines - a.lines || a.title.localeCompare(b.title);
}

function eidHit(want, have) {
	return !!(want && have && (want === have || want.indexOf(have) === 0));
}

function suggest(rows, ctx) {
	const c = ctx || {}, vid = c.vid ? String(c.vid) : '', eid = c.eid ? String(c.eid) : '', stack = c.family ? String(c.family) : '';
	const out = [];
	rows.forEach(function(r) {
		let rank = 9;
		r.devices.forEach(function(d) {
			const dv = cellOf(d, 'vendor_id') || '', de = cellOf(d, 'equipment_id') || '';
			if (vid && dv === vid && eidHit(eid, de)) rank = Math.min(rank, 0);
			else if (eidHit(eid, de)) rank = Math.min(rank, 1);
			else if (stack && d.family === stack) rank = Math.min(rank, 2);
			else if (vid && dv === vid) rank = Math.min(rank, 3);
		});
		if (rank < 9)
			out.push({ row: r, rank: rank });
	});
	out.sort(function(a, b) { return a.rank - b.rank || byStrength(a.row, b.row); });
	return out.slice(0, 6).map(function(x) { return { row: x.row, why: x.rank }; });
}

/* a row's searchable fields: [kind, text] — kind e (equipment ID), l (label words), v (vendor ID), o (operator), t (any text) */
function fieldsOf(r, makers) {
	const f = [];
	r.devices.forEach(function(d) {
		const vid = cellOf(d, 'vendor_id'), eid = cellOf(d, 'equipment_id');
		if (eid) f.push([ 'e', eid ]);
		if (vid) f.push([ 'v', vid ]);
		f.push([ 'l', devLabel(d) ]);
		(Array.isArray(d.operators) ? d.operators : []).forEach(function(op) { f.push([ 'o', op ]); });
		[ cellOf(d, 'ont_version'), cellOf(d, 'sw_version_0'), cellOf(d, 'sw_version_1'), d.oem, d.name ].forEach(function(x) { if (x) f.push([ 't', x ]); });
		const mk = makers && vid ? makers[vid] : null;
		if (mk && mk.name) f.push([ 'l', mk.name ]);
		if (mk && mk.aka) f.push([ 'l', mk.aka ]);
	});
	return f.map(function(x) {
		const k = gpon.foldText(x[1]);
		return { kind: x[0], text: k.text, tight: k.tight, words: k.text.split(/[^0-9a-zÀ-￿]+/).filter(function(w) { return w; }) };
	});
}

function tokenScore(tok, fields) {
	let best = 0;
	fields.forEach(function(f) {
		let s = 0;
		if (f.kind === 'e' && (f.text === tok.text || (tok.tight && f.tight === tok.tight))) s = 100;
		else if (f.kind === 'e' && (f.text.indexOf(tok.text) === 0 || (tok.tight && f.tight.indexOf(tok.tight) === 0))) s = 80;
		else if ((f.kind === 'l' || f.kind === 'v') && f.words.some(function(w) { return w === tok.text || (tok.tight && w === tok.tight); })) s = 60;
		else if (f.kind === 'o' && f.words.some(function(w) { return w === tok.text || (tok.tight && w === tok.tight); })) s = 50;
		else if (f.text.indexOf(tok.text) >= 0 || (tok.tight && f.tight.indexOf(tok.tight) >= 0)) s = 20;
		if (s > best)
			best = s;
	});
	return best;
}

function makerRows(rows, code) {
	const c = code ? String(code) : '';
	const mine = c ? rows.filter(function(r) { return r.devices.some(function(d) { return cellOf(d, 'vendor_id') === c; }); }) : [];
	const fam = {};
	mine.forEach(function(r) {
		r.devices.forEach(function(d) { if (cellOf(d, 'vendor_id') === c && d.family) fam[String(d.family)] = true; });
	});
	return { rows: mine.sort(byStrength), families: Object.keys(fam).length };
}

function search(rows, q, makers) {
	const toks = String(q || '').split(/\s+/).filter(function(t) { return t; }).map(function(t) { return gpon.foldText(t); });
	if (!toks.length)
		return [];
	const out = [];
	rows.forEach(function(r) {
		let best = -1;
		r.devices.forEach(function(d) {
			const fields = fieldsOf({ devices: [ d ] }, makers);
			let sum = 0;
			for (let i = 0; i < toks.length; i++) {
				const s = tokenScore(toks[i], fields);
				if (!s)
					return;
				sum += s;
			}
			sum += (d.grade === 'model') ? 10 : (d.grade === 'maker') ? 6 : 0;
			sum += Math.min(+d.lines || 0, 5);
			if (sum > best)
				best = sum;
		});
		if (best >= 0)
			out.push({ row: r, score: best });
	});
	out.sort(function(a, b) { return b.score - a.score || a.row.title.localeCompare(b.row.title); });
	return out;
}
/* MODELS-PURE END */

function injectStyle() {
	ppt.css('pp-models', [
		'.ppm-row { display:flex; flex-direction:column; gap:.15em; min-width:0 }',
		'.ppm-l1 { display:flex; flex-wrap:wrap; gap:.3em .6em; align-items:center; justify-content:space-between }',
		'.ppm-title { font-weight:600; overflow-wrap:anywhere; min-width:0 }',
		'.ppm-l2 { font-size:88%; color:var(--pp-muted-fg, #666); overflow-wrap:anywhere }',
		'.ppm-why { font-style:italic }',
		/* (on a chosen / active row's tint the muted colour drops under 4.5:1 on a dark theme: the row's own text colour there) */
		'.gpa-sl-opt[aria-selected="true"] .ppm-l2, .gpa-sl-opt.gpa-sl-act .ppm-l2 { color:inherit }',
		'.ppm-detail { margin-top:.8em; padding:.75em .9em; border-radius:10px; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); ' +
			'background:transparent; background:color-mix(in srgb, var(--text-color-high, #000) 3%, transparent) }',
		'.ppm-detail h5 { margin:0 0 .35em; font-size:1.05em; overflow-wrap:anywhere }',
		'.ppm-detail p { margin:.35em 0; line-height:1.45 }',
		'.ppm-detail code { overflow-wrap:anywhere }',
		'.ppm-detail label.ppm-check { display:flex; gap:.5em; align-items:flex-start; margin:.4em 0; cursor:pointer }',
		'.ppm-detail label.ppm-check input { margin-top:.2em; flex:none }',
		'.ppm-ver { display:flex; flex-wrap:wrap; gap:.3em .6em; align-items:center; margin:.4em 0 }',
		'.ppm-ver select { max-width:100%; min-width:0 }',
		'.ppm-err { display:flex; flex-wrap:wrap; gap:.6em; align-items:center; margin:0 0 .6em }'
	], gpon.injectAssistStyle);
}

/* the label values in the field's notation: a value still holding a byte escape once its zero padding is cut is BYTES ("the
 * model's own"), the rule of the label fields' placeholders */
function valueText(v) {
	const s = String(v == null ? '' : v);
	return (/\\(x[0-9a-fA-F]{2}|0)/).test(s.replace(/(\\0)+$/, '')) ? _('the model\'s own') : s.replace(/(\\0)+$/, '');
}

const WHY = function(i) {
	return [ _('Matches the Vendor ID and Equipment ID'), _('Matches the Equipment ID'), _('Same maker as the serial number'),
		_('Same maker as the Vendor ID') ][i] || '';
};

function open(o) {
	injectStyle();
	o = o || {};
	const fill = o.mode === 'fill';
	const ctx = o.ctx || {};
	const pe = o.persona || null;
	const makerCode = (pe && typeof pe.serial_maker_code === 'string') ? pe.serial_maker_code : null;
	const fam = (pe && pe.family) || {};
	const genText = fam.maker ? _('A generic %s ONT', 'the serial number\'s maker').format(String(fam.maker))
		: _('A generic ONT of the serial number\'s maker');
	const profiles = Array.isArray(o.profiles) ? o.profiles.filter(function(x) { return x && x.name; }) : [];
	let lib = null, rows = [], makers = {}, failed = false;
	let sel = null;   /* { kind: auto | generic | row | name | profile, row, value, version } */
	const detail = E('div', { 'class': 'ppm-detail', 'aria-live': 'polite' });
	const errBox = E('div');
	const useLabel = _('Use this model');
	let dlg = null, sl = null;
	const useBtn = function() { return dlg && dlg.node ? dlg.node.querySelector('.gpa-dlg-actions .ppm-use') : null; };
	const canUse = function() {
		if (!sel)
			return false;
		if (sel.kind === 'row' && sel.row.versions && !sel.version)
			return false;
		return true;
	};
	const sync = function() { const b = useBtn(); if (b) b.disabled = !canUse(); };
	const devOfSel = function() {
		if (!sel || sel.kind !== 'row')
			return null;
		return sel.row.versions ? (sel.row.devices.filter(function(d) { return d.name === sel.version; })[0] || null) : sel.row.devices[0];
	};
	const valueOfSel = function() {
		if (!sel) return null;
		if (sel.kind === 'auto') return '';
		if (sel.kind === 'generic') return 'generic';
		if (sel.kind === 'name' || sel.kind === 'profile') return sel.value;
		const d = devOfSel();
		return d ? String(d.name) : null;
	};
	const rowLine2 = function(r, why) {
		const ops = [];
		r.devices.forEach(function(d) { (Array.isArray(d.operators) ? d.operators : []).forEach(function(x) { if (ops.indexOf(x) < 0) ops.push(x); }); });
		const bits = [ r.vid, r.eid ].filter(function(x) { return x; }).concat(ops.slice(0, 3));
		if (r.versions)
			bits.push(N_(r.versions.length, '%d version', '%d versions').format(r.versions.length));
		return E('div', { 'class': 'ppm-l2' }, [ bits.join(' · ') ].concat((why != null) ? [ bits.length ? ' — ' : '', E('span', { 'class': 'ppm-why' }, [ WHY(why) ]) ] : []));
	};
	const item = function(id, section, title, sub, extra) {
		const node = E('div', { 'class': 'ppm-row' }, [ E('div', { 'class': 'ppm-l1' }, [ E('span', { 'class': 'ppm-title' }, [ title ]) ]), sub || '' ]);
		return Object.assign({ id: id, section: section, node: node,
			name: [ section, title, sub ? sub.textContent : '' ].filter(function(x) { return x; }).join(', ') }, extra || {});
	};
	const rowItem = function(r, section, why) {
		return item('r:' + r.key, section, withSp(r.title, r.sp) + r.mark, rowLine2(r, why), { kind: 'row', row: r });
	};
	const baseOf = function(p) {
		return (lib && Array.isArray(lib.devices)) ? lib.devices.filter(function(d) { return d && d.name === p.base; })[0] || null : null;
	};
	const profileSub = function(p) {
		const b = baseOf(p);
		return E('div', { 'class': 'ppm-l2' }, [ (!p.base || p.base === 'auto') ? _('On the detected model')
			: _('On %s').format(b ? withSp(devLabel(b), spOf(b)) : String(p.base)) ]);
	};
	const profileItem = function(p, section) {
		const b = baseOf(p);
		return item('p:' + p.name, section, withSp(String(p.label || p.name), b ? spOf(b) : null), profileSub(p),
			{ kind: 'profile', value: String(p.name), profile: p });
	};
	const autoSub = function() {
		const d = (pe && pe.base && pe.base.by === 'identity' && pe.name) ? (pe.label || pe.name) : null;
		return d ? _('Picks %s from the Vendor ID and Equipment ID.').format(String(d)) : _('Picks the model from the Vendor ID and Equipment ID.');
	};
	const names = (Array.isArray(o.names) ? o.names : []).concat(o.value ? [ String(o.value) ] : []).filter(function(n, i, a) {
		return n && n !== 'auto' && n !== 'generic' && a.indexOf(n) === i; });
	const items = function(q, maker) {
		const out = [];
		const query = String(q || '').trim();
		if (failed || !lib) {
			/* no library: what needs none — Automatic, the generic ONT, the saved name, the names of the option's key form */
			const SN = _('Models (names only)');
			if (!fill) {
				out.push(item('auto', _('Suggested'), _('Automatic (recommended)'), E('div', { 'class': 'ppm-l2' }, [ autoSub() ]), { kind: 'auto' }));
				out.push(item('generic', _('Suggested'), genText, null, { kind: 'generic' }));
			}
			const qf = gpon.foldText(query);
			names.filter(function(n) { const f = gpon.foldText(n); return !query || f.text.indexOf(qf.text) >= 0 || (qf.tight && f.tight.indexOf(qf.tight) >= 0); })
				.forEach(function(n) { out.push(item('n:' + n, SN, n, null, { kind: 'name', value: n })); });
			return fill ? [] : out;
		}
		const SUG = _('Suggested'), LOC = gpon.profileGroup('profiles').title || '';
		const qf = gpon.foldText(query);
		const pHit = function(p) { const f = gpon.foldText(String(p.label || p.name)); return f.text.indexOf(qf.text) >= 0 || (qf.tight && f.tight.indexOf(qf.tight) >= 0); };
		if (query) {
			if (!fill && (!maker || maker === '\u0001local'))
				profiles.filter(pHit).forEach(function(p) { out.push(profileItem(p, null)); });
			if (maker !== '\u0001local')
				search(rows.filter(function(r) { return !maker || r.maker === maker; }), query, makers)
					.forEach(function(x) { out.push(rowItem(x.row, null, null)); });
			return out;
		}
		if (maker) {
			if (maker === '\u0001local')
				profiles.forEach(function(p) { out.push(profileItem(p, null)); });
			else
				rows.filter(function(r) { return r.maker === maker; }).sort(byStrength).forEach(function(r) { out.push(rowItem(r, null, null)); });
			return out;
		}
		const shown = {};
		const mk = makerRows(rows, makerCode);
		if (mk.rows.length) {
			const none = !(pe && pe.name && pe.name !== 'generic');
			const sec = fill ? { section: _('From the serial number\'s maker') } : { section: _('The serial number\'s maker makes these. Is the operator\'s ONT one of them?'),
				lead: true, sectionNote: (none && mk.families > 1) ? _('This maker\'s ONTs differ: the model chosen here, or the Equipment ID, decides what the OLT sees.') : null };
			mk.rows.forEach(function(r) { shown[r.key] = true; out.push(Object.assign(rowItem(r, sec.section, null), sec)); });
		}
		if (!fill)
			out.push(item('auto', SUG, _('Automatic (recommended)'), E('div', { 'class': 'ppm-l2' }, [ autoSub() ]), { kind: 'auto' }));
		const sug = suggest(rows.filter(function(r) { return !shown[r.key]; }), ctx);
		sug.forEach(function(x) { shown[x.row.key] = true; out.push(rowItem(x.row, SUG, x.why)); });
		/* the saved choice, when no suggestion is it */
		const saved = String(o.value || '');
		if (saved && saved !== 'generic') {
			const r = rows.filter(function(x) { return x.devices.some(function(d) { return d.name === saved; }); })[0];
			if (r && !shown[r.key]) {
				shown[r.key] = true;
				out.push(rowItem(r, SUG, null));
			}
		}
		if (!fill)
			out.push(item('generic', SUG, genText, E('div', { 'class': 'ppm-l2' }, [ _('Answers as the maker\'s ONTs do, with no model\'s own values.') ]), { kind: 'generic' }));
		if (!fill)
			profiles.forEach(function(p) { out.push(profileItem(p, LOC)); });
		return out;
	};
	const facts = function(d) {
		const kids = [];
		if (!d)
			return kids;
		const vals = [ 'vendor_id', 'equipment_id', 'ont_version', 'sw_version_0' ].map(function(k) { return cellOf(d, k); })
			.filter(function(x) { return x != null; }).map(valueText);
		if (vals.length)
			kids.push(E('p', {}, [ _('The model\'s values:'), ' ', E('code', {}, [ vals.join(' · ') ]) ]));
		const more = [];
		const vid = cellOf(d, 'vendor_id'), eid = cellOf(d, 'equipment_id');
		if (d.auto === true && vid && eid)
			more.push(_('Automatic picks it for %s + %s.').format(vid, eid));
		if (d.router_advice === true)
			more.push(_('Comes with settings for the router.'));
		if (d.installed === true)
			more.push(_('Installed on this module from a profile file.'));
		if (more.length)
			kids.push(E('p', {}, [ more.join(' ') ]));
		return kids;
	};
	const drawDetail = function() {
		const kids = [];
		if (!sel) {
			ppt.content(detail, [ E('p', { 'class': 'gpa-muted' }, [ _('Choose a model to see what the OLT then receives.') ]) ]);
			return sync();
		}
		if (sel.kind === 'auto') {
			kids.push(E('h5', {}, [ _('Automatic (recommended)') ]), E('p', {}, [ autoSub() ]));
		}
		else if (sel.kind === 'generic') {
			kids.push(E('h5', {}, [ genText ]), E('p', {}, [ _('Answers as the maker\'s ONTs do, with no model\'s own values.') ]));
		}
		else if (sel.kind === 'name') {
			kids.push(E('h5', {}, [ sel.value ]));
		}
		else if (sel.kind === 'profile') {
			const p = sel.profile || {};
			kids.push(E('h5', {}, [ String(p.label || p.name || sel.value) ]), profileSub(p),
				E('p', {}, [ _('A custom profile of this module: its values are set on the ONT Profile page.') ]));
		}
		else {
			const r = sel.row, d = devOfSel();
			kids.push(E('h5', {}, [ d ? withSp(devLabel(d), spOf(d)) + ppfid.mark(d.g, d.l) : withSp(r.title, r.sp) + r.mark ]));
			if (r.versions) {
				const vs = E('select', { 'class': 'cbi-input-select', 'id': 'ppm-version' },
					[ E('option', { 'value': '' }, [ _('Choose a version') ]) ].concat(r.versions.map(function(v) {
						const vd = r.devices.filter(function(d) { return d.name === v.name; })[0] || {};
						return E('option', { 'value': v.name }, [ (r.sp ? v.text : withSp(v.text, spOf(vd))) + ppfid.mark(vd.g, vd.l) ]);
					})));
				vs.value = sel.version || '';
				vs.addEventListener('change', function() { sel.version = vs.value || null; drawDetail(); const f = document.getElementById('ppm-version'); if (f) f.focus(); });
				kids.push(E('div', { 'class': 'ppm-ver' }, [ E('label', { 'for': 'ppm-version' }, [ _('Version') ]), vs ]));
			}
			if (d)
				kids.push(ppfid.statement((pe && pe.name === d.name && pe.fidelity) ? pe.fidelity : ppfid.of(d)) || '');
			kids.push.apply(kids, facts(d));
		}
		ppt.content(detail, kids);
		sync();
	};
	const use = function(d) {
		if (!canUse())
			return;
		const v = valueOfSel();
		const dev = devOfSel();
		d.close();
		if (o.onUse)
			o.onUse({ value: v, device: dev });
	};
	const makerFilter = function() {
		const count = {}, nl = fill ? 0 : profiles.length;
		rows.forEach(function(r) { if (r.maker) count[r.maker] = (count[r.maker] || 0) + 1; });
		const list = Object.keys(count).sort(function(a, b) { return count[b] - count[a] || a.localeCompare(b); });
		return { label: _('Maker'), value: '', options: [ [ '', _('All makers') ] ].concat(nl ? [ [ '\u0001local', (gpon.profileGroup('profiles').title || '') + ' (' + nl + ')' ] ] : [],
			list.map(function(m) { return [ m, m + ' (' + count[m] + ')' ]; })) };
	};
	const build = function() {
		rows = models(lib);
		makers = (lib && lib.makers) || {};
		const nmk = {};
		rows.forEach(function(r) { if (r.maker) nmk[r.maker] = true; });
		sl = gpon.searchList({
			label: _('The operator\'s ONT model'),
			placeholder: _('Maker, model, equipment ID or operator'),
			filter: failed ? null : makerFilter(),
			max: 50,
			items: items,
			empty: function(q) { return (fill && !String(q || '').trim()) ? _('No model is suggested for this module\'s identity. Search, or choose a maker.')
				: _('No model matches. Choose Automatic and set the values on ONU Configuration › What the OLT sees.'); },
			status: function(shown, total) {
				if (failed)
					return (total > shown) ? _('Showing %d of %d. Type more to narrow the list.').format(shown, total) : '';
				const q = sl && sl.input.value.trim(), mk = sl && sl.select && sl.select.value;
				if (!q && !mk)
					return _('%d models from %d makers. Search, or choose a maker.').format(rows.length, Object.keys(nmk).length);
				return (total > shown) ? _('Showing %d of %d. Type more to narrow the list.').format(shown, total)
					: N_(total, '%d model found.', '%d models found.').format(total);
			},
			onChoose: function(it, again) {
				const nv = { kind: it.kind, row: it.row || null, value: it.value || null, version: null, profile: it.profile || null };
				if (nv.kind === 'row' && nv.row.versions) {
					const saved = String(o.value || '');
					nv.version = nv.row.devices.some(function(d) { return d.name === saved; }) ? saved : null;
				}
				const same = again && sel && sel.kind === nv.kind && sel.row === nv.row && sel.value === nv.value;
				if (!same)
					sel = nv;
				drawDetail();
				if (again && canUse() && dlg)
					use(dlg);
			}
		});
		return sl;
	};
	const preselect = function() {
		const saved = String(o.value || '');
		if (fill && !saved)
			return;
		if (!saved) { sl.choose('auto'); return; }
		if (saved === 'generic') { sl.choose('generic'); return; }
		const r = rows.filter(function(x) { return x.devices.some(function(d) { return d.name === saved; }); })[0];
		if (r)
			sl.choose('r:' + r.key);
		else if (profiles.some(function(p) { return p.name === saved; }))
			sl.choose('p:' + saved);
		else
			sl.choose('n:' + saved);
	};
	const body = E('div', { 'class': 'ppm' });
	const draw = function() {
		build();
		ppt.content(errBox, failed ? E('div', { 'class': 'ppm-err' }, [ gpon.notice('warn', [ E('p', {}, [ _('The list of models cannot be read now.') ]) ]),
			E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-neutral', 'click': function() {
				libCache = null;
				failed = false;
				sl.input.disabled = true;
				library(pe).then(function(r) { lib = (r && !r.error) ? r : null; failed = !lib; draw(); sl.input.focus(); });
			} }, [ _('Try again') ]) ]) : []);
		ppt.content(body, [ errBox, sl.node, rows.some(function(r) { return r.mark; }) ? ppfid.legend() : '', detail ]);
		sl.refresh();
		preselect();
		/* the serial number's maker's models stay in view at the top under their line while the saved choice is Automatic (choosing it
		 * scrolled the list down to it) */
		if (!fill && !String(o.value || '') && makerRows(rows, makerCode).rows.length) {
			const l = sl.node.querySelector('.gpa-sl-list');
			if (l)
				l.scrollTop = 0;
		}
		drawDetail();
	};
	dlg = gpon.dialog({ title: _('The operator\'s ONT model'), wide: true, stack: !!o.stack, opener: o.opener || null,
		body: [ body ],
		actions: [ { label: _('Cancel'), cancel: true },
			{ label: useLabel, cls: 'cbi-button-action important ppm-use', disabled: true, fn: function(d) { use(d); } } ] });
	ppt.content(body, [ E('p', { 'class': 'spinning' }, [ _('Reading the list of models…') ]) ]);
	return library(pe).then(function(r) {
		lib = (r && !r.error) ? r : null;
		failed = !lib;
		if (!dlg.node || !dlg.node.isConnected || !body.isConnected)
			return dlg;
		draw();
		sl.input.focus();
		return dlg;
	});
}

return baseclass.extend({
	library: library,
	forget: forget,
	search: search,
	spOf: spOf,
	open: open
});
