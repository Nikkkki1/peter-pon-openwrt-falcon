// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require tools.pp_theme as ppt';
'require tools.pp_foreign as ppf';


function injectStyle() {
	ppt.css('ppd', [
		'.ppd-grp { margin:.35em 0; border:1px solid var(--border-color-low, rgba(127,127,127,.22)); border-radius:10px; padding:.2em .7em }',
		'.ppd-grp > summary { cursor:pointer; padding:.35em 0; font-weight:600 }',
		'.ppd-ways > summary { cursor:pointer; color:var(--pp-muted-fg, #5f6b7a); font-size:92% } .ppd-ways .ppd-list li { padding:.1em 0; font-size:92% }',
		'.ppd-grp > summary .ppd-what { font-weight:normal; color:var(--pp-muted-fg, #5f6b7a); font-size:92% }',
		'.ppd-list { list-style:none; margin:.2em 0 .5em; padding:0; display:flex; flex-direction:column; gap:.35em }',
		'.ppd-st { display:flex; flex-wrap:wrap; gap:.3em .8em; align-items:center; margin:0; padding:.35em 0; color:inherit; ' +
			'border-top:1px solid var(--border-color-low, rgba(127,127,127,.15)) }',
		'.ppd-st:first-child { border-top:0 }',
		'.ppd-st > .ppd-txt { flex:1 1 18em; min-width:0; overflow-wrap:anywhere }',
		'.ppd-txt.ppd-clamp { display:-webkit-box; -webkit-line-clamp:2; -webkit-box-orient:vertical; overflow:hidden }',
		'.ppd-recs td { padding:.15em .3em; vertical-align:middle } .ppd-recs input[type="text"] { width:6.5em !important; min-width:0 }',
		'.ppd-recs .ppd-acts { flex-wrap:nowrap } .ppd-recs input.ppd-num { width:5em !important } .ppd-recs .ppd-rec-at { min-width:14em }',
		'.ppd-recs td:first-child { white-space:nowrap }',
		'.ppd-rec-more { display:flex; flex-wrap:wrap; gap:.4em 1.2em; align-items:center } .ppd-rec-more label { display:inline-flex; gap:.4em; align-items:center }',
		'.ppd-rec-more input[type="text"] { width:8em !important } .ppd-rec-more label:last-child input[type="text"] { width:24em !important; max-width:100% }',
		'.ppd-st.ppd-own > .ppd-txt { color:var(--pp-muted-fg, #5f6b7a) }',
		'.ppd-src { font-size:85%; color:var(--pp-muted-fg, #5f6b7a); font-family:inherit }',
		'.ppd-acts { display:flex; flex-wrap:wrap; gap:.35em }',
		'.ppd-form { flex:1 1 100%; min-width:0; padding:.5em .7em; margin:.2em 0; border-radius:8px; ' +
			'border:1px dashed var(--border-color-medium, rgba(127,127,127,.4)) }',
		'.ppd-f { display:flex; flex-direction:column; gap:.2em; margin:.35em 0; min-width:0 }',
		'.ppd-f > .ppd-k { font-weight:600; font-size:92% }',
		'.ppd-f > .ppd-k code { font-weight:600 }',
		'.ppd-f > .ppd-h { font-size:85%; color:var(--pp-muted-fg, #5f6b7a) }',
		'.ppd-f input[type="text"], .ppd-f select, .ppd-f textarea { width:100% !important; max-width:34em !important; box-sizing:border-box }',
		'.ppd-f textarea { font-family:monospace; font-size:90% }',
		'.ppd-sub { margin:.2em 0 .2em .6em; padding-left:.6em; border-left:2px solid var(--border-color-low, rgba(127,127,127,.25)) }',
		'.ppd-row { display:flex; flex-wrap:wrap; gap:.3em .6em; align-items:flex-start; margin:.25em 0 }',
		'.ppd-row > * { flex:1 1 9em; min-width:0 }',
		'.ppd-row > .ppd-acts { flex:0 0 auto }',
		'.ppd-ticks { display:flex; flex-wrap:wrap; gap:.25em 1em }',
		'.ppd-ticks label { display:inline-flex; align-items:center; gap:.3em; font-weight:normal }',
		'.ppd-err { flex:1 1 100%; color:var(--pp-err-fg, var(--error-color-high, #c62828)); font-size:92% }',
		'.ppd-err:empty { display:none }',
		'.ppd-add { display:flex; flex-wrap:wrap; gap:.4em .8em; align-items:center; margin:.6em 0 .2em }',
		'.ppd-add > select { flex:0 1 26em; min-width:0; max-width:100% }',
		'.ppd-more > summary { cursor:pointer; font-size:92% }',
		/* the studio: the three doors, the search's places, editing in place, the card */
		'.ppd-doors { display:grid; grid-template-columns:repeat(auto-fit, minmax(min(100%, 15em), 1fr)); gap:.8em; margin:.6em 0 }',
		'.ppd-door { padding:.8em .9em; border-radius:12px; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)) }',
		'.ppd-door > h5 { margin:0 0 .3em; font-size:1.05em }',
		'.ppd-door .ppd-q { width:100% !important; max-width:none !important; box-sizing:border-box }',
		'.ppd-drop { padding:.8em; border:2px dashed var(--border-color-medium, rgba(127,127,127,.4)); border-radius:10px; overflow-wrap:anywhere }',
		'.ppd-drop.ppd-over { border-color:var(--primary-color-high, #1976d2) }',
		'.ppd-hitlist { list-style:none; margin:.3em 0; padding:0; display:flex; flex-direction:column; gap:.4em }',
		'.ppd-hit { display:flex; flex-wrap:wrap; gap:.3em .8em; align-items:center; margin:0; padding:.5em .7em; color:inherit; ' +
			'border:1px solid var(--border-color-low, rgba(127,127,127,.22)); border-radius:10px }',
		'.ppd-hit > .ppd-hit-t { flex:1 1 18em; min-width:0; overflow-wrap:anywhere }',
		'.ppd-hit.ppd-editing { border-width:2px }',
		'.ppd-hit > .ppd-row, .ppd-hit > .ppd-check, .ppd-hit > .ppd-more, .ppd-hit > .ppd-note { flex:1 1 100% }',
		'.ppd-note { display:-webkit-box; -webkit-line-clamp:2; -webkit-box-orient:vertical; overflow:hidden; font-size:92% }',
		'.ppd-check { min-height:1.4em }',
		'.ppd-ok { color:var(--pp-ok-fg, var(--success-color-high, #2e7d32)); font-weight:600 }',
		'.ppd-bad { color:var(--pp-err-fg, var(--error-color-high, #c62828)) }',
		'.ppd-card > h4 { margin:0 0 .4em }',
		'.ppd-card-sum { font-weight:600; margin:.2em 0 .4em }',
		'.ppd-changes { list-style:none; margin:.2em 0 .6em; padding:0; display:flex; flex-direction:column; gap:.35em }',
		'.ppd-changes > li { display:flex; gap:.5em; align-items:center; justify-content:space-between; margin:0; color:inherit; overflow-wrap:anywhere }',
		'.ppd-scroll { overflow-x:auto }',
		'.ppd-whose { display:flex; flex-wrap:wrap; gap:.3em 1.2em; align-items:center; margin:.4em 0 }',
		'.ppd-whose label { display:inline-flex; align-items:center; gap:.35em; font-weight:normal }',
		/* an entity the original does not have: the class and its name on one line, the values a table */
		'.ppd-shown-cls { display:flex; flex-wrap:wrap; gap:.3em .8em; align-items:center }',
		'.ppd-shown input.ppd-num { width:8em !important; max-width:100% !important }',
		'.ppd-shown-name { font-weight:600 }',
		/* (one line an attribute: its number, its name, its bytes, its field; on a narrow screen the field under its name) */
		'.ppd-shown-vals { display:grid; grid-template-columns:auto minmax(0, max-content) auto auto; gap:.3em .7em; align-items:center; justify-content:start }',
		'.ppd-shown-row { display:contents }',
		'.ppd-shown-hd { font-weight:600; font-size:92% }',
		'.ppd-shown-vals .ppd-shown-n { white-space:nowrap; text-align:right }',
		'.ppd-shown-vals .ppd-shown-v { min-width:0 }',
		'.ppd-shown-vals input.ppd-hex { width:auto !important; max-width:100% !important; font-family:monospace; box-sizing:border-box }',
		'@media (max-width:40em) { .ppd-shown-vals { grid-template-columns:auto minmax(0, 1fr) auto } .ppd-shown-vals .ppd-shown-v { grid-column:2 / -1 } ' +
			'.ppd-shown-vals .ppd-shown-hd-v { display:none } }'
	]);
}

function tables(schema) {
	const out = {};
	((schema && Array.isArray(schema.doc)) ? schema.doc : []).forEach(function(t) { if (t && t.id) out[t.id] = t; });
	return out;
}

function clone(x) { return (x === undefined) ? undefined : JSON.parse(JSON.stringify(x)); }
function same(a, b) { return JSON.stringify(a) === JSON.stringify(b); }
function isObj(x) { return x != null && typeof x === 'object' && !Array.isArray(x); }

/* a value in short words: an object's members `k v`, a list's items, cut at 220 characters */
function brief(v) {
	let t;
	if (isObj(v))
		t = Object.keys(v).map(function(k) { const x = v[k]; return k + ' ' + ((x != null && typeof x === 'object') ? JSON.stringify(x) : String(x)); }).join(' · ');
	else if (Array.isArray(v))
		t = v.map(function(x) { return (x != null && typeof x === 'object') ? JSON.stringify(x) : String(x); }).join(', ');
	else
		t = String(v);
	return (t.length > 220) ? t.slice(0, 219) + '…' : t;
}

/* ---------------------------------------------------------------- one member's field, by its form */
function inputText(value, ph) {
	return E('input', { 'type': 'text', 'class': 'cbi-input-text', 'value': (value == null) ? '' : String(value), 'placeholder': ph || '' });
}

function numOf(s) {
	const t = String(s).trim();
	if (t === '')
		return undefined;
	if (/^-?[0-9]+$/.test(t))
		return +t;
	if (/^0x[0-9a-f]+$/i.test(t))
		return parseInt(t, 16);
	return t;   /* (kept as typed: the loader refuses it in its own words) */
}

function selectOf(opts, value) {
	const s = E('select', { 'class': 'cbi-input-select' }, opts.map(function(o) { return E('option', { 'value': o[0] }, [ o[1] ]); }));
	s.value = (value == null) ? '' : String(value);
	if (s.value !== String(value == null ? '' : value) && value != null) {   /* a value the options lack: kept, shown */
		s.appendChild(E('option', { 'value': String(value) }, [ String(value) ]));
		s.value = String(value);
	}
	return s;
}

function layoutOf(ctx) {
	const c = (ctx && typeof ctx.cls === 'function') ? ctx.cls() : null;
	return (c != null && ctx.layouts) ? ctx.layouts[String(c)] || null : null;
}

function attrSize(ctx, n) {
	const lo = layoutOf(ctx);
	const a = (lo && Array.isArray(lo.attrs)) ? lo.attrs.filter(function(x) { return x && +x.n === +n; })[0] : null;
	return a ? +a.size || null : null;
}

function field(form, value, ctx) {
	ctx = ctx || {};
	const f = form || { t: 'json' };
	switch (f.t) {
	case 'num': case 'instance': case 'class': {
		let ph = (f.t === 'class') ? _('class 0..65535') : (f.t === 'instance') ? _('instance 0..65535')
			: (f.min != null && f.max != null) ? '%d..%d'.format(f.min, f.max) : '';
		const i = inputText(value, ph);
		if (f.t === 'class' && ctx.layouts) {
			const id = 'ppd-cls-' + (++fieldSeq);
			i.setAttribute('list', id);
			const dl = E('datalist', { 'id': id }, Object.keys(ctx.layouts).map(function(c) {
				return E('option', { 'value': c }, [ c + ' ' + String(ctx.layouts[c].name || '') ]);
			}));
			return { node: E('div', {}, [ i, dl ]), input: i, get: function() { return numOf(i.value); } };
		}
		return { node: i, input: i, get: function() { return numOf(i.value); } };
	}
	case 'bool': {
		const s = selectOf([ [ '', '—' ], [ 'true', 'true' ], [ 'false', 'false' ] ], (value == null) ? '' : String(value));
		return { node: s, get: function() { return (s.value === '') ? undefined : (s.value === 'true') ? true : (s.value === 'false') ? false : s.value; } };
	}
	case 'word': {
		const s = selectOf([ [ '', '—' ] ].concat((f.words || []).map(function(w) { return [ String(w), String(w) ]; })), value);
		return { node: s, get: function() { return (s.value === '') ? undefined : s.value; } };
	}
	case 'attr': {
		const lo = layoutOf(ctx);
		if (lo && Array.isArray(lo.attrs) && lo.attrs.length) {
			const s = selectOf([ [ '', '—' ] ].concat(lo.attrs.map(function(a) {
				return [ String(a.n), '%d %s (%d B)'.format(+a.n, String(a.name || ''), +a.size || 0) ];
			})), value);
			return { node: s, get: function() { return numOf(s.value); } };
		}
		const i = inputText(value, _('attribute 1..16'));
		return { node: i, get: function() { return numOf(i.value); } };
	}
	case 'hex': {
		const n = (f.bytes === 'attr') ? ((typeof ctx.attr === 'function') ? attrSize(ctx, ctx.attr()) : null) : f.bytes;
		const i = inputText(value, n ? _('hex, %d bytes').format(n) : _('hex'));
		return { node: i, get: function() { const t = i.value.trim().replace(/\s+/g, ''); return (t === '') ? undefined : t.toLowerCase(); } };
	}
	case 'coord': {
		const id = 'ppd-crd-' + (++fieldSeq), i = inputText(value, _('coordinate'));
		i.setAttribute('list', id);
		const dl = E('datalist', { 'id': id }, ((ctx.schema && ctx.schema.cells) || []).map(function(c) {
			return E('option', { 'value': c.coord }, [ c.coord + ' ' + String(c.name || '') ]);
		}));
		return { node: E('div', {}, [ i, dl ]), get: function() { const t = i.value.trim(); return (t === '') ? undefined : t; } };
	}
	case 'bigtext': case 'json': {
		const big = f.t === 'bigtext';
		const ta = E('textarea', { 'class': 'cbi-input-textarea', 'rows': big ? 8 : 3 }, [ (value == null) ? '' : big ? String(value) : JSON.stringify(value) ]);
		return { node: ta, get: function() {
			const t = ta.value;
			if (t.trim() === '')
				return undefined;
			if (big)
				return t;
			try { return JSON.parse(t); } catch (e) { return t; }
		} };
	}
	case 'list':
		if (f.of && f.of.t === 'mode' && ctx.modes && ctx.modes.length)
			return modeTicks(value, ctx);
		return listField(f, value, ctx);
	case 'map':
		return mapField(f, value, ctx);
	case 'objs':
		return objsField(f, value, ctx);
	case 'obj':
		return objField(f.of || [], value, ctx);
	case 'doc': {
		const parsed = (typeof value === 'string') ? (function() { try { return JSON.parse(value); } catch (e) { return null; } })() : null;
		if (!isObj(parsed))
			return field({ t: 'bigtext' }, value, ctx);
		const o = objField(f.of || [], parsed, ctx);
		return { node: o.node, get: function() { const v = o.get(); return (v === undefined) ? undefined : JSON.stringify(v); } };
	}
	case 'records':
		return recordsField(f, value, ctx);
	default: {   /* text, mode, action and a form this page does not know yet: text */
		const ph = (f.len != null) ? _('%d characters').format(f.len) : (f.max != null) ? _('at most %d characters').format(f.max) : '';
		const i = inputText(value, ph);
		if (f.t === 'mode' && ctx.modes && ctx.modes.length) {
			const id = 'ppd-mode-' + (++fieldSeq);
			i.setAttribute('list', id);
			return { node: E('div', {}, [ i, E('datalist', { 'id': id }, ctx.modes.map(function(m) { return E('option', { 'value': m.name }); })) ]),
				get: function() { const t = i.value; return (t === '') ? undefined : t; } };
		}
		return { node: i, get: function() { const t = i.value; return (t === '') ? undefined : t; } };
	}
	}
}
let fieldSeq = 0;

function rmButton(fn) {
	return E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-remove', 'title': _('Remove'), 'click': fn }, [ '×' ]);
}

function addButton(label, fn) {
	return E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-add', 'click': fn }, [ label ]);
}

/* the document's modes, ticked (none ticked: the statement holds under every OLT) */
function modeTicks(value, ctx) {
	const have = Array.isArray(value) ? value.map(String) : [];
	const boxes = ctx.modes.map(function(m) {
		const b = E('input', { 'type': 'checkbox', 'value': m.name });
		b.checked = have.indexOf(m.name) >= 0;
		return E('label', {}, [ b, ' ', m.name + (m.when ? ' (' + m.when + ')' : '') ]);
	});
	return { node: E('div', {}, [ E('div', { 'class': 'ppd-ticks' }, boxes),
		E('div', { 'class': 'ppd-h' }, [ _('If no boxes are ticked, this applies to every OLT.') ]) ]),
		get: function() {
			const v = boxes.map(function(l) { return l.querySelector('input'); }).filter(function(b) { return b.checked; }).map(function(b) { return b.value; });
			return v.length ? v : undefined;
		} };
}

function listField(f, value, ctx) {
	const box = E('div', { 'class': 'ppd-sub' }), items = [];
	const add = function(v) {
		const fl = field(f.of || { t: 'text' }, v, ctx);
		const row = E('div', { 'class': 'ppd-row' }, [ fl.node, E('div', { 'class': 'ppd-acts' }, [ rmButton(function() {
			items.splice(items.indexOf(it), 1); row.remove(); }) ]) ]);
		const it = { fl: fl, row: row };
		items.push(it);
		box.insertBefore(row, more);
	};
	const more = addButton(_('Add an item'), function() { add(undefined); });
	box.appendChild(more);
	(Array.isArray(value) ? value : (value != null ? [ value ] : [])).forEach(add);
	return { node: box, get: function() {
		const v = items.map(function(it) { return it.fl.get(); }).filter(function(x) { return x !== undefined; });
		return v.length ? v : undefined;
	} };
}

