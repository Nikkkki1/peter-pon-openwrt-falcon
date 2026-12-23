// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require uci';
'require ui';
'require tools.gpon as gpon';
'require tools.pp_pages as ppg';
'require tools.pp_models as ppmod';
'require tools.pp_theme as ppt';
'require tools.pp_fidelity as ppfid';
'require tools.pp_report as ppr';
'require tools.pp_profile_doc as ppd';
'require rpc';


/* PROFILE-OPTS BEGIN */
const PROFILE_OPTS = {
	"gpon.onu.persona": { "what": "choice" },
	"gpon.onu.veip_layout": { "what": "shape" },
	"gpon.onu.pon_slot": { "what": "shape" },
	"gpon.onu.ip_hosts": { "what": "shape" },
	"gpon.onu.mib_file": { "what": "shape" },
	"gpon.onu.unit_cell": { "what": "unit", "list": true }
};
/* PROFILE-OPTS END */

const callProfileSchema = rpc.declare({ object: 'luci.gpon', method: 'profile_schema' });
const callProfileDocGet = rpc.declare({ object: 'luci.gpon', method: 'profile_doc_get', params: [ 'name' ] });
const callProfileDocPut = rpc.declare({ object: 'luci.gpon', method: 'profile_doc_put', params: [ 'name', 'doc', 'dry_run' ] });
/* luci.gpon profile_schema with its two documents parsed (the module sends schema_doc and layouts_doc as text) -> Promise({ ok,
 * schema, layouts, model, unit_cells, error } | null) */
function schemaGet() {
	return L.resolveDefault(callProfileSchema(), null).then(function(a) {
		if (!a || a.ok !== true)
			return a ? { ok: false, error: a.error } : null;
		try {
			return { ok: true, schema: JSON.parse(a.schema_doc), layouts: JSON.parse(a.layouts_doc), model: a.model,
				unit_cells: a.unit_cells, error: null };
		} catch (e) {
			return { ok: false, error: _('The editor\'s schema cannot be read.') };
		}
	});
}
/* door 1 compares a file of the original ONT with what the module presents (the MIB page's call: the model in force's MIB) */
const callMibGet = rpc.declare({ object: 'luci.gpon', method: 'mib_get', params: [ 'share', 'format', 'known_key' ] });


function str(v) { return (v == null) ? '' : String(v); }
function arr(v) { return Array.isArray(v) ? v.map(String) : (v == null || v === '') ? [] : [ String(v) ]; }
/* the link to the home of the rows ONU Configuration › What the OLT sees edits */
function onuLink() { return { href: L.url('admin/gpon/config_onu') + '#ident', text: _('Change on ONU Configuration › What the OLT sees') }; }

function docName(from, taken) {
	let base = String(from || '').replace(/^[ux]_/, '').toLowerCase().replace(/[^a-z0-9]+/g, '_').replace(/^_+|_+$/g, '').slice(0, 34).replace(/_+$/, '');
	if (!base)
		base = 'profile';
	let name = 'x_' + base, n = 2;
	while (taken && taken(name))
		name = 'x_' + base + '_' + n++;
	return name;
}

function injectStyle() {
	ppt.css('gpp', [
		'.gpp-top { display:flex; flex-wrap:wrap; align-items:baseline; gap:.3em 1em; margin:0 0 .4em }',
		'.gpp-sum { font-weight:600 }',
		'.gpp-model-name { font-size:1.15em; font-weight:650; overflow-wrap:anywhere; min-width:0 }',
		'.gpp-line { margin:.45em 0; line-height:1.5 }',
		'.gpp-row { display:flex; flex-wrap:wrap; align-items:center; gap:.4em .8em; margin:.55em 0 }',
		'.gpp-row > label { font-weight:600 }',
		'.gpp-row > select { flex:0 1 22em; min-width:0; max-width:100% }',
		'.gpp-cells { display:flex; flex-direction:column; gap:1em; margin:.4em 0 .8em }',
		'.gpp-cells > .gpon-cell { padding-bottom:.8em; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)) }',
		'.gpp-err { color:var(--pp-err-fg, var(--error-color-high, #c62828)); font-size:92% }',
		'.gpp-err:empty { display:none }',
		'.gpp-help { font-size:92%; color:var(--pp-muted-fg, #5f6b7a); line-height:1.45 }',
		'.gpp-profs { list-style:none; margin:.4em 0; padding:0; display:flex; flex-direction:column; gap:.5em }',
		'.gpp-profs > li { display:flex; flex-wrap:wrap; gap:.4em .8em; align-items:center; margin:0; padding:.5em .7em; color:inherit; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.3)); border-radius:10px }',
		'.gpp-profs > li > div { flex:1 1 14em; min-width:0 } .gpp-profs > li[data-editing="1"] { border-width:2px }',
		'.gpp-sug { list-style:none; margin:.4em 0 0; padding:0; display:flex; flex-direction:column; gap:.55em }',
		'.gpp-sug > li { border:1px solid var(--border-color-medium, rgba(127,127,127,.3)); border-radius:12px; padding:.55em .8em; ' +
			'display:flex; flex-wrap:wrap; gap:.4em .9em; align-items:center; color:inherit; margin:0 }',
		'.gpp-sug > li > div { flex:1 1 16em; min-width:0 }',
		'.gpp-sug p { margin:.15em 0; line-height:1.45 }',
		'.gpp-acts { display:flex; flex-wrap:wrap; gap:.6em; align-items:center; margin:.6em 0 }',
		'.gpp-pv-sum { font-weight:600; margin:.2em 0 .5em }',
		'.gpp-pv .ppg-kv td:first-child { width:40% }',
		'.gpp-plan { margin:.6em 0 0; line-height:1.45 }',
		'.gpp-try { margin:.7em 0 .9em; padding:.7em 0; border-top:1px solid var(--border-color-low, rgba(127,127,127,.2)); ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		'.gpp-dlg-f { display:flex; flex-direction:column; gap:.3em; margin:.6em 0 }',
		'.gpp-dlg-f > label { font-weight:600 }',
		'.gpp-dlg-f input[type="text"], .gpp-dlg-f select { width:100% !important; max-width:30em !important; box-sizing:border-box }',
		'.gpp-rm-list { margin:.3em 0 .3em 1.2em; padding:0 } .gpp-rm-list li { color:inherit; overflow-wrap:anywhere }',
		'.gpp-doc { margin:.8em 0 0; padding:.7em .8em; border:2px solid var(--border-color-medium, rgba(127,127,127,.35)); border-radius:12px }',
		'.gpp-doc > h4 { margin:0 0 .4em }',
		'.gpp-grp { margin:.6em 0 } .gpp-grp > summary { cursor:pointer; font-weight:650; padding:.3em 0 }',
		'.gpp-fold-all { margin:1em 0 .4em; padding-top:.6em; border-top:1px solid var(--border-color-low, rgba(127,127,127,.25)) }',
		'.gpp-fold-all > summary { cursor:pointer; font-weight:600 }',
		'.gpp-strip { list-style:none; margin:.8em 0; padding:0; display:grid; grid-template-columns:repeat(auto-fit, minmax(min(100%, 12em), 1fr)); gap:.6em }',
		'.gpp-strip > .gpp-step { margin:0; padding:.6em .7em; border-radius:10px; color:var(--pp-muted-fg, #5f6b7a); ' +
			'border:1px solid var(--border-color-low, rgba(127,127,127,.25)) }',
		'.gpp-strip > .gpp-step.gpp-step-on { color:inherit; border:2px solid var(--primary-color-high, #1976d2) }',
		'.gpp-strip > .gpp-step > strong { display:block; margin-bottom:.3em }',
		'.gpp-strip .btn { white-space:normal; overflow-wrap:normal; word-break:normal; max-width:100%; height:auto }',
		'.gpp-units { list-style:none; margin:.3em 0; padding:0 } .gpp-units > li { display:flex; flex-wrap:wrap; gap:.3em .7em; ' +
			'align-items:center; margin:.2em 0; color:inherit; overflow-wrap:anywhere }'
	]);
}

function actionWord(a) {
	switch (a) {
	case 'create': return _('Create', 'an OLT request');
	case 'delete': return _('Delete', 'an OLT request');
	case 'set': return _('Set', 'an OLT request');
	case 'get': return _('Read', 'an OLT request');
	case 'get_next': return _('Read a table', 'an OLT request');
	case 'get_current_data': return _('Read counters', 'an OLT request');
	case 'set_table': return _('Set a table', 'an OLT request');
	case 'test': return _('Test', 'an OLT request');
	}
	return String(a);
}

function resultWord(r) {
	switch (+r) {
	case 0: return _('0: done');
	case 1: return _('1: processing error');
	case 2: return _('2: not supported');
	case 3: return _('3: parameter error');
	case 4: return _('4: unknown entity');
	case 5: return _('5: unknown instance');
	case 6: return _('6: busy');
	case 7: return _('7: instance exists');
	case 9: return _('9: attributes failed');
	}
	return String(r);
}

/* a persona in words */
function modelLabel(pe) {
	if (!pe)
		return null;
	if (pe.name)
		return String(pe.label || pe.name);
	return (pe.family && pe.family.maker) ? _('a generic %s ONT').format(String(pe.family.maker)) : _('a generic ONT');
}

