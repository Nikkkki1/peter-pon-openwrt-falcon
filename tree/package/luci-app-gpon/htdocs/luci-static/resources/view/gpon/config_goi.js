// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require form';
'require uci';
'require rpc';
'require tools.gpon as gpon';
'require tools.gpon_svg as gsvg';
'require tools.pp_pages as ppg';
'require tools.pp_theme as ppt';


const callGoiDecode = rpc.declare({ object: 'luci.gpon', method: 'goi_decode' });

const K0 = 273.15;
function cOf(k) { return k - K0; }
function dbm(uw) { return (typeof uw === 'number' && uw > 0) ? 10 * Math.log10(uw / 1000) : null; }
function f1(v) { return (typeof v === 'number' && isFinite(v)) ? ppt.signed((Math.round(v * 10) / 10).toFixed(1)) : '—'; }
const UNIT_UI = { uW: 'µW', Ohm: 'Ω', 'uW/mA': 'µW/mA', uH: 'µH', '-': '' };
function uiUnit(u) { return UNIT_UI[u] != null ? UNIT_UI[u] : u; }

const SECTION_TITLE = {
	global: _('General'), goi_age: _('Laser operating time'), ranges: _('Ranges and limits'), temperature_tables: _('How the laser changes with temperature'),
	dcdc_apd: _('Photodiode supply (APD)'), transmitter: _('Transmitter'), transmit_power: _('Laser power targets'),
	monitor: _('Laser power monitor (MPD)'), measurement: _('Measurement: receiver and temperature sensor'),
	omu: _('OMU mode (not used on this board)'), bosa: _('BOSA: laser driver and receiver'), fcsi: _('Front end (FCSI)')
};
const FROM_WORD = {
	calibration: [ _('this unit'), 'ok', _('From this unit\'s own calibration.') ],
	'default': [ _('default'), null, _('Not in the calibration: the vendor\'s default (goi_defaults).') ],
	builtin: [ _('built in'), null, _('Neither file sets it: the optics tool\'s own value.') ],
	previous: [ _('previous value reused'), 'warn', _('Neither file sets it, and the optics tool reuses the value it read just before (as in the original firmware).') ],
	undefined: [ _('undefined'), 'warn', _('Neither file sets it and the optics tool has no value of its own.') ],
	not_read: [ _('never read'), 'warn', _('The optics tool never reads this value.') ]
};

function chip(text, cls, tip) {
	return E('span', { 'class': 'gpon-goi-chip' + (cls ? ' ' + cls : ''), 'title': tip || '' }, [ text ]);
}

/* one value with its unit; an absolute temperature in K also in °C */
function valText(f) {
	const v = f.value, u = uiUnit(f.unit || '');
	if (v == null || v === '')
		return '—';
	if (u === 'K' && typeof v === 'number' && v >= 173)
		return v + ' K (' + f1(cOf(v)) + ' °C)';
	if (u === 'hex' && typeof v === 'number')
		return '0x' + v.toString(16);
	if (u === 'text' || u === 'code' || u === 'index' || u === 'bit' || /^[0-9]/.test(u))
		return String(v);
	return String(v) + (u ? ' ' + u : '');
}