function mapField(f, value, ctx) {
	const box = E('div', { 'class': 'ppd-sub' }), items = [];
	const add = function(k, v) {
		const kf = field(f.key || { t: 'text' }, k, ctx);
		const vctx = Object.assign({}, ctx, { attr: function() { return kf.get(); } });
		const vf = field(f.val || { t: 'json' }, v, vctx);
		const row = E('div', { 'class': 'ppd-row' }, [ kf.node, vf.node, E('div', { 'class': 'ppd-acts' }, [ rmButton(function() {
			items.splice(items.indexOf(it), 1); row.remove(); }) ]) ]);
		const it = { kf: kf, vf: vf };
		items.push(it);
		box.insertBefore(row, more);
		/* a value whose form reads the key (an attribute's hex: its width) follows the key */
		if (/"attr"/.test(JSON.stringify(f.val || {})))
			kf.node.addEventListener('change', function() {
				const nv = field(f.val, it.vf.get(), vctx);
				row.replaceChild(nv.node, it.vf.node);
				it.vf = nv;
			});
	};
	const more = addButton(_('Add an entry'), function() { add(undefined, undefined); });
	box.appendChild(more);
	if (isObj(value))
		Object.keys(value).forEach(function(k) { add(k, value[k]); });
	return { node: box, get: function() {
		const out = {};
		let n = 0;
		items.forEach(function(it) {
			const k = it.kf.get(), v = it.vf.get();
			if (k !== undefined && v !== undefined) { out[String(k)] = v; n++; }
		});
		return n ? out : undefined;
	} };
}

/* the table among `ids` an object is of: the one whose members hold all its keys, else the first */
function tableFor(T, ids, value) {
	const ks = isObj(value) ? Object.keys(value) : [];
	const hit = ids.filter(function(id) { const t = T[id]; return t && ks.every(function(k) { return t.members.some(function(m) { return m.k === k; }); }); });
	return hit[0] || ids[0];
}

/* a table's name among alternatives: the members it has that the others lack */
function altLabel(T, ids, id) {
	const own = (T[id] ? T[id].members : []).map(function(m) { return m.k; });
	const others = {};
	ids.forEach(function(x) { if (x !== id && T[x]) T[x].members.forEach(function(m) { others[m.k] = true; }); });
	const d = own.filter(function(k) { return !others[k]; });
	return (T[id] ? T[id].what + ': ' : '') + (d.length ? d.slice(0, 4).join(', ') : id);
}

function objsField(f, value, ctx) {
	const box = E('div', { 'class': 'ppd-sub' }), items = [];
	const add = function(v) {
		const of = f.of || [];
		const o = objField([ tableFor(ctx.T, of, v) ], v, ctx);
		const row = E('div', { 'class': 'ppd-row' }, [ o.node, E('div', { 'class': 'ppd-acts' }, [ rmButton(function() {
			items.splice(items.indexOf(it), 1); row.remove(); }) ]) ]);
		const it = { o: o };
		items.push(it);
		box.insertBefore(row, more);
	};
	const more = addButton(_('Add an item'), function() { add({}); });
	box.appendChild(more);
	(Array.isArray(value) ? value : []).forEach(add);
	return { node: box, get: function() {
		const v = items.map(function(it) { return it.o.get(); }).filter(function(x) { return x !== undefined; });
		return v.length ? v : undefined;
	} };
}

/* an object of the tables `ids` (their members together): the members it holds first, the others under "More members" (open for a
 * new, empty object); an attr /
 * hex-of-attr field reads the object's own class member for its layout (re-drawn when the class changes) */
function objField(ids, value, ctx) {
	const T = ctx.T || {}, v = isObj(value) ? value : {};
	const members = [];
	ids.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) {
		if (!members.some(function(x) { return x.k === m.k; }) && !(m.t && m.t.never) && P(m).level !== 'fixed')
			members.push(m);
	}); });
	const box = E('div', {}), more = E('div', {}), fields = {};
	let clsKey = null;
	members.forEach(function(m) { if (m.t && m.t.t === 'class' && clsKey == null) clsKey = m.k; });
	const octx = Object.assign({}, ctx, { cls: function() { return (clsKey && fields[clsKey]) ? fields[clsKey].get() : v[clsKey]; } });
	const build = function(m, val) {
		const fl = field(m.t, val, octx);
		const pp = P(m);
		const node = E('div', { 'class': 'ppd-f', 'data-member': m.k }, [ E('div', { 'class': 'ppd-k' }, [ pp.label ? _(pp.label) : E('code', {}, [ m.k ]) ]),
			(pp.help || m.f) ? E('div', { 'class': 'ppd-h' }, [ pp.help ? _(pp.help) : String(m.f) ]) : '', fl.node ]);
		fields[m.k] = { get: fl.get, node: node, m: m };
		return node;
	};
	/* (shown: what it holds and its basic members; behind "more": the advanced ones it does not hold) */
	const held = members.filter(function(m) { return m.k in v || P(m).level !== 'advanced'; }), rest = members.filter(function(m) { return !(m.k in v) && P(m).level === 'advanced'; });
	held.forEach(function(m) { box.appendChild(build(m, v[m.k])); });
	rest.forEach(function(m) { more.appendChild(build(m, undefined)); });
	if (rest.length)
		box.appendChild(E('details', { 'class': 'ppd-more' }, [ E('summary', {}, [ N_(rest.length, '%d more', '%d more').format(rest.length) ]), more ]));
	/* the class changed: the attribute pickers and the hex widths of this object follow it */
	const redraw = function() {
		Object.keys(fields).forEach(function(k) {
			const m = fields[k].m, t = m.t || {};
			if (k === clsKey || !/"(attr|hex)"/.test(JSON.stringify(t)))
				return;
			const val = fields[k].get(), old = fields[k].node, parent = old.parentNode;
			parent.replaceChild(build(m, val), old);
		});
	};
	if (clsKey)
		box.addEventListener('change', function(ev) {
			if (fields[clsKey] && fields[clsKey].node.contains(ev.target))
				redraw();
		});
	return { node: box, get: function() {
		const out = {};
		let n = 0;
		members.forEach(function(m) {
			const x = fields[m.k] ? fields[m.k].get() : undefined;
			if (x !== undefined) { out[m.k] = x; n++; }
		});
		/* (members the schema does not name are kept as they were: the loader judges them) */
		Object.keys(v).forEach(function(k) { if (!members.some(function(m) { return m.k === k; })) { out[k] = v[k]; n++; } });
		return n ? out : undefined;
	} };
}

/* the packed records of an upload plan: one row a record — the entity by its name and number, its place, the attributes the record
 * carries by their names (the mask beside, small); the record's kind and its value bytes under the row's "more" — reorderable
 * (up / down), removable, added. The fields and their widths are the schema's (f.fields, f.body) */
function recordsField(f, value, ctx) {
	const fl = Array.isArray(f.fields) ? f.fields : [];
	const recs = [];
	const hex = String(value || '').toLowerCase();
	let o = 0;
	const total = fl.reduce(function(s, x) { return s + (+x[1] || 0); }, 0);
	while (total && o + total * 2 <= hex.length) {
		const r = {};
		let p = o;
		fl.forEach(function(x) { r[x[0]] = parseInt(hex.slice(p, p + x[1] * 2), 16); p += x[1] * 2; });
		const blen = (f.body && r[f.body] != null) ? r[f.body] : 0;
		r.body = hex.slice(p, p + blen * 2);
		recs.push(r);
		o = p + blen * 2;
	}
	const tail = hex.slice(o);   /* (bytes past the last whole record: kept, the loader judges them) */
	/* the columns: the entity (the first field), its place (the second), the attributes (the third, a mask); every other field and the
	 * value bytes under "more" */
	const own = fl.filter(function(x) { return x[0] !== f.body; }).map(function(x) { return x[0]; });
	const kC = own[0], kI = own[1], kM = own[2], rest = own.slice(3);
	const body = E('tbody', {});
	const head = E('tr', {}, [ E('th', {}, [ _('Entity') ]), E('th', {}, [ _('Instance') ]), E('th', {}, [ _('Attributes in this record') ]), E('th', {}, [ '' ]) ]);
	const rows = [];
	const names = function(r) {
		const lo = (ctx.layouts || {})[String(numOf(r.inp[kC].value))], m = numOf(r.inp[kM].value);
		if (typeof m !== 'number') return [ '' ];
		const ns = [];
		for (let n = 1; n <= 16; n++) {
			if (!(m & (0x8000 >> (n - 1)))) continue;
			const a = lo && (lo.attrs || []).filter(function(x) { return +x.n === n; })[0];
			ns.push(a && a.name ? String(a.name) : _('value %d').format(n));
		}
		return [ ns.length ? ns.join(', ') : _('none'), ' ', E('small', { 'class': 'ppd-h' }, [ '0x' + ('0000' + m.toString(16)).slice(-4) ]) ];
	};
	const draw = function() {
		const out = [];
		rows.forEach(function(r, i) {
			const lo = (ctx.layouts || {})[String(numOf(r.inp[kC].value))];
			const at = E('td', { 'class': 'ppd-rec-at' }, names(r));
			r.inp[kM].oninput = function() { ppt.content(at, names(r)); };
			r.inp[kC].oninput = function() { ppt.content(at, names(r)); };
			const more = E('button', { 'type': 'button', 'class': 'btn cbi-button', 'aria-expanded': r.open ? 'true' : 'false',
				'click': function() { r.open = !r.open; draw(); } }, [ r.open ? _('less') : _('more') ]);
			out.push(E('tr', { 'data-rec': String(i) }, [
				E('td', {}, [ E('span', {}, [ lo && lo.name ? String(lo.name) + ' ' : '' ]), r.inp[kC] ]),
				E('td', {}, [ r.inp[kI] ]),
				at,
				E('td', {}, [ E('div', { 'class': 'ppd-acts' }, [
					E('button', { 'type': 'button', 'class': 'btn cbi-button', 'title': _('Move up'), 'disabled': i ? null : '', 'click': function() { rows.splice(i - 1, 0, rows.splice(i, 1)[0]); draw(); } }, [ '↑' ]),
					E('button', { 'type': 'button', 'class': 'btn cbi-button', 'title': _('Move down'), 'disabled': (i < rows.length - 1) ? null : '', 'click': function() { rows.splice(i + 1, 0, rows.splice(i, 1)[0]); draw(); } }, [ '↓' ]),
					more, rmButton(function() { rows.splice(i, 1); draw(); }) ]) ]) ]));
			if (r.open)
				out.push(E('tr', { 'data-rec-more': String(i) }, [ E('td', { 'colspan': '4' }, [ E('div', { 'class': 'ppd-rec-more' },
					[ [ kM, _('Attribute mask') ] ].concat(rest.map(function(k) { return [ k, _('Record kind') ]; })).concat([ [ 'body', _('Values, as bytes') ] ]).map(function(x) {
						return E('label', {}, [ x[1], ' ', r.inp[x[0]] ]); })) ]) ]));
		});
		ppt.content(body, out);
	};
	const mk = function(r) {
		const inp = {};
		own.forEach(function(k) { inp[k] = inputText((r[k] == null) ? '' : (k === kM ? '0x' + ('0000' + (+r[k]).toString(16)).slice(-4) : String(r[k])), ''); });
		inp.body = inputText(r.body || '', '0x…');
		[ kC, kI ].forEach(function(k) { inp[k].classList.add('ppd-num'); });
		return { inp: inp, open: false };
	};
	recs.forEach(function(r) { rows.push(mk(r)); });
	draw();
	const tbl = E('table', { 'class': 'table ppd-recs' }, [ E('thead', {}, [ head ]), body ]);
	return { node: E('div', {}, [ E('div', { 'class': 'ppd-scroll' }, [ tbl ]), addButton(_('Add a record'), function() { const r = mk({}); r.open = true; rows.push(r); draw(); }) ]),
		get: function() {
			let out = '';
			rows.forEach(function(r) {
				const b = (r.inp.body.value || '').trim().replace(/^0x/i, '').replace(/\s+/g, '').toLowerCase();
				fl.forEach(function(x) {
					let n = (x[0] === f.body) ? b.length / 2 : (numOf(r.inp[x[0]].value) || 0);
					n = (typeof n === 'number') ? n : 0;
					out += ('0'.repeat(x[1] * 2) + n.toString(16)).slice(-x[1] * 2);
				});
				out += b;
			});
			out += tail;
			return out || undefined;
		} };
}

/* ---------------------------------------------------------------- AN ENTITY THE ORIGINAL DOES NOT HAVE
 * A row of the document's list of entities whose class is in the list of classes shown by their ids alone: the module shows the
 * instance to the OLT (in its list of entities, read and written), keeps what the OLT writes and does nothing with it. Found
 * through the schema's roles, never by a member's name: `shows` (the classes shown by their ids alone), `values` (a row's values
 * equal at every instance), `in_force` (the evidence levels in force), `lines` (template texts: the instances they give), `defaults`
 * (a class entry's default bytes) — and the forms of the row's table (its class, its instances, its evidence word). */

/* the value at a path of a document (a text holding a document is read through) */
function atPath(doc, path) {
	let x = doc;
	for (let i = 0; i < path.length; i++) {
		if (x == null) return undefined;
		x = x[path[i]];
		if (typeof x === 'string' && i + 1 < path.length) { try { x = JSON.parse(x); } catch (e) { return undefined; } }
	}
	return x;
}

/* a copy of doc with val at path (remove: the member or item taken out); a text holding a document is parsed, changed, written back
 * (its trailing blank kept: the module's rows document ends with a new line, and taking a statement back gives the text as it was) */
function putAt(doc, path, val, remove) {
	const d = clone(doc);
	const go = function(x, i) {
		const k = path[i];
		if (i === path.length - 1) {
			if (Array.isArray(x)) { if (remove) x.splice(+k, 1); else if (+k >= x.length) x.push(val); else x[+k] = val; }
			else if (remove) delete x[k]; else x[k] = val;
			return;
		}
		let y = x[k];
		if (typeof y === 'string') { let q; try { q = JSON.parse(y); } catch (e) { return; } go(q, i + 1); x[k] = JSON.stringify(q) + /\s*$/.exec(y)[0]; return; }
		if (y == null) y = x[k] = /^[0-9]+$/.test(String(path[i + 1])) ? [] : {};
		go(y, i + 1);
	};
	go(d, 0);
	return d;
}

/* the place of a shown entity in doc (root: the document's member whose statements are listed) -> { path (the object holding the
 * list of classes and the rows), showsK, rowsK, tid (the row's table), clsK, idsK, evK, valK, inForce (the evidence levels' path
 * and its words) | null } or null (the model keeps no list of entities of its own) */
function shownPlace(schema, doc, root) {
	const T = tables(schema), rk = root || 'model';
	const top = (T['pf_doc.TOP_KEYS'] && T['pf_doc.TOP_KEYS'].members.filter(function(m) { return m.k === rk; })[0]) || null;
	let hit = null, inForce = null;
	const role = function(ms, r) { return ms.filter(function(m) { return P(m).role === r; })[0] || null; };
	const walk = function(obj, ids, path) {
		if (hit || !isObj(obj)) return;
		const ms = [];
		ids.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) { ms.push(m); }); });
		const fm = role(ms, 'in_force');
		if (fm && !inForce)
			inForce = { path: path.concat([ fm.k ]), words: (fm.t && fm.t.of && fm.t.of.words) || [] };
		const sm = role(ms, 'shows');
		if (sm) {
			ms.forEach(function(m) {
				const t = m.t || {};
				if (hit || t.t !== 'objs') return;
				(t.of || []).forEach(function(tid) {
					const rs = (T[tid] && T[tid].members) || [];
					const c = rs.filter(function(x) { return x.t && x.t.t === 'class'; })[0];
					const i = rs.filter(function(x) { return x.t && x.t.t === 'list' && x.t.of && x.t.of.t === 'instance'; })[0];
					const v = role(rs, 'values');
					const e = rs.filter(function(x) { return x.t && x.t.t === 'word' && (x.t.words || []).indexOf('provisional') >= 0; })[0];
					if (!hit && c && i && v && e)
						hit = { path: path, showsK: sm.k, rowsK: m.k, tid: tid, clsK: c.k, idsK: i.k, evK: e.k, valK: v.k };
				});
			});
		}
		ms.forEach(function(m) {
			const t = m.t || {}, val = obj[m.k];
			if (hit || !(m.k in obj)) return;
			if (t.t === 'obj' && isObj(val)) walk(val, t.of || [], path.concat([ m.k ]));
			else if (t.t === 'doc' && typeof val === 'string') {
				let p = null;
				try { p = JSON.parse(val); } catch (e) {}
				if (isObj(p)) walk(p, t.of || [], path.concat([ m.k ]));
			}
		});
	};
	walk(doc && doc[rk], (top && top.t && top.t.of) || [], [ rk ]);
	if (hit) hit.inForce = inForce;
	return hit;
}

/* whether the document already gives class cls an instance: a row of it in its list of entities, or a line of it in a template text
 * (the members whose role is `lines`) */
function modelHas(schema, doc, root, pl, cls) {
	const T = tables(schema), rk = root || 'model';
	if (pl) {
		const rows = atPath(doc, pl.path.concat([ pl.rowsK ]));
		if (Array.isArray(rows) && rows.some(function(r) { return isObj(r) && +r[pl.clsK] === +cls; }))
			return true;
	}
	const re = new RegExp('^(?:\\? ?)?' + (+cls) + ' ', 'm');
	let found = false;
	const top = (T['pf_doc.TOP_KEYS'] && T['pf_doc.TOP_KEYS'].members.filter(function(m) { return m.k === rk; })[0]) || null;
	const walk = function(obj, ids) {
		if (found || !isObj(obj)) return;
		ids.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) {
			const t = m.t || {}, val = obj[m.k];
			if (found || !(m.k in obj)) return;
			if (P(m).role === 'lines' && typeof val === 'string') { if (re.test(val)) found = true; return; }
			if (t.t === 'obj' && isObj(val)) return walk(val, t.of || []);
			if (t.t === 'doc' && typeof val === 'string') { let p = null; try { p = JSON.parse(val); } catch (e) {} if (isObj(p)) walk(p, t.of || []); }
		}); });
	};
	walk(doc && doc[rk], (top && top.t && top.t.of) || []);
	return found;
}