return view.extend({
	load: function() {
		return Promise.all([
			gpon.loadSettings(),
			gpon.loadKeyForms(),
			L.resolveDefault(gpon.callApplyCaps(), {}),
			gpon.profileGet(null),
			L.resolveDefault(gpon.callAgentPage(), null),
			L.resolveDefault(gpon.callOltAsked(), null),
			L.resolveDefault(uci.changes(), {})
		]);
	},

	/* ---------------------------------------------------------------- the page's state: the saved settings and what is staged */
	setNow: function(pg) {
		this.now = (pg && pg.running && pg.persona) ? pg.persona : null;
		this.running = !!this.now;
	},

	/* the unit's custom profiles as the page holds them: { name, label, base, lists {cell, policy, class, attr, answer, fact}, isNew,
	 * deleted }, from UCI; the persona option; the shape options; the six common options' removal (Remove every value set here) */
	loadFromUci: function() {
		const self = this;
		this.profiles = uci.sections('gpon', 'profile').map(function(x) {
			return { name: x['.name'], label: str(x.label != null ? x.label : x['.name']), base: str(x.base || 'auto') };
		});
		this.persona = str(uci.get('gpon', 'onu', 'persona'));
		this.unitCells = arr(uci.get('gpon', 'onu', 'unit_cell'));
		this.identity = {};
		this.shape = {};
		this.shapeOpts().forEach(function(o) { self.shape[o] = str(uci.get('gpon', 'onu', o)); });
		this.dropCommon = false;
		this.saved = this.snapshot();
	},

	shapeOpts: function() {
		return Object.keys(PROFILE_OPTS).filter(function(k) { return PROFILE_OPTS[k].what === 'shape'; }).map(function(k) { return k.split('.')[2]; });
	},

	commonOpts: function() {
		const t = this.tables;
		return ((t && t.cells) || []).filter(function(c) { return c && c.common && c.place && c.place.store === 'unit'; })
			.map(function(c) { return str(c.place.uci).split('.')[2]; }).filter(function(o) { return o; });
	},

	snapshot: function() {
		return JSON.stringify({ p: this.profiles.map(function(p) { return [ p.name, !!p.deleted ]; }), persona: this.persona,
			shape: this.shape, drop: this.dropCommon, unit: this.unitCells, ident: this.identity });
	},
	dirty: function() { return this.snapshot() !== this.saved; },

	profile: function(name) { return this.profiles.filter(function(p) { return p.name === name && !p.deleted; })[0] || null; },
	live: function() {
		const docs = ((this.lib && Array.isArray(this.lib.devices)) ? this.lib.devices : []).filter(function(d) { return d && d.installed === true; })
			.map(function(d) { return { name: String(d.name), label: String(d.label || d.name), base: String((d.based_on && d.based_on.name) || d.model || ''), doc: true }; });
		/* (a u_NAME section saved as its document is deleted in the same step, staged: one profile, one entry) */
		return this.profiles.filter(function(p) { return !p.deleted; }).concat(docs);
	},

	/* ---------------------------------------------------------------- the draft and omcid's resolve of it */
	draftSet: function() {
		const self = this, set = {}, saved = JSON.parse(this.saved);
		const persona = this.persona;
		if (persona !== str(uci.get('gpon', 'onu', 'persona')))
			set['gpon.onu.persona'] = persona;
		this.shapeOpts().forEach(function(o) {
			if (self.shape[o] !== saved.shape[o])
				set['gpon.onu.' + o] = self.shape[o];
		});
		if (this.dropCommon)
			this.commonOpts().forEach(function(o) { set['gpon.onu.' + o] = ''; });
		if (JSON.stringify(this.unitCells) !== JSON.stringify(saved.unit || []))
			set['gpon.onu.unit_cell'] = this.unitCells.slice();
		Object.keys(this.identity || {}).forEach(function(o) { set['gpon.onu.' + o] = self.identity[o]; });
		return set;
	},

	refreshPreview: function(immediate) {
		const self = this;
		this.drawTop();
		if (!this.running) {
			this.mode = 'down';
			this.drawAside();
			return;
		}
		const set = this.draftSet(), key = JSON.stringify(set);
		this.wantKey = key;
		if (this.cache[key])
			return this.gotPreview(key, this.cache[key]);
		this.mode = 'wait';
		this.drawAside();
		const fb = { ok: false, code: 'failed', error: _('no answer') };
		const p = immediate ? L.resolveDefault(gpon.callProfilePreview(set), fb) : this.ask(set);
		return p.then(function(r) {
			if (r && r.ok === true)
				self.cache[key] = r;
			if (self.wantKey === key)
				self.gotPreview(key, r);
		});
	},

	gotPreview: function(key, r) {
		this.preview = r || null;
		if (r && r.ok === true) {
			this.mode = 'ok';
			this.then = r.persona || null;
		}
		else if (r && r.code === 'not_running') {
			this.mode = 'down';
			this.running = false;
		}
		else
			this.mode = 'error';
		/* the rows are drawn again only when what they show changed (another profile edited, its base, the model): never while
		 * the owner types — the focus stays where it is */
		const tk = this.tableKey();
		if (tk !== this.drawnKey)
			this.drawRows();
		this.drawAside();
		this.drawLine();
	},

	/* the persona the rows show: the draft's resolve while it answers, else the one in force */
	pe: function() { return (this.mode === 'ok' && this.then) ? this.then : this.now; },

	tableKey: function() {
		return JSON.stringify([ this.persona, (this.pe() || {}).name || null, this.mode === 'ok' ]);
	},

	changed: function() {
		this.drawTop();
		this.drawProfiles();
		this.refreshPreview(false);
	},

	/* every row: the identity's tables joined by id with the resolve's / the status' cells[] (gpon.identityRows; omcid down: the
	 * static half alone) */
	rows: function() {
		return gpon.identityRows(this.pe());
	},

	/* a row's choices: mib_file's shipped templates ([] until templates() has them), else cellRow's (a policy row's words, else
	 * its form's) */
	choicesOf: function(c) {
		if (c.id === 'shape.template' && !(this.mt && Array.isArray(this.mt.templates)))
			return [];
		if (c.id === 'shape.template') {
			/* a template is named by what the OLT is shown of it — the ports and their kind, the phone lines, the
			 * queues of each T-CONT, all read from the file's content by luci.gpon mib_templates — and its file name comes last;
			 * the list goes by port kind, port count, phone lines, queues (the file names alone sorted "alu_…" before "data_…") */
			const kind = function(t) { return t.pptp_uni ? 0 : t.veip ? 1 : 2; };
			const ports = function(t) { return (t.pptp_uni || 0) + (t.veip || 0); };
			const qpt = function(t) { return (t.tconts > 0 && t.us_queues % t.tconts === 0) ? t.us_queues / t.tconts : 0; };
			return this.mt.templates.slice().sort(function(a, b) {
				return kind(a) - kind(b) || ports(a) - ports(b) || (a.pots || 0) - (b.pots || 0) || qpt(b) - qpt(a) ||
					(String(a.file) < String(b.file) ? -1 : String(a.file) > String(b.file) ? 1 : 0);
			}).map(function(t) {
				const w = [];
				if (t.pptp_uni)
					w.push(t.pptp_uni > 1 ? _('%d Ethernet ports').format(t.pptp_uni) : _('1 Ethernet port'));
				if (t.veip)
					w.push(t.veip > 1 ? _('%d home-gateway ports (VEIP)').format(t.veip) : _('1 home-gateway port (VEIP)'));
				if (t.pots)
					w.push(t.pots > 1 ? _('%d phone lines').format(t.pots) : _('1 phone line'));
				if (qpt(t))
					w.push(_('%d queues per T-CONT').format(qpt(t)));
				return [ String(t.file), (w.length ? w.join(' · ') + ' — ' : '') + String(t.file) ];
			});
		}
		return null;
	},

	/* the MIB templates (luci.gpon mib_templates), asked the first time the template row's selector is shown — its switch on —,
	 * not with the page: one ask at a time; an answer that failed is asked again the next time */
	templates: function() {
		const self = this;
		if (!this.mtAsk)
			this.mtAsk = L.resolveDefault(gpon.callMibTemplates(), null).then(function(r) {
				if (r && Array.isArray(r.templates))
					self.mt = r;
				else
					self.mtAsk = null;
				return self.mt;
			});
		return this.mtAsk;
	},

	/* a number's switches: the row's bits in the identity tables (iop_mask: GPON_KEY_BITS' rows) */
	bitsOf: function(c) {
		const st = ((this.tables && this.tables.cells) || []).filter(function(x) { return x.id === c.id; })[0];
		return (st && st.bits.length) ? st.bits : null;
	},

	helpOf: function(c) {
		const u = /^gpon\.onu\.[a-z0-9_]+$/.test(str(c.home)) ? str(c.home) : null;
		return (u && gpon.keyText(u)) || c.help || '';
	},

	/* the value stored at a row's home as the page holds it (null: none) */
	homeValue: function(c) {
		const h = c.place || {};
		if (h.store === 'unit') {
			const o = str(h.uci).split('.')[2];
			if (this.shape[o] != null)
				return this.shape[o] !== '' ? this.shape[o] : null;
			return null;
		}
		return null;
	},

	/* a row's widget changed: its value to its home (a shape option of the unit; a profile's values are its document's: the editor) */
	setHome: function(c, v) {
		const h = c.place || {};
		if (h.store === 'unit')
			this.shape[str(h.uci).split('.')[2]] = str(v);
		this.changed();
	},

	foldable: function(c) {
		const m = c.model, f = c.in_force;
		if (!m || m.state !== 'not known' || c.owner)
			return false;
		if (f && (f.from === 'unit' || f.from === 'profile' || (f.value != null && f.value !== '')))
			return false;
		const h = c.place || {}, o = str(h.uci).split('.')[2];
		if (h.store === 'unit' && this.shape[o] == null && str(uci.get('gpon', 'onu', o)) !== '')
			return false;                    /* (a common option set on this unit: never hidden, whatever the status says) */
		return this.homeValue(c) == null;
	},

	/* o.noLink: the group's one line carries the link to the row's home (rows homed on ONU Configuration) */
	rowNode: function(c, o) {
		const self = this, h = c.place || {};
		const expert = true;
		const there = gpon.onuDraws(c);
		const editable = !there && h.store === 'unit';
		if (there)
			return gpon.cellRow(c, { home: false, expert: expert, help: this.helpOf(c), choices: this.choicesOf(c),
				link: (o && o.noLink) ? null : onuLink() });
		if (!editable)
			return gpon.cellRow(c, { home: false, expert: expert, help: this.helpOf(c), choices: this.choicesOf(c) });
		/* (no validator passed: cellRow judges a value by the row's own form — the identity table's, key_forms') */
		const tpl = c.id === 'shape.template';
		const node = gpon.cellRow(c, { home: true, expert: expert, help: this.helpOf(c), value: this.homeValue(c), choices: this.choicesOf(c),
			later: tpl && !this.mt, bits: this.bitsOf(c) });
		const w = L.dom.findClassInstance(node);
		const sync = function() { self.setHome(c, w.getValue()); };
		node.addEventListener('widget-change', sync);
		if (tpl && !this.mt) {
			/* the templates' list, the first time its selector is shown */
			const shown = function() {
				if (w.sw && w.sw.checked)
					self.templates().then(function(mt) { if (mt) w.setChoices(self.choicesOf(c)); });
			};
			node.addEventListener('widget-change', shown);
			shown();
		}
		node.addEventListener('input', function() { if (w.sw && w.sw.checked) sync(); });
		node.addEventListener('change', function() { if (w.sw && w.sw.checked) sync(); });
		this.widgets.push(w);
		return node;
	},

	/* the groups and their rows */
	drawRows: function() {
		const self = this;
		if (!this.rowsBox)
			return;
		if (this.doc) {
			this.drawnKey = null;
			this.widgets = [];
			return ppt.content(this.rowsBox, '');
		}
		this.drawnKey = this.tableKey();
		this.widgets = [];
		const all = (this.tables && this.tables.groups) || [];
		if (!all.length) {
			ppt.content(this.rowsBox, [ gpon.notice('warn', [ E('p', {}, [ _('The module did not return the identity tables, so the rows cannot be displayed. Reload the page; if this persists, the firmware is older than this page.') ]) ]) ]);
			return;
		}
		const rows = this.rows();
		const groups = all.filter(function(g) { return rows.some(function(c) { return c && c.group === g.id; }); });
		const head = this.live().length ? E('p', { 'class': 'gpp-line' }, [ _('Edit a custom profile to change these.') ])
			: E('p', { 'class': 'gpp-line' }, [ _('Create a custom profile to change these.') ]);
		/* per group: the rows in the tables' order — those homed on ONU Configuration under ONE line linking there (when more than
		 * one; a single such row keeps its own link) —, then the rows the model does not state folded into one line that opens
		 * them. The fold's state is the viewer's (this.folds, kept across redraws of this view, never saved) */
		const secs = groups.map(function(g) {
			const mine = rows.filter(function(c) { return c && c.group === g.id; });
			const fold = mine.filter(function(c) { return self.foldable(c); });
			const shown = mine.filter(function(c) { return fold.indexOf(c) < 0; });
			const onu = shown.filter(function(c) { return gpon.onuDraws(c); }).length > 1;
			const cells = [];
			let linked = false;
			shown.forEach(function(c) {
				if (onu && gpon.onuDraws(c) && !linked) {
					linked = true;
					const l = onuLink();
					cells.push(E('p', { 'class': 'gpon-cell-src gpp-home-link', 'data-home-link': 'onu' }, [ E('a', { 'href': l.href }, [ l.text ]) ]));
				}
				cells.push(self.rowNode(c, { noLink: onu }));
			});
			if (fold.length)
				cells.push(gpon.details(N_(fold.length, '%d value this model does not state', '%d values this model does not state').format(fold.length),
					[ E('div', { 'class': 'gpp-cells' }, fold.map(function(c) { return self.rowNode(c, { noLink: false }); })) ],
					{ 'class': 'gpp-fold', open: !!self.folds[g.id], key: g.id, onToggle: function(k, open) { self.folds[k] = open; } }));
			const kids = [ E('div', { 'class': 'gpp-cells' }, cells) ];
			return ppg.section({ id: g.id, title: g.title, lead: g.lead, body: kids });
		});
		ppt.content(this.rowsBox, [ head ].concat(secs, [ this.removeAllBox() ]));
	},

	removeAllBox: function() {
		const self = this;
		const btn = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-remove', 'data-act': 'remove-all' }, [ _('Remove every value set here') ]);
		btn.addEventListener('click', function() { self.removeAllDialog(btn); });
		return E('div', { 'class': 'gpp-acts', 'id': 'gpp-remove-all' }, [ btn ]);
	},

	ownerValues: function() {
		const out = [];
		const t = (this.tables && this.tables.cells) || [];
		const self = this;
		if (!this.dropCommon)
			this.commonOpts().forEach(function(o) {
				const v = str(uci.get('gpon', 'onu', o));
				if (v !== '') {
					const row = t.filter(function(c) { return c.place && c.place.uci === 'gpon.onu.' + o; })[0];
					out.push(_('%s on this unit: %s').format(row ? row.name : o, v));
				}
			});
		this.live().filter(function(p) { return !p.doc; }).forEach(function(p) { out.push(_('The custom profile %s').format(p.label)); });
		return out;
	},

	removeAllDialog: function(btn) {
		const self = this, vals = this.ownerValues();
		if (!vals.length) {
			gpon.notify(true, _('No values are set here. The model\'s values apply.'));
			return;
		}
		gpon.dialog({ title: _('Remove every value set here'), opener: btn, body: [
			E('p', {}, [ _('These values are removed, and the model\'s values apply again once the changes are saved and applied:') ]),
			E('ul', { 'class': 'gpp-rm-list' }, vals.map(function(v) { return E('li', {}, [ v ]); })) ],
			actions: [ { label: _('Cancel'), cancel: true },
				{ label: _('Remove'), cls: 'cbi-button-remove important', fn: function(d) {
					self.dropCommon = true;
					self.profiles.forEach(function(p) { p.deleted = true; });
					if (/^u_/.test(self.persona))
						self.persona = 'auto';
					self.doc = null;
					d.close();
					self.renderAll();
					self.changed();
					gpon.announce(_('All values set here have been cleared from the page. Select Save & Apply to make the changes take effect.'));
				} } ] });
	},

	modelSection: function() {
		this.modelBox = E('div', {});
		this.drawModel();
		return ppg.section({ id: 'model', icon: 'plate', title: _('Model'), body: [ this.modelBox ] });
	},

	libDevice: function(name) {
		return (this.lib && Array.isArray(this.lib.devices)) ? this.lib.devices.filter(function(d) { return d && d.name === name; })[0] || null : null;
	},

	baseText: function(base) {
		if (!base || base === 'auto')
			return _('the detected model');
		if (base === 'generic')
			return _('a generic ONT of the serial number\'s maker');
		const d = this.libDevice(base);
		const sp = d ? ppmod.spOf(d) : null;
		return (d ? String(d.label || d.name) : String(base)) + (sp ? ' (' + sp + ')' : '');
	},

	drawModel: function() {
		const self = this;
		if (!this.modelBox)
			return;
		const pe = this.now, kids = [];
		const ld = (pe && pe.name) ? this.libDevice(pe.name) : null;
		const fid = (pe && pe.fidelity && typeof pe.fidelity === 'object') ? pe.fidelity : ppfid.of(ld);
		const mk = fid ? ppfid.mark(fid.g, fid.l) : '';
		kids.push(E('div', { 'class': 'gpp-model-name' }, [ pe ? modelLabel(pe) + mk : _('Not known: the GPON service is not running.') ]));
		const b = (pe && pe.base) || {};
		if (b.profile && b.profile.name)
			kids.push(E('p', { 'class': 'gpp-line' }, [ _('The custom profile %s, on %s.').format(str(b.profile.label || b.profile.name), this.baseText(b.profile.base)) ]));
		else if (b.by === 'identity' && pe && pe.name)
			kids.push(E('p', { 'class': 'gpp-line' }, [ _('Detected from the Vendor ID and Equipment ID.') ]));
		else if (b.by === 'owner')
			kids.push(E('p', { 'class': 'gpp-line' }, [ _('Chosen on this module.') ]));
		const fam = (pe && pe.family && typeof pe.family === 'object') ? pe.family : null;
		if (fam && (fam.label || fam.name))
			kids.push(E('p', { 'class': 'gpp-line', 'data-family': String(fam.name || '') }, [ (fam.by === 'serial')
				? _('Family: %s, from the serial number\'s maker code %s.').format(String(fam.label || fam.name), str(pe.serial_maker_code) || '?')
				: _('Family: %s.').format(String(fam.label || fam.name)) ]));
		if (pe && pe.name) {
			const ins = b.instances || null;
			if (ins && ins.source === 'module')
				kids.push(E('p', { 'class': 'gpp-line gpp-help', 'data-instances': ins.held ? 'held' : str(ins.known) }, [ ins.held
					? _('Instances: the model\'s are held back; the module presents its own.')
					: _('Instances: none known for this model; the module presents its own.') ]));
			kids.push(ppfid.statement(fid) || '');
		}
		if (this.trial)
			kids.push(E('p', { 'class': 'gpp-line gpa-muted' }, [ _('On trial — it is kept if the line stays up, else undone.') ]));
		kids.push(E('p', { 'class': 'gpp-line' }, [ E('a', { 'href': L.url('admin/gpon/config_onu') + '#ident', 'data-link': 'chooser' }, [
			_('Change the model on ONU Configuration ›') ]) ]));
		/* "Help improve this model": its asks (profile_library's fidelity_asks) and the report form's two model kinds, in a dialog
		 * (pp_report); the "How to" pages need the project's repository (gh_status), read once */
		if (fid && pe.name) {
			const dev = String(pe.name), label = modelLabel(pe);
			kids.push(ppfid.help(fid, this.lib && this.lib.fidelity_asks, { repo: this.ghRepo || null,
				onReport: function(kind, btn) { ppr.open({ kind: kind, device: dev, label: label, opener: btn }); } }) || '');
			if (this.ghRepo === undefined) {
				this.ghRepo = null;
				ppr.repo().then(function(r) { if (r) { self.ghRepo = r; self.drawModel(); } });
			}
		}
		ppt.content(this.modelBox, kids);
	},

	/* the tables' group `id` (its title and lead), or {} without the tables */
	group: function(id) {
		return ((this.tables && this.tables.groups) || []).filter(function(g) { return g.id === id; })[0] || {};
	},

	customSection: function() {
		const self = this, g = this.group('profiles');
		this.profBox = E('div', {});
		const add = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-add gpa-btn', 'data-act': 'create' }, [ gpon.icon('plus', 16), _('Create a custom profile') ]);
		add.addEventListener('click', function() { self.createDialog(add); });
		this.drawProfiles();
		return ppg.section({ id: 'custom', icon: 'sliders', title: g.title || '', lead: g.lead || '', actions: [ add ], body: [ this.profBox ] });
	},

	drawProfiles: function() {
		const self = this;
		if (!this.profBox)
			return;
		const live = this.live();
		if (!live.length) {
			ppt.content(this.profBox, [ E('p', { 'class': 'ppg-empty' }, [ _('None yet: the module answers with the model\'s values.') ]), this.docNode() ]);
			return;
		}
		ppt.content(this.profBox, [ E('ul', { 'class': 'gpp-profs' }, live.map(function(p) {
			const inUse = (self.persona === p.name);
			const btn = function(label, act, fn, cls) {
				return E('button', { 'type': 'button', 'class': 'btn cbi-button ' + (cls || 'cbi-button-neutral'), 'data-act': act, 'click': fn }, [ label ]);
			};
			const acts = [ inUse ? btn(_('Return to automatic selection'), 'stop', function() { self.persona = 'auto'; self.changed(); })
				: btn(_('Use this profile'), 'use', function() { self.persona = p.name; self.changed(); }, 'cbi-button-action'),
				(self.doc && self.doc.from === p.name) ? btn(_('Close the editor'), 'close', function() { self.doc = null; self.docSeq = (self.docSeq || 0) + 1; self.drawProfiles(); self.drawAside(); self.drawRows(); })
					: btn(_('Edit'), 'edit', function() { self.openDoc({ from: p.name, label: p.label }); }),
				btn(_('Delete this profile'), 'delete', function(ev) { self.deleteDialog(p, ev.currentTarget); }, 'cbi-button-remove') ];
			const meta = [ E('strong', {}, [ p.label ]), ' ', E('span', { 'class': 'gpp-help' }, [ _('on %s').format(self.baseText(p.base)) ]),
				inUse ? E('span', { 'class': 'ppg-tag' }, [ _('in use') ]) : '' ];
			const kids = [ E('div', {}, meta) ].concat(acts);
			return E('li', { 'data-profile': p.name, 'data-editing': (self.doc && self.doc.from === p.name) ? '1' : null, 'data-in-use': inUse ? '1' : null }, kids);
		})), this.docNode() ]);
	},

	openDoc: function(o) {
		const self = this, seq = (this.docSeq = (this.docSeq || 0) + 1);
		this.doc = { from: o.from, label: o.label || '', create: !!o.create, loading: true, error: null };
		this.drawProfiles();
		this.drawRows();
		const schema = this.schemaAns ? Promise.resolve(this.schemaAns) : schemaGet();
		const get = o.from ? L.resolveDefault(callProfileDocGet(o.from), null) : Promise.resolve(null);
		return Promise.all([ schema, get ]).then(function(r) {
			if (seq !== self.docSeq || !self.doc)
				return;
			const sc = r[0], d = r[1];
			if (sc && sc.ok === true)
				self.schemaAns = sc;
			if (!sc || sc.ok !== true || !d || d.ok !== true || !d.doc) {
				self.doc.loading = false;
				self.doc.error = (!sc || sc.ok !== true) ? ((sc && sc.error) || _('The editor\'s schema cannot be read.'))
					: ((d && d.error) || _('The profile cannot be read as a document.'));
				return self.drawProfiles();
			}
			const doc = d.doc, bn = (doc.based_on && doc.based_on.name) || (d.origin === 'library' ? String(d.name || '') : '');
			if (o.create && doc.device)
				doc.device.label = self.doc.label;
			const base = (bn && bn !== d.name) ? L.resolveDefault(callProfileDocGet(bn), null) : Promise.resolve(d.origin === 'library' ? d : null);
			return base.then(function(b) {
				if (seq !== self.docSeq || !self.doc)
					return;
				const taken = function(n) { return ((self.lib && self.lib.devices) || []).some(function(x) { return x && x.name === n; }); };
				self.doc.loading = false;
				self.doc.origin = d.origin;
				self.doc.saveAs = (d.origin === 'imported') ? d.name : docName(o.create ? self.doc.label : o.from, taken);
				const base = (b && b.ok === true) ? b.doc : null;
				/* ONE document: the studio holds it; the editor below the fold shows the same and hands its changes back */
				self.doc.ed = ppd.editor({ schema: sc.schema, layouts: sc.layouts || {}, doc: doc, base: base, root: 'model', onChange: function() {
					if (self.doc && self.doc.st) self.doc.st.reset(self.doc.ed.value()); } });
				self.doc.st = ppd.studio({ schema: sc.schema, layouts: sc.layouts || {}, doc: doc, base: base,
					check: function(d2) {
						if (d2.device) d2.device.label = self.doc.label;
						return L.resolveDefault(callProfileDocPut(self.doc.saveAs, d2, true), null).then(function(r) {
							return { ok: !!(r && r.verdict && r.verdict.ok === true), rows: (r && r.verdict && r.verdict.rows) || [], error: r && r.error };
						});
					},
					onChange: function() { if (self.doc && self.doc.ed) self.doc.ed.reset(self.doc.st.value()); ppt.content(self.doc.say, ''); },
					onLine: function() { const s2 = document.getElementById('ppg-line'); if (s2) ppt.reveal(s2, { behavior: ppt.reducedMotion() ? 'auto' : 'smooth', block: 'start' }); },
					/* the search's "Show it": the statement of an entity the original does not have, below the fold, its class filled */
					showEntity: function(cls) {
						const f = document.querySelector('.gpp-doc .gpp-fold-all'), g = f && f.querySelector('details[data-group="model"]');
						if (f) f.open = true;
						if (g) g.open = true;
						const card = self.doc && self.doc.ed ? self.doc.ed.showEntity(cls) : null;
						if (card) ppt.reveal(card, { behavior: ppt.reducedMotion() ? 'auto' : 'smooth', block: 'center' });
					},
					/* door 1: what the module presents (the model in force), whether the edited profile is that model, the identity
					 * coordinates of this unit, its use, the sealed path, the strip */
					mes: function() {
						return L.resolveDefault(callMibGet(false, 'json'), null).then(function(r) {
							let m = null;
							try { m = (r && typeof r.doc === 'string') ? JSON.parse(r.doc) : null; } catch (e) {}
							return (m && m.mib && Array.isArray(m.mib.mes)) ? m.mib.mes : null;
						});
					},
					modelName: modelLabel(self.now),
					inForce: !!(self.now && self.now.name && ((doc.based_on && doc.based_on.name) || d.name) === self.now.name),
					useProfile: function() { self.persona = self.doc.from; self.changed();
						gpon.announce(_('This profile is chosen: Save & Apply makes it the one in use.')); },
					identity: self.identityKinds(),
					useIdentity: function(list) { self.useIdentity(list); },
					onSealed: function(f) { ppr.open({ kind: 'model_data', device: (self.now && self.now.name) || null, label: self.doc.label, file: f }); },
					strip: function(f) { self.doc.file = f; return self.stripNode(); },
					fold: null,
					actions: self.docActions() });
				self.drawProfiles();
				self.drawAside();
			});
		});
	},

	/* the editor's node under the profile list (nothing while no profile is edited) */
	docNode: function() {
		const self = this, d = this.doc;
		if (!d)
			return '';
		if (d.loading)
			return E('div', { 'class': 'gpp-doc', 'data-doc': 'loading' }, [ E('p', { 'class': 'spinning' }, [ _('Reading the profile…') ]) ]);
		if (d.error)
			return E('div', { 'class': 'gpp-doc', 'data-doc': 'error' }, [ gpon.notice('warn', E('p', {}, [ String(d.error) ])) ]);
		d.say = d.say || E('div', { 'aria-live': 'polite' });
		const label = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'id': 'gpp-doc-label', 'maxlength': '64', 'value': d.label });
		label.addEventListener('input', function() { d.label = label.value; });
		const check = E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'doc-check', 'click': function() { return self.saveDoc(true); } }, [ _('Check') ]);
		const unit = this.unitGroup();
		const model = E('details', { 'class': 'gpp-grp', 'data-group': 'model' }, [
			E('summary', {}, [ _('What the model states') ]),
			E('p', { 'class': 'gpp-help' }, [ _('The model\'s own statements are greyed: override one to change it, set one aside to remove it, or add a statement.') ]),
			d.ed.node ]);
		/* below the fold, for those who want it: this unit's identity, and every statement of the model */
		const fold = E('details', { 'class': 'gpp-fold-all', 'data-fold': 'all' }, [ E('summary', {}, [ _('Everything else: this unit\'s identity, tables, answers, every statement') ]),
			unit, model, E('div', { 'class': 'gpp-acts' }, [ check ]) ]);
		return E('div', { 'class': 'gpp-doc', 'data-doc': d.saveAs }, [
			E('h4', {}, [ d.create ? _('New profile') : _('Editing %s').format(d.label || d.from) ]),
			E('div', { 'class': 'gpp-row' }, [ E('label', { 'for': 'gpp-doc-label' }, [ _('Name') ]), label ]),
			d.st.node, fold, d.say ]);
	},

	/* the card's buttons: Try it first (saved, then the bounded trial of it), Save (the loader judges it, then it is installed) */
	docActions: function() {
		const self = this;
		return [ E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'doc-try', 'title': _('Saves the profile, then tries it on the line; if the line drops, the module undoes the changes'),
			'click': function(ev) { const b = ev.currentTarget; return self.saveDoc(false).then(function(ok) { if (ok && self.doc) { self.persona = self.doc.saveAs; self.tryFirst(b); } }); } }, [ _('Try it first') ]),
			E('button', { 'type': 'button', 'class': 'btn cbi-button-action important', 'data-act': 'doc-save', 'title': _('The module checks it, then keeps it; you can still undo each change'),
			'click': function() { return self.saveDoc(false); } }, [ _('Save the profile') ]) ];
	},

	/* door 1's identity: the identity cells (key_forms' tables: coordinate, where it is kept) and the unit's own card kinds (the form
	 * of gpon.onu.unit_cell) */
	identityKinds: function() {
		const t = this.tables || {};
		const cells = (t.cells || []).filter(function(c) { return c && c.cell; }).map(function(c) {
			return { coord: String(c.cell), store: c.store || (c.place && c.place.store) || null, home: c.home || (c.place && c.place.uci) || null };
		});
		const spec = String((this.forms && this.forms['gpon.onu.unit_cell']) || '');
		const kinds = spec.split(':').slice(2).join(':').split(';').map(function(x) { return x.split('=')[0]; }).filter(function(x) { return /^[0-9]+\.[0-9]+$/.test(x); });
		return { cells: cells, kinds: kinds };
	},

	/* "Use them": the original's identity as this unit's — a cell kept on the unit into its option (gpon.onu.*), a card value into
	 * gpon.onu.unit_cell; staged, the footer saves */
	useIdentity: function(list) {
		const self = this;
		this.identity = this.identity || {};
		list.forEach(function(d) {
			if (d.cell && d.cell.store === 'unit' && /^gpon\.onu\./.test(String(d.cell.home || '')))
				self.identity[String(d.cell.home).split('.')[2]] = d.text;
			else if (!d.cell) {
				const c = String(d.coord).split('.'), item = c[0] + '.' + d.inst + '.' + c[c.length - 1] + '=' + d.text;
				self.unitCells = self.unitCells.filter(function(x) { return x.split('=')[0] !== item.split('=')[0]; }).concat([ item ]);
			}
		});
		this.changed();
	},

	/* the strip, the same for everyone: Try it on the line -> its verdict -> Keep this profile -> Send this improvement to the project */
	stripNode: function() {
		const self = this, d = this.doc, t = this.trial, v = t && t.op ? String(t.op.verdict || 'pending') : null;
		const kept = !!(d && d.kept);
		const verdict = !t ? (kept ? _('Kept.') : _('Not tried yet.'))
			: /^(better|kept|held|ok|same)$/.test(v) ? _('The line stayed up and the internet was delivered.')
			: (v === 'worse') ? _('The line deteriorated. The module undid the changes automatically.')
			: _('Trial in progress. If the line drops, the module undoes the changes automatically.');
		const step = function(n, on, label, kids) {
			return E('li', { 'class': 'gpp-step' + (on ? ' gpp-step-on' : ''), 'data-step': String(n) }, [ E('strong', {}, [ label ]) ].concat(kids));
		};
		const tryB = E('button', { 'type': 'button', 'class': 'btn cbi-button-action', 'data-act': 'strip-try', 'title': _('Saves this profile, then tries it; you can undo it'),
			'click': function(ev) { const b = ev.currentTarget; return self.saveDoc(false).then(function(ok) { if (ok && self.doc) { self.persona = self.doc.saveAs; self.tryFirst(b); } }); } }, [ _('Try it on the line') ]);
		const keepB = E('button', { 'type': 'button', 'class': 'btn cbi-button-positive', 'data-act': 'strip-keep', 'disabled': t ? null : '',
			'title': _('Ends the trial and keeps the profile'), 'click': function() {
				return L.resolveDefault(gpon.callTrialConfirm(t.id), null).then(function(r) { if (r && r.ok !== false) { d.kept = true; self.reload(); } else gpon.notify(false, _('Not kept: %s').format(String((r && r.error) || _('no answer')))); });
			} }, [ _('Keep this profile') ]);
		const sendB = E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-act': 'strip-send', 'disabled': (t || kept) ? null : '',
			'title': _('Opens the report form with this file; nothing is sent before you agree'), 'click': function(ev) {
				ppr.open({ kind: 'model_data', device: (self.now && self.now.name) || null, label: d.label, file: d.file, opener: ev.currentTarget }); } }, [ _('Open the report') ]);
		return E('ol', { 'class': 'gpp-strip', 'data-strip': t ? (kept ? 'kept' : 'tried') : (kept ? 'kept' : 'start') }, [
			step(1, !t && !kept, _('Try it on the line'), [ E('p', { 'class': 'gpp-help' }, [ _('The module tests the profile. If the line drops, it undoes the changes automatically.') ]), tryB ]),
			step(2, !!t, _('Trial result'), [ E('p', { 'data-verdict': '' }, [ verdict ]) ]),
			step(3, !!t, _('Keep this profile'), [ keepB ]),
			step(4, kept, _('Send this improvement to the project'), [ sendB ]) ]);
	},

	/* "This unit's identity": the identity rows whose home is the unit (ONU Configuration's), and the unit's own card values
	 * (gpon.onu.unit_cell: its kinds from the option's own form — key_forms — on the cards the document's rows show) */
	unitGroup: function() {
		const self = this;
		const rows = this.rows().filter(function(c) { return c.place && c.place.store === 'unit'; });
		const spec = String((this.forms && this.forms['gpon.onu.unit_cell']) || '');
		const kf = spec.split(':'), kinds = kf.slice(2).join(':').split(';').map(function(x) {
			const i = x.indexOf('=');
			return (i > 0) ? { coord: x.slice(0, i), form: x.slice(i + 1) } : null;
		}).filter(Boolean);
		const list = E('ul', { 'class': 'gpp-units' });
		const draw = function() {
			ppt.content(list, self.unitCells.map(function(item, i) {
				const eq = item.indexOf('='), coord = (eq > 0) ? item.slice(0, eq) : item, val = (eq > 0) ? item.slice(eq + 1) : '';
				return E('li', { 'data-unit-cell': coord }, [ E('code', {}, [ coord ]), ' ', E('span', {}, [ val ]),
					E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-remove', 'click': function() {
						self.unitCells.splice(i, 1); draw(); self.changed(); } }, [ _('Remove') ]) ]);
			}));
		};
		draw();
		const ed = this.doc && this.doc.ed, doc = ed ? ed.value() : null;
		const cards = function(coord) {
			const cls = +String(coord).split('.')[0];
			return ppd.instancesOf((self.schemaAns || {}).schema, doc, cls);
		};
		const kSel = E('select', { 'class': 'cbi-input-select', 'data-unit': 'kind' }, kinds.map(function(k) {
			const lo = ((self.schemaAns || {}).layouts || {})[k.coord.split('.')[0]], a = lo && (lo.attrs || []).filter(function(x) { return +x.n === +k.coord.split('.')[1]; })[0];
			return E('option', { 'value': k.coord }, [ k.coord + (a ? ' ' + String(a.name || '') : '') + (lo ? ' (' + String(lo.name || '') + ')' : '') ]);
		}));
		const iSel = E('select', { 'class': 'cbi-input-select', 'data-unit': 'instance' });
		const fill = function() { ppt.content(iSel, cards(kSel.value).map(function(n) { return E('option', { 'value': String(n) }, [ String(n) ]); })); };
		kSel.addEventListener('change', fill);
		fill();
		const val = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'data-unit': 'value', 'placeholder': _('the value, as the unit holds it') });
		const err = E('div', { 'class': 'gpp-err', 'aria-live': 'polite' });
		const add = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-add', 'data-act': 'unit-add', 'click': function() {
			if (!kSel.value || iSel.value === '' || val.value === '')
				return ppt.content(err, _('Choose the kind and the card, and type the value.'));
			const c = kSel.value.split('.'), item = c[0] + '.' + iSel.value + '.' + c[1] + '=' + val.value;
			const r = gpon.vKey('gpon.onu.unit_cell')(null, self.unitCells.concat([ item ]));
			if (r !== true)
				return ppt.content(err, String(r));
			ppt.content(err, '');
			self.unitCells.push(item);
			val.value = '';
			draw();
			self.changed();
		} }, [ _('Add a card value') ]);
		return E('details', { 'class': 'gpp-grp', 'data-group': 'unit', 'open': this.unitCells.length ? '' : null }, [
			E('summary', {}, [ _('This unit\'s identity') ]),
			E('p', { 'class': 'gpp-help' }, [ _('These stay on this module: a downloaded profile never carries them.') ]),
			rows.length ? E('ul', { 'class': 'gpp-units' }, rows.map(function(c) {
				const v = c.in_force && c.in_force.value != null ? String(c.in_force.value) : '';
				return E('li', { 'data-cell': c.id }, [ E('span', {}, [ String(c.name || c.id) ]), ' ', E('code', {}, [ v !== '' ? v : _('(empty)') ]) ]);
			})) : '',
			rows.length ? E('p', { 'class': 'gpp-line' }, [ E('a', { 'href': onuLink().href }, [ onuLink().text ]) ]) : '',
			kinds.length ? E('h5', {}, [ _('The unit\'s own card values') ]) : '', list,
			kinds.length ? E('div', { 'class': 'gpp-row' }, [ kSel, iSel, val, add ]) : '', err ]);
	},

	/* Check / Save: the loader judges the edited document (dry run); refused, its sentence at the row it names and nothing installed;
	 * taken and not a dry run, it is installed under its x_ name */
	saveDoc: function(dryOnly) {
		const self = this, d = this.doc;
		if (!d || !d.ed)
			return Promise.resolve(false);
		const doc = d.st.value();
		if (doc.device)
			doc.device.label = d.label;
		ppt.content(d.say, E('p', { 'class': 'spinning' }, [ _('The module is checking the profile…') ]));
		return L.resolveDefault(callProfileDocPut(d.saveAs, doc, true), null).then(function(r) {
			if (!r || !r.verdict || r.verdict.ok !== true) {
				const rows = (r && r.verdict && Array.isArray(r.verdict.rows) && r.verdict.rows.length) ? r.verdict.rows
					: [ { path: '', sentence: (r && r.error) || _('no answer') } ];
				d.ed.verdict(rows);
				ppt.content(d.say, gpon.notice('err', E('p', {}, [ _('The module refuses the profile: nothing is saved. Its reason is shown at the statement.') ])));
				return false;
			}
			d.ed.clear();
			if (dryOnly) {
				ppt.content(d.say, gpon.notice('ok', E('p', {}, [ _('The profile passed the module\'s checks.') ])));
				return true;
			}
			return L.resolveDefault(callProfileDocPut(d.saveAs, doc, false), null).then(function(s) {
				if (!s || s.ok !== true || s.installed !== true) {
					d.ed.verdict((s && s.verdict && s.verdict.rows) || [ { path: '', sentence: (s && s.error) || _('no answer') } ]);
					ppt.content(d.say, gpon.notice('err', E('p', {}, [ _('The profile was not saved: %s').format((s && s.error) || _('no answer')) ])));
					return false;
				}
				/* a u_NAME section is replaced by its document: the section deleted, the document in use where the section was (both
				 * staged: the footer's Save & Apply) */
				if (d.from && /^u_/.test(d.from)) {
					if (self.persona === d.from)
						self.persona = d.saveAs;
					const sec = self.profile(d.from);
					if (sec)
						sec.deleted = true;
				}
				d.from = d.saveAs;
				d.origin = 'imported';
				d.create = false;
				ppmod.forget();
				ppmod.library(self.now).then(function(lib) { if (lib && Array.isArray(lib.devices)) { self.lib = lib; self.drawModel(); } });
				ppt.content(d.say, gpon.notice('ok', E('p', {}, [ _('Saved as %s.').format(d.saveAs) ])));
				self.changed();
				return true;
			});
		});
	},

	baseChoices: function(cur) {
		const out = [ [ 'auto', _('Follow the detected model') ] ];
		((this.lib && Array.isArray(this.lib.devices)) ? this.lib.devices : []).forEach(function(d) {
			if (d && d.name)
				out.push([ String(d.name), String(d.label || d.name) + (ppmod.spOf(d) ? ' (' + ppmod.spOf(d) + ')' : '') ]);
		});
		if (cur && !out.some(function(x) { return x[0] === cur; }))
			out.push([ cur, cur ]);
		return out;
	},

	createDialog: function(btn) {
		const self = this;
		const input = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'maxlength': '64', 'id': 'gpp-new-label', 'placeholder': _('e.g. FGW6 at home') });
		const base = E('select', { 'class': 'cbi-input-select', 'id': 'gpp-new-base' }, this.baseChoices('auto').map(function(c) {
			return E('option', { 'value': c[0] }, [ c[1] ]); }));
		const err = E('div', { 'class': 'gpp-err', 'aria-live': 'polite' });
		const check = function() {
			const r = (input.value === '') ? _('Type a name.') : gpon.vKey('gpon.@profile.label')(null, input.value);
			ppt.content(err, (r === true) ? [] : [ String(r) ]);
			return r === true;
		};
		input.addEventListener('input', check);
		gpon.dialog({ title: _('Create a custom profile'), focus: input, opener: btn, body: [
			E('p', {}, [ _('The profile starts with the model\'s values; each value set in it replaces the model\'s.') ]),
			E('div', { 'class': 'gpp-dlg-f' }, [ E('label', { 'for': 'gpp-new-label' }, [ _('Name') ]), input, err ]),
			E('div', { 'class': 'gpp-dlg-f' }, [ E('label', { 'for': 'gpp-new-base' }, [ _('Base') ]), base ]) ],
			actions: [ { label: _('Cancel'), cancel: true },
				{ label: _('Create'), cls: 'cbi-button-action important', fn: function(d) {
					if (!check())
						return;
					d.close();
					self.openDoc({ from: (base.value === 'auto') ? ((self.now && self.now.name) || null) : base.value, label: input.value, create: true });
				} } ] });
	},

	deleteDialog: function(p, btn) {
		const self = this;
		gpon.dialog({ title: _('Delete this profile'), opener: btn, body: [
			E('p', {}, [ _('The custom profile %s is deleted with everything it changes.').format(p.label) ]),
			(self.persona === p.name) ? E('p', {}, [ _('This profile is in use. If you delete it, the module will use the detected model.') ]) : '' ],
			actions: [ { label: _('Cancel'), cancel: true },
				{ label: _('Delete'), cls: 'cbi-button-remove important', fn: function(d) {
					if (self.doc && self.doc.from === p.name)
						self.doc = null;
					if (p.doc) {   /* (an installed document: the module removes it now, and refuses one a setting names) */
						return L.resolveDefault(gpon.callProfileRemove(p.name), null).then(function(r) {
							d.close();
							if (r && r.ok === true) {
								ppmod.forget();
								return ppmod.library(self.now).then(function(lib) { if (lib && Array.isArray(lib.devices)) self.lib = lib; self.renderAll(); self.changed();
									gpon.announce(_('Deleted: %s').format(p.label)); });
							}
							gpon.notify(false, String(self.removeRefusal(r)));
						});
					}
					p.deleted = true;
					if (self.persona === p.name)
						self.persona = 'auto';
					d.close();
					self.renderAll();
					self.changed();
					gpon.announce(_('Deleted: %s').format(p.label));
				} } ] });
	},

	/* ---------------------------------------------------------------- from this line (omcid's suggestions: answer rows) */
	lineSection: function() {
		this.lineBox = E('div', {});
		return ppg.section({ id: 'line', icon: 'talk', title: _('From this line'),
			lead: _('The module did not carry out these OLT requests. If the operator\'s ONT answers a request differently, add that answer to the custom profile.'),
			body: [ this.lineBox ] });
	},

	sugSource: function(s) {
		const pe = this.pe();
		const who = (pe && pe.name) ? modelLabel(pe) : _('The model');
		return _('%s answers %s.').format(who, resultWord(s.result));
	},

	drawLine: function() {
		const self = this;
		if (!this.lineBox)
			return;
		if (this.mode === 'down') {
			ppt.content(this.lineBox, [ E('p', { 'class': 'ppg-empty' }, [ _('The module\'s GPON service is not running: the requests are shown once it runs.') ]) ]);
			return;
		}
		if (this.mode !== 'ok' || !this.preview) {
			ppt.content(this.lineBox, [ E('p', { 'class': 'ppg-empty' }, [ _('Not checked yet') ]) ]);
			return;
		}
		const sg = Array.isArray(this.preview.suggest) ? this.preview.suggest : [];
		const more = +this.preview.suggest_more || 0;
		const conn = E('a', { 'href': L.url('admin/gpon/connection') }, [ _('All requests: Connection ›') ]);
		if (!sg.length) {
			ppt.content(this.lineBox, [ E('p', { 'class': 'ppg-empty' }, [ _('Nothing to answer: every request of the OLT was carried out or is answered by the profile.') ]),
				E('p', {}, [ conn ]) ]);
			return;
		}
		const items = sg.map(function(s) {
			const cls = +s['class'];
			const name = s.name ? '%s (%d)'.format(s.name, cls) : _('item %d').format(cls);
			const what = [ actionWord(s.action) ].concat(s.inst != null ? [ _('instance %d').format(+s.inst) ] : []).join(' · ');
			const how = (s.answer === 'refused') ? _('refused') : _('reported success without applying the request');
			const after = [];
			if (+s.reset > 0) after.push(N_(+s.reset, 'the OLT then reset the MIB once', 'the OLT then reset the MIB %d times').format(+s.reset));
			if (+s.retried > 0) after.push(N_(+s.retried, 'the OLT requested it again once', 'the OLT requested it again %d times').format(+s.retried));
			const line1 = E('p', {}, [ E('strong', {}, [ name ]), ' · ', what ]);
			const line2 = E('p', { 'class': 'gpa-small' }, [ N_(+s.n || 1, '%s, once', '%s, %d times').format(how, +s.n || 1) + (after.length ? '; ' + after.join('; ') : '') + '.' ]);
			const line3 = (s.evidence != null) ? E('p', { 'class': 'gpa-small' }, [ self.sugSource(s), s.not_in_force ? ' ' + _('Not in force: %s.').format(String(s.not_in_force)) : '' ])
				: E('p', { 'class': 'gpa-small gpa-muted' }, [ _('No record says how the operator\'s ONT answers it: choose the answer when its block opens.') ]);
			/* one click: the answer the record gives; none: the result is asked first (the schema's words) */
			const known = (s.evidence != null && s.result != null);
			const res = known ? null : E('select', { 'class': 'cbi-input-select', 'data-answer': 'result', 'aria-label': _('The answer') },
				[ E('option', { 'value': '' }, [ _('Choose the answer') ]) ].concat(Object.keys(self.words().results || {}).map(function(k) {
					return E('option', { 'value': k }, [ k + ': ' + _(self.words().results[k]) ]); })));
			const add = E('div', { 'class': 'gpp-acts' }, [ res || '', E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-add gpa-btn', 'data-act': 'answer',
				'title': _('Adds this answer to the profile; Undo is in the list of changes'), 'click': function() {
					if (res && res.value === '') return res.focus();
					self.addFromSuggestion(s, known ? +s.result : +res.value); } }, [ gpon.icon('plus', 16), _('Add this answer') ]) ]);
			return E('li', { 'data-row': str(s.row) }, [ E('div', {}, [ line1, line2, line3 ]), add ]);
		});
		ppt.content(this.lineBox, [ E('ul', { 'class': 'gpp-sug' }, items),
			E('p', {}, [ more ? N_(more, '%d more request.', '%d more requests.').format(more) + ' ' : '', conn ]) ]);
	},

	addFromSuggestion: function(s, result) {
		const self = this;
		const go = function() { if (self.doc && self.doc.st) { self.doc.st.addAnswer(s, result); gpon.announce(_('The answer is in the list of changes: try it or save it.')); } };
		if (this.doc && this.doc.st)
			return Promise.resolve(go());
		const cur = this.live().filter(function(p) { return p.name === self.persona; })[0];
		return this.openDoc(cur ? { from: cur.name, label: cur.label } : { from: (this.now && this.now.name) || null, label: _('My profile'), create: true }).then(go);
	},

	/* the schema's words (OLT results, requests), once the editor's schema is read */
	words: function() { return ((this.schemaAns && this.schemaAns.schema) || {}).words || {}; },

	/* #add=answer:CLASS.ACTION[.INSTANCE] (the Connection page's ledger): an answer row in the custom profile being edited — or in
	 * the one in use, which is then opened for editing */
	fromHash: function() {
		const h = String(window.location.hash || '');
		/* #ppg-SECTION (a link to one section of this page): that section, once drawn */
		const sec = /^#(ppg-[a-z_]+)$/.exec(h);
		if (sec) {
			const el = document.getElementById(sec[1]);
			if (el)
				ppt.reveal(el, { block: 'start' });
			return;
		}
		const m = /^#add=answer:([0-9]{1,5})\.([a-z_]+)(?:\.([0-9]{1,5}))?$/.exec(h);
		if (!m || gpon.rowWords('answer').indexOf(m[2]) < 0 || +m[1] > 65535)
			return;
		const sg = (this.preview && Array.isArray(this.preview.suggest)) ? this.preview.suggest : [];
		const s = sg.filter(function(x) { return x && +x['class'] === +m[1] && x.action === m[2] && (m[3] == null || +x.inst === +m[3]); })[0];
		/* (the request's answer into the profile's document; with no record of the answer, the line's entry asks for it) */
		if (s && s.evidence != null && s.result != null)
			this.addFromSuggestion(s, +s.result);
		else {
			const el = document.getElementById('ppg-line');
			if (el) ppt.reveal(el, { block: 'start' });
		}
		try { history.replaceState(null, '', window.location.pathname + window.location.search); } catch (e) {}
	},

	shareSection: function() {
		const self = this;
		this.shareOut = E('div', { 'class': 'gpp-share-out', 'aria-live': 'polite' });
		const dl = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-action gpa-btn' }, [ gpon.icon('download', 16), _('Download…') ]);
		dl.addEventListener('click', function() { self.downloadDialog(dl); });
		const file = E('input', { 'type': 'file', 'accept': '.json,application/json', 'style': 'display:none' });
		file.addEventListener('change', function(ev) {
			const f = ev.target.files && ev.target.files[0];
			if (!f)
				return;
			/* uhttpd takes at most 64 KiB in one request (UH_UBUS_MAX_POST_SIZE) and the file travels JSON-escaped (+~20 %): past
			 * 48 KiB it would fail there with no word on why — a bound of the browser's path, not of a profile (the module's own
			 * bound is `omng profile import`'s, which takes a larger file on the module) */
			if (f.size > 49152) {
				ev.target.value = '';
				self.say('err', _('This file is too large to send from the browser (%d KB, at most 48 KB). Copy it to the module and run: omng profile import FILE').format(Math.ceil(f.size / 1024)));
				return;
			}
			const rd = new FileReader();
			rd.onload = function() { ev.target.value = ''; self.planDialog(String(rd.result || '')); };
			rd.readAsText(f);
		});
		const ul = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-action gpa-btn' }, [ gpon.icon('upload', 16), _('Upload a profile…') ]);
		ul.addEventListener('click', function() { file.click(); });
		return ppg.section({ id: 'share', icon: 'download', title: _('Share'), body: [
			E('div', { 'class': 'gpp-acts' }, [ dl, ul, file ]),
			E('p', { 'class': 'gpp-help' }, [ _('A downloaded identity never carries the serial number, passwords, LOID or addresses.') ]),
			this.shareOut ] });
	},

	say: function(kind, text, more) {
		ppt.content(this.shareOut, text ? gpon.notice(kind, [ E('p', {}, [ text ]) ].concat(more || [])) : '');
	},

	downloadDialog: function(btn) {
		const self = this;
		const op = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'id': 'gpp-dl-op', 'maxlength': '40', 'placeholder': _('e.g. MEO') });
		const co = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'id': 'gpp-dl-co', 'maxlength': '2', 'placeholder': _('e.g. PT') });
		const err = E('div', { 'class': 'gpp-err', 'aria-live': 'polite' });
		gpon.dialog({ title: _('Download this identity'), focus: op, opener: btn, body: [
			E('p', {}, [ _('The profile in force, as a file another module can upload. Both fields are optional: they help others find it.') ]),
			E('div', { 'class': 'gpp-dlg-f' }, [ E('label', { 'for': 'gpp-dl-op' }, [ _('Operator') ]), op ]),
			E('div', { 'class': 'gpp-dlg-f' }, [ E('label', { 'for': 'gpp-dl-co' }, [ _('Country (two capital letters)') ]), co ]), err ],
			actions: [ { label: _('Cancel'), cancel: true }, { label: _('Download'), icon: 'download', cls: 'cbi-button-action important', fn: function(d) {
				const o = op.value.trim(), c = co.value.trim().toUpperCase();
				if (o !== '' && !/^[A-Za-z0-9.,&()'\/+-]([A-Za-z0-9 .,&()'\/+-]{0,38}[A-Za-z0-9.,&()'\/+-])?$/.test(o)) {
					ppt.content(err, [ _('Operator: 1 to 40 letters, digits, blanks and . , - & ( ) \' / +') ]);
					return;
				}
				if (c !== '' && !/^[A-Z][A-Z]$/.test(c)) {
					ppt.content(err, [ _('Country: two capital letters.') ]);
					return;
				}
				d.busy(true);
				return self.exportIt(o || undefined, c || undefined).then(function() { d.close(); });
			} } ] });
	},

	/* THE SCAN'S ANSWERS in the page's words (omng profile, src/profile/pf_scan.c + profile.c: the export's own scan, and an upload's,
	 * which scans first). Its texts are fixed — the place a path, "the file" or "the name of a member in PATH" (a key is never
	 * named by its text); `why` this unit's own value (by its name), a shape, or "a text that cannot be read whole[: reason]";
	 * `advice` one of two — so each is read here by its text. A text this table does not know is shown as the module wrote it */
	valueWord: function(name) {
		const w = str(name);
		if (/LOID password/.test(w)) return _('LOID password', 'what an export holds');
		if (/PLOAM password/.test(w)) return _('PLOAM password', 'what an export holds');
		if (/LOID/.test(w)) return _('LOID', 'what an export holds');
		if (/factory serial/.test(w)) return _('factory serial number', 'what an export holds');
		if (/serial/i.test(w)) return _('serial number', 'what an export holds');
		if (/MAC/.test(w)) return _('MAC address', 'what an export holds');
		if (/address/i.test(w)) return _('IP address', 'what an export holds');
		return w;
	},

	/* refused { field, why, advice } -> one sentence and the advice */
	scanRefusal: function(r) {
		const f = str(r && r.field), w = str(r && r.why), a = str(r && r.advice);
		const key = /^the name of a member in (.+)$/.exec(f);
		const at = key ? ((key[1] === 'the file') ? _('the name of a member at the top of the file') : _('the name of a member in %s').format(key[1]))
			: (f === 'the file' || f === '') ? _('the file') : f;
		const own = /^this unit's own value: (.+)$/.exec(w), cut = /^a text that cannot be read whole(?:: (.+))?$/.exec(w);
		const UNREAD = {
			'it is nested more than 32 levels deep': _('Could not read all of %s. Nesting exceeds 32 levels.'),
			'its escapes are escaped again more than 32 times': _('Could not read all of %s. Escape sequences were re-escaped more than 32 times.'),
			'a template value with an escape the template loader does not know, or of 255 characters or more':
				_('Could not read all of %s. A MIB template value contains an unrecognised escape sequence or is at least 255 characters long.')
		};
		const s = own ? _('%s holds this module\'s own %s.').format(at, this.valueWord(own[1]))
			: cut ? (cut[1] == null ? _('Could not read all of %s.').format(at) : UNREAD[cut[1]] ? UNREAD[cut[1]].format(at)
				: _('Could not read all of %s (%s).').format(at, cut[1]))
			: /^what looks like a GPON serial number/.test(w) ? _('%s holds what looks like a GPON serial number.').format(at)
			: /^what looks like a MAC address/.test(w) ? _('%s holds what looks like a MAC address.').format(at)
			: /^a long run of encoded data/.test(w) ? _('%s holds a long run of encoded data.').format(at)
			: _('%s holds %s.').format(at, w);
		const ADVICE = {
			'change that value and try again': _('Change that value and try again.'),
			'change that value and try again; if you did not type that text, it is the model\'s own word, equal to that value, and this profile cannot be exported while the value is set':
				_('Change that value and try again. If you did not enter it, a built-in value of the model matches this unit\'s value: this profile cannot be exported while that value is set.')
		};
		return s + (a ? ' ' + (ADVICE[a] || a) : '');
	},

	/* the values the scan did not search for (not_scannable[] { value, why }): each one the owner must look for himself — never the
	 * vendor default's (nothing secret in it) */
	unsearched: function(list) {
		const self = this;
		const why = function(t) {
			return /^shorter than 6 characters/.test(t) ? _('shorter than 6 characters') : /^too many values/.test(t) ? _('too many values') : t;
		};
		return (Array.isArray(list) ? list : []).filter(function(x) { return x && !/vendor default/.test(str(x.why)); })
			.map(function(x) { return _('The file was not searched for this module\'s own %s (%s): check it before you share it.').format(self.valueWord(x.value), why(str(x.why))); });
	},

	/* why an upload was refused: the scan's refusal (scanRefusal), the loader's refusal of a file whose model's rows do not say which
	 * of them apply (omcid_library.c WHY_ROWS_ON_MISSING), else the module's own words */
	importWhy: function(r) {
		if (r && r.refused && r.refused.field)
			return this.scanRefusal(r.refused);
		const e = String((r && r.error) || _('no answer'));
		return /does not say which of its rows apply/.test(e)
			? _('the file does not say which rows of its model apply. Export the profile again on the module it came from.') : e;
	},

	exportIt: function(op, co) {
		const self = this;
		const slug = function(t) { return String(t || '').toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-+|-+$/g, '').slice(0, 40) || 'module'; };
		return L.resolveDefault(gpon.callProfileExport(op, co), null).then(function(r) {
			if (r && r.ok === true && typeof r.text === 'string') {
				let label = modelLabel(self.now);
				try { const d = JSON.parse(r.text); if (d && d.device && d.device.label) label = d.device.label; } catch (e) { /* the file as it is */ }
				gpon.saveFile('identity-' + slug(label) + '.json', r.text, 'application/json');
				const un = self.unsearched(r.not_scannable);
				if (un.length)
					self.say('warn', un[0], un.slice(1).map(function(t) { return E('p', {}, [ t ]); }));
				else
					self.say(null, null);
			}
			else if (r && r.refused && r.refused.field)
				self.say('warn', _('Not exported: %s').format(self.scanRefusal(r.refused)));
			else
				self.say('err', _('Not exported: %s').format(String((r && r.error) || _('no answer'))));
		});
	},

	planDialog: function(text) {
		const self = this;
		return L.resolveDefault(gpon.callProfileImportPlan(text), null).then(function(p) {
			if (!p || p.ok !== true) {
				self.say('err', _('Not imported: %s').format(self.importWhy(p)));
				return;
			}
			const kids = [ E('p', {}, [ E('strong', {}, [ _('Model:') ]), ' ', String(p.label || p.name || ''),
				p.base ? ' ' + _('(based on %s)').format(self.baseText(String(p.base))) : '' ]) ];
			/* the values set on this unit that replace the file's model (the plan's overrides[], gpon.overridesNote's count and rows) and
			 * the settings the module refuses — each by its option's name and the reason, never the refused text */
			const ov = gpon.overridesNote({ plan: Array.isArray(p.overrides) ? p.overrides : [] });
			if (ov)
				kids.push(ov);
			const bad = (Array.isArray(p.checks) ? p.checks : []).filter(function(c) { return c && c.ok === false; });
			if (bad.length)
				kids.push(E('h5', {}, [ _('Refused, not applied') ]), E('ul', { 'data-checks': 'refused' }, bad.map(function(c) {
					return E('li', { 'style': 'color:inherit' }, [ E('strong', {}, [ self.optionLabel(c.uci) ]), ': ', String(c.why || '') ]); })));
			kids.push(E('p', {}, [ _('On trial — it is kept if the line stays up, else undone.') ]));
			gpon.dialog({ title: _('Upload a profile'), body: kids,
				actions: [ { label: _('Cancel'), cancel: true },
					{ label: _('Try it'), cls: 'cbi-button-action important', fn: function(d) { d.busy(true); return self.importTry(text, d); } } ] });
		});
	},

	/* a refused removal in the page's words, from the applet's `named_by` (the settings naming the document: gpon.onu.persona, a
	 * custom profile's gpon.u_NAME.base); the applet's own sentence is the command line's */
	removeRefusal: function(r) {
		const by = (r && Array.isArray(r.named_by)) ? r.named_by.map(str) : [];
		if (by.indexOf('gpon.onu.persona') >= 0)
			return _('Not removed: it is the model in use.');
		const labels = by.map(function(k) { const m = /^gpon\.(u_[a-z0-9_]+)\.base$/.exec(k); return m ? str(uci.get('gpon', m[1], 'label') || m[1]) : null; })
			.filter(function(x) { return x; });
		if (labels.length)
			return N_(labels.length, 'Not removed: the custom profile %s is based on it.', 'Not removed: the custom profiles %s are based on it.').format(labels.join(', '));
		return _('Not removed: %s').format(String((r && r.error) || _('no answer')));
	},

	/* a setting's name as the pages show it: its row of the identity's tables (by its home option), else gpon.optionName, else the key */
	optionLabel: function(key) {
		const k = str(key), rows = (this.tables && this.tables.cells) || [];
		const r = rows.filter(function(c) { return c && c.home === k; })[0];
		return r ? String(r.name || k) : (gpon.optionName(k.split('.').slice(2).join('.')) || k);
	},

	importTry: function(text, dlg) {
		const self = this;
		return L.resolveDefault(gpon.callProfileImportTry(text), null).then(function(r) {
			dlg.close();
			if (r && r.ok === true)
				return self.reload().then(function() { self.say('info', _('On trial — it is kept if the line stays up, else undone.')); });
			if (r && r.code === 'pending')
				self.say('info', _('The trial is starting. Reload the page in a minute to see it.'));
			else if (r && r.code === 'no-trials')
				self.say('err', _('Trials are not available on this module.'));
			/* the journal's own refusals, by their code (profile.c journal_code passes it on): the pages' words, never the command
			 * line's (gpon.trialBusyText names the open trial from the journal: this reply carries no id) */
			else if (r && r.code === 'experiment-open')
				return gpon.trialBusyText(null).then(function(t) { self.say('err', t); });
			else if (r && r.code === 'attempt-limit')
				self.say('err', _('Not tried: the module re-registered too often recently. Try again later.'));
			else if (r && r.code === 'busy')
				self.say('err', _('Not tried: another change is being applied. Try again in a moment.'));
			else
				self.say('err', _('Not tried: %s').format(self.importWhy(r)));
		});
	},

	/* ---------------------------------------------------------------- what the OLT will see (the aside) */
	asideSection: function() {
		this.pvBox = E('div', { 'class': 'gpp-pv' });
		return ppg.section({ id: 'preview', icon: 'plate', title: _('What the OLT will see'), body: [ this.pvBox ] });
	},

	/* the rows whose value in force differs, now -> then */
	diffRows: function(a, b) {
		const rows = [ [ _('Model'), modelLabel(a), modelLabel(b) ] ];
		const was = {};
		((a && a.cells) || []).forEach(function(c) { was[c.id] = c; });
		((b && b.cells) || []).forEach(function(c) {
			const x = was[c.id] || {};
			const v0 = (x.in_force || {}).value, v1 = (c.in_force || {}).value;
			rows.push([ String(c.name || c.id), (v0 == null || v0 === '') ? null : String(v0), (v1 == null || v1 === '') ? null : String(v1) ]);
		});
		return rows;
	},

	drawAside: function() {
		const self = this;
		if (!this.pvBox)
			return;
		if (this.doc && this.doc.st)
			return ppt.content(this.pvBox, [ this.doc.st.card ]);
		const kids = [];
		const set = this.draftSet();
		const sum = E('p', { 'class': 'gpp-pv-sum', 'aria-live': 'polite' });
		kids.push(sum);
		let table = null;
		if (this.mode === 'down') {
			kids.push(gpon.notice('wait', [ E('p', {}, [ _('The module\'s GPON service is not running: the changes are checked when it starts.') ]) ]));
			sum.textContent = _('Not checked');
		}
		else if (this.mode === 'error')
			sum.textContent = _('Not checked: %s').format(str((this.preview && this.preview.error) || _('no answer')));
		else if (this.mode !== 'ok' || !this.preview)
			sum.textContent = _('Checking…');
		else {
			const rows = this.diffRows(this.now, this.then);
			const n = rows.filter(function(r) { return str(r[1]) !== str(r[2]); }).length;
			sum.textContent = n ? N_(n, '%d difference from what the OLT sees now.', '%d differences from what the OLT sees now.').format(n) : _('The OLT would see the same values as now.');
			table = ppg.kvDiff(rows.filter(function(r, i) { return i === 0 || str(r[1]) !== str(r[2]); }));
			const pl = this.preview.plan || {};
			if ((pl.reregister || []).length)
				kids.push(E('p', { 'class': 'gpp-plan' }, [ _('Save & Apply makes the module re-register with the OLT.') ]));
			else if ((pl.live || []).length)
				kids.push(E('p', { 'class': 'gpp-plan' }, [ _('Save & Apply applies the changes immediately.') ]));
			(pl.refused || []).forEach(function(r) { if (r && r.key) kids.push(E('p', { 'class': 'gpp-plan' }, [ _('Not applied: %s — %s').format(String(r.key), str(r.why)) ])); });
			(this.preview.checks || []).filter(function(c) { return c && c.ok === false; }).forEach(function(c) {
				kids.push(E('p', { 'class': 'gpp-plan' }, [ _('Refused: %s').format(str(c.why)) ]));
			});
		}
		const can = this.running && !this.trial && Object.keys(set).length > 0;
		const tb = E('button', { 'type': 'button', 'id': 'gpp-try-btn', 'class': 'btn cbi-button cbi-button-action gpa-btn', 'disabled': can ? null : '' },
			[ gpon.icon('flask', 16), _('Try it first') ]);
		tb.addEventListener('click', function() { self.tryFirst(tb); });
		const tryBox = E('div', { 'class': 'gpp-try' }, [ tb, E('p', { 'class': 'gpp-help' }, [ this.trial ? _('A trial is open: keep it or undo it first.')
			: !Object.keys(set).length ? _('Change a setting on this page before starting a trial.') : _('Kept if the line stays up, else undone. The page\'s changes are tried without saving them.') ]) ]);
		if (this.trial)
			tryBox.appendChild(gpon.trialBar(this.trial, { held: true, title: _('Changes on trial'), onDone: function() { return self.reload(); } }));
		kids.push(tryBox);
		if (table)
			kids.push(table);
		ppt.content(this.pvBox, kids);
	},

	tryFirst: function(btn) {
		const self = this, set = this.draftSet();
		if (!Object.keys(set).length)
			return;
		const body = E('div', {}, [ E('p', { 'class': 'spinning' }, [ _('Checking what the trial means…') ]) ]);
		let iu = null, ok = false;
		const dlg = gpon.dialog({ title: _('Try the changes first'), body: body, opener: btn,
			actions: [ { label: _('Cancel'), cancel: true },
				{ label: _('Try it'), icon: 'flask', cls: 'cbi-button-action important gpp-try-go', disabled: true, fn: function(dl) {
					if (!ok || (iu && !iu.checked)) return;
					dl.busy(true);
					return L.resolveDefault(gpon.callProfileTry(set, false, (iu && iu.checked) ? true : undefined), null).then(function(r) {
						dl.close();
						if (r && r.ok === true && r.code === 'unchanged')
							gpon.notify(true, _('Nothing to try: the settings already hold these values.'));
						else if (r && r.ok === true)
							return self.reload();
						else if (r && r.code === 'pending')
							gpon.notify(true, _('The trial is starting. Reload the page in a minute to see it.'));
						else if (r && r.code === 'experiment-open')
							return gpon.trialBusyText(r.experiment).then(function(t) { gpon.notify(false, t); });
						else
							gpon.notify(false, _('Not tried: %s').format(String((r && r.error) || _('no answer'))));
					});
				} } ] });
		const go = function() { return dlg.node ? dlg.node.querySelector('.gpp-try-go') : null; };
		L.resolveDefault(gpon.callProfileTry(set, true, undefined), null).then(function(r) {
			const kids = [];
			if (!r || r.ok !== true) {
				const say = function(why) { ppt.content(body, [ gpon.notice('err', [ E('p', {}, [ why ]) ]) ]); };
				if (r && r.code === 'experiment-open')
					return gpon.trialBusyText(r.experiment).then(say);
				say((r && r.code === 'no-trials') ? _('Trials are not available on this module: save the changes instead.')
					: _('Not tried: %s').format(String((r && r.error) || _('no answer'))));
				return;
			}
			const needs = Array.isArray(r.needs) ? r.needs : [];
			const costs = r.costs || {};
			kids.push(E('p', {}, [ (+costs.reregistrations > 0) ? _('The module re-registers with the OLT: the internet stops for up to a minute.')
				: _('The changes apply immediately; the module does not re-register.') ]));
			kids.push(E('p', {}, [ _('Kept if the line stays up, else undone.') ]));
			if (costs.verdict === 'not-possible')
				kids.push(gpon.notice('warn', [ E('p', {}, [ _('The module receives no light, so it cannot evaluate the trial. It undoes the changes when the trial ends.') ]) ]));
			if (needs.some(function(n) { return /^--accept-one-way/.test(n); })) {
				kids.push(gpon.notice('err', [ E('p', {}, [ _('These changes cannot be tried: save them instead.') ]) ]));
				ppt.content(body, kids);
				return;
			}
			if (needs.indexOf('--i-understand') >= 0) {
				iu = E('input', { 'type': 'checkbox', 'id': 'gpp-try-iu' });
				iu.addEventListener('change', function() { const b = go(); if (b) b.disabled = !iu.checked; });
				kids.push(E('div', { 'class': 'gpp-row' }, [ iu, E('label', { 'for': 'gpp-try-iu' }, [
					N_(+r.attempts_24h || 0, 'The module re-registered once in the last 24 hours. Try it anyway: the OLT counts another attempt.',
						'The module re-registered %d times in the last 24 hours. Try it anyway: the OLT counts another attempt.').format(+r.attempts_24h || 0) ]) ]));
			}
			ppt.content(body, kids);
			ok = true;
			const b = go();
			if (b)
				b.disabled = !!(iu && !iu.checked);
		});
	},

	/* ---------------------------------------------------------------- the page */
	drawTop: function() {
		if (!this.topBox)
			return;
		ppt.content(this.topBox, [ E('span', { 'class': 'gpp-sum' }, [ this.doc ? _('Editing %s').format(this.doc.label || this.doc.from || '') : (modelLabel(this.now) || '') ]),
			this.dirty() ? E('span', { 'class': 'ppg-tag warn' }, [ _('not saved') ]) : this.stagedAny ? E('span', { 'class': 'ppg-tag warn' }, [ _('saved, not applied') ]) : '' ]);
	},

	renderAll: function() {
		this.rowsBox = E('div', { 'class': 'gpp-rows' });
		const model = this.modelSection();
		const custom = this.customSection();
		const rows = ppg.section({ id: 'rows', icon: 'sliders', title: _('Values'), body: [ this.rowsBox ] });
		const line = this.lineSection();
		const share = this.shareSection();
		const aside = this.asideSection();
		const bar = ppg.chipBar([ { id: 'model', label: _('Model'), icon: 'plate' }, { id: 'custom', label: this.group('profiles').title || '', icon: 'sliders' },
			{ id: 'rows', label: _('Values'), icon: 'sliders' }, { id: 'line', label: _('From this line'), icon: 'talk' },
			{ id: 'share', label: _('Share'), icon: 'download' } ], { label: _('Sections') });
		ppt.content(this.root, [ bar.node, ppg.split([ model, custom, rows, line, share ], aside, { asideAfter: model }) ]);
		this.drawRows();
		this.drawAside();
		this.drawLine();
		this.drawTop();
	},

	reload: function() {
		const self = this;
		uci.unload('gpon');
		return Promise.all([ uci.load('gpon'), gpon.profileGet(null), L.resolveDefault(gpon.callAgentPage(), null),
			L.resolveDefault(uci.changes(), {}) ]).then(function(r) {
			self.setNow(r[1]);
			self.trial = gpon.trialOf(r[2]);
			self.stagedAny = !!(r[3] && r[3].gpon && r[3].gpon.length);
			self.loadFromUci();
			self.cache = {};
			self.preview = null;
			self.then = null;
			self.mode = self.running ? 'wait' : 'down';
			self.renderAll();
			self.refreshPreview(true);
			if (self.doc && self.doc.st)
				self.doc.st.redrawDoor();
		});
	},

	render: function(data) {
		if (!data[0])
			return gpon.settingsNotice(this);
		const self = this;
		injectStyle();
		gpon.injectStyle();
		this.seq = 0;
		this.cache = {};
		this.widgets = [];
		this.folds = {};
		this.tables = gpon.profileTables();
		this.forms = data[1] || null;
		this.caps = data[2] || {};
		this.setNow(data[3]);
		this.trial = gpon.trialOf(data[4]);
		this.mt = null;                  /* the MIB templates: asked when their selector is shown (templates) */
		this.asked = (data[5] && data[5].olt_asked) || null;
		this.names = {};
		((this.asked && this.asked.asked) || []).concat((this.asked && this.asked.expects) || []).forEach(function(r) {
			if (r && r['class'] != null && r.name)
				self.names[+r['class']] = String(r.name);
		});
		this.stagedAny = !!(data[6] && data[6].gpon && data[6].gpon.length);
		this.loadFromUci();
		this.mode = this.running ? 'wait' : 'down';
		this.ask = gpon.latest(function(set) {
			return L.resolveDefault(gpon.callProfilePreview(set), { ok: false, code: 'failed', error: _('no answer') });
		}, 800);
		this.root = E('div', { 'class': 'gpp-page' });
		this.topBox = E('div', { 'class': 'gpp-top' });
		const modeNote = E('div');
		gpon.loadMode().then(function(x) { if (!x) ppt.content(modeNote, gpon.expertNote()); });
		this.renderAll();
		const first = this.running ? this.refreshPreview(true) : Promise.resolve();
		Promise.resolve(first).then(function() { window.setTimeout(function() { self.fromHash(); }, 0); });
		/* the editor's schema after the page (the words "From this line" answers with; the editor reads it again only if this failed) */
		schemaGet().then(function(sc) {
			if (sc && sc.ok === true) {
				self.schemaAns = self.schemaAns || sc;
				self.drawLine();
			}
		});
		/* the library (the models' labels and service points, the installed model documents) after the page */
		ppmod.library(this.now).then(function(lib) {
			if (lib && Array.isArray(lib.devices)) {
				self.lib = lib;
				self.drawModel();
				self.drawProfiles();
			}
		});
		return E('div', {}, [
			E('h2', {}, [ _('ONT Profile') ]),
			E('div', { 'class': 'cbi-map-descr' }, [ _('What the module presents to the OLT, value by value, and the custom profiles that change the model\'s values. Save & Apply applies them.') ]),
			modeNote, gpon.identityHow(), this.topBox, this.root ]);
	},

	/* LuCI's own footer — Save writes the staged changes (uci.set / uci.unset / uci.add / uci.remove, LuCI's uci.save); Save &
	 * Apply then applies with LuCI's apply, never after a refused save */
	handleSave: function(ev) {
		const self = this;
		const bad = this.widgets.filter(function(w) { w.triggerValidation(); return !w.isValid(); });
		if (bad.length) {
			ui.addNotification(null, E('p', {}, [ String(bad[0].getValidationError() || _('A value is refused.')) ]), 'danger');
			return Promise.resolve(false);
		}
		if (!this.dirty())
			return Promise.resolve(true);
		const saved = JSON.parse(this.saved);
		if (this.persona !== str(uci.get('gpon', 'onu', 'persona'))) {
			if (this.persona === '')
				uci.unset('gpon', 'onu', 'persona');
			else
				uci.set('gpon', 'onu', 'persona', this.persona);
		}
		this.shapeOpts().forEach(function(o) {
			if (self.shape[o] === saved.shape[o])
				return;
			if (self.shape[o] === '')
				uci.unset('gpon', 'onu', o);
			else
				uci.set('gpon', 'onu', o, self.shape[o]);
		});
		if (this.dropCommon)
			this.commonOpts().forEach(function(o) { uci.unset('gpon', 'onu', o); });
		Object.keys(this.identity || {}).forEach(function(o) { uci.set('gpon', 'onu', o, self.identity[o]); });
		if (JSON.stringify(this.unitCells) !== JSON.stringify(saved.unit || [])) {
			if (this.unitCells.length)
				uci.set('gpon', 'onu', 'unit_cell', this.unitCells.slice());
			else
				uci.unset('gpon', 'onu', 'unit_cell');
		}
		/* (a custom profile's values are its document, saved by the editor: here only a deleted section of an older profile) */
		this.profiles.forEach(function(p) { if (p.deleted) uci.remove('gpon', p.name); });
		return uci.save().then(function() {
			self.stagedAny = true;
			self.loadFromUci();
			self.cache = {};
			self.renderAll();
			self.refreshPreview(true);
			return true;
		});
	},

	handleSaveApply: function(ev, mode) {
		return this.handleSave(ev).then(function(ok) {
			if (ok !== false)
				ui.changes.apply(mode == '0');
		});
	},

	handleReset: function(ev) {
		this.loadFromUci();
		this.cache = {};
		this.renderAll();
		this.refreshPreview(true);
		return Promise.resolve();
	}
});
