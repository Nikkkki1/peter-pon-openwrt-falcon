// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require ui';
'require rpc';
'require tools.gpon as gpon';
'require tools.pp_mib as pmb';
'require tools.pp_theme as ppt';


const callMib = rpc.declare({ object: 'luci.gpon', method: 'mib_get', params: [ 'share', 'format', 'known_key' ] });
const callRefresh = rpc.declare({ object: 'luci.gpon', method: 'mib_refresh', nobatch: true });
const SNAP_MAX = 5;

function injectStyle() {
	pmb.injectStyle();
	ppt.css('mib', [
		'.pmv-state { display:flex; gap:.9em; align-items:center; border-radius:14px; padding:1.1em 1.3em; margin:0 0 1em; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.3)) }',
		'.pmv-spin { width:28px; height:28px; border-radius:50%; flex:none; border:3px solid color-mix(in srgb, var(--primary-color-high, #1976d2) 25%, transparent); ' +
			'border-top-color:var(--primary-color-high, #1976d2); animation:pmv-r 1s linear infinite }',
		'@keyframes pmv-r { to { transform:rotate(360deg) } } @media (prefers-reduced-motion: reduce) { .pmv-spin { animation:none } }',
		'.pmv-state b { display:block; font-size:1.1em; margin:0 0 .15em }',
		'.pmv-sec { margin:1.2em 0 .5em; font-size:1.08em; display:flex; align-items:center; gap:.5em; font-weight:650 }',
		'.pmv-actions { display:flex; flex-wrap:wrap; gap:.4em; align-items:center }',
		'.pmv-exp { display:grid; grid-template-columns:1fr 1fr; gap:.6em; margin:.6em 0 } .pmv-exp > div { border-radius:12px; padding:.8em .9em; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.3)) } .pmv-exp > div.share { border-color:var(--primary-color-high, #1976d2) }',
		'.pmv-exp b { display:block; margin:0 0 .3em } .pmv-exp p { margin:0 0 .6em; font-size:13px; line-height:1.45 }',
		'@media (max-width: 640px) { .pmv-exp { grid-template-columns:1fr } }',
		'.pmv-cmpsel { max-width:16em }',
		/* bootstrap paints list items in --text-color-medium (3.95:1 on white, measured by the theme gate): ours read as body text */
		'.pmv-page li { color:var(--pp-fg, var(--text-color-high, inherit)) }',
		/* a link inside a notice takes the notice's own text colour, underlined (a blue link on the warm tint was 4.42:1 on footstrap) */
		'.pmv-page .gpa-notice .pm-link { color:inherit; font-weight:600 }'
	]);
}

function ago(s) {
	if (s == null) return null;
	if (s < 90) return _('%d s').format(s);
	if (s < 5400) return _('%d min').format(Math.round(s / 60));
	if (s < 172800) return _('%d h').format(Math.round(s / 3600));
	return _('%d days').format(Math.round(s / 86400));
}

function store(k, v) { try { if (v == null) window.localStorage.removeItem(k); else window.localStorage.setItem(k, JSON.stringify(v)); } catch (e) {} }
function recall(k) { try { const t = window.localStorage.getItem(k); return t ? JSON.parse(t) : null; } catch (e) { return null; } }