/* why class cls cannot be shown — the first that applies, as a sentence — or null */
function shownWhyNot(schema, layouts, doc, root, pl, cls) {
	const C = (schema && schema.classes) || {};
	if (!(layouts && layouts[String(cls)]))
		return _('The module does not know this class.');
	if ((C.module_made || []).indexOf(+cls) >= 0 || (C.engine_owned || []).indexOf(+cls) >= 0)
		return _('The module makes this entity itself.');
	if (modelHas(schema, doc, root, pl, cls))
		return _('The model already has this entity. Search for it to change its values.');
	return null;
}

/* the defaults the document gives class cls: { attribute: hex } — the class entry's member whose role is `defaults`, each item's
 * attribute (form attr) and bytes (form hex) */
function shownDefaults(schema, doc, root, cls) {
	const T = tables(schema), rk = root || 'model', out = {};
	const top = (T['pf_doc.TOP_KEYS'] && T['pf_doc.TOP_KEYS'].members.filter(function(m) { return m.k === rk; })[0]) || null;
	const obj = doc && doc[rk];
	((top && top.t && top.t.of) || []).forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) {
		const t = m.t || {};
		if (t.t !== 'objs' || !isObj(obj) || !Array.isArray(obj[m.k])) return;
		obj[m.k].forEach(function(it) {
			const tid = tableFor(T, t.of || [], it), ms = (T[tid] && T[tid].members) || [];
			const c = ms.filter(function(x) { return x.t && x.t.t === 'class'; })[0], dm = ms.filter(function(x) { return P(x).role === 'defaults'; })[0];
			if (!c || !dm || !isObj(it) || +it[c.k] !== +cls || !Array.isArray(it[dm.k])) return;
			const its = (T[((dm.t && dm.t.of) || [])[0]] || {}).members || [];
			const an = its.filter(function(x) { return x.t && x.t.t === 'attr'; })[0], hm = its.filter(function(x) { return x.t && x.t.t === 'hex'; })[0];
			if (an && hm) it[dm.k].forEach(function(d) { if (isObj(d) && d[an.k] != null && typeof d[hm.k] === 'string') out[String(d[an.k])] = d[hm.k].toLowerCase(); });
		});
	}); });
	return out;
}

/* doc with the shown entity written: its row (class, evidence provisional, its instance, the values given), its class in the list of
 * classes shown by their ids alone (ascending), provisional among the evidence levels in force */
function shownAdd(schema, doc, pl, cls, inst, vals) {
	const T = tables(schema), row = {};
	((T[pl.tid] && T[pl.tid].members) || []).forEach(function(m) {   /* (the table's member order) */
		if (m.k === pl.clsK) row[m.k] = +cls;
		else if (m.k === pl.evK) row[m.k] = 'provisional';
		else if (m.k === pl.idsK) row[m.k] = [ +inst ];
		else if (m.k === pl.valK && Object.keys(vals).length) row[m.k] = vals;
	});
	const rows = atPath(doc, pl.path.concat([ pl.rowsK ]));
	let d = putAt(doc, pl.path.concat([ pl.rowsK, String(Array.isArray(rows) ? rows.length : 0) ]), row);
	const sh = atPath(d, pl.path.concat([ pl.showsK ]));
	const list = Array.isArray(sh) ? sh.map(Number) : [];
	if (list.indexOf(+cls) < 0) {
		list.push(+cls);
		d = putAt(d, pl.path.concat([ pl.showsK ]), list.sort(function(a, b) { return a - b; }));
	}
	if (pl.inForce) {
		const cur = atPath(d, pl.inForce.path), have = Array.isArray(cur) ? cur : [];
		if (have.indexOf('provisional') < 0) {
			const w = pl.inForce.words.length ? pl.inForce.words : [ 'model', 'maker', 'provisional' ];
			d = putAt(d, pl.inForce.path, w.filter(function(x) { return x === 'provisional' || have.indexOf(x) >= 0; }));
		}
	}
	return d;
}

/* doc with the shown entity's row at rowPath taken out, and what adding it wrote: its class from the list of classes shown by their
 * ids alone when no row of it is left (the list itself when it is then empty), provisional from the levels in force when no row
 * carries it and the document as opened (opened) did not hold it */
function shownRemove(schema, doc, pl, rowPath, opened) {
	const r = atPath(doc, rowPath), cls = isObj(r) ? +r[pl.clsK] : null;
	let d = putAt(doc, rowPath, undefined, true);
	const rows = atPath(d, pl.path.concat([ pl.rowsK ])) || [];
	if (cls != null && !rows.some(function(x) { return isObj(x) && +x[pl.clsK] === cls; })) {
		const sh = atPath(d, pl.path.concat([ pl.showsK ]));
		const left = (Array.isArray(sh) ? sh : []).filter(function(c) { return +c !== cls; });
		d = left.length ? putAt(d, pl.path.concat([ pl.showsK ]), left) : putAt(d, pl.path.concat([ pl.showsK ]), undefined, true);
	}
	if (pl.inForce && !rows.some(function(x) { return isObj(x) && x[pl.evK] === 'provisional'; })) {
		const was = atPath(opened, pl.inForce.path), cur = atPath(d, pl.inForce.path);
		if (Array.isArray(cur) && cur.indexOf('provisional') >= 0 && !(Array.isArray(was) && was.indexOf('provisional') >= 0))
			d = putAt(d, pl.inForce.path, cur.filter(function(x) { return x !== 'provisional'; }));
	}
	return d;
}

/* the rows of doc that show an entity the base does not: [{ path, cls, ids }] (a row of a class in the list of classes shown by
 * their ids alone that the base's list lacks) */
function shownRows(schema, doc, base, root) {
	const pl = shownPlace(schema, doc, root);
	if (!pl) return [];
	const rows = atPath(doc, pl.path.concat([ pl.rowsK ])), sh = atPath(doc, pl.path.concat([ pl.showsK ]));
	const bpl = base ? shownPlace(schema, base, root) : null;
	const brows = bpl ? atPath(base, bpl.path.concat([ bpl.rowsK ])) : [];
	const bset = {};
	(Array.isArray(brows) ? brows : []).forEach(function(x) { bset[JSON.stringify(x)] = true; });
	const out = [];
	(Array.isArray(rows) ? rows : []).forEach(function(x, i) {
		if (isObj(x) && Array.isArray(sh) && sh.map(Number).indexOf(+x[pl.clsK]) >= 0 && !bset[JSON.stringify(x)])
			out.push({ path: pl.path.concat([ pl.rowsK, String(i) ]), cls: +x[pl.clsK], ids: Array.isArray(x[pl.idsK]) ? x[pl.idsK] : [], value: x });
	});
	return out;
}

function shownWords(layouts, s) {
	const lo = layouts && layouts[String(s.cls)];
	return _('Shown by you: class %d (%s), instance %s').format(+s.cls, (lo && lo.name) ? String(lo.name) : _('Entity'), s.ids.join(', '));
}

/* the card of the statement: the text, the class (its name beside it, or the one line why it cannot be shown), the instance, one line
 * per attribute of the class's layout (a hex field holding its default, checked for its length as it is typed); onAdd(doc) */
function shownCard(o, pl, cls0, onAdd, onCancel) {
	const L = o.layouts || {};
	const top = E('p', { 'class': 'ppd-h ppd-shown-why' }, [ _('The original ONT lacks this entity. Adding it lets the OLT list, read and write it. The module stores the OLT\'s values without applying them. The OLT may treat an ONT differently if it lists entities its model lacks.') ]);
	const ci = inputText(cls0 == null ? '' : String(cls0), _('class 0..65535'));
	ci.setAttribute('data-shown', 'class');
	ci.classList.add('ppd-num');
	const cname = E('span', { 'class': 'ppd-shown-name', 'data-shown': 'name' }, [ '' ]);
	const why = E('div', { 'class': 'ppd-err', 'data-shown': 'why' }, [ '' ]);
	const rest = E('div', { 'data-shown': 'rest' });
	const node = E('div', { 'class': 'ppd-form ppd-shown', 'data-adding': 'shown' }, [ top,
		E('div', { 'class': 'ppd-f' }, [ E('div', { 'class': 'ppd-k' }, [ _('Class') ]), E('div', { 'class': 'ppd-shown-cls' }, [ ci, cname ]), why ]), rest ]);
	let fields = [], ii = null, cls = null;
	const draw = function() {
		const t = ci.value.trim();
		cls = /^[0-9]+$/.test(t) && +t <= 65535 ? +t : null;
		const lo = cls != null ? L[String(cls)] : null;
		ppt.content(cname, (lo && lo.name) ? String(lo.name) : '');
		fields = [];
		ii = null;
		const no = cls != null ? shownWhyNot(o.schema, L, o.doc(), o.root, pl, cls) : null;
		ppt.content(why, no || '');
		if (cls == null || no) return ppt.content(rest, '');
		const defs = shownDefaults(o.schema, o.doc(), o.root, cls);
		ii = inputText('0', _('instance 0..65535'));
		ii.setAttribute('data-shown', 'instance');
		ii.classList.add('ppd-num');
		const ie = E('div', { 'class': 'ppd-err' }, [ '' ]);
		ii.addEventListener('input', function() { ppt.content(ie, /^[0-9]+$/.test(ii.value.trim()) && +ii.value.trim() <= 65535 ? '' : _('An instance is a number from 0 to 65535.')); });
		ii.ie = ie;
		const rows = (lo.attrs || []).map(function(a) {
			const size = +a.size || 0, table = /T/.test(String(a.access || ''));
			const aname = String(a.name || _('value %d').format(+a.n));
			const cells = [ E('div', { 'class': 'ppd-shown-n', 'role': 'cell' }, [ String(a.n) ]), E('div', { 'role': 'cell' }, [ aname ]),
				E('div', { 'class': 'ppd-shown-n', 'role': 'cell' }, [ String(size) ]) ];
			if (table || !size) {
				cells.push(E('div', { 'class': 'ppd-shown-v ppd-h', 'role': 'cell' }, [ _('(a table: not given)') ]));
				return E('div', { 'class': 'ppd-shown-row', 'role': 'row', 'data-attr': String(a.n) }, cells);
			}
			const dv = defs[String(a.n)] && defs[String(a.n)].length === size * 2 ? defs[String(a.n)] : '00'.repeat(size);
			const f = inputText(dv, _('hex, %d bytes').format(size));
			f.setAttribute('size', String(Math.max(4, size * 2 + 1)));   /* (as wide as its bytes in hex) */
			f.setAttribute('data-shown-attr', String(a.n));
			f.setAttribute('aria-label', aname);
			f.classList.add('ppd-hex');
			const err = E('div', { 'class': 'ppd-err' }, [ '' ]);
			const fl = { n: +a.n, size: size, dv: dv, input: f, err: err, touched: false };
			fl.read = function() {
				const h = f.value.trim().replace(/^0x/i, '').replace(/\s+/g, '').toLowerCase();
				if (!/^[0-9a-f]*$/.test(h)) return { error: _('Type the bytes in hex, such as 2f.') };
				if (h.length !== size * 2) return { error: N_(size, 'This holds %d byte.', 'This holds %d bytes.').format(size) };
				return { hex: h };
			};
			f.addEventListener('input', function() { fl.touched = true; const r = fl.read(); ppt.content(err, r.error || ''); });
			fields.push(fl);
			cells.push(E('div', { 'class': 'ppd-shown-v', 'role': 'cell' }, [ f, err ]));
			return E('div', { 'class': 'ppd-shown-row', 'role': 'row', 'data-attr': String(a.n) }, cells);
		});
		ppt.content(rest, [ E('div', { 'class': 'ppd-f' }, [ E('div', { 'class': 'ppd-k' }, [ _('Instance') ]), ii, ie ]),
			E('div', { 'class': 'ppd-f' }, [ E('div', { 'class': 'ppd-k' }, [ _('Values') ]),
				E('div', { 'class': 'ppd-shown-vals', 'role': 'table', 'aria-label': _('Values') }, [
					E('div', { 'class': 'ppd-shown-row', 'role': 'row' }, [ E('div', { 'class': 'ppd-shown-hd ppd-shown-n', 'role': 'columnheader', 'title': _('Attribute') }, [ _('No.') ]),
						E('div', { 'class': 'ppd-shown-hd', 'role': 'columnheader' }, [ _('Name') ]), E('div', { 'class': 'ppd-shown-hd ppd-shown-n', 'role': 'columnheader' }, [ _('Bytes') ]),
						E('div', { 'class': 'ppd-shown-hd ppd-shown-hd-v', 'role': 'columnheader' }, [ _('Value') ]) ]) ].concat(rows)) ]) ]);
	};
	ci.addEventListener('input', draw);
	draw();
	const add = function() {
		if (cls == null || !ii) return;
		const it = ii.value.trim();
		if (!/^[0-9]+$/.test(it) || +it > 65535) { ppt.content(ii.ie, _('An instance is a number from 0 to 65535.')); return; }
		const vals = {};
		let bad = false;
		fields.forEach(function(fl) {
			const r = fl.read();
			ppt.content(fl.err, r.error || '');
			if (r.error) bad = true;
			else if (fl.touched || r.hex !== fl.dv) vals[String(fl.n)] = r.hex;   /* (what was typed, or differs from the default) */
		});
		if (bad) return;
		onAdd(shownAdd(o.schema, o.doc(), pl, cls, +it, vals));
	};
	node.appendChild(E('div', { 'class': 'ppd-acts' }, [
		E('button', { 'type': 'button', 'class': 'btn cbi-button-action', 'data-act': 'add', 'click': add }, [ _('Add') ]),
		E('button', { 'type': 'button', 'class': 'btn cbi-button', 'click': onCancel }, [ _('Cancel') ]) ]));
	return node;
}

