// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require tools.gpon as gpon';
'require tools.pp_live as live';
'require tools.pp_metrics as ppm';
'require tools.pp_widgets as ppw';
'require tools.pp_chart as chart';
'require tools.pp_theme as ppt';
'require tools.pp_pages as ppg';
'require tools.pp_qos as ppq';


const BOARDS = [
	{ id: 'traffic', icon: 'traffic', title: _('Traffic'), strip: true, charts: [
		{ title: _('Throughput'), series: [ [ 'uni.tx_kbps', 'left' ], [ 'uni.rx_kbps', 'left' ] ] },
		{ title: _('Packets'), series: [ [ 'uni.tx_pps', 'left' ], [ 'uni.rx_pps', 'left' ] ] },
		{ title: _('Shared fibre in use'), series: [ [ 'pon.tree_us_mean_pm', 'left' ], [ 'pon.tree_ds_pm', 'left' ] ] } ] },
	{ id: 'optics', icon: 'light', title: _('Optics'), charts: [
		{ title: _('Optical power'), series: [ [ 'optic.rx_nw', 'left' ], [ 'optic.tx_nw', 'left' ] ] },
		{ title: _('Laser currents and supply'), series: [ [ 'optic.bias_ua', 'left' ], [ 'optic.mod_ua', 'left' ], [ 'optic.vcc_mv', 'right' ] ] } ] },
	{ id: 'temps', icon: 'alert', title: _('Temperatures'), charts: [
		{ title: _('Laser and chip'), series: [ [ 'optic.laser_c100', 'left' ], [ 'soc.die_c100', 'left' ] ] } ] },
	{ id: 'system', icon: 'code', title: _('System'), charts: [
		{ title: _('Processor and packet engine'), series: [ [ 'cpu.util0_pm', 'left' ], [ 'cpu.util1_pm', 'left' ], [ 'pe.busy_pm', 'left' ], [ 'cpu.load1_x100', 'right' ] ] },
		{ title: _('Memory'), series: [ [ 'mem.avail_kb', 'left' ], [ 'mem.cached_kb', 'left' ], [ 'mem.free_kb', 'left' ], [ 'mem.shmem_kb', 'left' ] ] },
		{ title: _('Interrupts and task switches'), series: [ [ 'cpu.irq_hz', 'left' ], [ 'irq.gtc_ds_hz', 'left' ], [ 'irq.tmu_hz', 'left' ], [ 'cpu.ctxt_hz', 'right' ] ] } ] },
	{ id: 'errors', icon: 'cross', title: _('Errors'), charts: [
		{ title: _('Corrected and detected errors'), series: [ [ 'gtc.fec_corr_ps', 'left' ], [ 'gtc.hec_corr_ps', 'left' ], [ 'gtc.bip_ps', 'left' ] ] },
		{ title: _('Uncorrectable errors and drops'), series: [ [ 'gtc.fec_uncorr_ps', 'left' ], [ 'gtc.hec_uncorr_ps', 'left' ], [ 'gtc.drop_ps', 'left' ], [ 'iqm.drop_ps', 'left' ], [ 'tmu.drop_ps', 'left' ] ] } ] },
	{ id: 'custom', icon: 'sliders', title: _('Custom'), charts: [] }
];
const WINDOWS = [ [ '5m', _('5 min') ], [ '1h', _('1 hour') ], [ '24h', _('24 hours') ] ];
const GROUPS = [
	[ _('Traffic'), /^uni\./ ], [ _('Optics'), /^(optic|soc)\./ ], [ _('PON'), /^(pon|gtc|psm)\./ ], [ _('Packet engine'), /^(pe|iqm|tmu|sce)\./ ],
	[ _('Processor and memory'), /^(cpu|mem|net|live)\./ ], [ _('Interrupts'), /^irq\./ ]
];
const MAX_CUSTOM = 8;
const MAX_SVC = 4;
const DEFAULT_CUSTOM = [ 'uni.tx_kbps', 'optic.rx_nw' ];