return view.extend({
	load: function() {
		return Promise.all([ L.resolveDefault(callMib(false, 'json'), { error: 'rpc' }), gpon.loadMode() ]);
	},

	/* ---------------------------------------------------------------- data */
	take: function(r) {
		this.r = r || { error: 'rpc' };
		if (this.r.unchanged && this.doc)       /* the document this page holds is the stored one */
			return false;
		let doc = null;
		if (this.r.doc) {
			try { doc = JSON.parse(this.r.doc); } catch (e) { doc = null; }
		}
		const key = doc && doc.mib ? doc.mib.cache_key + '/' + doc.mib.built_s : null;
		const changed = key !== this.docKey;
		if (doc && changed) {
			this.doc = doc;
			this.idx = pmb.meIndex(doc);
			this.docKey = key;
			// "changed since your last view": against the reading this browser saw last time, then this one becomes the last view
			const lk = 'peterpon.mib.last.' + location.host;
			if (!this.lastView) this.lastView = recall(lk);
			this.sinceLast = this.lastView ? pmb.snapshotDiff(this.lastView, this.idx) : null;
			store(lk, pmb.snapshotOf(doc));
		}
		return changed;
	},

	changedSet: function() {
		if (this.cmp === 'template') return pmb.templateChanges(this.idx);
		if (this.cmp && this.cmp.indexOf('snap:') === 0) {
			const s = this.snaps().filter(function(x) { return 'snap:' + x.at === this.cmp; }, this)[0];
			return s ? pmb.snapshotDiff(s, this.idx) : null;
		}
		return this.sinceLast;
	},

	snaps: function() { return recall('peterpon.mib.snaps.' + location.host) || []; },

	/* ---------------------------------------------------------------- header */
	renderHead: function() {
		const s = (this.doc && this.doc.mib) || {}, r = this.r || {}, c = s.counts || {};
		const stat = function(label, value, sub, extra) {
			return E('div', { 'class': 'pm-stat' }, [ E('span', {}, [ label ]), E('b', {}, [ value == null ? '—' : String(value) ]), sub ? E('span', {}, [ sub ]) : '' ].concat(extra || []));
		};
		const rec = s.recording || {};
		let reset = null, resetSub = null;
		if (rec.reset_t != null && this.doc.uptime_s != null) {
			reset = _('%s before this reading').format(ago(Math.max(0, this.doc.uptime_s - rec.reset_t)));
			resetSub = _('message #%d of the OMCI recording').format(rec.reset_seq);
		} else if (rec.available) {
			reset = _('not in the recording');
			resetSub = rec.complete ? _('the recording holds everything since boot') : _('it reaches back to message #%d').format(rec.first_seq || 0);
		} else {
			reset = _('unknown');
			resetSub = rec.error ? _('no OMCI recording (%s)').format(rec.error) : _('no OMCI recording');
		}
		const tpl = s.template || {};
		const origins = E('div', { 'class': 'pm-origins' }, [ 'olt', 'ours', 'onu', 'template', 'unknown' ].filter(function(o) { return c[o]; }).map(function(o) {
			return pmb.originChip(o, c[o]); }));
		const state = r.building ? _('taking a new reading…') : r.stale ? _('the MIB has changed since this reading') : r.error === 'no_mib' ? _('the GPON service does not answer') : _('up to date');
		const refresh = E('button', { 'class': 'btn cbi-button-action gpa-btn', 'click': ui.createHandlerFn(this, 'refresh'), 'disabled': r.building ? 'disabled' : null },
			[ gpon.icon('refresh', 16), r.building ? _('Reading…') : _('Read again') ]);
		return E('div', { 'class': 'pm-head' }, [
			stat(_('MIB data sync'), s.mib_sync, _('counts every change the operator made')),
			stat(_('Managed entities'), s.me_count, null, [ origins ]),
			stat(_('Operator\'s last MIB reset'), reset, resetSub),
			stat(_('MIB template'), tpl.path ? tpl.path.replace(/^.*\//, '') : null, tpl.readable ? N_(tpl.entries || 0, '%d entry', '%d entries').format(tpl.entries || 0) +
				(tpl.hidden ? ' · ' + N_(tpl.hidden, '%d hidden', '%d hidden').format(tpl.hidden) : '') : (tpl.error || '')),
			stat(_('This reading'), r.age_s != null ? _('%s old').format(ago(r.age_s)) : '—', state, [ E('div', { 'style': 'margin-top:.45em' }, [ refresh ]) ])
		]);
	},

	renderProblems: function() {
		const s = this.doc.mib, self = this, out = [];
		const ref = (s.refused || []), dang = (s.links || []).filter(function(l) { return !l[5]; });
		if (!ref.length && !dang.length && !(s.errors || []).length)
			return E('div');
		const items = [];
		if (ref.length) {
			const missing = ref.filter(function(x) { return !x.exists; });
			items.push(E('li', {}, [ N_(ref.length, 'The OLT sent %d request that omcid refused', 'The OLT sent %d requests that omcid refused').format(ref.length),
				missing.length ? ' ' + N_(missing.length, '(%d on an ME this MIB does not have)', '(%d on MEs this MIB does not have)').format(missing.length) : '', ': ',
				E('span', {}, ref.slice(0, 6).map(function(x, k) { return E('span', {}, [ k ? ', ' : '', E('button', { 'class': 'pm-link', 'click': function() { self.select(x['class'] + '/' + x.inst, true); } },
					[ '%s %s → %s'.format(x.type, pmb.meName(self.idx, x['class'], x.inst), x.result_name || x.result) ]) ]); })), ref.length > 6 ? ' …' : '' ]));
		}
		if (dang.length)
			items.push(E('li', {}, [ N_(dang.length, '%d pointer names an ME that does not exist: ', '%d pointers name MEs that do not exist: ').format(dang.length),
				E('span', {}, dang.slice(0, 6).map(function(l, k) { return E('span', {}, [ k ? ', ' : '', E('button', { 'class': 'pm-link miss', 'click': function() { self.select(l[0] + '/' + l[1], true); } },
					[ '%s → %s'.format(pmb.meName(self.idx, l[0], l[1]), pmb.meName(self.idx, l[3], l[4])) ]) ]); })) ]));
		if ((s.errors || []).length)
			items.push(E('li', {}, [ N_(s.errors.length, '%d problem reading the MIB: ', '%d problems reading the MIB: ').format(s.errors.length),
				s.errors.slice(0, 3).map(function(e) { return e.text; }).join('; ') ]));
		out.push(gpon.notice('warn', E('ul', { 'style': 'margin:0; padding-left:1.1em' }, items), { title: _('Items to check'), icon: 'alert' }));
		return E('div', {}, out);
	},

	renderTools: function() {
		const self = this;
		const inp = E('input', { 'type': 'search', 'class': 'cbi-input-text', 'placeholder': _('Search: a class, a name, an instance (0x5901), any value (VLAN 2007)'),
			'aria-label': _('Search the MIB'), 'value': this.q || '' });
		inp.addEventListener('input', function() { self.q = inp.value; self.applyFilter(); });
		this.found = E('span', { 'class': 'pm-found', 'aria-live': 'polite' });
		const sel = E('select', { 'class': 'cbi-input-select pmv-cmpsel', 'aria-label': _('Compare with') }, [
			E('option', { 'value': '' }, [ _('Since the last view') ]),
			E('option', { 'value': 'template' }, [ _('The MIB template') ])
		].concat(this.snaps().map(function(x) { return E('option', { 'value': 'snap:' + x.at }, [ _('Snapshot of %s').format(new Date(x.at).toLocaleString()) ]); })));
		sel.value = this.cmp || '';
		sel.addEventListener('change', function() { self.cmp = sel.value || null; self.redraw(); });
		return E('div', { 'class': 'pm-bar' }, [
			E('div', { 'class': 'pm-search' }, [ gpon.icon('search', 16), inp ]), this.found,
			E('div', { 'class': 'pmv-actions' }, [ E('label', { 'class': 'gpa-small gpa-muted' }, [ _('Compare with') ]), sel,
				E('button', { 'class': 'btn cbi-button-neutral gpa-btn', 'click': ui.createHandlerFn(this, 'snapshot'), 'title': _('Keep this reading in this browser, to compare with later') },
					[ gpon.icon('clock', 16), _('Snapshot') ]),
				E('button', { 'class': 'btn cbi-button-neutral gpa-btn', 'click': ui.createHandlerFn(this, 'exportDialog') }, [ gpon.icon('download', 16), _('Export') ]) ])
		]);
	},

	renderLegend: function() {
		const it = function(cls, label, extra) { return E('span', {}, [ E('i', { 'class': (extra || '') + ' ' + cls }), label ]); };
		return E('div', { 'class': 'pm-legend pm', 'aria-hidden': 'true' }, [
			it('pm-o-olt', _('the operator (OLT)')), it('pm-o-template', _('the MIB template')), it('pm-o-onu', _('omcid itself')), it('pm-o-ours', _('this firmware\'s tools')),
			E('span', {}, [ E('i', { 'class': 'g' }), _('not in the MIB') ]), E('span', {}, [ E('i', { 'class': 'd' }), _('a reference to a missing entity') ]),
			E('span', { 'class': 'pm-note', 'style': 'margin:0' }, [ _('Drag to move, Ctrl + wheel or the buttons to zoom; arrow keys move between boxes.') ])
		]);
	},

	/* ---------------------------------------------------------------- page */
	renderAll: function() {
		const r = this.r || {}, self = this;
		const kids = [];
		if (!this.doc) {
			if (r.error === 'not_installed' || r.error === 'failed')
				kids.push(gpon.notice('err', E('p', {}, [ _('The MIB reader (omci-utils-ng) is not installed or failed to load: %s').format(r.detail || r.what || r.error) ])));
			else if (r.error === 'no_mib' && !r.building)
				kids.push(gpon.notice('err', E('p', {}, [ _('The GPON service does not answer, so the MIB cannot be read: %s').format(r.detail || '') ]), { title: _('No MIB') }));
			else if (r.error === 'rpc')
				kids.push(gpon.notice('err', E('p', {}, [ _('The router did not answer.') ])));
			else
				kids.push(E('div', { 'class': 'pmv-state', 'role': 'status' }, [ E('div', { 'class': 'pmv-spin' }), E('div', {}, [
					E('b', {}, [ _('Reading the MIB from omcid…') ]), E('span', { 'class': 'gpa-muted' }, [ _('The first reading takes a few seconds. This page updates by itself.') ]) ]) ]));
			ppt.content(this.root, kids);
			return;
		}
		const s = this.doc.mib;
		if (!s.complete)
			kids.push(gpon.notice('err', E('p', {}, [ _('The MIB could not be read: %s').format((s.errors || []).map(function(e) { return e.text; }).join('; ')) ])));
		if (r.stale && r.building)
			kids.push(gpon.notice('info', E('p', {}, [ _('The MIB changed since this reading. A new one is being read — this page updates by itself.') ]), { icon: 'refresh' }));
		else if (r.error === 'no_mib')
			kids.push(gpon.notice('warn', E('p', {}, [ _('The GPON service does not answer; this is the last reading.') ])));
		kids.push(this.renderHead(), this.renderProblems(), this.renderTools());
		kids.push(E('h3', { 'class': 'pmv-sec' }, [ gpon.icon('graph', 18), _('OLT provisioning') ]));
		this.graph = pmb.graphView(this.idx, { onSelect: function(k) { self.select(k, false); } });
		kids.push(E('div', { 'class': 'pm' }, [ this.graph.node ]), this.renderLegend());
		this.list = pmb.listView(this.idx, { onSelect: function(k) { self.select(k, true); } });
		this.detailBox = E('div');
		kids.push(E('div', { 'class': 'pm-main pm' }, [ E('div', {}, [ E('h3', { 'class': 'pmv-sec', 'style': 'margin-top:0' }, [ gpon.icon('code', 18), _('Every managed entity') ]), this.list.node ]),
			E('div', {}, [ E('h3', { 'class': 'pmv-sec', 'style': 'margin-top:0' }, [ gpon.icon('info', 18), _('Details') ]), this.detailBox ]) ]));
		ppt.content(this.root, kids);
		if (!this.sel) this.sel = this.defaultSel();
		this.redraw();
	},

	/* what the page opens on: the first thing worth a look (a ghost: something refused or missing), else the router-side bridge
	 * port of the first service, else the first box */
	defaultSel: function() {
		const m = pmb.graphModel(this.idx), ids = m.order;
		const pick = function(f) { return ids.filter(function(id) { return f(m.nodes[id]); })[0] || null; };
		return pick(function(n) { return n.ghost; }) || pick(function(n) { return n.col === 'uport'; }) || pick(function(n) { return n.col === 'uni'; }) || ids[0] || null;
	},

	redraw: function() {
		if (!this.graph) return;
		const ch = this.changedSet(), changed = ch ? ch.changed : {};
		this.chg = changed;
		this.match = this.q ? pmb.searchKeys(this.idx, this.q) : null;
		this.graph.update({ idx: this.idx, match: this.match, changed: changed });
		this.list.update({ idx: this.idx, match: this.match, changed: changed, sel: this.sel });
		if (this.found)
			this.found.textContent = this.match ? N_(this.match.size, '%d match', '%d matches').format(this.match.size) : '';
		this.showDetail();
		if (this.sel) this.graph.select(this.sel);
	},

	applyFilter: function() {
		this.match = this.q ? pmb.searchKeys(this.idx, this.q) : null;
		this.graph.update({ match: this.match, changed: this.chg });
		this.list.update({ match: this.match });
		this.found.textContent = this.match ? N_(this.match.size, '%d match', '%d matches').format(this.match.size) : '';
		if (this.sel) this.graph.select(this.sel);
	},

	showDetail: function() {
		if (!this.detailBox) return;
		const self = this, key = this.sel;
		const gm = this.graph && this.graph.model();
		const group = (key && gm && gm.groups[key] && !this.idx.byKey[key]) ? gm.groups[key] : null;
		const ghost = (key && gm && gm.nodes[key] && gm.nodes[key].ghost) ? gm.nodes[key] : null;
		ppt.content(this.detailBox, pmb.detailView(this.idx, group ? null : (key ? key.replace(/^ghost:/, '') : null), { group: group,
			chips: ghost ? ghost.chips : null, onSelect: function(k) { self.select(k, true); },
			changedAttrs: (this.chg && key && this.chg[key]) || [], showTemplate: this.cmp === 'template' }));
	},

	select: function(key, scrollGraph) {
		if (!key) return;
		const k = key.replace(/^ghost:/, '');
		this.sel = this.idx && this.idx.byKey[k] ? k : key;
		this.list.select(this.idx.byKey[k] ? k : null);
		const nid = this.graph.select(this.sel, false);
		this.showDetail();
		const p = this.sel.split('/');
		if (this.idx.byKey[this.sel] && p.length === 2 && history.replaceState)
			history.replaceState(null, '', pmb.meHash(+p[0], +p[1]));
		if (scrollGraph && nid && this.graph.node.scrollIntoView)
			ppt.reveal(this.detailBox, { block: 'nearest', behavior: 'smooth' });
	},

	fromHash: function() {
		const h = pmb.parseMeHash(location.hash);
		if (h && this.idx) {
			const k = h.cls + '/' + h.inst;
			this.select(this.idx.byKey[k] ? k : 'ghost:' + k, true);
			const nid = this.graph && this.graph.select(this.sel, true);
			void nid;
		}
	},

	/* ---------------------------------------------------------------- actions */
	refresh: function() {
		const self = this;
		return L.resolveDefault(callRefresh(), { ok: false }).then(function(x) {
			if (!x || !x.ok)
				return gpon.notify(false, _('A new reading could not be started: %s').format((x && (x.error || x.detail)) || _('no answer')));
			self.r.building = true;
			self.renderAll();
			self.schedule(1500);
		});
	},

	snapshot: function() {
		if (!this.doc) return;
		const list = this.snaps();
		list.unshift(pmb.snapshotOf(this.doc));
		store('peterpon.mib.snaps.' + location.host, list.slice(0, SNAP_MAX));
		gpon.notify(true, _('Snapshot kept in this browser. Choose it under "Compare with" after the next change.'));
		this.renderAll();
	},

	exportDialog: function() {
		const self = this;
		const dl = function(share, format) {
			return function() {
				return L.resolveDefault(callMib(share, format), { error: 'rpc' }).then(function(x) {
					if (!x || !x.doc)
						return gpon.notify(false, _('The MIB could not be exported: %s').format((x && (x.detail || x.error)) || _('no answer')));
					const name = 'mib%s.%s'.format(share ? '_for_sharing' : '', format === 'text' ? 'txt' : 'json');
					gpon.saveFile(name, x.doc, format === 'text' ? 'text/plain' : 'application/json');
					dlg.close();
				});
			};
		};
		const dlg = gpon.dialog({ title: _('Export the MIB'), actions: [ { label: _('Close'), cancel: true } ], body: [
			E('div', { 'class': 'pmv-exp' }, [
				E('div', { 'class': 'share' }, [ E('b', {}, [ _('For sharing — post this one') ]),
					E('p', {}, [ _('Passwords, the LOID, serial numbers, MAC and IP addresses and the identities of both ends are masked. The OLT provisioning stays readable.') ]),
					E('div', { 'class': 'pmv-actions' }, [ E('button', { 'class': 'btn cbi-button-action important', 'click': ui.createHandlerFn(self, dl(true, 'json')) }, [ 'JSON' ]),
						E('button', { 'class': 'btn cbi-button-action', 'click': ui.createHandlerFn(self, dl(true, 'text')) }, [ _('Text') ]) ]) ]),
				E('div', {}, [ E('b', {}, [ _('Everything — a private copy') ]),
					E('p', {}, [ _('Contains every value held by omcid, including credentials. Do not share this file.') ]),
					E('div', { 'class': 'pmv-actions' }, [ E('button', { 'class': 'btn cbi-button-neutral', 'click': ui.createHandlerFn(self, dl(false, 'json')) }, [ 'JSON' ]),
						E('button', { 'class': 'btn cbi-button-neutral', 'click': ui.createHandlerFn(self, dl(false, 'text')) }, [ _('Text') ]) ]) ])
			]) ] });
	},

	/* polling: 3 s while a reading runs or the document is stale, else 30 s; nothing while the tab is hidden */
	schedule: function(ms) {
		const self = this;
		if (this.timer) window.clearTimeout(this.timer);
		this.timer = window.setTimeout(function() { self.tick(); }, ms);
	},

	tick: function() {
		const self = this;
		/* a view no longer in the page (an SPA theme showed another one) stops: re-arming kept it and its MIB document alive */
		if (!document.body.contains(this.root))
			return (this.timer = null);
		if (document.visibilityState === 'hidden')
			return this.schedule(5000);
		return L.resolveDefault(callMib(false, 'json', (self.doc && self.docKey) || undefined), { error: 'rpc' }).then(function(r) {
			const was = JSON.stringify([ self.r && self.r.building, self.r && self.r.stale, self.r && self.r.error ]);
			const changed = self.take(r);
			if (changed || was !== JSON.stringify([ r.building, r.stale, r.error ])) {
				const keep = self.sel;
				self.renderAll();
				if (keep) self.select(keep, false);
			}
			self.schedule((r.building || r.stale || !self.doc) ? 3000 : 30000);
		});
	},

	render: function(data) {
		injectStyle();
		this.expert = data[1] === true;
		this.take(data[0]);
		this.root = E('div', { 'class': 'pmv-page' });
		const note = E('div');
		const page = E('div', {}, [
			E('h2', {}, [ _('MIB') ]),
			E('div', { 'class': 'cbi-map-descr' }, [ _('Every managed entity of the module\'s OMCI database — what the OLT provisioned, what the MIB template brought, what this module added — drawn, listed and decoded. For troubleshooting.') ]),
			note, this.root
		]);
		if (!this.expert) ppt.content(note, gpon.expertNote());
		this.renderAll();
		ppt.on(window, 'hashchange', L.bind(this.fromHash, this), { node: this.root });
		window.setTimeout(L.bind(this.fromHash, this), 0);
		this.schedule((this.r.building || this.r.stale || !this.doc) ? 2000 : 30000);
		return page;
	},

	handleSave: null,
	handleSaveApply: null,
	handleReset: null
});