function goiStyle() {
	if (document.getElementById('gpon-goi-css'))
		return;
	document.querySelector('head').appendChild(E('style', { 'id': 'gpon-goi-css', 'type': 'text/css' }, [
		'.gpon-goi { margin:0 0 1.6em; min-width:0 }',
		'.gpon-goi-chips { display:flex; flex-wrap:wrap; gap:.4em .5em; margin:.2em 0 1em }',
		'.gpon-goi-chip { display:inline-block; font-size:12px; font-weight:600; padding:.15em .6em; border-radius:999px; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.4)); color:var(--pp-muted-fg, inherit); white-space:nowrap }',
		'.gpon-goi-chip.ok { color:var(--pp-ok-fg, #1b6e2e); border-color:currentColor } .gpon-goi-chip.warn { color:var(--pp-warn-fg, #b25d00); border-color:currentColor }',
		'.gpon-goi-leg { display:flex; flex-wrap:wrap; gap:.3em 1.1em; font-size:12.5px; margin:.4em 0 0 }',
		'.gpon-goi-leg span { display:inline-flex; align-items:center; gap:.4em } .gpon-goi-leg i { display:inline-block; width:18px; height:0; border-top:3px solid var(--c) }',
		'.gpon-goi-leg i.dash { border-top-style:dashed }',
		'.gpon-goi-tbl { width:100%; border-collapse:collapse; font-size:13px } .gpon-goi-tbl th, .gpon-goi-tbl td { text-align:left; padding:.35em .6em .35em 0; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)); vertical-align:top; overflow-wrap:anywhere }',
		'.gpon-goi-tbl th { font-size:12px; font-weight:600; color:var(--pp-muted-fg, inherit) } .gpon-goi-tbl td.n { font-variant-numeric:tabular-nums; white-space:nowrap }',
		'.gpon-goi-tbl code { font-size:12px }',
		'.gpon-goi-scroll { overflow-x:auto; max-width:100% } .gpon-goi-scroll :is(.th, th) { top:0 !important }',
		'.gpon-goi-tbl { width:max-content; min-width:100% } .gpon-goi-tbl th { white-space:nowrap; overflow-wrap:normal }',
		'.gpon-goi-sec { margin:1em 0 0 } .gpon-goi-sec h5 { margin:.6em 0 .3em; font-size:13px }'
	]));
}

function T(o, text) { return gpon.tip(o, text); }

/* what the boot's recover_goi step (run by config_onu boot) can decode: `uuencode -m` output with every newline turned into '@'
 * (goi_store_uboot.sh), i.e. "begin-base64 644 goi_config@<base64 lines>@====@" (about 1,200 characters). */
function vGoi(section_id, value) {
	if (value == null || value === '')
		return _('Paste the calibration data, or untick the option above.');
	const v = String(value).trim();
	if (!/^begin-base64 [0-7]{3} \S+@/.test(v) || !/@====@?$/.test(v))
		return _('This is not a calibration block: it must start with "begin-base64 …@" and end with "@====" or "@====@" (the format of the goi_config variable).');
	if (!/^[A-Za-z0-9+\/=@._\-]+$/.test(v.replace(/^begin-base64 [0-7]{3} [^@\s]+/, '')))
		return _('The block contains characters that are not base64.');
	if (v.length < 1000)
		return _('The block is too short to be a calibration (%d characters).').format(v.length);
	return true;
}