function injectStyle() {
	ppt.css('realtime', [
		'.pprt { min-width:0 }',
		'.pprt-head { display:flex; flex-wrap:wrap; align-items:flex-end; justify-content:space-between; gap:.6em 1.2em; margin:0 0 .8em }',
		'.pprt-head h2 { margin:0 0 .25em } .pprt-head p { margin:0; line-height:1.5; max-width:46em }',
		'.pprt-top { position:sticky; top:0; z-index:20; display:flex; flex-wrap:wrap; align-items:center; gap:.5em .8em; padding:.55em 0; margin:0 0 1em; ' +
			'background:var(--pp-bg, var(--background-color-high, #fff)); border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		'.pprt-tabs { display:flex; gap:.35em; overflow-x:auto; flex:1 1 20em; min-width:0; scrollbar-width:thin; padding:.1em }',
		'.pprt-tab { display:inline-flex; align-items:center; gap:.4em; flex:none; font:inherit; font-size:13.5px; line-height:1.2; padding:.45em .85em .45em .65em; margin:0; ' +
			'border-radius:999px; cursor:pointer; color:inherit; background:transparent; min-height:0; height:auto; white-space:nowrap; box-shadow:none; ' +
			'text-transform:none; letter-spacing:normal; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)) }',
		'.pprt-tab .gpa-icon { width:15px; height:15px; opacity:.8 }',
		'.pprt-tab[aria-selected="true"] { background:var(--primary-color-high, #1976d2); color:var(--on-primary-color, #fff); border-color:transparent; font-weight:600 }',
		'.pprt-tab:focus-visible, .pprt-seg button:focus-visible, .pprt-btn:focus-visible, .pprt-pick:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'.pprt-tools { display:flex; flex-wrap:wrap; align-items:center; gap:.45em }',
		'.pprt-seg { display:inline-flex; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); border-radius:8px; overflow:hidden }',
		'.pprt-seg button, .pprt-btn { font:inherit; font-size:13px; line-height:1; padding:.5em .8em; margin:0; border:0; cursor:pointer; background:transparent; ' +
			'color:inherit; min-height:0; height:auto; box-shadow:none; text-transform:none; letter-spacing:normal; white-space:nowrap }',
		'.pprt-seg button + button { border-left:1px solid var(--border-color-medium, rgba(127,127,127,.35)) }',
		'.pprt-seg button[aria-pressed="true"] { background:var(--primary-color-high, #1976d2); color:var(--on-primary-color, #fff); font-weight:600 }',
		'.pprt-btn { display:inline-flex; align-items:center; gap:.4em; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); border-radius:8px }',
		'.pprt-btn .gpa-icon { width:14px; height:14px }',
		'.pprt-btn[aria-pressed="true"] { background:color-mix(in srgb, var(--warn-color-high, #ef6c00) 16%, transparent); border-color:var(--warn-color-high, #ef6c00) }',
		/* each chart's own window / pause / CSV give way to the one top bar */
		'.pprt .ppc-tools { display:none }',
		'.pprt-picker { border-radius:14px; padding:.8em 1em; margin:0 0 1.2em; border:1px solid var(--border-color-medium, rgba(127,127,127,.28)); ' +
			'background:var(--background-color-high, transparent) }',
		'.pprt-picker h4 { margin:0 0 .15em; font-size:1em } .pprt-picker p { margin:0 0 .6em; font-size:12.5px; color:var(--pp-muted-fg, #5f6b7a) }',
		'.pprt-grp { margin:.45em 0 0 } .pprt-grp b { display:block; font-size:12px; font-weight:600; color:var(--pp-muted-fg, #5f6b7a); margin:0 0 .25em }',
		'.pprt-picks { display:flex; flex-wrap:wrap; gap:.35em }',
		'.pprt-pick { font:inherit; font-size:12.5px; line-height:1.2; padding:.3em .7em; margin:0; border-radius:999px; cursor:pointer; color:inherit; background:transparent; ' +
			'min-height:0; height:auto; box-shadow:none; text-transform:none; letter-spacing:normal; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); max-width:100%; ' +
			'overflow:hidden; text-overflow:ellipsis; white-space:nowrap }',
		'.pprt-pick[aria-pressed="true"] { background:color-mix(in srgb, var(--primary-color-high, #1976d2) 14%, transparent); border-color:var(--primary-color-high, #1976d2); font-weight:600 }',
		'.pprt-pick:disabled { opacity:.45; cursor:default }',
		'.pprt-empty { border-radius:14px; padding:1.4em 1em; text-align:center; color:var(--pp-muted-fg, #5f6b7a); border:1px dashed var(--border-color-medium, rgba(127,127,127,.4)); margin:0 0 1.2em }',
		'@media (max-width: 600px) { .pprt-top { gap:.4em } .pprt-tabs { flex-basis:100% } }'
	]);
}