/* ---------------------------------------------------------------- the editor */
function editor(o) {
	injectStyle();
	o = o || {};
	const T = tables(o.schema), rootKey = o.root || 'model';
	const top = (T['pf_doc.TOP_KEYS'] && T['pf_doc.TOP_KEYS'].members.filter(function(m) { return m.k === rootKey; })[0]) || null;
	const rootForm = (top && top.t) || { t: 'obj', of: [] };
	let D = clone(o.doc) || {};
	const B = o.base ? clone(o.base) : null;
	const O0 = clone(o.doc) || {};   /* the document as opened: what removing a shown entity puts back */
	const node = E('div', { 'class': 'ppd' }), topErr = E('div', { 'class': 'ppd-err', 'data-err': 'top' });
	let verdictRows = [], editing = null, dirty = false;
	const open = {};   /* the groups the viewer opened (kept across redraws) */

	/* the document's modes (a mode field ticks them by name): every value of a member whose form DECLARES a mode (with the rest of
	 * its object in short words: its condition), then every mode a statement names */
	const modes = function() {
		const out = [], seen = {};
		const add = function(n, when) { if (n != null && n !== '' && !seen[n]) { seen[n] = true; out.push({ name: String(n), when: when || '' }); } };
		const walk = function(x, form) {
			if (!form || x == null) return;
			if (form.t === 'mode') return add(x);
			if (form.t === 'list' && Array.isArray(x)) return x.forEach(function(y) { walk(y, form.of); });
			if (form.t === 'map' && isObj(x)) return Object.keys(x).forEach(function(k) { walk(k, form.key); walk(x[k], form.val); });
			if (form.t === 'doc' && typeof x === 'string') { try { walk(JSON.parse(x), { t: 'obj', of: form.of }); } catch (e) {} return; }
			if (form.t !== 'objs' && form.t !== 'obj') return;
			(Array.isArray(x) ? x : [ x ]).forEach(function(y) {
				if (!isObj(y)) return;
				const ids = (form.t === 'obj') ? (form.of || []) : [ tableFor(T, form.of || [], y) ];
				ids.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) {
					if (!(m.k in y)) return;
					if (m.t && m.t.declares === 'mode') {
						const rest = {};
						Object.keys(y).forEach(function(k) { if (k !== m.k) rest[k] = y[k]; });
						add(y[m.k], Object.keys(rest).length ? brief(rest) : '');
					}
					else walk(y[m.k], m.t);
				}); });
			});
		};
		walk(D[rootKey], rootForm);
		return out;
	};
	const ctx = function() { return { T: T, schema: o.schema, layouts: o.layouts || {}, modes: modes() }; };

	/* reading and writing at a path (a `doc` member: its text parsed, the path goes on inside it, the text written back) */
	const getAt = function(root, path) {
		let x = root;
		for (let i = 0; i < path.length; i++) {
			if (x == null) return undefined;
			x = x[path[i]];
			if (typeof x === 'string' && path[i + 1] != null && i + 1 < path.length) {
				try { x = JSON.parse(x); } catch (e) { return undefined; }
			}
		}
		return x;
	};
	const setAt = function(path, val, remove) {
		const go = function(x, i) {
			const k = path[i];
			if (i === path.length - 1) {
				if (Array.isArray(x)) {
					if (remove) x.splice(+k, 1);
					else if (+k >= x.length) x.push(val);
					else x[+k] = val;
				}
				else if (remove) delete x[k];
				else x[k] = val;
				return;
			}
			let y = x[k];
			if (typeof y === 'string') {
				let p;
				try { p = JSON.parse(y); } catch (e) { return; }
				go(p, i + 1);
				x[k] = JSON.stringify(p);
				return;
			}
			if (y == null) { y = x[k] = (/^[0-9]+$/.test(String(path[i + 1])) ? [] : {}); }
			go(y, i + 1);
		};
		go(D, 0);
		dirty = true;
		if (typeof o.onChange === 'function') o.onChange();
	};

	/* THE STATEMENTS: [{ path, group, gpath, what, form (scalar) | ids (an object's tables) | key (a map entry's key form), value }] */
	const statements = function(root) {
		const out = [], groups = [];
		const walk = function(obj, ids, path, label) {
			if (!isObj(obj)) return;
			ids.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) {
				if (!(m.k in obj) || (m.t && m.t.never)) return;
				const t = m.t || { t: 'json' }, p = path.concat([ m.k ]), lab = label.concat([ m.k ]), g = p.join('.');
				const val = obj[m.k];
				if (t.t === 'obj' && isObj(val))
					return walk(val, t.of || [], p, lab);
				if (t.t === 'doc' && typeof val === 'string') {
					let parsed = null;
					try { parsed = JSON.parse(val); } catch (e) {}
					if (isObj(parsed))
						return walk(parsed, t.of || [], p, lab);
				}
				groups.push({ gpath: g, label: lab, m: m });
				if (t.t === 'objs' && Array.isArray(val))
					val.forEach(function(it, i) { out.push({ path: p.concat([ String(i) ]), gpath: g, ids: [ tableFor(T, t.of || [], it) ], alts: t.of || [], value: it }); });
				else if (t.t === 'map' && isObj(val) && t.val && (t.val.t === 'obj' || t.val.t === 'objs'))
					Object.keys(val).forEach(function(k) { out.push({ path: p.concat([ k ]), gpath: g, key: t.key, entry: k, form: t.val, value: val[k] }); });
				else
					out.push({ path: p, gpath: g, form: t, value: val });
			}); });
		};
		walk(root && root[rootKey], rootForm.of || [], [ rootKey ], []);
		return { list: out, groups: groups };
	};

	/* the model's own: the base holds the statement as it is (an item: anywhere in its list; an entry or a member: at its key) */
	const baseSet = function() {
		if (!B) return null;
		const s = statements(B), set = {};
		s.list.forEach(function(st) { set[st.gpath + '|' + (st.entry != null ? st.entry + '|' : (st.ids ? '' : '#|')) + JSON.stringify(st.value)] = true; });
		return set;
	};
	const ownKey = function(st) { return st.gpath + '|' + (st.entry != null ? st.entry + '|' : (st.ids ? '' : '#|')) + JSON.stringify(st.value); };

	/* the loader's row: the statement whose path ends with the verdict's (its segments), the longest such; else the group it names */
	const refusedAt = function(list, groups) {
		const at = {};
		verdictRows.forEach(function(r) {
			const vp = String(r.path || '').split('.').filter(Boolean);
			let best = null, bestN = 0;
			const ends = function(p) {
				for (let n = Math.min(vp.length, p.length); n > 0; n--) {
					const a = p.slice(p.length - n).join('.'), b = vp.slice(0, n).join('.'), c = vp.slice(vp.length - n).join('.');
					if (a === c || a === b) return n;
				}
				return 0;
			};
			list.forEach(function(st) { const n = ends(st.path); if (n > bestN) { bestN = n; best = 's:' + st.path.join('.'); } });
			if (!best)
				groups.forEach(function(g) {
					if (vp.indexOf(g.m.k) < 0)
						return;
					best = 'g:' + g.gpath;
					/* the loader's sentence names the item (its key or its index) after the member: that statement */
					const tail = String(r.sentence || '').split(g.m.k + ': ').slice(1).join(g.m.k + ': ');
					list.forEach(function(st) {
						const key = st.path[st.path.length - 1];
						if (st.gpath === g.gpath && st.path.length > g.gpath.split('.').length && tail &&
						    new RegExp('^(?:item |record |row )?' + String(key).replace(/[.*+?^${}()|[\]\\]/g, '\\$&') + '(?![0-9.])').test(tail))
							best = 's:' + st.path.join('.');
					});
				});
			const k = best || 'top';
			(at[k] = at[k] || []).push(String(r.sentence || ''));
		});
		return at;
	};

	const formFor = function(st, c) {
		if (st.ids)   /* an item of a list of objects: its table (asked first among several, for a new item) */
			return objField(st.ids, st.value, c);
		if (st.key) {
			const kf = field(st.key, st.entry, c), vf = field(st.form, st.value, c);
			return { node: E('div', {}, [ E('div', { 'class': 'ppd-f' }, [ E('div', { 'class': 'ppd-k' }, [ _('Key') ]), kf.node ]), vf.node ]),
				get: function() { return { key: kf.get(), value: vf.get() }; } };
		}
		return field(st.form, st.value, c);
	};

	const apply = function(st, got, isNew) {
		if (st.key) {
			if (got.key === undefined || got.value === undefined) return;
			if (!isNew && String(got.key) !== String(st.entry))
				setAt(st.path, undefined, true);
			setAt(st.path.slice(0, -1).concat([ String(got.key) ]), got.value);
			return;
		}
		if (got === undefined)
			return setAt(st.path, undefined, true);
		setAt(st.path, got);
	};

	const stNode = function(st, own, errs, c) {
		const key = st.path.join('.');
		/* (a long statement: three lines, the rest behind "more") */
		const said = words(st), long = said.length > 240;
		const txt = E('div', { 'class': 'ppd-txt' + (long ? ' ppd-clamp' : '') }, [ said, own ? E('span', { 'class': 'ppd-src' }, [ ' — ', _('from the model') ]) : '' ]);
		const li = E('li', { 'class': 'ppd-st' + (own ? ' ppd-own' : ''), 'data-path': key, 'data-own': own ? 'model' : 'owner',
			'data-refused': errs ? '1' : null }, [ txt ]);
		if (long)
			li.appendChild(E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'more', 'click': function(ev) {
				txt.classList.toggle('ppd-clamp'); ev.currentTarget.textContent = txt.classList.contains('ppd-clamp') ? _('more') : _('less'); } }, [ _('more') ]));
		const err = E('div', { 'class': 'ppd-err' }, [ errs ? errs.join(' ') : '' ]);
		if (editing === key) {
			const fm = formFor(st, c);
			li.appendChild(E('div', { 'class': 'ppd-form' }, [ fm.node, E('div', { 'class': 'ppd-acts' }, [
				E('button', { 'type': 'button', 'class': 'btn cbi-button-action', 'data-act': 'apply', 'click': function() {
					apply(st, fm.get(), false); editing = null; draw(); } }, [ _('Apply') ]),
				E('button', { 'type': 'button', 'class': 'btn cbi-button', 'click': function() { editing = null; draw(); } }, [ _('Cancel') ]) ]) ]));
		}
		else
			li.appendChild(E('div', { 'class': 'ppd-acts' }, [
				E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': own ? 'override' : 'edit', 'click': function() {
					editing = key; draw(); } }, [ own ? _('Override') : _('Edit') ]),
				E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-remove', 'data-act': 'aside', 'click': function() {
					if (st.shown) {   /* (a shown entity: what adding it wrote goes with it) */
						D = shownRemove(o.schema, D, shownPlace(o.schema, D, rootKey), st.path, O0);
						dirty = true;
						if (typeof o.onChange === 'function') o.onChange();
					}
					else setAt(st.path, undefined, true);
					draw(); } }, [ _('Set aside') ]) ]));
		li.appendChild(err);
		return li;
	};

	/* "Add a statement": every place a statement can go — the lists of objects, the maps, and each member the document lacks */
	const places = function(root) {
		const out = [];
		const walk = function(obj, ids, path, label) {
			ids.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) {
				const t = m.t || { t: 'json' };
				if (t.never || P(m).level === 'fixed' || out.some(function(x) { return x.path.join('.') === path.concat([ m.k ]).join('.'); })) return;
				const p = path.concat([ m.k ]), lab = label.concat([ m.k ]), val = isObj(obj) ? obj[m.k] : undefined;
				if (t.t === 'obj' && isObj(val))
					return walk(val, t.of || [], p, lab);
				if (t.t === 'doc' && typeof val === 'string') {
					let parsed = null;
					try { parsed = JSON.parse(val); } catch (e) {}
					if (isObj(parsed)) return walk(parsed, t.of || [], p, lab);
				}
				if (t.t === 'objs' || (t.t === 'map' && t.val && (t.val.t === 'obj' || t.val.t === 'objs')))
					out.push({ path: p, label: lab, m: m, many: true, n: Array.isArray(val) ? val.length : 0 });
				else if (val === undefined)
					out.push({ path: p, label: lab, m: m, many: false });
			}); });
		};
		walk(root && root[rootKey], rootForm.of || [], [ rootKey ], []);
		return out;
	};
	let adding = null;   /* { place, table } */
	const addBox = E('div', {});
	const placeName = function(pl) {
		const sec = ((o.schema && o.schema.sections) || []).filter(function(x) { return x.id === P(pl.m).section; })[0];
		return _(P(pl.m).label || pl.m.k) + (sec ? ' — ' + _(sec.title) : '');
	};
	const drawAdd = function(c) {
		const pls = places(D), spl = shownPlace(o.schema, D, rootKey);
		const sel = selectOf([ [ '', _('Choose the kind of statement') ] ].concat(pls.map(function(pl, i) { return [ String(i), placeName(pl) ]; }))
			.concat(spl ? [ [ 'shown', _('An entity the original does not have') ] ] : []),
			adding ? (adding.shown ? 'shown' : String(pls.findIndex(function(p) { return p.path.join('.') === adding.place.path.join('.'); }))) : '');
		sel.setAttribute('aria-label', _('The kind of statement'));
		sel.setAttribute('data-add', 'kind');
		const kids = [ E('div', { 'class': 'ppd-add' }, [ sel ]) ];
		sel.addEventListener('change', function() {
			const pl = pls[+sel.value];
			adding = (sel.value === 'shown') ? { shown: true, cls: null } : (sel.value === '' || !pl) ? null : { place: pl, table: null };
			draw();
		});
		if (adding && adding.shown) {   /* an entity the original does not have: its own card, kept across redraws */
			if (!spl) adding = null;
			else {
				adding.node = adding.node || shownCard({ schema: o.schema, layouts: o.layouts || {}, root: rootKey, doc: function() { return D; } }, spl, adding.cls,
					function(nd) {
						D = nd;
						dirty = true;
						if (typeof o.onChange === 'function') o.onChange();
						open['entities'] = true;
						adding = null;
						draw();
					}, function() { adding = null; draw(); });
				kids.push(adding.node);
			}
		}
		else if (adding) {
			const pl = adding.place, t = pl.m.t || {};
			const ids = (t.t === 'objs') ? (t.of || []) : (t.t === 'map' && t.val) ? (t.val.of || []) : [];
			if (t.t === 'objs' && ids.length > 1 && !adding.table) {
				const alt = selectOf([ [ '', _('Choose its form') ] ].concat(ids.map(function(id) { return [ id, altLabel(T, ids, id) ]; })), '');
				alt.setAttribute('data-add', 'form');
				alt.addEventListener('change', function() { adding.table = alt.value || null; draw(); });
				kids.push(E('div', { 'class': 'ppd-add' }, [ alt ]));
			}
			else {
				const st = (t.t === 'objs') ? { path: pl.path.concat([ String(pl.n) ]), ids: [ adding.table || ids[0] ], value: {} }
					: (t.t === 'map') ? { path: pl.path.concat([ '' ]), key: t.key, form: t.val, value: undefined }
					: { path: pl.path, form: t, value: undefined };
				const fm = formFor(st, c);
				kids.push(E('div', { 'class': 'ppd-form', 'data-adding': pl.path.join('.') }, [
					E('div', { 'class': 'ppd-h' }, [ String(pl.m.f || '') ]), fm.node, E('div', { 'class': 'ppd-acts' }, [
					E('button', { 'type': 'button', 'class': 'btn cbi-button-action', 'data-act': 'add', 'click': function() {
						const got = fm.get();
						if (got === undefined || (st.key && got.value === undefined)) return;
						apply(st, got, true);
						open[pl.path.join('.')] = true;
						adding = null;
						draw();
					} }, [ _('Add') ]),
					E('button', { 'type': 'button', 'class': 'btn cbi-button', 'click': function() { adding = null; draw(); } }, [ _('Cancel') ]) ]) ]));
			}
		}
		ppt.content(addBox, kids);
	};

	/* a statement in words (the schema's sentence, else its members by their forms and labels) */
	const W = wordsOf(o.schema, o.layouts || {});
	const words = function(st) {
		if (st.shown)
			return shownWords(o.layouts || {}, st.shown);
		if (st.ids) {
			const tid = st.ids[0], ms = (T[tid] && T[tid].members) || [];
			return W.sentenceOf(tid, st.value || {}) || W.said(ms, st.value || {}) || brief(st.value);
		}
		if (st.key) {   /* an entry of a map of objects (an identity value): its name, its state in words */
			const c = ((o.schema && o.schema.cells) || []).filter(function(x) { return x.coord === st.entry; })[0];
			const ms = (T[(st.form.of || [])[0]] || {}).members || [];
			return (c ? c.name + ' (' + st.entry + ')' : st.entry) + ': ' + (isObj(st.value) ? W.said(ms, st.value) : brief(st.value));
		}
		const g = st.m || {}, pp = P(g), v = st.value;
		return _(pp.label || g.k || '') + ': ' + ((pp.choices && pp.choices[v] != null) ? _(pp.choices[v]) : (Array.isArray(v) && st.form && st.form.of &&
			st.form.of.t === 'class') ? v.map(function(cc) { return W.entity(cc) + ' (' + cc + ')'; }).join(', ') : brief(v));
	};
	/* the plan's and the upload's place in the list: move a statement up or down among its list (one write of the list) */
	const move = function(st, peers, dir) {
		const i = peers.indexOf(st), j = i + dir;
		if (j < 0 || j >= peers.length) return;
		const lp = st.path.slice(0, -1), list = getAt(D, lp);
		if (!Array.isArray(list)) return;
		const a = +st.path[st.path.length - 1], b = +peers[j].path[peers[j].path.length - 1], nl = list.slice(), x = nl[a];
		nl[a] = nl[b]; nl[b] = x;
		setAt(lp, nl);
		draw();
	};
	const sectionOf = function(st, g) {
		const pp = P(g.m);
		if (pp.section_by && st.ids && isObj(st.value)) {
			const ms = (T[st.ids[0]] && T[st.ids[0]].members) || [], cm = ms.filter(function(x) { return x.k === pp.section_by.member || (x.t && x.t.t === 'class'); })[0];
			const set = (o.schema && o.schema.classes && o.schema.classes[pp.section_by.set]) || [];
			if (cm && set.indexOf(+st.value[cm.k]) >= 0) return pp.section_by.section;
		}
		return pp.section || 'more';
	};
	const draw = function() {
		const c = ctx(), s = statements(D), base = baseSet(), at = refusedAt(s.list, s.groups);
		const sh = {};
		shownRows(o.schema, D, B, rootKey).forEach(function(x) { sh[x.path.join('.')] = x; });
		s.list.forEach(function(st) { st.shown = sh[st.path.join('.')] || null; });
		const kids = [ topErr ], secs = ((o.schema && o.schema.sections) || []).map(function(x) { return x.id; });
		ppt.content(topErr, at.top ? [ at.top.join(' ') ] : []);   /* (a list: LuCI writes a bare string as HTML) */
		const bySec = {};
		s.groups.forEach(function(g) {
			s.list.filter(function(st) { return st.gpath === g.gpath; }).forEach(function(st) {
				st.m = g.m;
				const sec = (P(g.m).level === 'fixed') ? 'fixed' : sectionOf(st, g);
				((bySec[sec] = bySec[sec] || {})[g.gpath] = bySec[sec][g.gpath] || { g: g, items: [] }).items.push(st);
			});
		});
		secs.concat(Object.keys(bySec).filter(function(x) { return secs.indexOf(x) < 0; })).forEach(function(sid) {
			const groups = bySec[sid];
			if (!groups) return;
			const title = (((o.schema && o.schema.sections) || []).filter(function(x) { return x.id === sid; })[0] || {}).title || sid;
			const all = [];
			Object.keys(groups).forEach(function(k) { all.push.apply(all, groups[k].items); });
			const owner = all.filter(function(st) { return !(base && base[ownKey(st)]); }).length;
			const refused = all.some(function(st) { return at['s:' + st.path.join('.')]; }) || Object.keys(groups).some(function(k) { return at['g:' + k]; });
			const body = [];
			if (sid === 'fixed') {   /* the fixed parts: one collapsed line, read only */
				all.forEach(function(st) { body.push(E('li', { 'class': 'ppd-st ppd-own', 'data-path': st.path.join('.') }, [ E('div', { 'class': 'ppd-txt' }, [ words(st) ]) ])); });
			}
			else if (sid === 'plan') {   /* T-CONTs, queues and schedulers: one table, rows in their order (up / down) */
				const tb = E('tbody', {}, all.map(function(st) {
					const own = !!(base && base[ownKey(st)]), li = stNode(st, own, at['s:' + st.path.join('.')], c);
					return E('tr', { 'data-path': st.path.join('.') }, [ E('td', {}, [ li ]), E('td', {}, [ E('div', { 'class': 'ppd-acts' }, [
						E('button', { 'type': 'button', 'class': 'btn cbi-button', 'title': _('Move up'), 'click': function() { move(st, all, -1); } }, [ '↑' ]),
						E('button', { 'type': 'button', 'class': 'btn cbi-button', 'title': _('Move down'), 'click': function() { move(st, all, 1); } }, [ '↓' ]) ]) ]) ]);
				}));
				body.push(E('div', { 'class': 'ppd-scroll' }, [ E('table', { 'class': 'table ppd-plan' }, [ tb ]) ]));
			}
			else if (sid === 'upload') {   /* the upload order: each plan its records as a table (reorderable), "Use this order" */
				all.forEach(function(st) {
					if (!st.ids || !isObj(st.value)) return body.push(stNode(st, !!(base && base[ownKey(st)]), at['s:' + st.path.join('.')], c));
					const ms = (T[st.ids[0]] && T[st.ids[0]].members) || [];
					const rm = ms.filter(function(x) { return x.t && x.t.t === 'records'; })[0];
					if (!rm) return body.push(stNode(st, !!(base && base[ownKey(st)]), at['s:' + st.path.join('.')], c));
					const rf = field(rm.t, st.value[rm.k], c);
					const rest = {};
					Object.keys(st.value).forEach(function(k) { if (k !== rm.k) rest[k] = st.value[k]; });
					body.push(E('div', { 'class': 'ppd-upload', 'data-path': st.path.join('.') }, [ E('p', { 'class': 'ppd-h' }, [ W.said(ms, rest) || _('Under every OLT') ]),
						rf.node, E('div', { 'class': 'ppd-acts' }, [ E('button', { 'type': 'button', 'class': 'btn cbi-button-action', 'data-act': 'records-apply',
							'title': _('Puts this order in the profile; Undo is in the list'), 'click': function() { setAt(st.path.concat([ rm.k ]), rf.get()); draw(); } }, [ _('Use this order') ]) ]),
						at['s:' + st.path.join('.')] ? E('div', { 'class': 'ppd-err' }, [ at['s:' + st.path.join('.')].join(' ') ]) : '' ]));
				});
			}
			else
				Object.keys(groups).forEach(function(k) {
					const gr = groups[k];
					body.push(E('h5', { 'class': 'ppd-sub-h' }, [ _(P(gr.g.m).label || gr.g.m.k) ]));
					if (at['g:' + k]) body.push(E('div', { 'class': 'ppd-err' }, [ at['g:' + k].join(' ') ]));
					body.push(E('ul', { 'class': 'ppd-list' }, gr.items.map(function(st) { return stNode(st, !!(base && base[ownKey(st)]), at['s:' + st.path.join('.')], c); })));
				});
			const d = E('details', { 'class': 'ppd-grp', 'data-section': sid }, [
				E('summary', {}, [ _(title), ' ', E('span', { 'class': 'ppd-what' }, [ N_(all.length, '%d statement', '%d statements').format(all.length) +
					(owner && sid !== 'fixed' ? ' · ' + N_(owner, '%d set here', '%d set here').format(owner) : '') ]) ]),
				(sid === 'fixed') ? E('ul', { 'class': 'ppd-list' }, body) : E('div', {}, body) ]);
			d.open = !!(open[sid] || (sid !== 'fixed' && (owner || refused)) || all.some(function(st) { return editing === st.path.join('.'); }));
			d.addEventListener('toggle', function() { open[sid] = d.open; });
			kids.push(d);
		});
		drawAdd(c);
		kids.push(addBox);
		ppt.content(node, kids);
	};
	draw();

	return {
		node: node,
		value: function() { return clone(D); },
		dirty: function() { return dirty; },
		verdict: function(rows) { verdictRows = Array.isArray(rows) ? rows : []; draw();
			const r = node.querySelector('[data-refused="1"], .ppd-err:not(:empty)');
			if (r) ppt.reveal(r, { block: 'center' }); },
		clear: function() { verdictRows = []; draw(); },
		reset: function(doc) { D = clone(doc) || {}; dirty = false; editing = null; adding = null; draw(); },
		/* "Add a statement" opened on an entity the original does not have, its class filled (the search's "Show it") -> the card */
		showEntity: function(cls) {
			if (!shownPlace(o.schema, D, rootKey)) return null;
			adding = { shown: true, cls: cls };
			draw();
			return adding.node || null;
		}
	};
}