return view.extend({
	load: function() {
		return Promise.all([
			gpon.loadSettings(),
			L.resolveDefault(gpon.callGoi(), {})
		]);
	},

	decoded: function(r, st) {
		goiStyle();
		ppg.injectStyle();
		const d = r && r.doc;
		if (!d || r.error)
			return gpon.notice('warn', E('p', {}, [ _('The calibration could not be decoded (%s).').format((r && (r.error || r.detail)) || _('no answer')) ]));
		const cal = d.calibration || {}, fields = Array.isArray(d.fields) ? d.fields : [];
		const fid = {};
		fields.forEach(function(f) { fid[f.id] = f; });
		const val = function(id) { const f = fid[id]; return f && typeof f.value === 'number' ? f.value : null; };
		const kids = [];
		/* who calibrated it, and when */
		const ts = String(cal.timestamp || ''), m = ts.match(/^(\d{4}-\d\d-\d\d)T(\d\d:\d\d)/);
		const own = fields.filter(function(f) { return f.from === 'calibration'; }).length, dflt = fields.filter(function(f) { return f.from === 'default'; }).length;
		const chips = [
			cal.calibrated === false ? chip(_('not calibrated'), 'warn') : chip(m ? _('calibrated %s %s').format(m[1], m[2]) : _('calibrated'), 'ok', ts),
			Array.isArray(cal.ocal_version) ? chip('OCAL ' + cal.ocal_version.join('.')) : '',
			chip(_('%d values from this unit').format(own)), chip(_('%d defaults').format(dflt))
		];
		if (typeof cal.laser_age_s === 'number')
			chips.push(chip(_('laser on for %d hours').format(Math.floor(cal.laser_age_s / 3600))));
		kids.push(E('h3', {}, [ _('This module\'s calibration') ]),
			E('p', { 'class': 'cbi-map-descr' }, [ _('Measured for this unit in the factory: how the laser and the receiver behave, and the values the optics driver keeps them at. Shown as the stock optics tool hands them to the driver.') ]),
			E('div', { 'class': 'gpon-goi-chips' }, chips));
		const t = ppt.tokens();
		const legend = function(items) {
			return E('div', { 'class': 'gpon-goi-leg' }, items.map(function(i) {
				return E('span', {}, [ E('i', { 'class': i.dash ? 'dash' : '', 'style': '--c:' + t.series[i.colour % t.series.length] }), i.label ]);
			}));
		};
		const nowC = (+st.laser_temp_k > 0) ? cOf(+st.laser_temp_k) : null;
		const rows = (d.live && d.live.temptable && Array.isArray(d.live.temptable.rows)) ? d.live.temptable.rows : [];
		/* the laser over temperature: bias and modulation per power level (the driver's per-Kelvin table) */
		if (rows.length) {
			const pl = [ _('power level 0 (normal)'), _('power level 1'), _('power level 2') ];
			const series = [];
			[ 0, 1, 2 ].forEach(function(i) {
				series.push({ label: _('Bias, %s').format(pl[i]), colour: i, points: rows.map(function(x) { return [ Math.round(cOf(x.t)), x.ibias ? x.ibias[i] : NaN ]; }) });
			});
			[ 0, 1, 2 ].forEach(function(i) {
				series.push({ label: _('Modulation, %s').format(pl[i]), colour: i, dash: true, points: rows.map(function(x) { return [ Math.round(cOf(x.t)), x.imod ? x.imod[i] : NaN ]; }) });
			});
			const lr = (d.tables && d.tables.laser_ref && Array.isArray(d.tables.laser_ref.rows)) ? d.tables.laser_ref.rows : [];
			const box = E('div');
			const spec = { kind: 'curves', title: _('The laser\'s currents over temperature'), desc: _('Bias and modulation current for the three power levels, from -40 to 100 °C.'),
				x: { min: -40, max: 100, step: 20, fmt: function(v) { return f1(v).replace(/\.0$/, '') + ' °C'; } }, y: { min: 0, unit: 'mA', fmt: function(v) { return String(+v.toFixed(1)); } },
				series: series, marks: nowC !== null ? [ { x: Math.round(nowC), label: _('now %s °C').format(f1(nowC)) } ] : [] };
			kids.push(ppg.box(_('The laser at each temperature'), [ box,
				legend([ { label: _('bias'), colour: 0 }, { label: _('modulation'), colour: 0, dash: true }, { label: pl[0], colour: 0 }, { label: pl[1], colour: 1 }, { label: pl[2], colour: 2 } ]),
				E('p', { 'class': 'ppg-note' }, [ _('The driver keeps the laser on these curves: as it warms up it needs more current for the same light. Hover the chart (or focus it and use ← →) for the values at one temperature.') ]),
				lr.length ? ppg.kv(lr.map(function(x) {
					return [ _('Measured at %s °C').format(f1(cOf(x[0]))), _('threshold %s mA · slope %s µW/mA').format(f1(x[1]), f1(x[2])),
						_('The threshold is the current where the laser starts to emit; the slope is how much light each extra mA gives.') ];
				})) : '' ]));
			window.setTimeout(function() { gsvg.mount(box, spec); }, 0);
		}
		/* the power targets */
		const tp = [ 0, 1, 2 ].map(function(i) { return { p0: val('transmit_power.P0_' + i), p1: val('transmit_power.P1_' + i) }; });
		if (tp.some(function(x) { return x.p0 !== null || x.p1 !== null; })) {
			const ign = (Array.isArray(d.ignored) ? d.ignored : []).filter(function(x) { return /^transmitter\.P[01]_/.test(x.key); });
			const own = {};
			ign.forEach(function(x) { own[x.key.replace(/^transmitter\./, '')] = x.raw; });
			const trs = [ E('tr', {}, [ E('th', {}, [ _('Power level') ]), E('th', {}, [ _('Light for a 0') ]), E('th', {}, [ _('Light for a 1') ]),
				E('th', {}, [ _('Average') ]), E('th', {}, [ _('Extinction ratio') ]) ]) ].concat(tp.map(function(x, i) {
				const avg = (x.p0 !== null && x.p1 !== null) ? (x.p0 + x.p1) / 2 : null;
				return E('tr', {}, [ E('td', {}, [ String(i) ]),
					E('td', { 'class': 'n' }, [ x.p0 !== null ? x.p0 + ' µW (' + f1(dbm(x.p0)) + ' dBm)' : '—' ]),
					E('td', { 'class': 'n' }, [ x.p1 !== null ? x.p1 + ' µW (' + f1(dbm(x.p1)) + ' dBm)' : '—' ]),
					E('td', { 'class': 'n' }, [ avg !== null ? f1(dbm(avg)) + ' dBm' : '—' ]),
					E('td', { 'class': 'n' }, [ (x.p0 > 0 && x.p1 > 0) ? f1(10 * Math.log10(x.p1 / x.p0)) + ' dB' : '—' ]) ]);
			}));
			const kidsP = [ E('div', { 'class': 'gpon-goi-scroll' }, [ E('table', { 'class': 'gpon-goi-tbl' }, trs) ]),
				E('p', { 'class': 'ppg-note' }, [ _('The laser sends a 1 brighter than a 0; the extinction ratio is how much brighter. Power levels 1 and 2 are the lower powers the OLT can request.') ]) ];
			if (ign.length)
				kidsP.push(gpon.notice('warn', E('p', {}, [ _('This unit has transmit power targets of its own (%s), but they are stored where the optics tool does not read them. The laser therefore uses the defaults above, as it did with the original firmware.')
					.format(Object.keys(own).sort().map(function(k) { return k + ' = ' + own[k] + ' µW'; }).join(', ')) ])));
			kids.push(ppg.box(_('Laser power targets'), kidsP));
		}
		/* the receiver */
		const rx = d.rx || {}, rc = (d.live && d.live.rx_cfg) || {};
		const nwDbm = function(o) { return (o && typeof o.nw === 'number' && o.nw > 0) ? f1(10 * Math.log10(o.nw / 1e6)) + ' dBm' : null; };
		kids.push(ppg.box(_('The receiver'), [ ppg.kv([
			[ _('Loss of signal below'), nwDbm(rx.los_set), _('The optics driver reports loss of signal when receive power falls below this threshold.') ],
			[ _('Signal back above'), nwDbm(rx.los_clear), _('Loss of signal clears when receive power rises above this threshold.') ],
			[ _('Overload above'), nwDbm(rx.overload), _('More light than this can saturate the receiver.') ],
			[ _('Alarm: light too strong'), nwDbm(rc.power_high), _('The receiver alarm levels the driver uses now (set at start-up, not by the calibration).') ],
			[ _('Alarm: light too weak'), nwDbm(rc.power_low) ]
		]) ]));
		/* the photodiode supply */
		if (rows.length && rows.some(function(x) { return typeof x.vapd === 'number'; })) {
			const vb = (d.tables && d.tables.vapd_bd && Array.isArray(d.tables.vapd_bd.rows)) ? d.tables.vapd_bd.rows : [];
			const box2 = E('div');
			const spec2 = { kind: 'curves', title: _('The photodiode supply over temperature'), desc: _('The APD bias voltage the driver sets at each temperature.'),
				x: { min: -40, max: 100, step: 20, fmt: function(v) { return String(v) + ' °C'; } }, y: { unit: 'V', fmt: function(v) { return String(+v.toFixed(1)); } },
				series: [ { label: _('APD voltage'), colour: 4, points: rows.map(function(x) { return [ Math.round(cOf(x.t)), x.vapd ]; }) } ],
				dots: vb.map(function(x) { return { x: Math.round(cOf(x[0])), y: x[1], colour: 6, label: _('breakdown %s V at %s °C').format(f1(x[1]), f1(cOf(x[0]))) }; }),
				marks: nowC !== null ? [ { x: Math.round(nowC), label: _('now') } ] : [] };
			kids.push(ppg.box(_('Photodiode supply (APD)'), [ box2, legend([ { label: _('APD voltage'), colour: 4 } ].concat(vb.length ? [ { label: _('measured breakdown voltage (dot)'), colour: 6 } ] : [])),
				E('p', { 'class': 'ppg-note' }, [ _('The avalanche photodiode amplifies the light it receives; it needs a high voltage just under its breakdown voltage, which rises with temperature.') ]) ]));
			window.setTimeout(function() { gsvg.mount(box2, spec2); }, 0);
		}
		/* every value */
		const bySec = {}, order = [];
		fields.forEach(function(f) { if (!bySec[f.section]) { bySec[f.section] = []; order.push(f.section); } bySec[f.section].push(f); });
		const secs = order.map(function(sec) {
			return E('div', { 'class': 'gpon-goi-sec' }, [ E('h5', {}, [ SECTION_TITLE[sec] || sec ]), E('div', { 'class': 'gpon-goi-scroll' }, [ E('table', { 'class': 'gpon-goi-tbl' },
				[ E('tr', {}, [ E('th', {}, [ _('Option') ]), E('th', {}, [ _('Value') ]), E('th', {}, [ _('Source', 'where a value comes from') ]) ]) ].concat(bySec[sec].map(function(f) {
					const w = FROM_WORD[f.from] || [ f.from || '—', null, '' ];
					return E('tr', {}, [ E('td', {}, [ E('code', {}, [ f.key ]) ]), E('td', { 'class': 'n' }, [ valText(f) ]), E('td', {}, [ chip(w[0], w[1], w[2]) ]) ]);
				}))) ]) ]);
		});
		const ign = Array.isArray(d.ignored) ? d.ignored : [];
		if (ign.length)
			secs.unshift(gpon.notice('warn', E('p', {}, [ _('Stored but never used: %s. The optics tool looks these up under another name, so the driver gets other values.')
				.format(ign.map(function(x) { return x.key + ' = ' + x.raw; }).join(', ')) ])));
		kids.push(gpon.details(_('Every value (%d)').format(fields.length), secs));
		return kids;
	},

	render: function(data) {
		if (!data[0])
			return gpon.settingsNotice(this);
		const goi = data[1] || {};
		const present = !!goi.present;
		let m, s, o;

		m = new form.Map('gpon', _('Optical Calibration (GOI)'),
			_('The laser and receiver calibration this module keeps in its U-Boot environment. Every unit\'s calibration is unique: never copy it from another module.'));
		this.map = m;

		s = m.section(form.NamedSection, 'goi', 'gpon');
		s.anonymous = true;
		s.addremove = false;

		o = s.option(form.DummyValue, '_state', _('Calibration in U-Boot'));
		o.rawhtml = true;
		o.cfgvalue = function() {
			return present
				? '<span class="gpon-badge ok">%s</span>'.format(_('present (%d characters)').format(goi.length || 0))
				: '<span class="gpon-badge err">%s</span>'.format(_('missing'));
		};
		T(o, _('Shows whether the U-Boot variable goi_config contains calibration data. The laser needs this module\'s own calibration for operation on fibre.'));

		if (present) {
			o = s.option(form.Flag, 'overwrite', _('Force Overwrite'),
				_('Warning: a calibration already exists. Overwriting it is strongly discouraged.'));
			o.default = '0';
			T(o, _('Show the import box below only to replace the calibration with this module\'s own backup. Save & Apply writes the new value to the U-Boot environment immediately. The laser uses it from the next reboot.'));
		}
		else {
			o = s.option(form.Flag, 'overwrite', _('Import Calibration'),
				_('No calibration was found. Paste this module\'s calibration below.'));
			o.default = '1';
			T(o, _('Reveals the import box below. Paste this module\'s own calibration backup (the value of its goi_config variable). Save & Apply writes it to the U-Boot environment immediately; the laser uses it from the next reboot.'));
		}
		o.rmempty = false;

		o = s.option(form.TextValue, 'goivalue', _('Calibration Data'),
			'<strong style="color:var(--pp-err-fg, #c62828)">' + _('Warning: wrong calibration data can damage the laser. Use only this module\'s own backup.') + '</strong>');
		o.rows = 12;
		o.wrap = 'soft';
		o.depends('overwrite', '1');
		o.monospace = true;
		o.cfgvalue = function() { return goi.value || ''; };
		o.validate = vGoi;
		o.write = function(section_id, value) {
			let v = String(value).trim();
			if (/@====$/.test(v))
				v += '@';
			return form.TextValue.prototype.write.call(this, section_id, v);
		};
		T(o, _('The calibration block in the goi_config format, on one line: it starts with "begin-base64 644 goi_config@" and ends with "@====@" (or "@===="). It is checked for that shape before saving.'));

		o = s.option(form.Button, '_save_env', _('Save System Calibration to U-Boot'),
			present ? _('Not needed: U-Boot already holds a calibration.') : _('Store the calibration the system is using now in U-Boot.'));
		o.inputtitle = _('Write');      /* an action, not LuCI's Save (the footer's) */
		o.inputstyle = 'apply';
		o.depends('overwrite', '0');
		o.readonly = present;
		o.onclick = function() {
			if (present) {
				gpon.notify(false, _('A calibration already exists in U-Boot. To replace it, enable "Force Overwrite" and paste the new data.'));
				return;
			}
			return gpon.callGoiStore().then(function(r) {
				if (r && r.ok)
					gpon.notify(true, _('The system calibration was saved to U-Boot (%d characters).').format(r.length || 0));
				else
					gpon.notify(false, _('The calibration was not saved: %s').format((r && r.error) || _('unknown error')));
				window.setTimeout(function() { location.reload(); }, 1500);
			});
		};
		T(o, _('Packs the calibration files the system is running with (/etc/config/goi_config and the optic tables) into the U-Boot environment, so that they survive a firmware change. Only possible while U-Boot holds none.'));

		/* the decoded calibration, filled after the page is drawn (one omng run on the unit) */
		const decoded = E('div', { 'class': 'gpon-goi' }, [ E('p', { 'class': 'ppg-empty' }, [ _('Reading the calibration…') ]) ]);
		const self = this;
		window.setTimeout(function() {
			Promise.all([ L.resolveDefault(callGoiDecode(), { error: 'rpc' }), L.resolveDefault(gpon.callStatus(), {}) ]).then(function(r) {
				ppt.content(decoded, self.decoded(r[0] || { error: 'rpc' }, r[1] || {}));
			});
		}, 0);

		/* in simple mode this page is not in the menu (still reachable by URL): one line says so (data[0] loaded gpon) */
		return m.render().then(function(el) {
			const page = E('div', {}, [ decoded, E('h3', {}, [ _('Backup and restore') ]), el ]);
			return gpon.isExpert() ? page : E('div', {}, [ gpon.expertNote(), page ]);
		});
	}
});