/* the metrics picked for Custom: from the link (#m=…), else what this browser remembered, else a default */
function parseHash() {
	const h = String(window.location.hash || '').replace(/^#/, '');
	const out = {};
	h.split('&').forEach(function(kv) {
		const i = kv.indexOf('=');
		if (i > 0)
			out[kv.substring(0, i)] = decodeURIComponent(kv.substring(i + 1));
	});
	return out;
}

function validIds(list) {
	const seen = {};
	return (Array.isArray(list) ? list : []).filter(function(id) {
		if (typeof id !== 'string' || !ppm.get(id) || seen[id])
			return false;
		seen[id] = true;
		return true;
	}).slice(0, MAX_CUSTOM);
}

/* ids -> chart specs: the metrics grouped by their registry axis; two axis groups per chart (left, right) */
function customCharts(ids) {
	const groups = [];
	ids.forEach(function(id) {
		const ax = (ppm.get(id) || {}).axis || id;
		let g = groups.filter(function(x) { return x.axis === ax; })[0];
		if (!g) { g = { axis: ax, ids: [] }; groups.push(g); }
		g.ids.push(id);
	});
	const out = [];
	for (let i = 0; i < groups.length; i += 2) {
		const L_ = groups[i], R = groups[i + 1];
		const series = L_.ids.map(function(id) { return [ id, 'left' ]; }).concat(R ? R.ids.map(function(id) { return [ id, 'right' ]; }) : []);
		out.push({ title: series.map(function(s) { return ppm.get(s[0]).label; }).join(' · '), series: series });
	}
	return out;
}

/* one CSV for the board: every chart's rows joined by their time */
function csvSplit(line) {
	const out = [];
	let cur = '', q = false;
	for (let i = 0; i < line.length; i++) {
		const c = line.charAt(i);
		if (q) {
			if (c === '"' && line.charAt(i + 1) === '"') { cur += '"'; i++; }
			else if (c === '"') q = false;
			else cur += c;
		}
		else if (c === '"') q = true;
		else if (c === ',') { out.push(cur); cur = ''; }
		else cur += c;
	}
	out.push(cur);
	return out;
}

function mergeCsv(texts) {
	const cols = [], rows = {};
	let off = 0;
	texts.forEach(function(t) {
		const lines = String(t || '').trim().split('\n').filter(function(l) { return l; });
		if (!lines.length) return;
		const head = csvSplit(lines[0]).slice(1);
		head.forEach(function(h) { cols.push(h); });
		lines.slice(1).forEach(function(l) {
			const f = csvSplit(l);
			rows[f[0]] = rows[f[0]] || [];
			for (let k = 0; k < head.length; k++)
				rows[f[0]][off + k] = f[k + 1] || '';
		});
		off += head.length;
	});
	const q = function(s) { return (/[",\n]/).test(s) ? '"' + s.replace(/"/g, '""') + '"' : s; };
	const out = [ [ 'time' ].concat(cols.map(q)).join(',') ];
	Object.keys(rows).sort().forEach(function(t) {
		const r = rows[t];
		const vals = [];
		for (let k = 0; k < cols.length; k++) vals.push(r[k] || '');
		out.push(t + ',' + vals.join(','));
	});
	return out.join('\n') + '\n';
}

return view.extend({
	render: function() {
		injectStyle();
		ppg.injectStyle();
		const self = this;
		this.P = live.page();
		this.win = '5m';
		this.paused = false;
		this.charts = [];
		this.strip = null;
		const h = parseHash();
		const fromLink = h.m ? validIds(h.m.split(',')) : [];
		this.custom = fromLink.length ? fromLink : (validIds(ppg.store('realtime.custom')) || []);
		if (!this.custom.length)
			this.custom = DEFAULT_CUSTOM.slice();
		if (fromLink.length)
			ppg.store('realtime.custom', this.custom);
		const want = fromLink.length ? 'custom' : (h.board || ppg.store('realtime.board') || 'traffic');
		this.board = BOARDS.filter(function(b) { return b.id === want; })[0] || BOARDS[0];

		this.tabs = {};
		const tabs = E('div', { 'class': 'pprt-tabs', 'role': 'tablist', 'aria-label': _('Boards') }, BOARDS.map(function(b) {
			const t = E('button', { 'type': 'button', 'role': 'tab', 'class': 'pprt-tab', 'data-board': b.id, 'aria-selected': 'false', 'aria-controls': 'pprt-board' },
				[ gpon.icon(b.icon, 15), b.title ]);
			t.addEventListener('click', function() { self.show(b.id); });
			self.tabs[b.id] = t;
			return t;
		}));
		this.segBtns = {};
		const seg = E('div', { 'class': 'pprt-seg', 'role': 'group', 'aria-label': _('Time window') }, WINDOWS.map(function(w) {
			const b = E('button', { 'type': 'button', 'data-win': w[0], 'aria-pressed': w[0] === self.win ? 'true' : 'false' }, [ w[1] ]);
			b.addEventListener('click', function() { self.setWindow(w[0]); });
			self.segBtns[w[0]] = b;
			return b;
		}));
		this.pauseBtn = E('button', { 'type': 'button', 'class': 'pprt-btn', 'data-act': 'pause', 'aria-pressed': 'false' }, [ gpon.icon('clock', 14), E('span', {}, [ _('Pause') ]) ]);
		this.pauseBtn.addEventListener('click', function() { self.pause(!self.paused); });
		const csvBtn = E('button', { 'type': 'button', 'class': 'pprt-btn', 'data-act': 'csv', 'title': _('Download the board\'s shown data as one CSV file') },
			[ gpon.icon('download', 14), E('span', {}, [ 'CSV' ]) ]);
		csvBtn.addEventListener('click', function() { gpon.saveFile('peterpon-' + self.board.id + '-' + self.win + '.csv', self.csv(), 'text/csv'); });

		this.pill = ppg.livePill(this.P);
		this.boardBox = E('div', { 'id': 'pprt-board', 'role': 'tabpanel' });
		this.root = E('div', { 'class': 'pprt' }, [
			E('div', { 'class': 'pprt-head' }, [
				E('div', {}, [ E('h2', {}, [ _('Realtime') ]), E('p', { 'class': 'cbi-map-descr' }, [
					_('How the module changes over time: pick a board, a time window, and hover a chart for the exact values. PLOAM state changes are marked on every chart.') ]) ]),
				this.pill.node
			]),
			E('div', { 'class': 'pprt-top' }, [ tabs, E('div', { 'class': 'pprt-tools' }, [ seg, this.pauseBtn, csvBtn ]) ]),
			this.boardBox
		]);
		this.show(this.board.id);
		ppt.on(window, 'hashchange', function() {
			const hh = parseHash();
			const ids = hh.m ? validIds(hh.m.split(',')) : [];
			if (ids.length) {
				self.custom = ids;
				ppg.store('realtime.custom', ids);
				self.show('custom');
			}
			else if (hh.board)
				self.show(hh.board);
		}, { node: this.root });
		return this.root;
	},

	/* ---------------------------------------------------------------- boards */
	show: function(id) {
		const b = BOARDS.filter(function(x) { return x.id === id; })[0] || BOARDS[0];
		this.board = b;
		ppg.store('realtime.board', b.id);
		for (const k in this.tabs)
			this.tabs[k].setAttribute('aria-selected', k === b.id ? 'true' : 'false');
		this.build();
	},

	build: function() {
		const self = this, b = this.board, P = this.P;
		this.charts.forEach(function(c) { c.destroy(); });
		if (this.strip) this.strip.destroy();
		this.charts = [];
		this.strip = null;
		const kids = [];
		const specs = b.id === 'custom' ? customCharts(this.custom) : b.charts;
		if (b.id === 'custom')
			kids.push(this.picker());
		specs.forEach(function(s, i) {
			const c = chart.create({ live: P, title: s.title, window: self.win, height: i === 0 ? 280 : 220, paused: self.paused,
				series: s.series.map(function(x) { return { id: x[0], axis: x[1] }; }) });
			self.charts.push(c);
			kids.push(c.node);
			if (i === 0 && b.strip) {
				self.strip = ppw.stateStrip({ live: P, id: 'pon.state', window: self.win });
				kids.push(self.strip.node);
			}
		});
		if (!specs.length)
			kids.push(E('div', { 'class': 'pprt-empty' }, [ _('Pick one or more metrics above.') ]));
		if (b.id === 'traffic')
			kids.push(this.serviceChart());
		ppt.content(this.boardBox, kids);
	},

	/* the Traffic board's third chart: one series per service and direction (the GEM counters), or a sentence why there is none */
	serviceChart: function() {
		const self = this, inv = this.P.inventory();
		if (!inv) {
			if (!this.invWait)
				this.invWait = this.P.subscribe([], function(P, ev) {
					if (ev.type === 'inventory' && self.board.id === 'traffic') { self.invWait(); self.invWait = true; self.build(); }
				});
			return E('div', { 'class': 'pprt-empty', 'data-svc': 'wait' }, [ _('Per service: waiting for the sampler…') ]);
		}
		const inUse = Array.isArray(inv.gem_in_use) ? inv.gem_in_use : null;
		if (inUse === null)
			return E('div', { 'class': 'pprt-empty', 'data-svc': 'none' }, [ _('Per service: this firmware\'s sampler does not count traffic per GEM port yet.') ]);
		if (!inUse.length)
			return E('div', { 'class': 'pprt-empty', 'data-svc': 'none' }, [ _('Per service: no GEM port has carried traffic since the module started.') ]);
		if (!this.svcAsk) {
			this.svcAsk = Promise.all([ L.resolveDefault(gpon.callServices(), { error: 'rpc' }), L.resolveDefault(ppq.callHwOnly(), { error: 'rpc' }) ]).then(function(r) {
				self.svcMap = ppq.gemMap(r[0], r[1], inUse).filter(function(x) { return !x.omci; });
				if (self.board.id === 'traffic') self.build();
			});
			return E('div', { 'class': 'pprt-empty', 'data-svc': 'wait' }, [ _('Per service: reading the provisioned services…') ]);
		}
		if (!this.svcMap)
			return E('div', { 'class': 'pprt-empty', 'data-svc': 'wait' }, [ _('Per service: reading the provisioned services…') ]);
		const map = this.svcMap.slice(0, MAX_SVC);
		if (!map.length)
			return E('div', { 'class': 'pprt-empty', 'data-svc': 'none' }, [ _('Per service: only the management channel carries traffic.') ]);
		const series = [];
		map.forEach(function(m, i) {
			series.push({ id: 'gem.' + m.idx + '.rx_kbps', axis: 'left', colour: (i * 2) % 8, label: m.label + ' ↓' });
			series.push({ id: 'gem.' + m.idx + '.tx_kbps', axis: 'left', colour: (i * 2 + 1) % 8, label: m.label + ' ↑' });
		});
		const c = chart.create({ live: this.P, title: _('Per service'), window: this.win, height: 220, series: series, paused: this.paused });
		this.charts.push(c);
		return c.node;
	},

	picker: function() {
		const self = this;
		const chosen = this.custom;
		const full = chosen.length >= MAX_CUSTOM;
		const groups = GROUPS.map(function(g) {
			const ids = ppm.ids().filter(function(id) { return g[1].test(id); });
			if (!ids.length) return '';
			return E('div', { 'class': 'pprt-grp' }, [ E('b', {}, [ g[0] ]), E('div', { 'class': 'pprt-picks' }, ids.map(function(id) {
				const on = chosen.indexOf(id) >= 0;
				const btn = E('button', { 'type': 'button', 'class': 'pprt-pick', 'data-id': id, 'aria-pressed': on ? 'true' : 'false',
					'title': (ppm.get(id) || {}).desc || '', 'disabled': (!on && full) ? 'disabled' : null }, [ ppm.get(id).label ]);
				btn.addEventListener('click', function() { self.toggle(id); });
				return btn;
			})) ]);
		});
		return E('div', { 'class': 'pprt-picker' }, [
			E('h4', {}, [ _('This board') ]),
			E('p', {}, [ _('Pick up to %d metrics. This browser remembers them.').format(MAX_CUSTOM) ])
		].concat(groups));
	},

	toggle: function(id) {
		const i = this.custom.indexOf(id);
		if (i >= 0) this.custom.splice(i, 1);
		else if (this.custom.length < MAX_CUSTOM) this.custom.push(id);
		ppg.store('realtime.custom', this.custom);
		this.build();
	},

	/* ---------------------------------------------------------------- the top bar */
	setWindow: function(w) {
		this.win = w;
		for (const k in this.segBtns)
			this.segBtns[k].setAttribute('aria-pressed', k === w ? 'true' : 'false');
		this.charts.forEach(function(c) { c.setWindow(w); });
		if (this.strip) {
			/* the strip's window is fixed at creation: build the board again (the charts keep their state) */
			this.build();
		}
	},

	pause: function(p) {
		this.paused = !!p;
		this.pauseBtn.setAttribute('aria-pressed', this.paused ? 'true' : 'false');
		this.pauseBtn.lastChild.textContent = this.paused ? _('Resume') : _('Pause');
		this.charts.forEach(function(c) { c.pause(p); });
	},

	csv: function() {
		return mergeCsv(this.charts.map(function(c) { return c.csv(); }));
	},

	handleSave: null,
	handleSaveApply: null,
	handleReset: null
});