function P(m) { return (m && m.p) || {}; }

/* a value in the person's words: an entity attribute's bytes by its layout (text for a text attribute, a number for a number one,
 * 0x… otherwise); a number; a text */
function viewOf(hexv, attr) {
	const h = String(hexv == null ? '' : hexv).toLowerCase();
	const ty = String((attr && attr.type) || '').toUpperCase();
	if (/^[0-9a-f]*$/.test(h) && h.length && !(h.length & 1)) {
		if (ty === 'STR') {
			let t = '';
			for (let i = 0; i < h.length; i += 2) { const c = parseInt(h.slice(i, i + 2), 16); if (c === 0) break; t += (c >= 32 && c < 127) ? String.fromCharCode(c) : '?'; }
			return '"' + t + '"';
		}
		if (/^(UINT|ENUM|PTR|SINT|BF)$/.test(ty) && h.length <= 12)
			return String(parseInt(h, 16)) + ' (0x' + h.replace(/^(00)+(?=..)/, '') + ')';
		return '0x' + h;
	}
	return String(hexv);
}

/* what a person typed for bytes of `width` (null: any): "0x2f" / "2f" bytes, a number (a number attribute), else text -> { hex, said }
 * or { error } */
function readBytes(s, attr, width) {
	const t = String(s).trim(), ty = String((attr && attr.type) || '').toUpperCase();
	let h = null, said = '';
	if (/^0x[0-9a-f]+$/i.test(t)) { h = t.slice(2).toLowerCase(); if (h.length & 1) h = '0' + h; said = _('bytes %s').format('0x' + h); }
	else if (/^[0-9]+$/.test(t) && ty !== 'STR' && width) {
		h = (+t).toString(16); if (h.length & 1) h = '0' + h; said = _('the number %s').format(t);
	}
	else if (/^[0-9a-f]+$/i.test(t) && !(t.length & 1) && ty !== 'STR') { h = t.toLowerCase(); said = _('bytes %s').format('0x' + h); }
	else if (t !== '') {
		h = '';
		for (let i = 0; i < t.length; i++) h += ('0' + (t.charCodeAt(i) & 255).toString(16)).slice(-2);
		said = _('the text "%s"').format(t);
	}
	if (h == null)
		return { error: _('Type a number, a text, or bytes such as 0x2f.') };
	const said_ = function() { return viewOf(h, attr); };
	if (width) {
		if (h.length > width * 2) {
			if (/^0+$/.test(h.slice(0, h.length - width * 2))) h = h.slice(h.length - width * 2);
			else return { error: N_(width, 'This holds %d byte.', 'This holds %d bytes.').format(width) };
		}
		h = (ty === 'STR') ? (h + '00'.repeat(width)).slice(0, width * 2) : ('00'.repeat(width) + h).slice(-width * 2);
	}
	/* (what it understood, as the value reads everywhere: a number "48 (0x30)", a text in quotes, bytes 0x…) */
	return { hex: h, said: (attr && attr.type) ? said_() : said };
}

/* a statement's words, read through the schema (forms, presentation, words) and the class layouts:
 *   entity(cls) -> "PPTP Ethernet UNI" · sentenceOf(tid, item) -> the table's sentence, or null · said(members, item) -> an object in
 *   words: an entity "Name (number)", its places "#n", each value "Name = 47 (0x2f)" with where it is shown, the OLT types "under
 *   Nokia (ALU) OLTs", the rest by their labels (basic members only) */
function wordsOf(schema, layouts) {
	const T = tables(schema), WD = (schema && schema.words) || {};
	const modeWord = function(n) { return _((WD.modes || {})[n] || n); };
	const entity = function(cls) { const lo = layouts && layouts[String(cls)]; return (lo && lo.name) ? String(lo.name) : _('Entity'); };
	const attrOf = function(cls, n) { const lo = layouts && layouts[String(cls)]; return lo && (lo.attrs || []).filter(function(a) { return +a.n === +n; })[0] || null; };
	const sentenceOf = function(tid, it) {
		const tpl = (schema && schema.sentences || {})[tid];
		if (!tpl) return null;
		const ms = (T[tid] && T[tid].members) || [];
		return _(tpl).replace(/\{([a-z_]+)\}/g, function(all, k) {
			const m = ms.filter(function(x) { return x.k === k; })[0], v = it[k], t = (m && m.t) || {};
			if (v == null) return '';
			if (t.t === 'class') return entity(v) + ' (' + v + ')';
			if (t.t === 'instance') return '#' + v;
			if (t.t === 'word' && (WD.actions || {})[v]) return _(WD.actions[v]);
			if (t.t === 'list' && Array.isArray(v)) return v.map(function(x) { return (WD.actions || {})[x] ? _(WD.actions[x]) : String(x); }).join(_(' or '));
			if (t.t === 'num' && t.max === 255 && (WD.results || {})[String(v)]) return '“' + _(WD.results[String(v)]) + '”';
			return String(v);
		}).replace(/\s+/g, ' ').trim();
	};
	const places = function(v) { return (v.length > 4) ? '#' + v.slice(0, 3).join(', #') + ' … ' + N_(v.length, '(%d place)', '(%d places)').format(v.length) : '#' + v.join(', #'); };
	const said = function(ms, it) {
		const cm = ms.filter(function(x) { return x.t && x.t.t === 'class' && x.k in it; })[0], cls = cm ? it[cm.k] : null;
		const vals = function(amap) { return Object.keys(amap).map(function(n) { const a = attrOf(cls, n);
			return (a && a.name ? a.name : _('value %d').format(+n)) + ' = ' + viewOf(amap[n], a); }).join(', '); };
		const where = function(x) { return P(x).tag === 'read' ? ' ' + _('when the OLT requests it') : P(x).tag === 'upload' ? ' ' + _('in the upload') : ''; };
		return ms.filter(function(x) { return x.k in it && (P(x).level === 'basic' || P(x).tag); }).map(function(x) {
			const t = x.t || {}, v = it[x.k];
			if (t.t === 'class') return entity(v) + ' (' + v + ')';
			if (t.t === 'instance') return '#' + v;
			if (t.t === 'list' && t.of && t.of.t === 'instance' && Array.isArray(v)) return places(v);
			if (t.t === 'list' && t.of && t.of.t === 'mode' && Array.isArray(v)) return _('under %s OLTs').format(v.map(modeWord).join(', '));
			if (t.t === 'list' && t.of && t.of.t === 'class' && Array.isArray(v)) return _(P(x).label) + ' ' + v.map(function(c) { return entity(c) + ' (' + c + ')'; }).join(', ');
			if (t.t === 'map' && t.key && t.key.t === 'attr' && isObj(v)) return vals(v) + where(x);
			if (t.t === 'map' && t.val && t.val.t === 'map' && isObj(v)) return Object.keys(v).map(function(i) { return '#' + i + ': ' + vals(v[i]); }).join('; ') + where(x);
			if (P(x).says && !/\{v\}/.test(P(x).says)) return _(P(x).says);
			return _(P(x).label) + ' ' + ((v != null && typeof v === 'object') ? brief(v) : String(v));
		}).join(' · ');
	};
	return { entity: entity, sentenceOf: sentenceOf, said: said, modeWord: modeWord };
}

function leaves(schema, layouts, doc, root) {
	const T = tables(schema), out = [], WD = (schema && schema.words) || {};
	const modeWord = function(n) { return _((WD.modes || {})[n] || n); };
	const cellName = {};
	((schema && schema.cells) || []).forEach(function(c) { cellName[c.coord] = c; });
	const top = (T['pf_doc.TOP_KEYS'] && T['pf_doc.TOP_KEYS'].members.filter(function(m) { return m.k === (root || 'model'); })[0]) || null;
	const layoutAttr = function(cls, n) {
		const lo = layouts && layouts[String(cls)];
		return lo && (lo.attrs || []).filter(function(a) { return +a.n === +n; })[0] || null;
	};
	const W2 = wordsOf(schema, layouts), entity = W2.entity, sentenceOf = W2.sentenceOf, said = W2.said;
	const walk = function(obj, ids, path, sec) {
		if (!isObj(obj)) return;
		ids.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) {
			if (!(m.k in obj) || (m.t && m.t.never)) return;
			const t = m.t || { t: 'json' }, p = P(m), val = obj[m.k], at = path.concat([ m.k ]);
			if (p.level === 'fixed') return;
			const section = p.section || sec;
			if (t.t === 'obj' && isObj(val)) return walk(val, t.of || [], at, section);
			if (t.t === 'doc' && typeof val === 'string') {
				let parsed = null;
				try { parsed = JSON.parse(val); } catch (e) {}
				if (isObj(parsed)) return walk(parsed, t.of || [], at, section);
				return;
			}
			if (t.t === 'map' && t.key && t.key.t === 'coord' && isObj(val)) {
				Object.keys(val).forEach(function(c) {
					/* (the cell's state: its member whose presentation says it is the value, or a note — nothing presented) */
					const cell = val[c], st = isObj(cell) ? cell : {}, ci = cellName[c] || {};
					const cms = (T[(t.val && t.val.of || [])[0]] || {}).members || [];
					const sm = cms.filter(function(x) { return P(x).state && x.k in st; })[0];
					const note = sm && P(sm).state === 'note';
					const v = sm ? (note ? String(P(sm).short || P(sm).label) : String(st[sm.k])) : '';
					const other = cms.filter(function(x) { return !P(x).state && P(x).says && x.k in st; })[0];
					out.push({ key: 'cell:' + c, kind: 'cell', path: at.concat([ c ]), value: cell, section: 'identity', cell: ci, cms: cms,
						words: { what: String(ci.name || c), num: c, view: v, note: note ? String(st[sm.k]) : (other ? String(st[other.k]) : ''),
							label: sm ? P(sm).label : '' } });
				});
				return;
			}
			if (t.t === 'objs' && Array.isArray(val)) {
				val.forEach(function(it, i) {
					const tid = tableFor(T, t.of || [], it), ms = (T[tid] && T[tid].members) || [];
					const clsM = ms.filter(function(x) { return x.t && x.t.t === 'class'; })[0];
					const idsM = ms.filter(function(x) { return x.t && x.t.t === 'list' && x.t.of && x.t.of.t === 'instance'; })[0];
					const modM = ms.filter(function(x) { return x.t && x.t.t === 'list' && x.t.of && x.t.of.t === 'mode'; })[0];
					const maps = ms.filter(function(x) { return x.t && x.t.t === 'map' && x.k in it && (
						(x.t.key && x.t.key.t === 'attr') || (x.t.val && x.t.val.t === 'map' && x.t.val.key && x.t.val.key.t === 'attr')); });
					const cls = clsM ? it[clsM.k] : null;
					const sec2 = (p.section_by && clsM && schema.classes && (schema.classes[p.section_by.set] || []).indexOf(+cls) >= 0) ? p.section_by.section : section;
					if (cls != null && maps.length) {
						const idsv = idsM && Array.isArray(it[idsM.k]) ? it[idsM.k] : [];
						const under = modM && Array.isArray(it[modM.k]) ? it[modM.k] : [];
						maps.forEach(function(mm) {
							const per = mm.t.key && mm.t.key.t !== 'attr';
							const add = function(inst, amap, pth) {
								Object.keys(amap || {}).forEach(function(a) {
									const la = layoutAttr(cls, a);
									out.push({ key: [ 'v', cls, per ? inst : idsv.join(','), under.join(','), mm.k, a ].join(':'), kind: 'value', section: sec2,
										path: pth.concat([ a ]), value: amap[a], cls: +cls, attr: la, attrN: +a, listPath: at, tid: tid, underNames: under,
										words: { entity: entity(cls), num: +cls, inst: per ? [ inst ] : idsv, what: la ? String(la.name || '') : String(a),
											where: P(mm).tag || '', under: under.map(modeWord), view: viewOf(amap[a], la) } });
								});
							};
							if (per) Object.keys(it[mm.k]).forEach(function(inst) { add(inst, it[mm.k][inst], at.concat([ String(i), mm.k, inst ])); });
							else add(null, it[mm.k], at.concat([ String(i), mm.k ]));
						});
						return;
					}
					out.push({ key: 's:' + at.join('.') + ':' + JSON.stringify(it), kind: 'statement', section: sec2, path: at.concat([ String(i) ]), value: it,
						words: { what: _(p.label || m.k), view: said(ms, it), cls: cls, sentence: sentenceOf(tid, it) } });
				});
				return;
			}
			if (/^(num|word|bool|text|class)$/.test(t.t)) {
				out.push({ key: 'm:' + at.join('.'), kind: 'setting', section: section, path: at, value: val, form: t,
					words: { what: _(p.label || m.k), view: (p.choices && p.choices[val] != null) ? _(p.choices[val]) : String(val) }, choices: p.choices || null });
				return;
			}
			out.push({ key: 's:' + at.join('.') + ':' + JSON.stringify(val), kind: 'statement', section: section, path: at, value: val,
				words: { what: p.label || m.k, view: (t.t === 'list' && t.of && t.of.t === 'class') ? val.map(function(c) { return entity(c) + ' (' + c + ')'; }).join(', ') : brief(val) } });
		}); });
	};
	walk(doc && doc[root || 'model'], (top && top.t && top.t.of) || [], [ root || 'model' ], 'more');
	return out;
}

function sentence(l, change) {
	const w = l.words || {}, bits = [];
	if (l.kind === 'value')
		bits.push(w.entity + ' (' + w.num + ')' + (w.inst && w.inst.length ? ' #' + w.inst.join(', #') : '') + ' · ' + w.what);
	else if (l.kind === 'cell')
		bits.push(w.what + ' (' + w.num + ')');
	else if (w.sentence)
		return w.sentence;
	else
		bits.push(w.what);
	let t = bits.join('');
	t += change ? ': ' + change : (w.view !== '' ? ': ' + w.view : '');
	if (w.where === 'upload') t += ' · ' + _('in the upload');
	if (w.where === 'read') t += ' · ' + _('when the OLT requests it');
	if (w.under && w.under.length) t += ' · ' + _('under %s OLTs').format(w.under.join(', '));
	return t;
}

/* what changed between the base's leaves and the document's: [{ key, a (base leaf | null), b (doc leaf | null) }] */
function changes(A, B) {
	const ia = {}, ib = {}, out = [];
	A.forEach(function(l) { ia[l.key] = l; });
	B.forEach(function(l) { ib[l.key] = l; });
	B.forEach(function(l) { const a = ia[l.key]; if (!a || !same(a.value, l.value)) out.push({ key: l.key, a: a || null, b: l }); });
	A.forEach(function(l) { if (!ib[l.key]) out.push({ key: l.key, a: l, b: null }); });
	return out;
}

function readUpload(frames, dirs, layouts) {
	const recs = {};
	let undecoded = 0, olt = 0, written = {};
	(frames || []).forEach(function(h) {
		h = String(h).toLowerCase();
		const mt = parseInt(h.slice(4, 6), 16), t = mt & 0x1f;
		/* a request of the OLT (AR, no AK): what it Creates or Sets is the OLT's, not the original's — an upload record taken after it
		 * carries the OLT's value; a MIB reset starts the ONT's entities again */
		if ((mt & 0x40) && !(mt & 0x20)) {
			if (t === 15) { written = {}; return; }
			const k = parseInt(h.slice(8, 12), 16) + ':' + parseInt(h.slice(12, 16), 16), at = (h.slice(6, 8) === '0b') ? 20 : 16;
			if (t === 4) written[k] = true;
			else if (t === 8) {
				const m = parseInt(h.slice(at, at + 4), 16);
				for (let n = 1; n <= 16; n++) if (m & (0x8000 >> (n - 1))) written[k + ':' + n] = true;
			}
			return;
		}
		if (t !== 14 || !(mt & 0x20) || h.length < 8 * 2 + 12)
			return;
		const b = h.slice(16), cls = parseInt(b.slice(0, 4), 16), inst = parseInt(b.slice(4, 8), 16), mask = parseInt(b.slice(8, 12), 16);
		const lo = layouts && layouts[String(cls)];
		if (!mask)
			return;
		if (!lo || !Array.isArray(lo.attrs)) { undecoded++; return; }
		const k = cls + ':' + inst, r = recs[k] = recs[k] || { cls: cls, inst: inst, attrs: {} };
		let o = 12;
		for (let n = 1; n <= 16; n++) {
			if (!(mask & (0x8000 >> (n - 1)))) continue;
			const a = lo.attrs.filter(function(x) { return +x.n === n; })[0];
			if (!a || !(+a.size > 0) || o + a.size * 2 > b.length) { undecoded++; break; }
			if (written[k] || written[k + ':' + n]) olt++;
			else r.attrs[String(n)] = b.slice(o, o + a.size * 2);
			o += a.size * 2;
		}
	});
	return { recs: recs, undecoded: undecoded, olt: olt };
}

/* the classes the OLT writes whole, never the ONT's own (G.988 9.12.2 OLT-G: the OLT tells the ONT who it is): a value of theirs is
 * never offered to a model, whatever the file says */
const OLT_OWNS = { '131': true };
/* the identity coordinates that say which model a file comes from (ident_cells.py LABEL: vendor_id, equipment_id) */
const MODEL_IDS = [ '256:0:1', '257:0:1' ];

/* a byte string's trailing padding: 'spaces' (0x20), 'zeros' (0x00), or '' */
function padOf(h) { const m = /(?:20|00)+$/.exec(h); return m && !(m.index & 1) ? h.slice(m.index) : ''; }
function textOf(h) {
	let t = '';
	for (let i = 0; i + 1 < h.length; i += 2) { const c = parseInt(h.slice(i, i + 2), 16); if (c === 0) break; t += (c >= 32 && c < 127) ? String.fromCharCode(c) : ''; }
	return t.trim();
}

/* door 1's first check: whether the file holds an upload, and whether it comes from this model (its vendor id and equipment id
 * against what the module presents) -> { empty, other: the file's equipment id (or vendor id) in words | null } */
function precheck(up, mes) {
	const model = {};
	(mes || []).forEach(function(m) { if (m && m['class'] != null) model[m['class'] + ':' + m.inst] = m.attrs || {}; });
	const differs = MODEL_IDS.some(function(id) {
		const p = id.split(':'), r = up.recs[p[0] + ':' + p[1]], a = r && r.attrs[p[2]], m = model[p[0] + ':' + p[1]], v = m && m[p[2]];
		return a != null && v && v.raw != null && textOf(a) !== textOf(String(v.raw).toLowerCase());
	});
	const said = function(id) { const p = id.split(':'), r = up.recs[p[0] + ':' + p[1]]; return (r && r.attrs[p[2]]) ? textOf(r.attrs[p[2]]) : ''; };
	const other = differs ? (said(MODEL_IDS[1]) || said(MODEL_IDS[0]) || '?') : null;
	return { empty: !Object.keys(up.recs).length, other: other };
}

function compare(o) {
	const T = tables(o.schema), L = o.layouts || {}, mine = o.whose === 'own';
	const up = o.up || readUpload(o.frames, o.dirs, L), orig = up.recs, model = {};
	(o.mes || []).forEach(function(m) {
		if (!m || m.upload === false || m['class'] == null) return;
		const k = m['class'] + ':' + m.inst, a = {}, own = {}, sec = {};
		Object.keys(m.attrs || {}).forEach(function(n) {
			const v = m.attrs[n];
			if (!v || v.raw == null) return;
			a[n] = String(v.raw).toLowerCase();
			/* (the producer's own data class on every value: a personal or secret one is never learned by a model) */
			if (v['class'] === 'personal' || v.secret === true) own[n] = true;
			if (v.secret === true) sec[n] = true;
		});
		model[k] = { cls: +m['class'], inst: +m.inst, attrs: a, own: own, secret: sec };
	});
	const name = function(c) { return (L[String(c)] && L[String(c)].name) ? String(L[String(c)].name) : _('Entity'); };
	const attrOf = function(c, n) { const lo = L[String(c)]; return lo && (lo.attrs || []).filter(function(x) { return +x.n === +n; })[0] || null; };
	const idCells = {}, kinds = {};
	(o.identity && o.identity.cells || []).forEach(function(c) { idCells[c.coord] = c; });
	(o.identity && o.identity.kinds || []).forEach(function(k) { kinds[k] = true; });
	/* the model's own per-unit and live: its identity cells it gives per unit, the attributes it answers live (from the document,
	 * through the schema: a cell whose state is a note; a list of attributes whose presentation says "read live") */
	const live = {};
	leaves(o.schema, L, o.doc).forEach(function(l) {
		if (l.kind === 'cell' && l.cms && l.value && l.cms.some(function(x) { return P(x).state === 'note' && x.k in l.value; })) live['cell:' + l.cell.coord] = true;
	});
	(function() {   /* (the live set: walked once, here) */
		const top = (T['pf_doc.TOP_KEYS'] && T['pf_doc.TOP_KEYS'].members) || [];
		const walk = function(x, form) {
			if (!form || x == null) return;
			if (form.t === 'doc' && typeof x === 'string') { try { walk(JSON.parse(x), { t: 'obj', of: form.of }); } catch (e) {} return; }
			if (form.t !== 'obj' && form.t !== 'objs') return;
			(Array.isArray(x) ? x : [ x ]).forEach(function(y) {
				if (!isObj(y)) return;
				const ids = (form.t === 'obj') ? (form.of || []) : [ tableFor(T, form.of || [], y) ], ms = [];
				ids.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) { ms.push(m); }); });
				const cm = ms.filter(function(m) { return m.t && m.t.t === 'class' && m.k in y; })[0];
				ms.forEach(function(m) {
					if (!(m.k in y)) return;
					if (cm && P(m).role === 'live' && Array.isArray(y[m.k]))
						y[m.k].forEach(function(n) { live['a:' + y[cm.k] + ':' + n] = true; });
					else walk(y[m.k], m.t);
				});
			});
		};
		top.forEach(function(m) { if (o.doc && m.k in o.doc) walk(o.doc[m.k], m.t); });
	})();
	const out = { identity: [], learn: [], onlyO: {}, onlyM: {}, live: 0, olt: up.olt || 0 };
	Object.keys(orig).forEach(function(k) {
		const a = orig[k], b = model[k];
		if (OLT_OWNS[String(a.cls)]) return;
		if (!b) { (out.onlyO[a.cls] = out.onlyO[a.cls] || []).push(a); return; }
		Object.keys(a.attrs).forEach(function(n) {
			const x = a.attrs[n], y = b.attrs[n];
			if (y == null || x === y || OLT_OWNS[String(a.cls)]) return;
			/* two sides that read the same: a difference in padding alone is said, any other is no difference to a person */
			let pad = null;
			if (viewOf(x, attrOf(a.cls, n)) === viewOf(y, attrOf(a.cls, n))) {
				const px = padOf(x), py = padOf(y);
				if (x.slice(0, x.length - px.length) !== y.slice(0, y.length - py.length) || px.slice(0, 2) === py.slice(0, 2)) return;
				pad = [ px.slice(0, 2), py.slice(0, 2) ];
			}
			const coord = (a.cls === 7) ? '7.' + a.inst + '.' + n : a.cls + '.' + n, la = attrOf(a.cls, n);
			const d = { cls: a.cls, inst: a.inst, n: +n, attr: la, orig: x, model: y, coord: coord, pad: pad, aname: (la && la.name) ? String(la.name) : _('value %d').format(+n),
				what: name(a.cls) + ' (' + a.cls + ') #' + a.inst + ' · ' + (la && la.name ? la.name : _('value %d').format(+n)) };
			if (live['cell:' + coord] || live['a:' + a.cls + ':' + n]) { out.live++; return; }
			const cell = (a.cls === 7 || a.inst === 0) ? idCells[coord] : null;
			d.secret = !!b.secret[n];
			if ((cell && cell.store === 'unit') || kinds[a.cls + '.' + n]) { d.cell = cell; d.kind = !cell; out.identity.push(d); return; }
			/* a personal value that is no identity of this unit (an address, the OLT's own strings) or a credential: never offered */
			if (b.own[n]) return;
			if (cell) d.cell = cell;
			out.learn.push(d);
		});
	});
	Object.keys(model).forEach(function(k) { const b = model[k]; if (!orig[k] && !OLT_OWNS[String(b.cls)]) (out.onlyM[b.cls] = out.onlyM[b.cls] || []).push(b); });
	out.count = (mine ? out.identity.length : 0) + out.learn.length + Object.keys(out.onlyO).length + Object.keys(out.onlyM).length;
	out.name = name;
	return out;
}

/* the original's value as the unit's identity text (the identity grammar: printable as itself, any other byte \xHH, trailing zero
 * bytes dropped) */
function identText(hexv) {
	let h = String(hexv).toLowerCase().replace(/(00)+$/, ''), t = '';
	for (let i = 0; i < h.length; i += 2) {
		const c = parseInt(h.slice(i, i + 2), 16);
		t += (c >= 0x21 && c < 0x7f && c !== 0x5c && c !== 0x27) ? String.fromCharCode(c) : '\\x' + h.slice(i, i + 2);
	}
	return t;
}

/* ---------------------------------------------------------------- THE STUDIO: the three doors, the search, the card
 * studio(o) -> { node, card, value(), reset(doc) }   o = { schema, layouts, doc, base, check(doc) -> Promise(verdict {ok, rows}),
 *   onLine() (door 3), onFile(file) (door 1), fold (a node: below the fold), onChange(), actions (the card's buttons: [node…]) } */
function studio(o) {
	injectStyle();
	o = o || {};
	let D = clone(o.doc) || {};
	const B = o.base ? clone(o.base) : null;
	const node = E('div', { 'class': 'ppd-studio' }), card = E('div', { 'class': 'ppd-card' });
	const results = E('div', { 'class': 'ppd-hits', 'aria-live': 'polite' });
	let editing = null;
	const O0 = clone(o.doc) || {};   /* the document as opened: what removing a shown entity puts back */
	/* the document's leaves, a shown entity ONE statement (its values are its own, written and taken back with it) */
	const L0 = function() {
		const sh = shownRows(o.schema, D, B, 'model');
		const inRow = function(p) { return sh.some(function(x) { return x.path.length <= p.length && x.path.join('.') === p.slice(0, x.path.length).join('.'); }); };
		return leaves(o.schema, o.layouts, D).filter(function(l) { return !inRow(l.path || []); }).concat(sh.map(function(x) {
			return { key: 'shown:' + x.cls + ':' + x.ids.join(','), kind: 'statement', shown: true, path: x.path, value: x.value,
				words: { what: shownWords(o.layouts || {}, x), view: '', sentence: shownWords(o.layouts || {}, x) } };
		}));
	};
	const LB = function() { return B ? leaves(o.schema, o.layouts, B) : []; };
	/* write at a path of a document (a text holding a document: parsed, written, put back as text) -> a new document */
	const withAt = function(doc, path, val, remove) {
		const d = clone(doc);
		const go = function(x, i) {
			const k = path[i];
			if (i === path.length - 1) {
				if (Array.isArray(x)) { if (remove) x.splice(+k, 1); else if (+k >= x.length) x.push(val); else x[+k] = val; }
				else if (remove) delete x[k]; else x[k] = val;
				return;
			}
			let y = x[k];
			if (typeof y === 'string') { let q; try { q = JSON.parse(y); } catch (e) { return; } go(q, i + 1); x[k] = JSON.stringify(q); return; }
			if (y == null) y = x[k] = /^[0-9]+$/.test(String(path[i + 1])) ? [] : {};
			go(y, i + 1);
		};
		go(d, 0);
		return d;
	};

	/* the card: every change of this profile as a sentence, each with Undo */
	const drawCard = function() {
		const ch = changes(LB(), L0());
		const list = E('ul', { 'class': 'ppd-changes' }, ch.map(function(c) {
			const l = c.b || c.a;
			const txt = (c.a && c.b) ? sentence(l, c.a.words.view + ' → ' + c.b.words.view)
				: c.b ? sentence(l, c.b.words.view) + (c.b.shown ? '' : ' — ' + _('added')) : sentence(l, c.a.words.view) + ' — ' + _('removed');
			return E('li', { 'data-change': c.key }, [ E('span', {}, [ txt ]), E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'undo',
				'title': _('Puts back the model\'s own; you can change it again'), 'click': function() { undo(c); } }, [ _('Undo') ]) ]);
		}));
		ppt.content(card, [ ch.length ? E('p', { 'class': 'ppd-card-sum' }, [ N_(ch.length, 'This profile changes %d item:', 'This profile changes %d items:').format(ch.length) ])
				: E('p', { 'class': 'ppd-card-sum' }, [ _('Nothing changed yet: the OLT sees the model as it is.') ]),
			list, E('p', { 'class': 'ppd-h' }, [ _('Nothing reaches the line before you try it or save it.') ]),
			E('div', { 'class': 'ppd-acts' }, o.actions || []) ]);
	};
	const undo = function(c) {
		if (c.a && c.b)
			D = withAt(D, c.b.path, c.a.value);
		else if (c.b && c.b.shown)   /* a shown entity: what adding it wrote goes with it */
			D = shownRemove(o.schema, D, shownPlace(o.schema, D, 'model'), c.b.path, O0);
		else if (c.b)
			D = withAt(D, c.b.path, undefined, true);
		else if (c.a) {
			/* put back what the model had: at its own path when that still holds, else its whole statement */
			D = withAt(D, c.a.path, c.a.value);
		}
		changed();
	};
	const changed = function() { drawCard(); if (editing) search(); if (typeof o.onChange === 'function') o.onChange(); };

	/* door 2: the search — plain names, numbers and values; a hit edits in place, the module checks as you type */
	const q = E('input', { 'type': 'search', 'class': 'cbi-input-text ppd-q', 'placeholder': _('A name or a value: version, port, queue, 2f …'),
		'aria-label': _('Search the values the OLT reads') });
	let timer = null;
	q.addEventListener('input', function() { window.clearTimeout(timer); timer = window.setTimeout(search, 200); });
	const hay = function(l) {
		const w = l.words || {};
		return [ w.entity, w.num, w.what, w.view, w.label, w.note, typeof l.value === 'string' ? l.value : '', l.cell && l.cell.coord,
			(w.inst || []).join(' '), (w.under || []).join(' ') ].filter(function(x) { return x != null && x !== ''; }).join(' ').toLowerCase();
	};
	const search = function() {
		const s = q.value.trim().toLowerCase().replace(/^0x/, '');
		if (!s) { editing = null; return ppt.content(results, ''); }
		const own = {};
		LB().forEach(function(l) { own[l.key + '|' + JSON.stringify(l.value)] = true; });
		const toks = s.split(/\s+/);
		const hits = L0().filter(function(l) { const h = hay(l); return toks.every(function(t) { return h.indexOf(t) >= 0; }); });
		const sh = shownOffer(s, toks);
		ppt.content(results, (hits.length ? [ E('p', { 'class': 'ppd-h' }, [ N_(hits.length, '%d place found.', '%d places found.').format(hits.length) ]),
			E('ul', { 'class': 'ppd-hitlist' }, hits.slice(0, 40).map(function(l) { return hitNode(l, !!own[l.key + '|' + JSON.stringify(l.value)]); })) ]
			: sh ? [] : [ E('p', { 'class': 'ppd-h' }, [ _('Nothing found. Try another word, a number, or a value such as 2f.') ]) ]).concat(sh ? [ sh ] : []));
	};
	/* the search names a class (its number, or words of its name) the module has a layout for, the model does not show and the module
	 * can show: ONE line at the end of the results, "Show it" opening the statement's card with the class filled */
	const shownOffer = function(s, toks) {
		const L = o.layouts || {}, pl = shownPlace(o.schema, D, 'model');
		if (!pl || typeof o.showEntity !== 'function') return null;
		let cls = null;
		if (/^[0-9]+$/.test(s) && L[s]) cls = +s;
		else if (!/^[0-9]+$/.test(s))
			cls = Object.keys(L).map(Number).sort(function(a, b) { return a - b; }).filter(function(c) {
				const n = String(L[String(c)].name || '').toLowerCase();
				return n && toks.every(function(t) { return n.indexOf(t) >= 0; });
			})[0];
		if (cls == null || shownWhyNot(o.schema, L, D, 'model', pl, cls)) return null;
		return E('ul', { 'class': 'ppd-hitlist' }, [ E('li', { 'class': 'ppd-hit', 'data-kind': 'shown', 'data-class': String(cls) }, [
			E('div', { 'class': 'ppd-hit-t' }, [ _('%s (class %d): the original does not have this entity').format(String(L[String(cls)].name), cls) ]),
			E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'show-it', 'click': function() { o.showEntity(cls); } }, [ _('Show it') ]) ]) ]);
	};
	const hitNode = function(l, fromModel) {
		const li = E('li', { 'class': 'ppd-hit', 'data-key': l.key, 'data-kind': l.kind }, [
			E('div', { 'class': 'ppd-hit-t' }, [ sentence(l), E('span', { 'class': 'ppd-src' }, [ ' — ', fromModel ? _('from the model') : _('set here') ]) ]) ]);
		if (l.words.note)
			li.appendChild(E('div', { 'class': 'ppd-note' }, [ String(l.words.note) ]));
		if (l.kind === 'statement') {
			li.appendChild(E('div', { 'class': 'ppd-h' }, [ _('Change it below, under "Everything else".') ]));
			return li;
		}
		const btn = E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'change', 'click': function() { editing = l.key; li.replaceWith(editNode(l, fromModel)); } }, [ _('Change') ]);
		li.appendChild(btn);
		return li;
	};

	/* editing in place: the input that fits the value; "more": where it is shown and the OLT types; the module's check as you type */
	const editNode = function(l, fromModel) {
		const li = E('li', { 'class': 'ppd-hit ppd-editing', 'data-key': l.key, 'data-kind': l.kind }, [ E('div', { 'class': 'ppd-hit-t' }, [ sentence(l) ]) ]);
		const say = E('div', { 'class': 'ppd-check', 'aria-live': 'polite' });
		let input, read, more = null;
		if (l.kind === 'value') {
			const width = l.attr ? +l.attr.size || null : null;
			input = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'value': l.words.view.replace(/^"(.*)"$/, '$1') });
			read = function() { return readBytes(input.value, l.attr, width); };
			/* more: in the upload / when the OLT requests it / both · only under these OLT types (a new statement where they differ) */
			const where = E('select', { 'class': 'cbi-input-select', 'data-more': 'where' }, [
				E('option', { 'value': 'upload' }, [ _('in the upload') ]), E('option', { 'value': 'read' }, [ _('when the OLT requests it') ]),
				E('option', { 'value': 'both' }, [ _('both') ]) ]);
			where.value = l.words.where || 'upload';
			const modes = modeNames(o.schema, D), MW = ((o.schema && o.schema.words) || {}).modes || {};
			const ticks = modes.map(function(m) {
				const b = E('input', { 'type': 'checkbox', 'value': m });
				b.checked = (l.underNames || []).indexOf(m) >= 0;
				return E('label', {}, [ b, ' ', _(MW[m] || m) ]);
			});
			more = E('details', { 'class': 'ppd-more' }, [ E('summary', {}, [ _('more') ]),
				E('div', { 'class': 'ppd-row' }, [ E('span', {}, [ _('Shown') ]), where ]),
				modes.length ? E('div', {}, [ E('span', {}, [ _('Limit to these OLT types (leave all unticked for every OLT)') ]), E('div', { 'class': 'ppd-ticks' }, ticks) ]) : '' ]);
			more.addEventListener('change', function() { check(); });
			li.moreOf = function() {
				return { where: where.value, under: ticks.map(function(t) { return t.querySelector('input'); }).filter(function(b) { return b.checked; }).map(function(b) { return b.value; }) };
			};
		}
		else if (l.kind === 'cell') {
			const c = l.cell || {}, st = isObj(l.value) ? l.value : {};
			const sm = (l.cms || []).filter(function(x) { return P(x).state === 'value' && x.k in st; })[0];
			const cur = sm ? ((sm.t && sm.t.t === 'hex') ? '0x' + st[sm.k] : String(st[sm.k])) : '';
			input = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'value': cur });
			/* the value member that fits the cell's kind (the identity cells' table): a number, a text, else bytes */
			const vm = function(tt) { return (l.cms || []).filter(function(x) { return P(x).state === 'value' && x.t && x.t.t === tt; })[0]; };
			read = function() {
				const t = input.value, cell = {};
				if (/^(num|flag)$/.test(c.kind)) {
					if (!/^[0-9]+$/.test(t.trim())) return { error: _('Type a number.') };
					cell[(vm('num') || {}).k] = +t.trim();
					return { cell: cell, said: t.trim() };
				}
				if (c.kind === 'text') { cell[(vm('text') || {}).k] = t; return { cell: cell, said: '"' + t + '"' }; }
				const r = readBytes(t, null, c.width || null);
				if (r.error) return r;
				cell[(vm('hex') || {}).k] = r.hex;
				return { cell: cell, said: r.said };
			};
		}
		else {
			input = (l.form && l.form.t === 'word') ? selectOf((l.form.words || []).map(function(w) { return [ w, (l.choices && l.choices[w] != null) ? _(l.choices[w]) : w ]; }), l.value)
				: (l.form && l.form.t === 'bool') ? selectOf([ [ 'true', _('yes') ], [ 'false', _('no') ] ], String(l.value))
				: E('input', { 'type': 'text', 'class': 'cbi-input-text', 'value': String(l.value) });
			read = function() {
				const v = input.value;
				if (l.form && (l.form.t === 'num' || l.form.t === 'class')) return /^[0-9]+$/.test(v) ? { set: +v, said: v } : { error: _('Type a number.') };
				if (l.form && l.form.t === 'bool') return { set: v === 'true', said: v === 'true' ? _('yes') : _('no') };
				return { set: v, said: (l.choices && l.choices[v] != null) ? '“' + _(l.choices[v]) + '”' : v };
			};
		}
		input.setAttribute('data-edit', l.key);
		/* the candidate document of this edit */
		const candidate = function(r) {
			if (l.kind === 'cell') {
				/* (kept: what is neither its state nor a note on it — its evidence, its per-OLT-type values) */
				const keep = {};
				(l.cms || []).forEach(function(x) { if (!P(x).state && !P(x).says && l.value && x.k in l.value) keep[x.k] = l.value[x.k]; });
				return withAt(D, l.path, Object.assign(keep, r.cell));
			}
			if (l.kind === 'setting') return withAt(D, l.path, r.set);
			const mo = li.moreOf();
			const sameWhere = (mo.where === (l.words.where || 'upload')), sameUnder = same(mo.under.slice().sort(), (l.underNames || []).slice().sort());
			if (sameWhere && sameUnder)
				return withAt(D, l.path, r.hex);
			/* another place: a statement of its own beside the model's — the entity, its instances, the value where it is shown */
			return addValue(o.schema, D, l, r.hex, mo, withAt);
		};
		let seq = 0, last = null;
		const check = function() {
			const r = read();
			if (r.error) { last = null; return ppt.content(say, E('span', { 'class': 'ppd-bad' }, [ r.error ])); }
			const d = candidate(r), my = ++seq;
			ppt.content(say, E('span', { 'class': 'ppd-h' }, [ _('Understood as %s. The module is checking it…').format(r.said) ]));
			window.clearTimeout(li.t);
			li.t = window.setTimeout(function() {
				Promise.resolve(typeof o.check === 'function' ? o.check(d) : { ok: true }).then(function(v) {
					if (my !== seq) return;
					if (v && v.ok === true) {
						last = d;
						ppt.content(say, E('span', { 'class': 'ppd-ok', 'data-check': 'ok' }, [ '✓ ', _('The module can take %s.').format(r.said) ]));
					}
					else {
						last = null;
						const rows = (v && v.rows) || [];
						ppt.content(say, E('span', { 'class': 'ppd-bad', 'data-check': 'refused' }, [ _('The module cannot take this: %s').format(
							rows.map(function(x) { return x.sentence; }).join(' ') || (v && v.error) || _('no answer')) ]));
					}
				});
			}, 600);
		};
		input.addEventListener('input', check);
		input.addEventListener('change', check);
		li.appendChild(E('div', { 'class': 'ppd-row' }, [ input ]));
		if (more) li.appendChild(more);
		li.appendChild(say);
		li.appendChild(E('div', { 'class': 'ppd-acts' }, [
			E('button', { 'type': 'button', 'class': 'btn cbi-button-action', 'data-act': 'use', 'title': _('Adds it to this profile; Undo takes it back'), 'click': function() {
				if (!last) return check();
				D = last; editing = null; changed(); search(); } }, [ _('Use it') ]),
			E('button', { 'type': 'button', 'class': 'btn cbi-button', 'click': function() { editing = null; search(); } }, [ _('Cancel') ]) ]));
		window.setTimeout(function() { input.focus(); }, 0);
		return li;
	};

	/* ---- door 1 in the studio: the file read here, whose it is (asked, nothing preselected), the comparison, the strip */
	const d1 = E('div', { 'class': 'ppd-d1', 'aria-live': 'polite' });
	const d1s = { file: null, x: null, whose: null, up: null, mes: null, anyway: false };
	const handleFile = function(f) {
		d1s.file = f; d1s.x = null; d1s.whose = null; d1s.up = null; d1s.mes = null; d1s.anyway = false;
		ppt.content(d1, E('p', { 'class': 'spinning' }, [ _('Reading %s…').format(String(f.name || '')) ]));
		const rd = new FileReader();
		rd.onload = function() {
			d1s.bytes = new Uint8Array(rd.result);
			d1s.x = ppf.extract(d1s.bytes);
			drawD1();
		};
		rd.readAsArrayBuffer(f);
	};
	/* the schema's place of a statement of an entity: the list whose table has a class, its instances and the values `tag` shows */
	const entityPlace = function() {
		const T = tables(o.schema), seen = {};
		const top = (T['pf_doc.TOP_KEYS'] && T['pf_doc.TOP_KEYS'].members) || [];
		let hit = null;
		const walk = function(form, path) {
			if (hit || !form) return;
			if ((form.t === 'obj' || form.t === 'doc') && Array.isArray(form.of))
				form.of.forEach(function(id) { if (seen[id] || !T[id]) return; seen[id] = true;
					T[id].members.forEach(function(m) { walk(m.t, path.concat([ m.k ])); }); });
			if (form.t === 'objs' && Array.isArray(form.of))
				form.of.forEach(function(id) {
					const ms = (T[id] && T[id].members) || [];
					if (!hit && ms.some(function(m) { return m.t && m.t.t === 'class'; }) && ms.some(function(m) { return m.t && m.t.t === 'list' && m.t.of && m.t.of.t === 'instance'; }) &&
					    ms.some(function(m) { return m.t && m.t.t === 'map' && P(m).tag === 'upload'; }))
						hit = { tid: id, listPath: path, ms: ms };
				});
		};
		top.forEach(function(m) { walk(m.t, [ m.k ]); });
		return hit;
	};
	const listAt = function(path) { let x = D; for (let i = 0; i < path.length; i++) { x = x == null ? x : x[path[i]];
		if (typeof x === 'string' && i + 1 < path.length) { try { x = JSON.parse(x); } catch (e) { return null; } } } return x; };
	const placeOk = function(pl) {
		/* (the list's document must be there: a model without its list of entities cannot take a statement of one here) */
		const up = pl ? listAt(pl.listPath.slice(0, -1)) : null;
		return !!(pl && isObj(up));
	};
	const addItem = function(pl, item) {
		const list = listAt(pl.listPath);
		D = withAt(D, pl.listPath.concat([ String(Array.isArray(list) ? list.length : 0) ]), item);
	};
	const memberOf = function(pl, fn) { return pl.ms.filter(fn)[0] || null; };
	const learn = function(d) {
		if (d.cell) {   /* an identity value the model holds: its cell, in the value member that fits the cell's kind */
			const l = leaves(o.schema, o.layouts, D).filter(function(x) { return x.kind === 'cell' && x.cell && x.cell.coord === d.coord; })[0];
			const cms = l ? l.cms : [], c = d.cell || {}, cell = {};
			const vm = function(tt) { return cms.filter(function(x) { return P(x).state === 'value' && x.t && x.t.t === tt; })[0]; };
			if (/^(num|flag)$/.test(c.kind)) cell[(vm('num') || {}).k] = parseInt(d.orig, 16);
			else if (c.kind === 'text') cell[(vm('text') || {}).k] = identText(d.orig).replace(/\\x[0-9a-f]{2}/g, '');
			else cell[(vm('hex') || {}).k] = d.orig;
			D = withAt(D, l ? l.path : [ 'model' ], cell);
			return true;
		}
		const pl = entityPlace();
		if (!placeOk(pl)) return false;
		/* a statement of that entity already there: the value goes into it (its value for every place it covers, or its value for
		 * that place) — a second statement of one place is one the loader refuses */
		const cm = memberOf(pl, function(m) { return m.t && m.t.t === 'class'; });
		const im = memberOf(pl, function(m) { return m.t && m.t.t === 'list' && m.t.of && m.t.of.t === 'instance'; });
		const common = memberOf(pl, function(m) { return m.t && m.t.t === 'map' && m.t.key && m.t.key.t === 'attr' && P(m).tag === 'upload'; });
		const per = memberOf(pl, function(m) { return m.t && m.t.t === 'map' && m.t.val && m.t.val.t === 'map' && P(m).tag === 'upload'; });
		const list = listAt(pl.listPath) || [];
		const i = list.findIndex(function(it) { return isObj(it) && +it[cm.k] === +d.cls && Array.isArray(it[im.k]) && it[im.k].map(Number).indexOf(+d.inst) >= 0; });
		if (i >= 0) {
			const it = list[i], one = it[im.k].length === 1;
			D = withAt(D, one ? pl.listPath.concat([ String(i), common.k, String(d.n) ]) : pl.listPath.concat([ String(i), per.k, String(d.inst), String(d.n) ]), d.orig);
			return true;
		}
		D = addValue(o.schema, D, { tid: pl.tid, listPath: pl.listPath, cls: d.cls, attrN: d.n, words: { inst: [ d.inst ] } }, d.orig,
			{ where: 'upload', under: [] }, withAt);
		return true;
	};
	const showToo = function(cls, recs) {
		const pl = entityPlace();
		if (!placeOk(pl)) return false;
		const cm = memberOf(pl, function(m) { return m.t && m.t.t === 'class'; });
		const im = memberOf(pl, function(m) { return m.t && m.t.t === 'list' && m.t.of && m.t.of.t === 'instance'; });
		const vm = memberOf(pl, function(m) { return m.t && m.t.t === 'map' && m.t.val && m.t.val.t === 'map' && P(m).tag === 'upload'; });
		const item = {};
		item[cm.k] = +cls;
		item[im.k] = recs.map(function(r) { return r.inst; });
		if (vm) { item[vm.k] = {}; recs.forEach(function(r) { if (Object.keys(r.attrs).length) item[vm.k][String(r.inst)] = r.attrs; }); }
		addItem(pl, item);
		return true;
	};
	const stopShowing = function(cls, recs) {
		const pl = entityPlace();
		if (!placeOk(pl)) return false;
		const cm = memberOf(pl, function(m) { return m.t && m.t.t === 'class'; });
		const im = memberOf(pl, function(m) { return m.t && m.t.t === 'list' && m.t.of && m.t.of.t === 'instance'; });
		const hm = memberOf(pl, function(m) { return P(m).role === 'hide'; });
		if (!hm) return false;
		const item = {};
		item[cm.k] = +cls;
		item[im.k] = recs.map(function(r) { return r.inst; });
		item[hm.k] = true;
		addItem(pl, item);
		return true;
	};
	const done = function(btn, ok, quiet) {
		if (ok === false) { ppt.content(btn.parentNode, E('span', { 'class': 'ppd-bad' }, [ _('This model keeps no list of entities of its own: the module cannot take this here yet.') ])); return; }
		btn.disabled = true;
		btn.parentNode.appendChild(E('span', { 'class': 'ppd-h' }, [ ' ', _('Added to the list on the right. Select Undo there to reverse the change.') ]));
		if (!quiet) changed();
	};
	const drawD1 = function() {
		const x = d1s.x;
		if (!x) return;
		if (!x.format) {
			return ppt.content(d1, [ E('p', {}, [ _('The module could not read this file. It can be sent sealed: only the project can open it.') ]),
				E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'd1-sealed', 'click': function() { if (o.onSealed) o.onSealed(d1s.file); } },
					[ _('Send it sealed to the project…') ]) ]);
		}
		const kids = [ E('p', {}, [ N_(x.frames.length, 'Read %d message from %s.', 'Read %d messages from %s.').format(x.frames.length, String(d1s.file.name || '')) ]) ];
		/* first: is there anything to compare, and is it this model's — said before anything else */
		const up = d1s.up = d1s.up || readUpload(x.frames, x.dirs, o.layouts);
		if (!Object.keys(up.recs).length) {
			kids.push(E('p', { 'class': 'ppd-bad', 'data-d1': 'no-upload' }, [ _('The file contains no usable upload of the ONT\'s entities to compare.') ]));
			return ppt.content(d1, kids);
		}
		if (o.inForce === false) {
			kids.push(E('p', {}, [ _('Use this profile first: the module compares the file with what it presents.') ]),
				E('button', { 'type': 'button', 'class': 'btn cbi-button-action', 'data-act': 'd1-use', 'click': function() { if (o.useProfile) o.useProfile(); } }, [ _('Use this profile') ]));
			return ppt.content(d1, kids);
		}
		if (d1s.mes == null) {
			kids.push(E('p', { 'class': 'spinning' }, [ _('Comparing with what the module presents…') ]));
			ppt.content(d1, kids);
			const f = d1s.file;
			Promise.resolve(typeof o.mes === 'function' ? o.mes() : null).then(function(mes) {
				if (d1s.file !== f) return;
				d1s.mes = Array.isArray(mes) ? mes : false;
				drawD1();
			});
			return;
		}
		if (d1s.mes === false) {
			d1s.mes = null;   /* (read again on the next look) */
			kids.push(gpon_notice(_('What the module presents cannot be read now. Try again in a minute.')));
			return ppt.content(d1, kids);
		}
		const pre = precheck(up, d1s.mes);
		if (pre.other != null && !d1s.anyway) {
			kids.push(E('p', { 'class': 'ppd-bad', 'data-d1': 'other-model' }, [ _('This file appears to come from %s rather than %s. Compare anyway?')
				.format(pre.other, o.modelName || _('this model')) ]),
				E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'd1-anyway', 'click': function() { d1s.anyway = true; drawD1(); } }, [ _('Compare anyway') ]));
			return ppt.content(d1, kids);
		}
		kids.push(E('div', { 'class': 'ppd-whose', 'role': 'radiogroup', 'aria-label': _('This file is from') }, [ E('span', {}, [ _('This file is from:') ]) ].concat(
			[ [ 'own', _('the original ONT for this line') ], [ 'other', _('another ONT of the same model') ] ].map(function(w) {
				const r = E('input', { 'type': 'radio', 'name': 'ppd-whose', 'value': w[0], 'data-whose': w[0] });
				r.checked = d1s.whose === w[0];
				r.addEventListener('change', function() { d1s.whose = w[0]; drawD1(); });
				return E('label', {}, [ r, ' ', w[1] ]);
			}))));
		if (!d1s.whose)
			return ppt.content(d1, kids);
		const c = compare({ schema: o.schema, layouts: o.layouts, up: up, mes: d1s.mes, doc: D, whose: d1s.whose, identity: o.identity });
		kids.push(E('p', { 'class': 'ppd-card-sum', 'data-d1': 'sum' }, [ N_(c.count, 'The original ONT and this model differ in %d place.',
			'The original ONT and this model differ in %d places.').format(c.count) ]));
		const grp = function(id, title, note, items, all, closed) {
			return E('details', { 'class': 'ppd-grp', 'data-d1': id, 'open': closed ? null : '' }, [ E('summary', {}, [ title, ' ', E('span', { 'class': 'ppd-what' }, [ note ]) ]),
				all || '', E('ul', { 'class': 'ppd-list' }, items) ]);
		};
		const row = function(text, btn) { return E('li', { 'class': 'ppd-st' }, [ E('div', { 'class': 'ppd-hit-t' }, [ text ]), E('div', { 'class': 'ppd-acts' }, [ btn ]) ]); };
		const padWord = function(b) { return (b === '20') ? _('spaces') : (b === '00') ? _('zeros') : _('nothing'); };
		const says = function(d) {
			return d.pad ? _('the original pads it with %s, the model with %s').format(padWord(d.pad[0]), padWord(d.pad[1]))
				: _('the original says %s, the model says %s').format(viewOf(d.orig, d.attr), viewOf(d.model, d.attr));
		};
		if (d1s.whose === 'own' && c.identity.length) {
			const use = E('button', { 'type': 'button', 'class': 'btn cbi-button-action', 'data-act': 'd1-identity', 'title': _('Writes them as this unit\'s identity; Save & Apply keeps them, Undo is in the list'),
				'click': function() { if (o.useIdentity) o.useIdentity(c.identity.map(function(d) { return { coord: d.coord, inst: d.inst, cell: d.cell || null, text: identText(d.orig) }; })); use.disabled = true;
					use.parentNode.appendChild(E('span', { 'class': 'ppd-h' }, [ ' ', _('Save to use these values as this unit\'s identity.') ])); } }, [ _('Use them') ]);
			kids.push(grp('identity', _('The original\'s identity'), _('kept on this module, never shared'),
				c.identity.map(function(d) { return E('li', { 'class': 'ppd-st' }, [ E('div', { 'class': 'ppd-hit-t' }, [ d.what + ': ' + (d.secret ? '••••••••' : viewOf(d.orig, d.attr)) ]) ]); }),
				E('div', { 'class': 'ppd-acts' }, [ use ])));
		}
		else if (c.identity.length)
			kids.push(E('p', { 'class': 'ppd-h', 'data-d1': 'identity-other' }, [ N_(c.identity.length,
				'%d value is another ONT\'s own serial number or version: it is never offered here.',
				'%d values are another ONT\'s own serial numbers and versions: they are never offered here.').format(c.identity.length) ]));
		if (c.learn.length) {
			/* by entity kind, each kind folded with its counts and its own "Use these"; inside, one line per attribute and difference:
			 * the places listed only where they differ among themselves (a model that keeps no list of entities of its own takes an
			 * identity value only: the rest is said once) */
			const can = placeOk(entityPlace());
			const shown = c.learn.filter(function(d) { return can || d.cell; });
			const lines = [], byCls = {}, order = [];
			/* an attribute whose places differ in more than MANY ways (a pointer: each place its own) is ONE line, its places under it */
			const MANY = 3, pairs = {};
			shown.forEach(function(d) { const a = d.cls + '|' + d.n; (pairs[a] = pairs[a] || {})[d.orig + '|' + d.model] = true; });
			shown.forEach(function(d) {
				const a = d.cls + '|' + d.n, np = Object.keys(pairs[a]).length, k = (np > MANY) ? a : a + '|' + d.orig + '|' + d.model;
				let ln = byCls[d.cls] && byCls[d.cls].idx[k];
				if (!byCls[d.cls]) { byCls[d.cls] = { lines: [], idx: {}, insts: {} }; order.push(d.cls); }
				if (!ln) { ln = byCls[d.cls].idx[k] = { ds: [], first: d, done: false, ways: (np > MANY) ? np : 0 }; byCls[d.cls].lines.push(ln); lines.push(ln); }
				ln.ds.push(d);
				byCls[d.cls].insts[d.inst] = true;
			});
			const take = function(ln) { if (ln.done) return true; let ok = true; ln.ds.forEach(function(d) { if (learn(d) === false) ok = false; }); ln.done = ok; return ok; };
			const mark = function(b) { if (!b.disabled) done(b, true, true); };
			const places = function(ln, all) {
				const n = ln.ds.length;
				if (n === all && n > 1) return _('all %d').format(n);
				const is = ln.ds.map(function(d) { return '#' + d.inst; });
				return (is.length > 6) ? _('%s and %d more').format(is.slice(0, 6).join(', '), is.length - 6) : is.join(', ');
			};
			const sub = order.map(function(cls) {
				const g = byCls[cls], all = Object.keys(g.insts).length, nv = g.lines.reduce(function(s, ln) { return s + ln.ds.length; }, 0);
				const items = g.lines.map(function(ln) {
					const b = E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'd1-learn', 'title': _('Adds it to this profile; Undo takes it back'),
						'click': function() { done(b, take(ln)); } }, [ _('Use the original\'s') ]);
					ln.btn = b;
					if (!ln.ways)
						return row(places(ln, all) + ' · ' + ln.first.aname + ': ' + says(ln.first), b);
					return E('li', { 'class': 'ppd-st' }, [ E('div', { 'class': 'ppd-hit-t' }, [
						places(ln, all) + ' · ' + ln.first.aname + ': ' + N_(ln.ways, 'the original and the model differ in %d way across these instances',
							'the original and the model differ in %d ways across these instances').format(ln.ways),
						E('details', { 'class': 'ppd-ways' }, [ E('summary', {}, [ _('show them') ]), E('ul', { 'class': 'ppd-list' }, ln.ds.map(function(d) {
							return E('li', {}, [ '#' + d.inst + ': ' + says(d) ]); })) ]) ]), E('div', { 'class': 'ppd-acts' }, [ b ]) ]);
				});
				const these = E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'd1-learn-kind', 'title': _('Adds every value of this kind to this profile; Undo takes each back'),
					'click': function() { let ok = true; g.lines.forEach(function(ln) { if (!take(ln)) ok = false; else mark(ln.btn); }); these.disabled = true; if (!ok) done(these, false); else changed(); } }, [ _('Use these') ]);
				g.btn = these;
				return E('details', { 'class': 'ppd-grp ppd-kind', 'data-kind': String(cls) }, [ E('summary', {}, [ c.name(cls) + ' (' + cls + ')', ' ',
					E('span', { 'class': 'ppd-what' }, [ '— ' + N_(nv, '%d value', '%d values').format(nv) + ' ' + N_(all, 'in %d entity', 'in %d entities').format(all) ]) ]),
					E('div', { 'class': 'ppd-acts' }, [ these ]), E('ul', { 'class': 'ppd-list' }, items) ]);
			});
			const all = E('button', { 'type': 'button', 'class': 'btn cbi-button-action', 'data-act': 'd1-learn-all', 'title': _('Adds them all to this profile; Undo takes each back'), 'click': function() {
				lines.forEach(function(ln) { if (take(ln)) mark(ln.btn); });
				order.forEach(function(cls) { byCls[cls].btn.disabled = true; });
				all.disabled = true; changed(); } }, [ _('Use all') ]);
			kids.push(E('details', { 'class': 'ppd-grp', 'data-d1': 'learn', 'open': '' }, [ E('summary', {}, [ _('Values this profile can take from the original'), ' ',
				E('span', { 'class': 'ppd-what' }, [ N_(shown.length, '%d value', '%d values').format(shown.length) + ' · ' + N_(order.length, '%d kind', '%d kinds').format(order.length) ]) ]),
				shown.length ? E('div', { 'class': 'ppd-acts' }, [ all ]) : '',
				E('div', {}, sub.concat(can ? [] : [ E('p', { 'class': 'ppd-h', 'data-d1': 'learn-none' }, [ _('This model has no entity list of its own. These values cannot yet be imported here.') ]) ])) ]));
		}
		const ent = function(map, id, title, label, fn) {
			const ks = Object.keys(map);
			if (!ks.length) return;
			kids.push(grp(id, title, N_(ks.length, '%d kind', '%d kinds').format(ks.length), ks.map(function(cls) {
				const b = E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'd1-' + id, 'click': function() { done(b, fn(cls, map[cls])); } }, [ label ]);
				return row(c.name(cls) + ' (' + cls + '): ' + N_(map[cls].length, '%d', '%d').format(map[cls].length), b);
			}), null, true));
		};
		ent(c.onlyO, 'only-original', _('The original shows these and the model does not'), _('Show them too'), showToo);
		ent(c.onlyM, 'only-model', _('The model shows these and the original does not'), _('Stop showing them'), stopShowing);
		const alone = [];
		if (c.live)
			alone.push(N_(c.live, '%d value changes while the ONT runs', '%d values change while the ONT runs').format(c.live));
		if (c.olt)
			alone.push(N_(c.olt, '%d value the OLT wrote before the ONT upload recorded in the file', '%d values the OLT wrote before the ONT upload recorded in the file').format(c.olt));
		if (alone.length)
			kids.push(E('p', { 'class': 'ppd-h', 'data-d1': 'live' }, [ _('Left alone: %s.').format(alone.join('; ')) ]));
		if (typeof o.strip === 'function')
			kids.push(o.strip(d1s.file));
		ppt.content(d1, kids);
	};
	const gpon_notice = function(t) { return E('p', { 'class': 'ppd-bad' }, [ t ]); };

	const nodeDoors = E('div', { 'class': 'ppd-doors' }, [
		door('file', _('I have a file from my original ONT'), _('A log, a capture or a saved dump. The module reads it and shows what differs.'), function(box) {
			const f = E('input', { 'type': 'file', 'data-door': 'file' });
			f.addEventListener('change', function() { if (f.files && f.files[0]) handleFile(f.files[0]); });
			const zone = E('div', { 'class': 'ppd-drop' }, [ _('Drop the file here, or '), f ]);
			zone.addEventListener('dragover', function(ev) { ev.preventDefault(); zone.classList.add('ppd-over'); });
			zone.addEventListener('dragleave', function() { zone.classList.remove('ppd-over'); });
			zone.addEventListener('drop', function(ev) { ev.preventDefault(); zone.classList.remove('ppd-over');
				const x = ev.dataTransfer && ev.dataTransfer.files && ev.dataTransfer.files[0]; if (x) handleFile(x); });
			box.appendChild(zone);
		}),
		door('value', _('I know a value'), _('Search for anything the OLT reads — a version, a port, a queue — and change it.'), function(box) { box.appendChild(q); }),
		door('line', _('My line does not work as it should'), _('See what the OLT requested that the module did not do.'), function(box) {
			box.appendChild(E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-door': 'line', 'click': function() { if (typeof o.onLine === 'function') o.onLine(); } }, [ _('Show what the OLT requested') ]));
		}) ]);
	ppt.content(node, [ nodeDoors, d1, results, o.fold || '' ]);
	drawCard();
	return {
		node: node, card: card,
		value: function() { return clone(D); },
		reset: function(doc) { D = clone(doc) || {}; changed(); },
		search: function(t) { q.value = t; search(); },
		file: function(f) { handleFile(f); },
		/* an answer to a request of the OLT (the page's "From this line"): a statement of the list whose presentation is the answers'
		 * — its members filled by their forms: the entity, the request, the place (none: every one), the result -> true | false */
		addAnswer: function(s, result) {
			const T = tables(o.schema), top = (T['pf_doc.TOP_KEYS'] && T['pf_doc.TOP_KEYS'].members.filter(function(m) { return m.k === 'model'; })[0]) || null;
			const root = (top && top.t && top.t.of) || [];
			let m = null;
			root.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(x) { if (!m && P(x).role === 'answer' && x.t && x.t.t === 'objs') m = x; }); });
			if (!m) return false;
			const ms = (T[(m.t.of || [])[0]] && T[(m.t.of || [])[0]].members) || [], item = {};
			ms.forEach(function(x) {
				const t = x.t || {};
				if (t.t === 'class') item[x.k] = +s['class'];
				else if (t.t === 'word' && (t.words || []).indexOf(String(s.action)) >= 0) item[x.k] = String(s.action);
				else if (t.t === 'instance' && s.inst != null) item[x.k] = +s.inst;
				else if (t.t === 'num' && t.max === 255 && result != null) item[x.k] = +result;
			});
			const list = listAt([ 'model', m.k ]);
			D = withAt(D, [ 'model', m.k, String(Array.isArray(list) ? list.length : 0) ], item);
			changed();
			return true;
		},
		redrawDoor: function() { drawD1(); }
	};
}

function door(id, title, caption, fill) {
	const box = E('div', { 'class': 'ppd-door', 'data-door-id': id }, [ E('h5', {}, [ title ]), E('p', { 'class': 'ppd-h' }, [ caption ]) ]);
	fill(box);
	return box;
}

/* the OLT types a document names: every value of a member whose form declares a mode, then every mode a statement names */
function modeNames(schema, doc) {
	const T = tables(schema), out = [];
	const add = function(n) { if (n != null && n !== '' && out.indexOf(String(n)) < 0) out.push(String(n)); };
	const walk = function(x, form) {
		if (!form || x == null) return;
		if (form.t === 'mode') return add(x);
		if (form.t === 'list' && Array.isArray(x)) return x.forEach(function(y) { walk(y, form.of); });
		if (form.t === 'map' && isObj(x)) return Object.keys(x).forEach(function(k) { walk(x[k], form.val); });
		if (form.t === 'doc' && typeof x === 'string') { try { walk(JSON.parse(x), { t: 'obj', of: form.of }); } catch (e) {} return; }
		if (form.t !== 'objs' && form.t !== 'obj') return;
		(Array.isArray(x) ? x : [ x ]).forEach(function(y) {
			if (!isObj(y)) return;
			const ids = (form.t === 'obj') ? (form.of || []) : [ tableFor(T, form.of || [], y) ];
			ids.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) {
				if (!(m.k in y)) return;
				if (m.t && m.t.declares === 'mode') add(y[m.k]);
				else walk(y[m.k], m.t);
			}); });
		});
	};
	const top = (T['pf_doc.TOP_KEYS'] && T['pf_doc.TOP_KEYS'].members) || [];
	top.forEach(function(m) { if (doc && m.k in doc) walk(doc[m.k], m.t); });
	return out;
}

function addValue(schema, doc, l, hexv, mo, withAt) {
	const T = tables(schema), ms = (T[l.tid] && T[l.tid].members) || [];
	const find = function(fn) { return ms.filter(fn)[0] || null; };
	const clsM = find(function(m) { return m.t && m.t.t === 'class'; });
	const idsM = find(function(m) { return m.t && m.t.t === 'list' && m.t.of && m.t.of.t === 'instance'; });
	const modM = find(function(m) { return m.t && m.t.t === 'list' && m.t.of && m.t.of.t === 'mode'; });
	const tags = (mo.where === 'both') ? [ 'upload', 'read' ] : [ mo.where ];
	const item = {};
	if (clsM) item[clsM.k] = l.cls;
	if (idsM && l.words.inst && l.words.inst.length) item[idsM.k] = l.words.inst.map(Number);
	if (modM && mo.under.length) item[modM.k] = mo.under.slice();
	tags.forEach(function(tg) {
		const vm = find(function(m) { return m.t && m.t.t === 'map' && m.t.key && m.t.key.t === 'attr' && P(m).tag === tg; });
		if (vm) { item[vm.k] = {}; item[vm.k][String(l.attrN)] = hexv; }
	});
	const list = (function() { let x = doc; for (let i = 0; i < l.listPath.length; i++) { x = x == null ? x : x[l.listPath[i]];
		if (typeof x === 'string' && i + 1 < l.listPath.length) { try { x = JSON.parse(x); } catch (e) { x = null; } } } return x; })();
	return withAt(doc, l.listPath.concat([ String(Array.isArray(list) ? list.length : 0) ]), item);
}

/* the instances a document states of a class: in every object whose class member (form `class`) is `cls`, each value of a member
 * whose form is an instance or a list of instances; ascending, once each */
function instancesOf(schema, doc, cls) {
	const T = tables(schema), seen = {}, out = [];
	const walk = function(x, form) {
		if (!form || x == null) return;
		if (form.t === 'doc' && typeof x === 'string') { try { walk(JSON.parse(x), { t: 'obj', of: form.of }); } catch (e) {} return; }
		if (form.t === 'map' && isObj(x)) return Object.keys(x).forEach(function(k) { walk(x[k], form.val); });
		if (form.t === 'list' && Array.isArray(x)) return x.forEach(function(y) { walk(y, form.of); });
		if (form.t !== 'obj' && form.t !== 'objs') return;
		(Array.isArray(x) ? x : [ x ]).forEach(function(y) {
			if (!isObj(y)) return;
			const ids = (form.t === 'obj') ? (form.of || []) : [ tableFor(T, form.of || [], y) ];
			const ms = [];
			ids.forEach(function(id) { ((T[id] && T[id].members) || []).forEach(function(m) { ms.push(m); }); });
			const mine = ms.some(function(m) { return m.t && m.t.t === 'class' && +y[m.k] === +cls && m.k in y; });
			ms.forEach(function(m) {
				if (!(m.k in y) || !m.t) return;
				if (mine && (m.t.t === 'instance' || (m.t.t === 'list' && m.t.of && m.t.of.t === 'instance')))
					(Array.isArray(y[m.k]) ? y[m.k] : [ y[m.k] ]).forEach(function(n) { if (!seen[n] && n != null) { seen[n] = true; out.push(+n); } });
				else
					walk(y[m.k], m.t);
			});
		});
	};
	const top = (T['pf_doc.TOP_KEYS'] && T['pf_doc.TOP_KEYS'].members) || [];
	top.forEach(function(m) { if (doc && m.k in doc) walk(doc[m.k], m.t); });
	return out.sort(function(a, b) { return a - b; });
}

return baseclass.extend({
	instancesOf: instancesOf,
	studio: studio,
	changes: changes,
	readUpload: readUpload,
	precheck: precheck,
	editor: editor
});
