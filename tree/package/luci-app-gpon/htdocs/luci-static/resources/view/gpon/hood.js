// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require ui';
'require rpc';
'require tools.gpon as gpon';
'require tools.gpon_svg as gsvg';
'require tools.pp_live as live';
'require tools.pp_metrics as ppm';
'require tools.pp_widgets as ppw';
'require tools.pp_chart as chart';
'require tools.pp_theme as ppt';
'require tools.pp_pages as ppg';
'require tools.pp_slots as pps';
'require tools.gpon_uboot as ub';
'require tools.pp_qos as ppq';


const SECTIONS = [
	[ 'cpu', 'code', _('SoC & CPU') ], [ 'pe', 'sliders', _('Packet engine') ], [ 'gpon', 'globe', _('GPON') ], [ 'optics', 'light', _('Optics') ],
	[ 'sfp', 'router', _('SFP host') ], [ 'traffic', 'traffic', _('Traffic') ], [ 'qos', 'shield', _('QoS') ], [ 'flash', 'stick', _('Flash') ],
	[ 'memory', 'building', _('Memory') ], [ 'software', 'wrench', _('Software', 'on the stick') ], [ 'identity', 'key', _('Identity', 'stick identity') ]
];
/* a stick block -> its section */
const BLOCK_SEC = { fibre: 'optics', bosa: 'optics', gtc: 'gpon', gpe: 'pe', sgmii: 'sfp', edge: 'sfp', router: 'traffic', cpu: 'cpu', ram: 'memory', flash: 'flash' };
const IRQS = [ 'gtc_ds', 'gtc_us', 'fsqm', 'tmu', 'link', 'config', 'pma_rx', 'pma_tx', 'timer' ];
const LATCH_REPORTED = [ 'alarm.gem_lof', 'alarm.gem_stv', 'alarm.ploam_tx_buffer_error', 'alarm.counter_overflow', 'alarm.loss_of_allocation' ];
const IQ_ROLE = [ _('LAN 0'), _('LAN 1'), _('LAN 2'), _('LAN 3'), _('processor, upstream'), _('GEM unicast'), _('GEM multicast'), 'OMCI', _('processor, downstream') ];
const ALARM_WORD = {
	signal_degrade: _('Signal degraded'), signal_fail: _('Signal failed'), tx_p0_intraburst: _('Light between bursts'), rogue_ont_p0: _('Rogue ONU'),
	temperature_yellow: _('Laser temperature warning'), temperature_red: _('Laser temperature alarm'), bias_overload: _('Bias current overload'),
	tx_current_high: _('Laser current high'), tx_current_low: _('Laser current low'), rx_power_high: _('Receive power too high'), rx_power_low: _('Receive power too low'),
	loss_of_signal: _('Loss of signal'), tx_fault: _('Transmitter fault'), tx_disable_pin: _('TX_DISABLE pin')
};
const callUbootState = rpc.declare({ object: 'luci.gpon', method: 'uboot_state' });
const callFlashMap = rpc.declare({ object: 'luci.gpon', method: 'flash_map' });
const callUbootInspect = rpc.declare({ object: 'luci.gpon', method: 'uboot_inspect' });   /* read-only, on demand */

const ENV_FOLD = 96;
function envValue(v) {
	const s = String(v);
	if (s.length <= ENV_FOLD)
		return E('code', { 'class': 'pph-ed-c' }, [ s ]);
	return E('details', { 'class': 'pph-ed-fold' }, [
		E('summary', {}, [ E('code', { 'class': 'pph-ed-c' }, [ s.slice(0, ENV_FOLD - 30) + '…' ]), ' ',
			E('span', { 'class': 'mut' }, [ N_(s.length, '%d character', '%d characters').format(s.length) ]) ]),
		E('code', { 'class': 'pph-ed-c' }, [ s ]) ]);
}
function envDiffList(diff) {
	const now = function(x) {
		return x.value != null ? envValue(x.value) : E('span', { 'class': 'mut' }, [ N_(x.length || 0, '%d character', '%d characters').format(x.length || 0) ]);
	};
	const row = function(label, val) { return [ E('span', { 'class': 'pph-ed-k' }, [ label ]), E('div', { 'class': 'pph-ed-v' }, [ val ]) ]; };
	const groups = [
		[ 'changed', function(n) { return _('Changed (%d)').format(n); }, function(x) { return row(_('Built in'), envValue(x.default != null ? x.default : '')).concat(row(_('In use'), now(x))); } ],
		[ 'added', function(n) { return _('Added (%d)').format(n); }, function(x) { return row(_('In use'), now(x)); } ],
		[ 'removed', function(n) { return _('Removed (%d)').format(n); }, function(x) { return row(_('Built in'), envValue(x.default != null ? x.default : '')); } ]
	];
	const out = [];
	groups.forEach(function(g) {
		const items = diff.filter(function(x) { return x.status === g[0]; });
		if (!items.length)
			return;
		out.push(E('h5', { 'class': 'pph-ed-h' }, [ g[1](items.length) ]));
		out.push(E('ul', { 'class': 'pph-ed' }, items.map(function(x) {
			return E('li', {}, [ E('code', { 'class': 'pph-ed-n' }, [ x.name ]) ].concat(g[2](x)));
		})));
	});
	return E('div', { 'class': 'pph-eds' }, out);
}
const callProcTop = rpc.declare({ object: 'luci.gpon', method: 'proc_top' });
const callMacTable = rpc.declare({ object: 'luci.gpon', method: 'mac_table' });
const PROC_MS = 30000;
const SFP_JSON = '/var/run/omci-ng/sfp_i2c.json';
const callEvents = rpc.declare({ object: 'luci.gpon', method: 'events_get', params: [ 'slow' ] });

/* a document's text -> its object, or null */
function parseDoc(t) {
	if (typeof t !== 'string' || !t)
		return null;
	try {
		const d = JSON.parse(t);
		return (d && typeof d === 'object') ? d : null;
	}
	catch (e) {
		return null;
	}
}
const REFRESH_MS = 15000;

function injectStyle() {
	ppt.css('hood', [
		'.pph { min-width:0 }',
		'.pph-hero { display:flex; flex-wrap:wrap; align-items:flex-end; justify-content:space-between; gap:.6em 1.2em; margin:0 0 .9em }',
		'.pph-hero h2 { margin:0 0 .25em } .pph-hero p { margin:0; line-height:1.5; max-width:46em }',
		'.pph-stick { border-radius:18px; padding:.9em 1em .7em; margin:0 0 1em; min-width:0; box-sizing:border-box; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.28)); background:var(--background-color-high, transparent) }',
		'.pph-stick .pph-hint { font-size:12px; color:var(--pp-muted-fg, #5f6b7a); margin:.4em 0 0; text-align:center }',
		'.pph .ppw-tiles { margin-bottom:1em }',
		/* the MT picture */
		'.pph-mt { display:grid; grid-template-columns:1fr 1fr; gap:.6em; font-size:12.5px }',
		'.pph-vpe { border-radius:12px; padding:.6em .7em; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); min-width:0 }',
		'.pph-vpe b { display:block; font-size:13.5px } .pph-vpe span { display:block; color:var(--pp-muted-fg, #5f6b7a); line-height:1.4; overflow-wrap:anywhere }',
		'.pph-vpe.on { border-color:var(--primary-color-high, #1976d2); background:color-mix(in srgb, var(--primary-color-high, #1976d2) 7%, transparent) }',
		'.pph-vpe.fw { border-color:var(--success-color-high, #2e7d32); background:color-mix(in srgb, var(--success-color-high, #2e7d32) 7%, transparent) }',
		'.pph-tcs { display:flex; gap:.35em; margin-top:.45em; flex-wrap:wrap }',
		'.pph-tc { font-size:11px; font-weight:600; padding:.1em .45em; border-radius:6px; border:1px solid currentColor; color:var(--pp-muted-fg, #5f6b7a) }',
		'.pph-tc.idle { color:var(--pp-muted-fg, #5f6b7a); border-style:dashed }',
		'.pph-ways { display:grid; grid-template-columns:repeat(4, 1fr); gap:3px; margin:.3em 0 .4em }',
		'.pph-way { height:30px; border-radius:6px; display:flex; align-items:center; justify-content:center; font-size:11.5px; font-weight:600; ' +
			'color:var(--on-primary-color, #fff); background:var(--primary-color-high, #1976d2) }',
		/* every way holds both programs' code — the left half in Linux's colour, the right in the EEPROM firmware's */
		'.pph-way.sh { padding:0; overflow:hidden; background:none }',
		'.pph-way.sh > span { flex:1 1 0; align-self:stretch; display:flex; align-items:center; justify-content:center; font-size:10.5px; ' +
			'color:var(--on-primary-color, #fff); background:var(--primary-color-high, #1976d2) }',
		'.pph-way.sh > span.fw { color:var(--pp-bg, #fff); background:var(--pp-ok-fg, #1b6e2e) }',
		/* the packet processors */
		'.pph-pes { display:grid; grid-template-columns:repeat(3, minmax(0, 1fr)); gap:.5em }',
		'.pph-pe { position:relative; border-radius:12px; padding:.55em .6em .5em; min-width:0; overflow:hidden; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.35)) }',
		'.pph-pe .pph-pf { position:absolute; left:0; bottom:0; right:0; height:0; background:color-mix(in srgb, var(--primary-color-high, #1976d2) 22%, transparent); ' +
			'transition:height .5s cubic-bezier(.2,.8,.2,1) }',
		'.pph-pe > * { position:relative } .pph-pe b { display:block; font-size:12.5px } .pph-pe span { display:block; font-size:15px; font-weight:650; font-variant-numeric:tabular-nums }',
		'.pph-pe.off { color:var(--pp-muted-fg, #5f6b7a); border-style:dashed }',
		'.pph-vms { display:flex; gap:4px; margin-top:.3em } .pph-vms i { width:9px; height:9px; border-radius:50%; background:var(--primary-color-high, #1976d2) }',
		'.pph-pe.off .pph-vms i { background:transparent; border:1px solid currentColor }',
		/* the event timeline */
		'.pph-tl { list-style:none; margin:0; padding:0; font-size:13px; max-height:22em; overflow:auto }',
		'.pph-tl li { display:grid; grid-template-columns:5.2em auto minmax(0, 1fr); gap:.6em; align-items:baseline; padding:.35em 0; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)) }',
		'.pph-tl time { font-variant-numeric:tabular-nums; color:var(--pp-muted-fg, #5f6b7a) } .pph-tl span:last-child { overflow-wrap:anywhere; color:var(--pp-muted-fg, #5f6b7a) }',
		'.pph-big { display:flex; flex-wrap:wrap; gap:.6em 2.2em; margin:0 0 1em }',
		'.pph-big div { min-width:0 } .pph-big b { display:block; font-size:12.5px; font-weight:600; color:var(--pp-muted-fg, #5f6b7a) }',
		'.pph-big span { font-size:2.1em; font-weight:650; font-variant-numeric:tabular-nums; line-height:1.15; white-space:nowrap }',
		'.pph-big small { font-size:.5em; font-weight:600; color:var(--pp-muted-fg, #5f6b7a); margin-left:.25em } .pph-big .pph-pps { font-size:13px; font-weight:600; color:var(--pp-muted-fg, #5f6b7a) }',
		'.pph-ds { color:var(--pph-ds, inherit) } .pph-us { color:var(--pph-us, inherit) }',
		'.pph-tbl { width:100%; border-collapse:collapse; font-size:13px } .pph-tbl th, .pph-tbl td { text-align:left; padding:.4em .6em .4em 0; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)); vertical-align:top; overflow-wrap:anywhere }',
		'.pph-tbl th { font-size:12px; font-weight:600; color:var(--pp-muted-fg, #5f6b7a) } .pph-tbl td.n { font-variant-numeric:tabular-nums; white-space:nowrap }',
		'.pph-scroll { overflow-x:auto; max-width:100% }',
		/* footstrap tags every table and, in its top-bar
		   layout, pins the heading cells with position:sticky at the bar's height. Inside a scrolling box that offset is measured from the
		   BOX, so the heading slid down over the first row and left an empty band (the DDM table's laser-temperature row vanished). In our
		   scrolling boxes the heading sticks to the box's own top. */
		'.pph-scroll :is(.th, th) { top:0 !important }',
		'.pph-code-i { font-family:monospace; font-size:11.5px; overflow-wrap:anywhere; word-break:break-all }',
		/* the U-Boot card's settings that differ (envDiffList) */
		'.pph-ed-h { margin:.75em 0 .15em; font-size:12px; font-weight:650; color:var(--pp-muted-fg, #5f6b7a) }',
		'.pph-ed { list-style:none; margin:0; padding:0; font-size:12.5px }',
		'.pph-ed li { display:grid; grid-template-columns:max-content minmax(0, 1fr); gap:.12em .6em; align-items:baseline; padding:.4em 0; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)) }',
		'.pph-ed-n { grid-column:1 / -1; font-family:monospace; font-size:12px; font-weight:650; overflow-wrap:anywhere; background:none !important; padding:0 !important }',
		'.pph-ed-k { font-size:11.5px; color:var(--pp-muted-fg, #5f6b7a) } .pph-ed-v { min-width:0 } .pph-ed .mut { color:var(--pp-muted-fg, #5f6b7a); font-size:11.5px }',
		'.pph-ed-c { font-family:monospace; font-size:11.5px; overflow-wrap:anywhere; word-break:break-all; white-space:pre-wrap }',
		'.pph-ed-fold > summary { cursor:pointer } .pph-ed-fold[open] > summary > code { display:none }',
		'.pph-shs { display:grid; grid-template-columns:repeat(auto-fit, minmax(min(100%, 280px), 1fr)); gap:.8em; margin:.6em 0 }',
		'.pph-sh { border-radius:12px; padding:.65em .85em; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); min-width:0 }',
		'.pph-subh { margin:1.1em 0 .2em; font-size:14px; font-weight:650 }',
		'.pph-subh2 { margin:.9em 0 .1em; font-size:13px; font-weight:650 }',
		'.pph-rng { font-size:11px; color:var(--pp-muted-fg, inherit); white-space:nowrap; font-variant-numeric:tabular-nums }',
		'.pph-macs { width:100%; margin:8px 0 4px; font-size:13px }',
		'.pph-macs th, .pph-macs td { padding:4px 8px; text-align:left }',
		'.pph-mono { font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace; font-variant-numeric:tabular-nums }',
		'@media (max-width: 560px) { .pph-macs .pph-opt { display:none } .pph-macs th, .pph-macs td { padding:4px 6px } }',
		'.pph-als-grid { display:grid; grid-template-columns:repeat(auto-fill, minmax(170px, 1fr)); gap:6px; margin:4px 0 6px }',
		'.pph-al { border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); border-radius:10px; padding:.4em .6em; min-width:0; font-size:12.5px }',
		'.pph-al b { display:block; font-weight:600; overflow-wrap:anywhere } .pph-al .pph-als { font-weight:650 } .pph-al .pph-aln { float:right; color:var(--pp-muted-fg, inherit) }',
		'.pph-al.on { border-color:var(--pp-err-fg, #c62828); background:color-mix(in srgb, var(--pp-err-fg, #c62828) 10%, transparent) } .pph-al.on .pph-als { color:var(--pp-err-fg, #c62828) }',
		'.pph-al.new { border-color:var(--pp-warn-fg, #ef6c00); background:color-mix(in srgb, var(--pp-warn-fg, #ef6c00) 10%, transparent) }',
		'.pph-tbl .mut { color:var(--pp-muted-fg, inherit) } .ppg-note.pph-warn { color:var(--pp-warn-fg, #ef6c00) }',
		'.pph-al.unk { opacity:.6 } .pph-peak { margin:.4em 0 0; font-size:13px } .pph-peak .mut { color:var(--pp-muted-fg, inherit) }',
		'.pph-sh h4 .mut { color:var(--pp-muted-fg, inherit); font-weight:normal; font-size:12px }',
		'.pph-sh h4 { margin:0 0 .35em; font-size:13.5px; display:flex; flex-wrap:wrap; gap:.4em; align-items:center }',
		'.pph-fill { display:grid; grid-template-columns:auto 1fr auto; gap:.25em .6em; align-items:center; font-size:12px; margin:.35em 0 }',
		'.pph-fill > .bar { height:8px; border-radius:4px; overflow:hidden; background:color-mix(in srgb, currentColor 10%, transparent) }',
		'.pph-fill > .bar > span { display:block; height:100%; background:var(--pp-info-fg, #2b6cb0) }',
		'.pph-fill > .n { font-variant-numeric:tabular-nums; text-align:right }',
		'.pph-slots { display:grid; grid-template-columns:repeat(auto-fit, minmax(min(100%, 260px), 1fr)); gap:.8em; margin:.8em 0 }',
		'.pph-slot { border-radius:12px; padding:.7em .85em; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); min-width:0 }',
		'.pph-slot h4 { display:flex; flex-wrap:wrap; align-items:center; gap:.4em; margin:0 0 .4em; font-size:1em }',
		'.pph-code { font-family:monospace; font-size:12px; line-height:1.5; padding:.55em .7em; border-radius:8px; overflow-wrap:anywhere; ' +
			'background:color-mix(in srgb, currentColor 6%, transparent) }',
		'.pph-chips { display:flex; flex-wrap:wrap; gap:.3em } .pph-chips span { font-size:12px; font-family:monospace; padding:.1em .5em; border-radius:6px; ' +
			'background:color-mix(in srgb, currentColor 7%, transparent) }',
		'.pph-procs td { vertical-align:middle } .pph-procs td.pph-pbar { width:40%; min-width:5em } .pph-pt { height:8px; border-radius:4px; background:color-mix(in srgb, currentColor 8%, transparent); overflow:hidden }',
		'.pph-pt i { display:block; height:100%; border-radius:4px } .pph-sub { font-size:12px; color:var(--pp-muted-fg, #5f6b7a) }',
		'@media (max-width: 600px) { .pph-stick { padding:.6em .5em .5em } .pph-big span { font-size:1.7em } .pph-pes { grid-template-columns:repeat(2, minmax(0, 1fr)) } ' +
			'.pph-tl li { grid-template-columns:4.6em minmax(0, 1fr) } .pph-tl li span:last-child { grid-column:1 / -1 } }',
		'@media (prefers-reduced-motion: reduce) { .pph-pe .pph-pf { transition:none } }'
	]);
}

function pad2(n) {
	return (n < 10 ? '0' : '') + n;
}

function clockOf(ms) {
	if (typeof ms !== 'number' || !isFinite(ms))
		return '—';
	const d = new Date(ms);
	return pad2(d.getHours()) + ':' + pad2(d.getMinutes()) + ':' + pad2(d.getSeconds());
}

function mib(n) {
	return (typeof n === 'number' && n > 0) ? (n / 1048576).toFixed(2) + ' MiB' : '—';
}

function yesNo(b) {
	return b === true ? _('yes') : b === false ? _('no') : '—';
}

function rebootWords(info) {
	const d = info && info.reboot_cause_detail;
	if (!d || !d.cause)
		return null;
	const w = rebootCauseWords(d);
	/* ramoops kept the previous boot's last kernel messages across the reset */
	return (Array.isArray(d.kept_log) && d.kept_log.length) ? E('span', {}, [ w, ' · ', _('its last kernel messages were kept (in the logger report)') ]) : w;
}

function rebootCauseWords(d) {
	const why = {
		non_o5_reboottry: _('the monitor: not registered with the OLT ("Reboot When Not Registered")'),
		fifo_overflow_reboottry: _('the monitor: a driver event queue overflowed'),
		omcid_restarttry: _('omcid kept failing to start'),
		cop_error_reboottry: _('the monitor: a packet-engine (COP) error')
	};
	switch (d.cause) {
	case 'power_on': return _('Power-on: the module was powered up (or the power was cut)');
	case 'rst_pin': return _('The reset pin');
	case 'watchdog': return _('The watchdog: the system stopped responding and the hardware reset it');
	case 'ploam': return _('The operator (a PLOAM message)');
	case 'software':
	case 'software_sys1':
		return (d.reason && why[d.reason]) ? _('A restart by software: %s').format(why[d.reason]) : _('A restart by software (a reboot)');
	case 'watchdog_or_reboot': return _('A reboot, or the watchdog');
	}
	return _('Unknown');
}

function tag(text, lvl) {
	return E('span', { 'class': 'ppg-tag' + (lvl ? ' ' + lvl : '') }, [ text ]);
}


/* a key/value table whose rows are always the same: drawn into `box` the first time (or when `tbl`, the last one drawn, is no
 * longer there: the page was drawn again), its values written after -> the table */
function putKv(box, tbl, rows) {
	if (tbl && tbl.parentNode === box) {
		ppg.kvUpdate(tbl, rows);
		return tbl;
	}
	tbl = ppg.kv(rows);
	ppt.content(box, tbl);
	return tbl;
}

/* a box showing one line instead of its reading: drawn only when `held` (the line drawn last) is not that line -> the line */
function putMsg(box, held, cls, text) {
	if (held && held.parentNode === box && held.textContent === text)
		return held;
	const p = E('p', { 'class': cls }, [ text ]);
	ppt.content(box, p);
	return p;
}

return view.extend({
	load: function() {
		return Promise.all([
			L.resolveDefault(gpon.callInfo(), {}),
			L.resolveDefault(ppg.callSoftware(), {}),
			gpon.release()
		]);
	},

	/* ---------------------------------------------------------------- helpers bound to the page's poller */
	v: function(id) {
		const l = this.P.latest(id);
		return l && typeof l.v === 'number' ? l.v : null;
	},

	openRt: function(ids) {
		ppg.realtimePath().then(function(p) { window.location.href = L.url(p) + '#m=' + [].concat(ids).join(','); });
	},

	tiles: function(ids) {
		const self = this;
		return ppw.tiles(ids.map(function(id) {
			const t = ppw.tile({ live: self.P, id: id, onClick: function() { self.openRt(id); } });
			self.all.push(t);
			return t;
		}));
	},

	/* ---------------------------------------------------------------- SoC & CPU */
	secCpu: function() {
		const P = this.P;
		const irq = ppg.barList({ live: P, rows: IRQS.map(function(n) { return { id: 'irq.' + n + '_hz', label: n }; }) });
		/* an SMP kernel — both VPEs are Linux CPUs; the GPON drivers run on CPU0 only (the island) and every program
		   that calls them is kept there; our EEPROM engine runs on thread context 2 beside ONE of the CPUs (CPU1 unless overridden —
		   away from CPU0's GPON interrupts), waking at each I2C START from the router. Where it is comes from sfp_i2c.json's
		   `engine` (paintEngine); until the first read the badge stands where the SMP image puts it. */
		this.tc2 = [ E('span', { 'class': 'pph-tc fw', 'style': 'display:none' }, [ 'TC2' ]), E('span', { 'class': 'pph-tc fw' }, [ 'TC2' ]) ];
		this.tc3 = E('span', { 'class': 'pph-tc idle' }, [ 'TC3' ]);
		const mt = E('div', { 'class': 'pph-mt' }, [
			E('div', { 'class': 'pph-vpe on' }, [ E('b', {}, [ 'VPE0 · Linux CPU0' ]), E('span', {}, [ _('The GPON drivers run only here. This CPU also runs the kernel, programs that call the drivers (omcid and the logger) and other scheduled tasks.') ]),
				E('div', { 'class': 'pph-tcs' }, [ E('span', { 'class': 'pph-tc' }, [ 'TC0' ]), this.tc2[0] ]) ]),
			E('div', { 'class': 'pph-vpe on' }, [ E('b', {}, [ 'VPE1 · Linux CPU1' ]), E('span', {}, [ _('Everything else — this web page, the network services, the shell — wherever the scheduler places it.') ]),
				E('div', { 'class': 'pph-tcs' }, [ E('span', { 'class': 'pph-tc' }, [ 'TC1' ]), this.tc2[1], this.tc3 ]) ])
		]);
		const ways = E('div', { 'class': 'pph-ways', 'role': 'img', 'aria-label': _('Instruction cache: four ways, shared by both CPUs and the EEPROM engine') },
			[ 0, 1, 2, 3 ].map(function() { return E('div', { 'class': 'pph-way sh' }, [ E('span', {}, [ 'Linux' ]), E('span', { 'class': 'fw' }, [ 'TC2' ]) ]); }));
		this.cpuKv = E('div');
		this.paintCpuKv = function() {
			const i = P.inventory() || {};
			this.cpuTbl = putKv(this.cpuKv, this.cpuTbl, [
				[ _('Processor'), i.cpu_model || 'MIPS 34Kc', _('One MIPS 34Kc core with the MT extension: 2 virtual processors (VPE) and 4 thread contexts (TC).') ],
				[ _('Clock'), (this.clk && this.clk.cpu) ? _('%d MHz').format(this.clk.cpu.mhz) : null,
					_('Read from the chip\'s clock register. There is no faster setting, and the half-speed one stops the processor, so the clock is fixed.') ],
				[ 'BogoMIPS', typeof i.bogomips_x100 === 'number' ? (i.bogomips_x100 / 100).toFixed(2) : null ],
				[ _('Chip'), 'Lantiq FALC ON-S (PEB/PEF 98035)' ],
				[ _('Kernel'), i.kernel || null ],
				[ _('Threads for Linux'), _('Both virtual processors: CPU0 (VPE0) and CPU1 (VPE1)') ],
				[ _('SFP EEPROM engine'), this.engineText(), _('The EEPROM engine on thread context 2: it answers the router on the I2C bus and shares the processor of the CPU it sits beside.') ]
			]);
		};
		this.paintCpuKv();
		return ppg.section({ id: 'cpu', icon: 'code', title: _('SoC & CPU'), rt: [ 'cpu.util0_pm', 'cpu.util1_pm', 'cpu.load1_x100', 'cpu.irq_hz', 'cpu.ctxt_hz' ],
			lead: _('One processor core runs three threads at once: Linux on both virtual processors, and the SFP EEPROM engine beside one of them.'),
			body: [
				this.tiles([ 'cpu.util_pm', 'cpu.util0_pm', 'cpu.util1_pm', 'cpu.load1_x100', 'cpu.ctxt_hz', 'cpu.irq_hz', 'cpu.irq_pm', 'soc.die_c100', 'live.sample_us' ]),
				E('div', { 'class': 'ppg-grid' }, [
					ppg.box(_('Utilisation per CPU'), [ E('div', { 'class': 'ppw-gauges' }, [
						ppw.gauge({ live: P, id: 'cpu.util0_pm', size: 140, title: _('CPU0 · GPON drivers') }).node,
						ppw.gauge({ live: P, id: 'cpu.util1_pm', size: 140, title: _('CPU1') }).node ]) ]),
					ppg.box(_('Interrupts per second, by source'), [ irq.node, this.irqBox = E('div') ]),
					ppg.box(_('CPU and thread assignments'), [ mt, E('p', { 'class': 'ppg-note' }, [ _('TC2 runs the SFP EEPROM engine (sfp_i2c_tc.bin) beside the CPU the table marks; TC3 is not used.') ]) ]),
					ppg.box(_('Instruction cache: 32 KiB in four ways'), [ ways,
						E('p', { 'class': 'ppg-note' }, [ _('Both CPUs and the EEPROM engine share the whole 32 KiB instruction cache; the stock firmware left Linux one 8 KiB way.') ]) ])
				]),
				this.cpuKv
			] });
	},

	secPe: function() {
		const P = this.P;
		this.peCells = [ 0, 1, 2, 3, 4, 5 ].map(function(p) {
			const fill = E('i', { 'class': 'pph-pf' });
			const val = E('span', {}, [ '—' ]);
			const node = E('div', { 'class': 'pph-pe', 'data-pe': String(p) }, [ fill, E('b', {}, [ _('Processor %d').format(p) ]), val,
				E('div', { 'class': 'pph-vms', 'aria-hidden': 'true' }, [ E('i'), E('i'), E('i') ]) ]);
			return { node: node, fill: fill, val: val, p: p };
		});
		this.poolBox = E('div');
		const iq = ppg.barList({ live: P, rows: IQ_ROLE.map(function(r, i) { return { id: 'iqm.q' + i + '_pps', label: _('Queue %d').format(i), sub: r }; }) });
		this.peKv = E('div');
		return ppg.section({ id: 'pe', icon: 'sliders', title: _('Packet engine'),
			rt: [ 'pe.busy_pm', 'pe.0.busy_pm', 'pe.1.busy_pm', 'pe.2.busy_pm', 'pe.3.busy_pm', 'pe.4.busy_pm', 'pe.5.busy_pm', 'pe.pool_free' ],
			lead: _('The GPE forwards traffic in hardware without passing it through Linux. Packets share a buffer. The processors classify and tag them, then the traffic manager shapes outgoing traffic.'),
			body: [
				this.peTiles = this.tiles([ 'pe.busy_pm', 'pe.0.busy_pm', 'pe.1.busy_pm', 'pe.2.busy_pm', 'pe.3.busy_pm', 'pe.4.busy_pm', 'pe.5.busy_pm', 'pe.health' ]),
				E('div', { 'class': 'ppg-grid' }, [
					ppg.box(_('Packet processors'), [ E('div', { 'class': 'pph-pes' }, this.peCells.map(function(c) { return c.node; })),
						E('p', { 'class': 'ppg-note' }, [ _('Each has three virtual machines of four threads. Work fills processor 0 first; the next one takes over only while those before it are full. The shade is how busy it was over the last seconds.') ]) ]),
					ppg.box(_('Shared packet buffer'), [ this.poolBox ]),
					ppg.box(_('Packets into the engine, per queue'), [ iq.node, E('p', { 'class': 'ppg-note' }, [ _('Queue roles are the driver\'s design names.') ]) ])
				]),
				this.tiles([ 'pe.pool_free', 'tmu.free_pdu', 'iqm.occ', 'tmu.occ', 'iqm.drop_ps', 'tmu.drop_ps', 'tmu.us_drop_ps', 'tmu.ds_drop_ps',
					'sce.exc_lost_ps', 'sce.discard_ps' ]),
				this.peKv
			] });
	},

	/* the alarm set `gtcag` reports, read without its acknowledge. Red = active now; amber = the chip
	 * latched it since this page opened (its count moved); the count is since the GTC last started. The PLOAM ones are the
	 * state machine's own flags (no count). Built once, then only classes and texts change. */
	paintAlarms: function() {
		const self = this;
		const ids = ppm.ids().filter(function(id) { return /^alarm\.[a-z_]+$/.test(id) && id !== 'alarm.any' && id !== 'alarm.sets' && id !== 'alarm.latch_resets'; });
		if (!this.alCells) {
			if (!ids.some(function(id) { return self.v(id) !== null; })) {
				if (!this.alNone)
					ppt.content(this.alBox, this.alNone = E('p', { 'class': 'ppg-note' }, [ _('This firmware\'s driver does not report the GTC alarms.') ]));
				return;
			}
			this.alBase = {};
			this.alCells = ids.map(function(id) {
				const m = ppm.get(id), st = E('span', { 'class': 'pph-als' }), n = E('span', { 'class': 'pph-aln' });
				const node = E('div', { 'class': 'pph-al', 'title': m.desc }, [ E('b', {}, [ m.label ]), st, n ]);
				return { id: id, node: node, st: st, n: n };
			});
			ppt.content(this.alBox, [ E('div', { 'class': 'pph-als-grid' }, this.alCells.map(function(c) { return c.node; })),
				E('p', { 'class': 'ppg-note' }, [ _('Red means active. Amber means the condition occurred since the link started and remains flagged until the link restarts. Counts are since the link started.') ]) ]);
		}
		this.alCells.forEach(function(c) {
			const on = self.v(c.id), sets = self.v(c.id + '.sets');
			if (sets !== null && !(c.id in self.alBase))
				self.alBase[c.id] = sets;
			const fresh = sets !== null && sets > self.alBase[c.id];
			const latch = LATCH_REPORTED.indexOf(c.id) >= 0;
			const live = latch ? false : (on === 1);
			const amber = latch ? (on === 1 || fresh) : (on !== 1 && fresh);
			c.node.classList.toggle('on', live);
			c.node.classList.toggle('new', amber);
			c.node.classList.toggle('unk', on === null);
			c.st.textContent = on === null ? '—' : live ? _('Active', 'alarm state') : amber ? _('Latched', 'alarm state') : _('Clear', 'alarm state');
			c.n.textContent = sets ? _('latched %d×').format(sets) : '';      /* a count only once it latched */
		});
	},

	paintPe: function() {
		const P = this.P, inv = P.inventory() || {}, self = this;
		const n = typeof inv.pe_count === 'number' ? inv.pe_count : null;
		this.peCells.forEach(function(c) {
			const on = n === null ? c.p < 4 : c.p < n;
			const raw = self.v('pe.' + c.p + '.busy_pm');
			c.node.classList.toggle('off', !on);
			c.val.textContent = on ? ppm.format('pe.' + c.p + '.busy_pm', raw) : _('off');
			/* the tile of a processor that does not run leaves the row (a config that runs 4 of them) */
			const tl = self.peTiles && self.peTiles.querySelector('[data-id="pe.' + c.p + '.busy_pm"]');
			if (tl)
				tl.style.display = on ? '' : 'none';
			c.fill.style.height = (on && raw !== null ? Math.max(0, Math.min(100, raw / 10)) : 0).toFixed(1) + '%';
		});
		const tot = typeof inv.pool_segments === 'number' ? inv.pool_segments : null;
		const free = this.v('pe.pool_free'), io = this.v('iqm.occ'), eo = this.v('tmu.occ');
		const t = ppt.tokens();
		const parts = [ { label: _('free'), raw: free, colour: t.alpha(t.ok, 0.75) }, { label: _('ingress queues'), raw: io, colour: t.series[2] },
			{ label: _('egress queues'), raw: eo, colour: t.series[4] } ];
		if (tot !== null && free !== null)
			parts.push({ label: _('elsewhere'), raw: Math.max(0, tot - free - (io || 0) - (eo || 0)), colour: t.series[7] });
		/* the peak since the ratchet was armed — a LOWER bound of the true peak, exact within its step */
		const pk = this.v('fsqm.peak_used'), pst = this.v('fsqm.peak_state'), ppool = this.v('fsqm.pool');
		const peak = pk === null ? null : _('Peak since the module started: at least %s (%s of the buffer).').format(
			ppm.format('fsqm.peak_used', pk), ppool ? (100 * pk / ppool).toFixed(pk * 1000 < ppool ? 2 : 1) + ' %' : '—');
		const sq = { parts: parts, total: tot, fmt: 'pe.pool_free' }, shape = parts.length + (peak === null ? '' : '+peak');
		let b = this.pool;
		if (b && b.shape === shape && b.st.node.parentNode === this.poolBox)
			b.st.update(sq);
		else {
			b = this.pool = { shape: shape, st: ppg.stack(sq), peak: document.createTextNode(''), mut: E('span', { 'class': 'mut' }), note: E('p', { 'class': 'ppg-note' }) };
			ppt.content(this.poolBox, [ b.st.node, peak === null ? '' : E('p', { 'class': 'pph-peak' }, [ b.peak, b.mut ]), b.note ]);
		}
		b.peak.data = peak || '';
		b.mut.textContent = pst !== null && pst !== 1 ? ' · ' + ppm.format('fsqm.peak_state', pst) : '';
		b.note.textContent = tot !== null ? _('%d segments of 64 bytes (%s).').format(tot, (tot * 64 / 1048576).toFixed(3) + ' MiB') :
			_('The pool size is not published yet.');
		const tse = [ 0, 1, 2, 3, 4, 5 ].map(function(t) { return self.v('tse.' + t + '.busy_pm'); });
		this.peTbl = putKv(this.peKv, this.peTbl, [
			[ _('Processors'), n !== null ? _('%d of 6 running').format(n) : null ],
			[ _('Clock'), (self.clk && self.clk.gpe) ? _('%s MHz').format(self.clk.gpe.mhz) : null,
				_('Read from the chip\'s clock register. The GPON software is written for 625 MHz, so it stays there.') ],
			[ _('Threads'), typeof inv.pe_vms === 'number' ? _('%d virtual machines × 4 threads per processor').format(inv.pe_vms) : null ],
			[ _('Firmware'), inv.pe_fw_version || null, _('The packet processors\' firmware (lib/firmware), loaded by the driver at start.') ],
			[ _('Coprocessor microcode'), inv.cop_versions || null, _('The six table-search coprocessors: FID, FWD, TAG, TBL, MSF, EXT.') ],
			[ _('Table search engines busy'), tse.some(function(x) { return x !== null; })
				? tse.map(function(x, t) { return t + ': ' + (x === null ? '—' : ppm.format('tse.' + t + '.busy_pm', x)); }).join(' · ') : null,
				_('Experimental: how often each engine reported busy. Ignore this reading if all six report full load without traffic.') ],
			[ _('Tables'), _('9 ingress queues · 256 egress queues · 72 egress ports · 128 schedulers · 256 shapers · 32 T-CONTs') ]
		]);
	},

	/* ---------------------------------------------------------------- GPON */
	secGpon: function() {
		const P = this.P;
		this.stepBox = E('div');
		this.tlBox = E('div', {}, [ E('p', { 'class': 'ppg-empty' }, [ _('Reading the events…') ]) ]);
		this.gponKv = E('div');
		this.tcBox = E('div', {}, [ E('p', { 'class': 'ppg-empty', 'data-wait': '1' }, [ _('Reading the OLT configuration…') ]) ]);
		this.alBox = E('div');
		this.lineKv = E('div');
		return ppg.section({ id: 'gpon', icon: 'globe', title: _('GPON'), rt: [ 'pon.state', 'pon.us_grant_kbps', 'gtc.fec_corr_ps', 'gtc.bip_ps', 'gtc.hec_uncorr_ps' ],
			lead: _('How the module registers with the OLT: from O1 (looking for the signal) to O5 (in service), and how clean the line is.'),
			body: [
				this.stepBox,
				ppw.stateStrip({ live: P, id: 'pon.state', window: '24h' }).node,
				ppg.box(_('The fibre shared with other homes'), [ ppw.fibre({ live: P }).node ]),
				ppg.box(_('This line, as the module measures it'), [ this.lineKv ]),
				this.tiles([ 'pon.state', 'pon.us_grant_kbps', 'pon.us_alloc_ps', 'gtc.eqd', 'gtc.fec_corr_ps', 'gtc.fec_uncorr_ps', 'gtc.bip_ps', 'gtc.hec_corr_ps',
					'gtc.hec_uncorr_ps', 'gtc.drop_ps', 'psm.state' ]),
				ppg.box(_('GTC alarms'), [ this.alBox ]),
				E('div', { 'class': 'ppg-grid' }, [
					ppg.box(_('What happened'), [ this.tlBox ]),
					ppg.box(_('Registration'), [ this.gponKv ])
				]),
				ppg.box(_('T-CONTs and GEM ports'), [ this.tcBox ])
			] });
	},

	paintStepper: function() {
		const st = this.v('pon.state');
		if (st === this.lastState && this.stepBox.firstChild)
			return;
		this.lastState = st;
		const names = [ null, _('Initial'), _('Standby'), _('Serial number'), _('Ranging'), _('Operation') ];
		const stations = [ 1, 2, 3, 4, 5 ].map(function(i) {
			let s = 'wait';
			if (st === null) s = 'unknown';
			else if (st >= 1 && st <= 5) s = i < st ? 'ok' : (i === st ? (st === 5 ? 'ok' : 'info') : 'wait');
			else if (st === 6) s = i < 5 ? 'ok' : 'err';
			else if (st === 7) s = i === 1 ? 'err' : 'wait';
			return { id: 'o' + i, label: 'O' + i, icon: [ null, 'light', 'clock', 'person', 'refresh', 'check' ][i], state: s, caption: names[i],
				panel: [ E('h4', {}, [ ppm.stateLabel(i) ]), E('p', {}, [ ppm.stateWord(i) ]),
					((st === 6 && i === 5) || (st === 7 && i === 1)) ? E('p', {}, [ _('Now: %s.').format(ppm.stateLabel(st)) ]) : '' ] };
		});
		const cur = st >= 1 && st <= 5 ? 'o' + st : (st === 6 ? 'o5' : 'o1');
		ppt.content(this.stepBox, gpon.stepper(stations, { label: _('PON activation'), selected: cur }).node);
	},

	paintEvents: function() {
		const P = this.P, ev = this.events, sec = ev && ev.ngd_events;
		const at = function(ms) { return typeof ms === 'number' && P.stats().offset !== null ? clockOf(P.wall(ms)) : '—'; };
		if (!sec) {
			ppt.content(this.tlBox, E('p', { 'class': 'ppg-empty' }, [ this.events === false ? _('No event record: omci_ngd is not running.') : _('Reading the events…') ]));
		}
		else {
			const rows = [];
			(sec.timeline || []).forEach(function(t) {
				rows.push({ ms: t.mono_ms, what: tag(ppm.stateShort(t.previous) + ' → ' + ppm.stateShort(t.state), ppm.health('pon.state', t.state)),
					text: t.source === 'initial' ? _('state when the record started') : ppm.stateWord(t.state) });
			});
			(sec.alarms || []).forEach(function(a) {
				rows.push({ ms: a.mono_ms, what: tag(a.set ? _('raised') : _('cleared'), a.set ? 'err' : 'ok'), text: ALARM_WORD[a.name] || a.name || String(a.code) });
			});
			/* omci_ngd's Rx-dip observation — the light more than 1.5 dB under its 24-hour mean (ngd_ev.h) */
			(sec.rx_dips || []).forEach(function(d) {
				const db = (d.rx_nw > 0 && d.mean_nw > 0) ? (10 * Math.log10(d.mean_nw / d.rx_nw)).toFixed(1) : null;
				rows.push({ ms: d.mono_ms, what: tag(_('light dip'), 'warn'),
					text: db ? _('Receive power is %s, which is %s dB below its 24-hour mean of %s').format(ppm.format('optic.rx_nw', d.rx_nw), db,
						ppm.format('optic.rx_nw', d.mean_nw)) : _('Receive power fell below its 24-hour mean') });
			});
			rows.sort(function(a, b) { return (b.ms || 0) - (a.ms || 0); });
			/* the list and the PLOAM messages go in together, in ONE replacement: added after it, the box was laid out for a moment
			 * without them, one line shorter, and the page under the reader moved when it grew back. The PLOAM list stays open
			 * when the reader opened it. */
			const was = this.tlBox.querySelector(':scope > details');
			const pl = (sec.ploam || []).slice(0, 12);
			ppt.content(this.tlBox, [ rows.length ? E('ol', { 'class': 'pph-tl' }, rows.slice(0, 24).map(function(r) {
				return E('li', {}, [ E('time', {}, [ at(r.ms) ]), r.what, E('span', {}, [ r.text ]) ]);
			})) : E('p', { 'class': 'ppg-empty' }, [ _('Nothing has happened since the record started.') ]),
			pl.length ? gpon.details(_('PLOAM messages (newest first)'), E('ol', { 'class': 'pph-tl' }, pl.map(function(m) {
				return E('li', {}, [ E('time', {}, [ at(m.last_ms || m.mono_ms) ]), tag(m.dir === 'us' ? '↑ ' + _('to the OLT') : '↓ ' + _('from the OLT')),
					E('span', {}, [ (m.name || ('#' + m.id)) + (m.count > 1 ? ' ×' + m.count : '') + (m.info ? ' · ' + m.info : '') ]) ]);
			})), { open: !!(was && was.open) }) : null ]);
		}
		const g = sec && sec.gtc || {}, inv = P.inventory() || {};
		const onuId = typeof inv.onu_id === 'number' ? inv.onu_id : (typeof g.onu_id === 'number' ? g.onu_id : null);
		const inf = this.info || {};
		const olt = [ inf.olt_vendor_name || inf.olt_vendor, inf.olt_equipment, inf.olt_version ].filter(function(x) { return x; }).join(' · ') || null;
		/* the since-boot peak of the upstream the OLT grants — the stick's upload ceiling once a speed test ran */
		const gp = P.peaks()['pon.us_grant_kbps'];
		/* FEC + response time come from the SLOW inventory poll (onu gtcsg -> live_inv.json ds_fec/us_fec/response_time),
		   NOT the CHANGE-event gtc object (null until a GTC transition) — which is why these read "—". Fall back to the event. */
		const dsFec = (typeof inv.ds_fec === 'boolean') ? inv.ds_fec : (g.ds_fec != null ? !!g.ds_fec : null);
		const usFec = (typeof inv.us_fec === 'boolean') ? inv.us_fec : (g.us_fec != null ? !!g.us_fec : null);
		const rt = (typeof inv.response_time === 'number') ? inv.response_time : (typeof g.response_time === 'number' ? g.response_time : null);
		const num = function(x) { return typeof x === 'number'; };
		const np = this.v('pon.ds_ports'), ne = this.v('pon.ds_ports_enc');
		const enc = (this.v('pon.state') !== 5 || !num(np) || !num(ne) || np === 0) ? null
			: (ne >= np) ? _('On: all data ports (%d)').format(np) : (ne === 0) ? _('Off') : _('On: data ports %d of %d').format(ne, np);
		const al = this.v('pon.us_alloc_ps'), rf = this.v('pon.us_refused_ps');
		const grants = !num(al) ? null : (num(rf) && rf > 0)
			? _('%s · refused: %s').format(ppm.format('pon.us_alloc_ps', al), ppm.format('pon.us_refused_ps', rf)) : ppm.format('pon.us_alloc_ps', al);
		const fc = this.v('gtc.fec_corr_ps'), fu = this.v('gtc.fec_uncorr_ps');
		const fec = (dsFec === false) ? _('Error correction is off on this line') : !num(fc) ? null
			: (num(fu) && fu > 0) ? _('Repaired: %s · lost: %s').format(ppm.format('gtc.fec_corr_ps', fc), ppm.format('gtc.fec_uncorr_ps', fu))
			: _('Repaired: %s · none lost').format(ppm.format('gtc.fec_corr_ps', fc));
		const le = this.v('lane.rx_err_ps'), la = this.v('lane.loss_absorbed'), ld = this.v('lane.loss_down');
		const lane = [ !num(le) ? null : (le > 0) ? _('Code errors: %s').format(ppm.format('lane.rx_err_ps', le)) : _('No code errors'),
			(num(la) && num(ld)) ? _('Brief losses without a link drop (%d) · link drops (%d)').format(la, ld) : null ].filter(function(x) { return x; }).join(' · ') || null;
		/* the upstream pause (the live row lane.pause) and, beside it, what the upstream queues dropped: the pair says whether
		   the router is being held back and whether packets are still lost at the module */
		const lp = this.v('lane.pause'), ud = this.v('tmu.us_drop_ps');
		const hold = !num(lp) ? null : [ ppm.format('lane.pause', lp),
			(num(ud) && ud > 0) ? _('upload packets dropped: %s').format(ppm.format('tmu.us_drop_ps', ud)) : null ].filter(function(x) { return x; }).join(' · ');
		ppt.content(this.lineKv, ppg.kv([
			[ _('Downstream encryption'), enc, _('Whether the OLT encrypts what it sends to this home. Every home on the fibre receives the same light, so only encryption keeps another home\'s equipment from reading it. The operator decides; TV sent to every home and the management channel are not counted.') ],
			[ _('Upstream grants'), grants, _('How many upstream transmission grants the OLT gives the module each second and how many it could not use. Refused grants during an upload mean timing between the module and the OLT is limiting the upload.') ],
			[ _('Errors on the fibre'), fec, _('Downstream bit errors corrected and blocks that could not be corrected. Corrected errors are normal on a long or weak link. Uncorrectable blocks mean data loss. Clean the connector and check the fibre.') ],
			[ _('Link to the router'), lane, _('The electrical link between the module and the router\'s cage. The counts distinguish code errors, brief losses of sync and losses that brought the port down. Errors here point to the cage, its contacts or the router, not the fibre.') ],
			[ _('Upload hold-back'), hold, _('The module\'s upload queue is short. When it fills, the module drops packets, and uploads to far servers slow down. With the hold-back on, the module sends the router PAUSE frames so that the router waits instead. It works when the router accepts PAUSE frames (flow control) on the port the module is in. Where it does not, switch flow control on at the router. The setting is among the last-resort settings on the Connection page.') ]
		]));
		ppt.content(this.gponKv, ppg.kv([
			[ _('ONU-ID'), onuId !== null ? String(onuId) : null, _('The number the operator gave this module when it registered.') ],
			[ _('Peak granted upstream rate'), (gp && typeof gp.v === 'number') ? ppm.format('pon.us_grant_kbps', gp.v) : null,
				_('The highest upstream rate the OLT has granted this module since start-up (over one second). Run a speed test to see the subscription\'s upload rate.') ],
			[ _('Equalisation delay'), ppm.format('gtc.eqd', this.v('gtc.eqd')), _('The equalisation delay the OLT assigned, so every ONU\'s bursts arrive on time.') ],
			[ _('Downstream FEC'), dsFec != null ? (dsFec ? _('On') : _('Off')) : null,
				_('Forward error correction on the downstream — the operator\'s OLT decides whether to use it.') ],
			[ _('Upstream FEC'), usFec != null ? (usFec ? _('On') : _('Off')) : null,
				_('Forward error correction on the upstream — the operator\'s OLT decides whether to use it.') ],
			[ _('Response time'), rt != null ? String(rt) : null,
				_('The ONU response time the operator\'s OLT measured for this module (a raw GTC value).') ],
			[ _('OLT identity'), olt, _('The OLT\'s identity, as it reports it over OMCI.') ],
			[ _('Power saving state'), ppm.format('psm.state', this.v('psm.state')) ]
		]));
	},

	paintModel: function() {
		const m = this.svc;
		/* the ONU-ID (inventory, gtcsg) lets the panel name the OMCI channel's default T-CONT instead of counting it */
		const inv = this.P.inventory() || {};
		this.qos.update(m, this.hw, { onuId: typeof inv.onu_id === 'number' ? inv.onu_id : null, peaks: this.P.peaks() });
		this.paintServices();
		/* not_available: omcid has compiled no Service Map yet (no OLT has provisioned anything): the empty table's sentence below */
		if (!m || (m.error && m.error !== 'not_available')) {
			ppt.content(this.tcBox, E('p', m ? { 'class': 'ppg-empty' } : { 'class': 'ppg-empty', 'data-wait': '1' }, [ !m ? _('Reading the OLT configuration…') : _('The services could not be read.') ]));
			return;
		}
		/* the T-CONTs the OLT set up: every one a service uses, and every one with an Alloc-ID outside every service */
		const pv = ppq.prov(m.error ? null : m);
		const tc = Object.keys(pv.tconts).map(function(k) { return pv.tconts[k]; }).sort(function(a, b) { return a.inst - b.inst; });
		const g = this.tcg, by = {}, self = this;
		if (g && Array.isArray(g.allocs))
			g.allocs.forEach(function(a) { by[a.alloc] = a; });
		const grant = function(alloc) {
			if (!g) return '—';
			const a = alloc != null ? by[alloc] : null;
			if (!a || !a.hits) return E('span', { 'class': 'mut' }, [ _('none seen') ]);
			return ppm.format('pon.us_grant_kbps', a.kbps) + ' · ' + _('%s of frames').format(Math.min(100, Math.round(a.share_pm / 10)) + ' %');
		};
		const tcRows = tc.map(function(t) {
			const gems = pv.gems.filter(function(e) { return (e.g && e.g.tcont && e.g.tcont.inst === t.inst) || e.tcont === t.inst; }).map(function(e) { return 'GEM ' + e.id; });
			return E('tr', {}, [ E('td', { 'class': 'n' }, [ t.alloc_id != null ? String(t.alloc_id) : '—' ]), E('td', { 'class': 'n' }, [ String(t.inst) ]),
				E('td', { 'title': t.used ? _('A service sends its upstream through this T-CONT.') : _('The OLT gave this T-CONT an Alloc-ID, but no service uses it.') }, [
					t.used ? tag(_('in use'), 'ok') : tag(_('no service')) ]),
				E('td', {}, [ gems.join(', ') || '—' ]),
				E('td', { 'class': 'n' }, [ t.alloc_id != null ? grant(t.alloc_id) : '—' ]) ]);
		});
		/* the OMCI channel's own Alloc-ID (= the ONU-ID) is not one of the provider's T-CONTs: its own row when it was granted */
		const omcc = g && Array.isArray(g.allocs) ? g.allocs.filter(function(a) { return a.omcc && a.hits; })[0] : null;
		if (omcc)
			tcRows.push(E('tr', {}, [ E('td', { 'class': 'n' }, [ String(omcc.alloc) ]), E('td', {}, [ '—' ]), E('td', {}, [ tag(_('management channel'), 'info') ]),
				E('td', {}, [ 'OMCI' ]), E('td', { 'class': 'n' }, [ grant(omcc.alloc) ]) ]));
		const notes = [];
		if (g) {
			notes.push(E('p', { 'class': 'ppg-note' }, [ _('Granted now: measured over %d frames, once a minute. All Alloc-IDs together: %s; the total upstream the OLT grants: %s.').format(
				g.samples, ppm.format('pon.us_grant_kbps', g.sum_kbps), ppm.format('pon.us_grant_kbps', self.v('pon.us_grant_kbps'))) ]));
			const bad = g.tcont_changed || (g.entries_nonzero > 0 && (2 * (g.entries_torn + g.entries_invalid) >= g.entries_nonzero)) || g.ids_dropped > 0;
			if (bad)
				notes.push(E('p', { 'class': 'ppg-note pph-warn' }, [ _('This reading may be off: the T-CONT set-up changed during it, or many grant entries could not be read cleanly.') ]));
		}
		ppt.content(this.tcBox, tc.length ? [ E('div', { 'class': 'pph-scroll' }, [ E('table', { 'class': 'pph-tbl' }, [
			E('tr', {}, [ E('th', {}, [ 'Alloc-ID' ]), E('th', {}, [ _('T-CONT') ]), E('th', {}, [ _('State') ]), E('th', {}, [ _('GEM ports') ]), E('th', {}, [ _('Granted now') ]) ]) ].concat(tcRows)) ]) ].concat(notes)
			: E('p', { 'class': 'ppg-empty' }, [ _('No T-CONT is set up yet.') ]));
		this.paintEvents();
	},

	/* the per-service bars: the sampler's GEM indices named through qos_hw (index ↔ GEM port ID) and the Service Map's services */
	paintServices: function() {
		const m = this.svc, hw = this.hw, inv = this.P.inventory() || {};
		const inUse = Array.isArray(inv.gem_in_use) ? inv.gem_in_use : null;
		const map = ppq.gemMap(m, hw, inUse);
		const key = JSON.stringify(map) + '|' + (inUse ? inUse.join(',') : '-') + '|' + (m ? 1 : 0) + (hw ? 1 : 0);
		if (key === this.svcKey)
			return;
		this.svcKey = key;
		if (this.svcBars) {
			this.svcBars.destroy();
			this.svcBars = null;
		}
		if (map.length) {
			this.svcBars = ppq.serviceBars({ live: this.P, rows: map });
			ppt.content(this.svcBox, [ this.svcBars.node, E('p', { 'class': 'ppg-note' }, [ _('Counted by the packet engine for each GEM port: ↓ from the OLT, ↑ to the OLT.') ]) ]);
			return;
		}
		ppt.content(this.svcBox, E('p', { 'class': 'ppg-empty' }, [ (!m && !hw) ? _('Reading the OLT configuration…')
			: inUse === null ? _('This firmware\'s sampler does not count traffic per GEM port yet.')
			: _('No GEM port has carried traffic since the module started, and the chip lists none.') ]));
	},

	/* ---------------------------------------------------------------- Optics */
	secOptics: function() {
		const P = this.P;
		this.optKv = E('div');
		return ppg.section({ id: 'optics', icon: 'light', title: _('Optics'), rt: [ 'optic.rx_nw', 'optic.tx_nw', 'optic.bias_ua', 'optic.mod_ua', 'optic.vcc_mv' ],
			lead: _('The BOSA: a photodiode for the light coming down at 1490 nm and a laser sending up at 1310 nm, on the same fibre.'),
			body: [
				E('div', { 'class': 'ppg-grid' }, [
					ppg.box(_('Receive power'), [ this.lightIn().node, this.lightLeg, this.lightLevels ]),
					ppg.box(_('Laser temperature'), [ ppw.gauge({ live: P, id: 'optic.laser_c100', min: 0, max: 10000, size: 160 }).node ]),
					ppg.box(_('Chip temperature'), [ ppw.gauge({ live: P, id: 'soc.die_c100', min: 0, max: 12000, size: 160 }).node ])
				]),
				this.tiles([ 'optic.rx_nw', 'optic.tx_nw', 'optic.tx_on', 'optic.bias_ua', 'optic.mod_ua', 'optic.laser_c100', 'optic.vcc_mv', 'pon.los', 'pon.lol' ]),
				this.optKv
			] });
	},

	/* the Receive power window with the levels this unit and the router act on (▼ the stick, ▲ the router), a legend, and every
	 * level in a table (the ones outside the bar too) */
	lightIn: function() {
		const w = ppg.dbmWindow({ live: this.P, id: 'optic.rx_nw', title: _('Normal range for this receiver: −28 to −8 dBm (ITU-T class B+). Outside it the connection may fail.') });
		this.lightLeg = E('div', {}, [ gpon.lightLegend([]) ]);
		this.lightLevels = E('div');
		const self = this;
		gpon.lightLimits().then(function(lim) {
			const list = gpon.lightMarkList(lim);
			gpon.lightMarks(w.bar, list, w.pos, w.geo);
			ppt.content(self.lightLeg, gpon.lightLegend(list));
			ppt.content(self.lightLevels, list.length ? gpon.details(_('Every level'), gpon.lightTable(lim)) : '');
		});
		return w;
	},

	paintOptKv: function() {
		const o = (this.events && this.events.ngd_events && this.events.ngd_events.optic) || {};
		const age = o.laser_age_s;
		ppt.content(this.optKv, ppg.kv([
			[ _('Wavelengths'), _('1490 nm down · 1310 nm up') ],
			[ _('Receiver window (class B+)'), ppt.minus() + '28 … ' + ppt.minus() + '8 dBm' ],
			[ _('Transmitter window (class B+)'), '+0.5 … +5 dBm' ],
			/* read from the optics driver when omci_ngd subscribes (state, mode, laser age, the pin wiring), then kept
			   up to date by its events; the two pin LEVELS have no driver call, so they are known only once an event reports them */
			[ _('Optics state'), o.state_name || null, _('The optics driver\'s state machine; "run" = the laser is calibrated and in service.') ],
			[ _('Laser servo'), o.servo_active === true ? _('working: it keeps the laser power and modulation steady') : o.servo_active === false ? _('idle') : null,
				_('The control loop that adjusts the laser\'s bias and modulation currents as the temperature changes. It runs while the optics are in service.') ],
			[ _('Laser operating time'), typeof age === 'number' ? (age >= 172800 ? _('%d days').format(Math.floor(age / 86400)) : _('%d hours').format(Math.floor(age / 3600))) : null,
				_('How long the laser has been on over its whole life, as the optics driver counts it (it is saved in the calibration).') ],
			[ _('Transmitter fault'), o.tx_fault_wired === false ? _('not wired on this module') : o.tx_fault === true ? _('yes') : o.tx_fault === false ? _('no') : _('no change reported'),
				_('The TX_FAULT pin the module raises towards the router. Known when it changes.') ],
			[ _('TX_DISABLE pin'), o.tx_disable_wired === false ? _('not wired on this module') : o.tx_disable_pin != null ? (+o.tx_disable_pin ? _('1: the router requests the laser off') : _('0: laser allowed')) : _('no change reported'),
				_('The router\'s laser switch. Known when it changes.') ]
		]));
	},

	/* ---------------------------------------------------------------- SFP host */
	secSfp: function() {
		this.sfpBox = E('div', {}, [ E('p', { 'class': 'ppg-empty' }, [ _('Reading the EEPROM record…') ]) ]);
		return ppg.section({ id: 'sfp', icon: 'router', title: _('SFP host'), rt: [ 'uni.link', 'optic.vcc_mv' ],
			lead: _('The module\'s electrical side: the SGMII lane to the router, and the SFP EEPROM the router reads to learn what it holds.'),
			body: [
				this.tiles([ 'uni.link', 'uni.duplex', 'optic.vcc_mv' ]),
				this.sfpBox
			] });
	},

	engineText: function() {
		const e = this.sfp && this.sfp.sfp_i2c && this.sfp.sfp_i2c.engine;
		if (!e || typeof e.vpe !== 'number')
			return this.sfp === false ? _('not reported') : null;
		return e.shared ? _('thread context %d, beside CPU%d').format(e.tc, e.vpe) : _('thread context %d, on VPE%d alone').format(e.tc, e.vpe);
	},
	paintEngine: function() {
		const e = this.sfp && this.sfp.sfp_i2c && this.sfp.sfp_i2c.engine;
		if (this.tc2 && e && (e.vpe === 0 || e.vpe === 1)) {
			this.tc2[0].style.display = e.vpe === 0 ? '' : 'none';
			this.tc2[1].style.display = e.vpe === 1 ? '' : 'none';
		}
		if (this.paintCpuKv)
			this.paintCpuKv();
	},

	paintSfp: function() {
		const d = this.sfp && this.sfp.sfp_i2c;
		if (!d) {
			ppt.content(this.sfpBox, E('p', { 'class': 'ppg-empty' }, [ this.sfp === false ? _('No EEPROM record: the sfp_i2c daemon is not running.') : _('Reading the EEPROM record…') ]));
			return;
		}
		const self = this, dd = d.ddm || {};
		const fx = function(v, n, u) { return typeof v === 'number' ? v.toFixed(n) + ' ' + u : '—'; };
		const dbmOf = function(mw) { return typeof mw === 'number' && mw > 0 ? ppt.signed((10 * Math.log10(mw)).toFixed(1)) + ' dBm' : (mw === 0 ? _('No light') : '—'); };
		const row = function(l, host, ours) { return E('tr', {}, [ E('td', {}, [ l ]), E('td', { 'class': 'n' }, [ host ]), E('td', { 'class': 'n' }, [ ours ]) ]); };
		const ddm = E('div', { 'class': 'pph-scroll' }, [ E('table', { 'class': 'pph-tbl' }, [
			E('tr', {}, [ E('th', {}, [ '' ]), E('th', {}, [ _('The router reads') ]), E('th', {}, [ _('Inside the module now') ]) ]),
			row(_('Temperature (laser)'), fx(dd.temp_c, 1, '°C'), ppm.format('optic.laser_c100', self.v('optic.laser_c100'))),
			row(_('Supply voltage'), fx(dd.vcc_v, 2, 'V'), ppm.format('optic.vcc_mv', self.v('optic.vcc_mv'))),
			row(_('Laser bias current'), fx(dd.bias_ma, 2, 'mA'), ppm.format('optic.bias_ua', self.v('optic.bias_ua'))),
			row(_('Transmit power'), dbmOf(dd.tx_mw), ppm.format('optic.tx_nw', self.v('optic.tx_nw'))),
			row(_('Receive power'), dbmOf(dd.rx_mw), ppm.format('optic.rx_nw', self.v('optic.rx_nw')))
		]) ]);
		const a = d.a2_110 || {}, id = d.identity || {}, hw = d.host_writes || {};
		const byChip = Array.isArray(d.eeprom_addr) && d.eeprom_addr[0] === 0xFF;
		/* A0h LISTENING (0x80 | its address): the census of the router's bus did not decide, and the router has not read since —
		 * the emulated identity below is only what the module answers if nothing else does */
		const listening = Array.isArray(d.eeprom_addr) && !byChip && (d.eeprom_addr[0] & 0x80) !== 0;
		const sid = this.sid || {}, chip = sid.eeprom || {}, cu = sid.user_set || {};
		const noDdm = byChip && typeof chip.chip_diag === 'number' && ((chip.chip_diag & 0x40) === 0 || chip.chip_sff8472 === 0);
		const cmds = (d.host_commands || []).slice(0, 8);
		ppt.content(this.sfpBox, [ E('div', { 'class': 'ppg-grid' }, [
			ppg.box(_('What the router reads (DDM)'), [ ddm, E('p', { 'class': 'ppg-note' }, [ noDdm
				? _('The module\'s EEPROM chip tells the router it has no live readings, so the router does not read these.')
				: _('The router\'s numbers are refreshed every 5 s; the module\'s every second.') ]) ]),
			ppg.box(_('Status bits the router sees'), [ ppg.kv([
				[ 'RX_LOS', yesNo(a.rx_los) ], [ 'TX_FAULT', yesNo(a.tx_fault) ], [ 'TX_DISABLE', yesNo(a.tx_disable_state) ], [ _('Data not ready'), yesNo(a.data_not_ready) ],
				[ _('Alarm flags'), typeof d.alarm_flags === 'number' ? '0x' + d.alarm_flags.toString(16) : null ],
				[ _('Warning flags'), typeof d.warning_flags === 'number' ? '0x' + d.warning_flags.toString(16) : null ]
			]) ]),
			byChip ? ppg.box(_('Identity reported by the EEPROM'), [ ppg.kv([
				[ _('Vendor'), String(cu.chip_vendor || '').trim() || null ], [ _('Part number'), String(cu.chip_pn || '').trim() || null ]
			]), E('p', { 'class': 'ppg-note' }, [ (chip.chip_valid === false) ? _('The module\'s own EEPROM chip answers the router, but it holds no identity a router can use.')
				: _('Read from the module\'s own EEPROM chip, which answers the router.') ]) ])
			: ppg.box(listening ? E('span', {}, [ _('Identity reported by the EEPROM'), ' ', gpon.tipBadge(
				_('The router has not read the module yet. If the board has its own EEPROM chip, the router gets that chip\'s identity, not this one.')) ])
				: _('Identity reported by the EEPROM'), [ ppg.kv([
				[ _('Vendor'), id.vendor || null ], [ _('Part number'), id.part_number || null ], [ _('Revision', 'hardware revision'), id.revision || null ],
				[ _('Serial number'), id.vendor_sn || null ], [ _('Date code'), id.date_code || null ]
			]) ]),
			ppg.box(_('Writes by the router'), [ ppg.kv([
				[ _('Writes'), typeof hw.count === 'number' ? String(hw.count) : null ], [ _('Last written'), hw.last || null ]
			]), cmds.length ? E('ol', { 'class': 'pph-tl' }, cmds.map(function(c) {
				return E('li', {}, [ E('time', {}, [ 'A2:' + c.byte ]), tag('0x' + (+c.value).toString(16)), E('span', {}, [ c.action || '' ]) ]);
			})) : E('p', { 'class': 'ppg-note' }, [ _('The router has sent no command.') ]) ]),
			this.readsBox(d)
		]) ]);
	},

	/* which parts of the EEPROM the router has read, and when (the emulator's read map, drained every second
	 * by sfp_i2c), and how busy the EEPROM engine is (its counter words). The vendor firmware needs its measuring copy for both;
	 * with the original one the map stays empty and the counters are "not present". */
	readsBox: function(d) {
		const hr = d.host_reads || {}, up = this.sfp && typeof this.sfp.uptime_s === 'number' ? this.sfp.uptime_s : null;
		const when = function(b) {
			if (!b) return '—';
			if (typeof b.last_seen_s !== 'number') return _('not read since the module started');
			const ago = up !== null ? Math.max(0, up - b.last_seen_s) : null;
			if (ago === null) return _('read');
			if (ago < 2) return _('read now');
			if (ago < 90) return _('read %d s ago').format(ago);
			if (ago < 5400) return _('read %d min ago').format(Math.round(ago / 60));
			if (ago < 129600) return _('read %d h ago').format(Math.round(ago / 3600));
			return _('read %d days ago').format(Math.round(ago / 86400));
		};
		/* the label, and under it the bytes it covers (not translated: the SFF-8472 address and offsets) */
		const lab = function(t, rng) { return E('span', {}, [ t, E('div', { 'class': 'pph-rng' }, [ rng ]) ]); };   /* one node: kv() does not flatten */
		const rows = [
			[ lab(_('Identity block'), 'A0 0–127'), hr.a0 ? when(hr.a0.identity) : null ],
			[ lab(_('Vendor block'), 'A0 128–255'), hr.a0 ? when(hr.a0.vendor) : null ],
			[ lab(_('Alarm and warning levels'), 'A2 0–95'), hr.a2 ? when(hr.a2.thresholds) : null ],
			[ lab(_('Live readings'), 'A2 96–127'), hr.a2 ? when(hr.a2.ddm_status) : null ],
			[ lab(_('User block'), 'A2 128–255'), hr.a2 ? when(hr.a2.upper) : null ]
		];
		const v = d.vpe1, dl = v && v.delta;
		let busy = null;
		if (v && v.present === true)
			busy = dl && typeof dl.busy_permille === 'number'
				? (dl.busy_permille / 10).toFixed(1) + ' % · ' + _('%d transactions in %d s').format(dl.txn || 0, Math.round((dl.ms || 0) / 1000))
				: _('counting…');
		else if (v && v.present === false)
			busy = _('not counted by this firmware');
		rows.push([ _('EEPROM emulator busy'), busy, _('How much of the time the EEPROM engine — a hardware thread beside one of the CPUs — spends answering the router on the I2C bus.') ]);
		const kids = [ ppg.kv(rows) ];
		if (!hr.a0 && !hr.a2)
			kids.push(E('p', { 'class': 'ppg-note' }, [ _('The read map is not available yet.') ]));
		kids.push(E('p', { 'class': 'ppg-note' }, [ _('A router reads the identity once when the module is plugged in, and the live readings every few seconds if it shows them.') ]));
		return ppg.box(_('Reads by the router'), kids);
	},

	/* ---------------------------------------------------------------- Traffic */
	secTraffic: function() {
		const P = this.P;
		this.bigDs = E('span', { 'class': 'pph-ds' }, [ '—', E('small') ]);   /* the number, then its unit (paintTraffic) */
		this.bigUs = E('span', { 'class': 'pph-us' }, [ '—', E('small') ]);
		this.bigDsP = E('span', { 'class': 'pph-pps' });
		this.bigUsP = E('span', { 'class': 'pph-pps' });
		this.svcBox = E('div', {}, [ E('p', { 'class': 'ppg-empty' }, [ _('Reading the OLT configuration…') ]) ]);
		this.macBox = E('div', {}, [ E('p', { 'class': 'ppg-empty' }, [ _('Reading the address table…') ]) ]);
		const c = chart.create({ live: P, title: _('The last 5 minutes'), window: '5m', windows: [ '5m' ], height: 220,
			series: [ { id: 'uni.tx_kbps', axis: 'left' }, { id: 'uni.rx_kbps', axis: 'left' } ] });
		this.charts.push(c);
		return ppg.section({ id: 'traffic', icon: 'traffic', title: _('Traffic'), rt: [ 'uni.tx_kbps', 'uni.rx_kbps', 'uni.tx_pps', 'uni.rx_pps' ],
			lead: _('Everything between the operator and the router, counted by the port to the router.'),
			body: [
				E('div', { 'class': 'pph-big' }, [
					E('div', {}, [ E('b', {}, [ _('Down, to the router') ]), this.bigDs, E('div', {}, [ this.bigDsP ]) ]),
					E('div', {}, [ E('b', {}, [ _('Up, to the OLT') ]), this.bigUs, E('div', {}, [ this.bigUsP ]) ])
				]),
				c.node,
				ppg.box(_('Per service'), [ this.svcBox ]),
				ppg.box(_('Devices the module has learned'), [ this.macBox ]),
				this.tiles([ 'net.conntrack' ])
			] });
	},

	paintTraffic: function() {
		const big = function(el, arrow, id, raw) { const x = ppm.parts(id, raw); el.firstChild.data = arrow + x.num; el.lastChild.textContent = x.unit || ''; el.lastChild.hidden = !x.unit; };
		const t = ppt.tokens();
		this.root.style.setProperty('--pph-ds', t.series[6]);
		this.root.style.setProperty('--pph-us', t.series[3]);
		big(this.bigDs, '↓ ', 'uni.tx_kbps', this.v('uni.tx_kbps'));
		big(this.bigUs, '↑ ', 'uni.rx_kbps', this.v('uni.rx_kbps'));
		this.bigDsP.textContent = ppm.format('uni.tx_pps', this.v('uni.tx_pps'));
		this.bigUsP.textContent = ppm.format('uni.rx_pps', this.v('uni.rx_pps'));
	},

	paintMacs: function() {
		const m = this.macs;
		if (!this.macBox || m === undefined) return;
		if (!m || m.error) {
			ppt.content(this.macBox, E('p', { 'class': 'ppg-note' }, [ (m && m.error === 'absent')
				? _('This firmware\'s driver does not list the learned addresses.')
				: _('The address table could not be read.') ]));
			return;
		}
		const macs = (m.entries || []).filter(function(e) { return e.kind === 'mac'; });
		const sideTxt = function(s) { return s === 'uni' ? _('local side') : s === 'ani' ? _('operator\'s side') : '—'; };
		const fails = Array.isArray(m.learning_fail) ? m.learning_fail.filter(function(f) { return typeof f.count === 'number'; }) : [];
		const failN = fails.reduce(function(a, f) { return a + f.count; }, 0);
		const ani = macs.filter(function(e) { return e.side === 'ani'; }).length;
		const kids = [ ppg.kv([
			[ _('On the local side'), m.behind ? _('%d devices, %d with traffic').format(m.behind.entries, m.behind.active) : null,
				_('Addresses learned on the bridge ports toward the router: the router, and anything it bridges through.') ],
			[ _('On the OLT side'), m.behind ? String(ani) : null, _('Addresses learned from the fibre side, such as the operator\'s gateway.') ],
			[ _('Table full'), fails.length ? (failN ? N_(failN, '%d address could not be learned', '%d addresses could not be learned').format(failN) : _('never')) : null,
				_('The packet engine counts each address it could not learn because the table or the port\'s limit was full.') ]
		]) ];
		/* the table sits in a fold: open while it is short, closed when the PON has many devices, and as the reader left it
		 * once he has touched it (the list is drawn again every minute) */
		const was = this.macBox.querySelector(':scope > details');
		if (macs.length)
			kids.push(gpon.details(_('Addresses (%d)').format(macs.length), E('table', { 'class': 'table pph-macs' }, [
				E('tr', { 'class': 'tr table-titles' }, [ [ _('Address') ], [ _('Side') ], [ _('Bridge port'), 1 ], [ _('Traffic') ], [ _('Kind'), 1 ] ].map(function(t) {
					return E('th', { 'class': t[1] ? 'th pph-opt' : 'th' }, [ t[0] ]); })) ].concat(macs.map(function(e) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td pph-mono' }, [ e.mac ]), E('td', { 'class': 'td' }, [ sideTxt(e.side) ]),
					E('td', { 'class': 'td pph-opt' }, [ String(e.bridge_port_index) ]),
					E('td', { 'class': 'td' }, [ e.activity ? _('yes') : '—' ]),
					E('td', { 'class': 'td pph-opt' }, [ e.dynamic_enable ? _('learned') : _('fixed') ])
				]); }))), { open: was ? was.open : macs.length <= 8 }));
		else
			kids.push(E('p', { 'class': 'ppg-note' }, [ _('No addresses have been learned. No traffic has crossed the module\'s bridge since boot.') ]));
		kids.push(E('p', { 'class': 'ppg-note' }, [ _('The packet engine learns addresses from frames passing through the module. It removes addresses after a period of inactivity. The address table is read once a minute.') ]));
		ppt.content(this.macBox, kids);
	},

	/* ---------------------------------------------------------------- QoS (phase 5: tools/pp_qos.js) */
	secQos: function() {
		this.qos = ppq.panel();
		return ppg.section({ id: 'qos', icon: 'shield', title: _('QoS & provisioning'),
			lead: _('What the OLT provisioned — containers, queues, schedulers and the committed bandwidth — beside what the chip was programmed with.'),
			body: [
				this.qos.node,
				E('h4', { 'class': 'pph-subh' }, [ _('Upload shapers on the module') ]),
				this.shBox = E('div', {}, [ E('p', { 'class': 'ppg-empty' }, [ _('Reading…') ]) ])
			] });
	},

	/* the stick's own upload shapers, read live from the chip's token buckets once a minute — is one of them
	 * holding the upload back? Only the shapers that can limit anything are listed (capped below the hardware maximum, or on an
	 * upstream queue); none listed = the stick sets no upload limit and the cap, if any, is the upstream time the provider grants. */
	paintShapers: function() {
		const ss = this.shState;
		const P_ = function(t) { return E('p', { 'class': 'ppg-note' }, [ t ]); };
		if (ss === undefined) return;
		if (!ss || ss.t_ms == null) {
			ppt.content(this.shBox, E('p', { 'class': 'ppg-empty' }, [ ss === null ? _('The shaper state is not available.') : _('Reading…') ]));
			return;
		}
		if (ss.measurable === false) {
			ppt.content(this.shBox, P_(_('The driver cannot report its shapers\' state.')));
			return;
		}
		const list = Array.isArray(ss.shapers) ? ss.shapers : [];
		const caveat = P_(_('A shaper holds traffic back only when it reaches its rate. If the upload is capped while no shaper is throttling, the cap is the upstream time the OLT grants (GPON section above).'));
		const hw = this.hw && !this.hw.error ? this.hw : null;
		const sch = {}, shp = {};
		(hw && hw.schedulers || []).forEach(function(x) { if (x) sch[x.idx] = x; });
		(hw && hw.shapers || []).forEach(function(x) { if (x) shp[x.idx] = x; });
		const placeOf = function(x) {
			if (x.tcont != null) return { up: true };
			let sc = shp[x.idx] ? sch[shp[x.idx].scheduler] : null;
			for (let n = 0; sc && n < 9; n++) {
				if (sc.use_tcont === 1) return { up: true };
				if (sc.use_regular === 1 && sc.port_idx !== 255) return { up: false, port: sc.port_idx };
				sc = sch[sc.connected];
			}
			return { up: null };
		};
		list.forEach(function(x) { x._place = placeOf(x); });
		const upList = list.filter(function(x) { return x._place.up === true; });
		const other = list.filter(function(x) { return x._place.up !== true; });
		if (!upList.length && !other.length) {
			ppt.content(this.shBox, [ P_(_('No upload limit is set on the module itself: the operator enforces the subscription in the OLT.')) ]);
			return;
		}
		const rate = function(Bps) {
			if (typeof Bps !== 'number') return '—';
			if (Bps === 0) return _('none');
			const b = Bps * 8;
			return b >= 1e9 ? (b / 1e9).toFixed(2) + ' Gbit/s' : b >= 1e6 ? (b / 1e6).toFixed(1) + ' Mbit/s' : Math.round(b / 1e3) + ' kbit/s';
		};
		const fill = function(label, pm) {
			const pc = typeof pm === 'number' ? Math.max(0, Math.min(100, Math.round(pm / 10))) : null;
			return [ E('span', {}, [ label ]),
				E('span', { 'class': 'bar', 'role': 'meter', 'aria-label': label, 'aria-valuemin': '0', 'aria-valuemax': '100', 'aria-valuenow': pc == null ? '' : String(pc) },
					[ E('span', { 'style': 'width:' + (pc == null ? 0 : pc) + '%' }) ]),
				E('span', { 'class': 'n' }, [ pc == null ? '—' : pc + ' %' ]) ];
		};
		const card = function(x) {
			const st = x.throttling === true ? tag(_('Throttling now'), 'warn') : x.throttling === false ? tag(_('Not throttling'), 'ok') : tag(_('Not measurable'));
			const where = [ x.queue != null ? _('queue %d').format(x.queue) : null, x.tcont != null ? 'T-CONT ' + x.tcont : null,
				x._place && x._place.port != null ? _('egress port %d').format(x._place.port) : null ].filter(function(v) { return v; }).join(' · ');
			return E('div', { 'class': 'pph-sh' }, [
				E('h4', {}, [ _('Shaper %d').format(x.idx), where ? E('span', { 'class': 'mut' }, [ where ]) : '', st ]),
				E('div', {}, [ _('Committed %s · peak %s').format(rate(x.cir), rate(x.pir)) ]),
				E('div', { 'class': 'pph-fill' }, fill(_('Committed bucket'), x.fill0_pm).concat(fill(_('Peak bucket'), x.fill1_pm))),
				E('div', { 'class': 'ppg-note' }, [ typeof x.samples_1h === 'number' && x.samples_1h > 0
					? _('Throttled in %d of %d samples over the last hour').format(x.throttled_1h || 0, x.samples_1h) : _('No samples yet') ])
			]);
		};
		const kids = [];
		kids.push(upList.length ? E('div', { 'class': 'pph-shs' }, upList.map(card))
			: P_(_('No upload limit is set on the module itself: the operator enforces the subscription in the OLT.')));
		if (other.length) {
			kids.push(E('h5', { 'class': 'pph-subh2' }, [ _('Other shapers on the module') ]),
				P_(other.some(function(x) { return x._place.up === false; })
					? _('These end on the module\'s other egress ports — toward the router or the module itself — not on the upstream path, so they do not limit the upload.')
					: _('The shapers\' locations could not be read, so it is unclear whether they affect upstream traffic.')),
				E('div', { 'class': 'pph-shs' }, other.map(card)));
		}
		kids.push(caveat);
		ppt.content(this.shBox, kids);
	},

	/* ---------------------------------------------------------------- Flash */
	secFlash: function() {
		this.mapBox = E('div', { 'class': 'pph-map' });
		this.slotBox = E('div', {}, [ E('p', { 'class': 'ppg-empty' }, [ _('Reading the flash…') ]) ]);
		const lead = E('span', {}, [ _('16 MiB of SPI NOR flash: the boot loader, its settings, and two firmware images — one runs, the other waits. Inspect reads what an image holds from the flash itself.') ]);
		gpon.flashPart().then(function(f) {
			if (f && f.label)
				ppt.content(lead, _('16 MiB of SPI NOR flash (%s): the boot loader, its settings, and two firmware images — one runs, the other waits. Inspect reads what an image holds from the flash itself.').format(f.label));
		});
		return ppg.section({ id: 'flash', icon: 'stick', title: _('Flash'),
			lead: lead,
			body: [
				this.norKv = E('div'),
				this.mapBox,
				this.slotBox
			] });
	},

	paintNor: function() {
		const c = this.clk || {}, f = c.flash || {}, n = c.nor || {};
		if (!this.norKv)
			return;
		const fls = /^0120184d0([01])80$/i.exec(f.jedec_id || ''), mx = /^c22018$/i.test(f.jedec_id || '');
		ppt.content(this.norKv, ppg.kv([
			[ _('Flash chip'), f.label ? (f.jedec_id ? _('%s (JEDEC %s)').format(f.label, f.jedec_id) : f.label) : null,
				fls ? _('As the kernel identified the chip; U-Boot names it %s.').format(fls[1] === '1' ? 'S25FL129P_64K' : 'S25FL129P_256K')
					: mx ? _('As the kernel identified the chip: several Macronix models share this ID, and U-Boot names every one of them %s.').format('MX25L12805')
					: _('As the kernel identified it when it started.') ],
			[ _('Read/write clock'), typeof n.sck_mhz === 'number' ? _('%s MHz').format(n.sck_mhz) : null,
				_('Read from the flash controller\'s registers. Reads and writes both run at this clock (only a few rarely used commands run at 50 MHz). U-Boot reads the kernel at 100 MHz as well, and falls back to its stock speed if that read fails its checksum.') ],
			[ _('Read path'), n.read === 'direct' ? (n.lines === '1-1-4' ? _('Direct (memory-mapped, four data lines)') : _('Direct (memory-mapped, two data lines)'))
				: n.read === 'pio' ? _('One command per 4 bytes') : null,
				n.read === 'direct' ? _('The processor reads the flash through a memory window, 32 bytes per cache line, without polling — while it waits, the other threads keep running.')
					: _('Each 4-byte read is a separate command, and the processor waits for each one to complete.') ]
		]));
	},

	paintFlash: function() {
		const st = this.uboot, g = pps.geometry(this.fmap);
		if (!st || st.error || !Array.isArray(st.slots) || !g) {
			const failed = (st && (st.error || !Array.isArray(st.slots))) || (this.fmap && !g);
			ppt.content(this.slotBox, E('p', { 'class': 'ppg-empty' }, [ failed ? _('The flash could not be read.') : _('Reading the flash…') ]));
			return;
		}
		const env = st.env || {}, h = st.health || {}, hs = h.slots || [];
		const mks = ub.parseHex(env.max_kernel_size);
		const facts = function(s) {
			return { f: st.slots.filter(function(x) { return x.slot === s; })[0] || {}, v: hs.filter(function(x) { return x.slot === s; })[0] || hs[s] || {} };
		};
		const slotOf = function(p) { const m = /^image([01])$/.exec(p.name); return m ? +m[1] : null; };
		const label = { uboot: 'U-Boot', uboot_env: 'env' };
		const windows = [];
		const parts = g.parts.map(function(p) {
			const o = { id: (p.name === 'uboot_env') ? 'env' : p.name, label: label[p.name] || p.name, sub: _('%d KiB').format(Math.round(p.size / 1024)),
				offs: p.offset, size: p.size };
			const s = slotOf(p);
			if (s !== null) {
				const x = facts(s);
				o.sub2 = x.f.present ? gpon.slotKindText(x.v.kind) : _('not found');
				o.status = (env['image' + s + '_is_valid'] === '1') ? (x.v.ok ? 'ok' : 'err') : 'off';
				if (mks !== null && x.f.present && x.v.ok)
					windows.push({ part: p.name, offs: p.offset, size: mks, kernel: x.v.kernel || 0,
						label: ((x.v.kernel || 0) > mks ? _('image%d: U-Boot reads %s, the kernel is %s — truncated') : _('image%d: U-Boot reads %s, the kernel is %s')).format(s, mib(mks), mib(x.v.kernel || 0)) });
			}
			else if (g.one && p.name === 'linux' && p.running) {
				o.sub2 = _('running');
				o.status = 'ok';
			}
			return o;
		});
		const slots = g.slots.map(slotOf).filter(function(s) { return s !== null; });
		const two = g.total === 0x1000000 && slots.length === 2;
		const spec = { kind: 'flash', title: _('The flash and U-Boot\'s kernel read window'),
			desc: two ? _('The 16 MiB flash: boot loader, environment, two firmware images; under each image the part U-Boot reads.')
				: _('The %s flash: boot loader, boot settings and firmware.').format(_('%s MiB').format((g.total / 1048576).toFixed(g.total % 1048576 ? 1 : 0))),
			total: g.total, parts: parts, windows: windows };
		if (this.map) this.map.update(spec);
		else this.map = gsvg.mount(this.mapBox, spec);
		const self = this;
		const cards = g.slots.map(function(p) {
			const s = slotOf(p);
			if (s === null)                                  /* a one-slot module's firmware: its partition, no slot facts */
				return E('div', { 'class': 'pph-slot' }, [ E('h4', {}, [ p.name ].concat(p.running ? [ tag(_('running'), 'ok') ] : [])) ]);
			const x = facts(s), f = x.f, v = x.v;   /* the verdict: see above */
			const tags = [];
			if (st.running_slot === s) tags.push(tag(_('running'), 'ok'));
			if (String(env.committed_image) === String(s)) tags.push(tag(_('boots next')));
			tags.push(env['image' + s + '_is_valid'] === '1' ? tag(_('marked valid')) : tag(_('marked invalid'), 'warn'));
			return E('div', { 'class': 'pph-slot' }, [ E('h4', {}, [ 'image' + s ].concat(tags)), ppg.kv([
				[ _('Holds'), f.present ? gpon.slotKindText(v.kind) : _('not found') ],
				[ _('Image name'), f.name || null ],
				[ _('Built'), typeof f.time === 'number' ? new Date(f.time * 1000).toISOString().replace('T', ' ').slice(0, 16) + ' UTC' : null ],
				[ _('Kernel'), v.kernel ? mib(v.kernel) : null ],
				[ _('Checked'), f.present ? (v.ok ? _('bootable') : (v.reason || _('not bootable'))) : null ]
			]), self.insp.part(s) ]);
		});
		cards.unshift(this.ubootCard());
		ppt.content(this.slotBox, [ E('div', { 'class': 'pph-slots' }, cards), slots.length === 2 ? this.insp.compare() : '', ppg.kv([
			[ _('Running from'), st.ram_boot ? _('RAM (a test boot: nothing in the flash changes)') : (st.running_slot != null ? 'image' + st.running_slot : null) ],
			[ _('Settings (U-Boot environment)'), h.readable ? (h.redundant ? (h.identical ? _('two copies, identical') : _('two copies, different')) : _('one copy')) : _('not readable') ],
			[ _('U-Boot reads for the kernel'), mks !== null ? mib(mks) : null ]
		]), E('p', { 'class': 'ppg-note' }, [ _('Change these on GPON → Boot loader.') ]) ]);
	},

	ubootCard: function() {
		const self = this, d = this.ubootDoc;
		const kids = [ E('h4', {}, [ 'U-Boot', tag(_('read-only')) ]) ];
		if (!d) {
			kids.push(E('p', { 'class': 'ppg-note' }, [ _('The boot loader in the first 256 KiB of the flash: the program that starts the module and chooses the image.') ]),
				E('button', { 'class': 'btn cbi-button cbi-button-action', 'click': ui.createHandlerFn(this, function() {
					return Promise.all([ L.resolveDefault(callUbootInspect(), { error: 'rpc' }), gpon.stickId() ]).then(function(r) {
						self.ubootDoc = r[0] || { error: 'rpc' };
						self.ubootSid = r[1];
						self.paintFlash();
					});
				}) }, [ _('Inspect') ]));
			return E('div', { 'class': 'pph-slot' }, kids);
		}
		const u = (d.doc && d.doc.uboot_inspect) || null;
		if (d.error || !u) {
			kids.push(E('p', { 'class': 'ppg-empty' }, [ _('The boot loader could not be read (%s).').format(d.error || _('no answer')) ]));
			return E('div', { 'class': 'pph-slot' }, kids);
		}
		const b = (u.banners || [])[0] || {};
		const used = u.digest && u.digest.used;
		const known = gpon.ubootBuild(this.ubootSid);
		const diff = Array.isArray(d.diff) ? d.diff : [];
		const short = function(x) { return x ? String(x).replace(/^(md5|sha256):/, '') : null; };
		kids.push(ppg.kv([
			[ _('Version'), u.version || b.release || null ],
			[ _('Built'), b.built || null ],
			[ _('Board'), [ u.board, u.build ].filter(function(x) { return x; }).join(' · ') || null ],
			[ _('Size'), typeof u.used_bytes === 'number' && typeof u.dev_bytes === 'number' ? _('%s used of %s').format(mib(u.used_bytes), mib(u.dev_bytes)) : null ],
			[ _('Known build'), known === true ? _('yes') : known || (known === false ? _('not in the list') : _('unknown')),
				_('Recognised by the fingerprint of its bytes. A boot loader that is not in the list works as well: it started this module.') ],
			[ 'MD5', used ? E('code', { 'class': 'pph-code-i' }, [ short(used.md5) ]) : null, _('Of the bytes U-Boot uses (the rest of the partition is empty).') ],
			[ 'SHA-256', used ? E('code', { 'class': 'pph-code-i' }, [ short(used.sha256) ]) : null ],
			[ _('Compiler'), u.compiler || null ],
			[ _('Built-in settings'), u.default_env ? _('%d, of which %d differ in use now').format(u.default_env.count, diff.length) : null,
				_('U-Boot carries a default for each setting; the environment partition holds the ones in use.') ]
		]));
		if (diff.length)
			kids.push(gpon.details(_('Settings that differ from the built-in ones (%d)').format(diff.length), [ envDiffList(diff) ]));
		return E('div', { 'class': 'pph-slot' }, kids);
	},

	/* ---------------------------------------------------------------- Memory */
	secMemory: function() {
		const P = this.P;
		this.memBox = E('div');
		this.procBox = E('div');
		return ppg.section({ id: 'memory', icon: 'building', title: _('Memory'), rt: [ 'mem.avail_kb', 'mem.free_kb', 'mem.cached_kb', 'mem.shmem_kb' ],
			lead: _('64 MB of RAM: all of it for Linux except 16 KB, where the SFP EEPROM firmware runs.'),
			body: [
				E('div', { 'class': 'ppg-grid' }, [
					ppg.box(_('Where it goes'), [ this.memBox ]),
					ppg.box(_('Available'), [ ppw.gauge({ live: P, id: 'mem.avail_kb', size: 170, maxFrom: function(inv) { return inv ? inv.mem_total_kb : null; } }).node ])
				]),
				this.tiles([ 'mem.avail_kb', 'mem.free_kb', 'mem.cached_kb', 'mem.shmem_kb' ]),
				ppg.box(_('Processes using the most memory'), [ this.procBox ])
			] });
	},

	/* the top programs by resident memory (luci.gpon proc_top): every PROC_MS, only while the section is on screen and the tab visible */
	procTick: function() {
		const self = this;
		if (!this.procSeen || (this.folds && this.folds.isFolded('memory')) || document.hidden || !this.root.isConnected || this.procBusy ||
		    Date.now() - this.procAt < PROC_MS - 500)
			return;
		this.procBusy = true;
		this.procAt = Date.now();
		L.resolveDefault(callProcTop(), { error: 'rpc' }).then(function(r) {
			self.procBusy = false;
			self.procs = r || { error: 'rpc' };
			self.procCalls = (self.procCalls || 0) + 1;
			self.paintProcs();
		});
	},

	paintProcs: function() {
		/* before the first answer: the table's shape with empty rows, so the page does not grow while a click scrolls past it */
		const r = this.procs || { procs: [ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 ].map(function() { return { name: '—', rss_kb: null, cpu_pct: null, avg_pct: null }; }),
			count: null, placeholder: true };
		if (r.error || !Array.isArray(r.procs)) {
			/* a table already drawn stays, the failure said under it: one line in its place took the box's height from under a
			 * reader further down the page */
			const held = this.procT;
			if (held && held.rows && held.note.parentNode === this.procBox) {
				held.note.textContent = _('The process list could not be read.');
				return;
			}
			this.procT = { msg: putMsg(this.procBox, this.procT && this.procT.msg, 'ppg-empty', _('The process list could not be read.')) };
			return;
		}
		const t = ppt.tokens();
		const mx = r.procs.reduce(function(a, p) { return Math.max(a, p.rss_kb || 0); }, 0);
		const kb = function(n) { return typeof n === 'number' ? (n >= 10240 ? (n / 1024).toFixed(1) + ' MiB' : n + ' KiB') : '—'; };
		const avg = r.procs.some(function(p) { return p.cpu_pct == null; });
		/* the table is drawn again only when it gets another number of rows; a reading's names and numbers go into its cells */
		let b = this.procT;
		if (!b || !b.rows || b.rows.length !== r.procs.length || b.note.parentNode !== this.procBox) {
			b = this.procT = { note: E('p', { 'class': 'ppg-note' }), rows: r.procs.map(function() {
				return { name: E('b'), sub: E('span', { 'class': 'pph-sub' }), bar: E('i'), mem: E('td', { 'class': 'n' }), cpu: E('td', { 'class': 'n' }) };
			}) };
			ppt.content(this.procBox, [ E('div', { 'class': 'pph-scroll' }, [ E('table', { 'class': 'pph-tbl pph-procs' }, [
				E('tr', {}, [ E('th', {}, [ _('Program') ]), E('th', {}, [ '' ]), E('th', {}, [ _('Memory') ]), E('th', {}, [ _('CPU') ]) ]) ].concat(b.rows.map(function(c) {
				return E('tr', {}, [ E('td', {}, [ c.name, c.sub ]), E('td', { 'class': 'pph-pbar' }, [ E('div', { 'class': 'pph-pt' }, [ c.bar ]) ]), c.mem, c.cpu ]);
			}))) ]), b.note ]);
		}
		r.procs.forEach(function(p, i) {
			const c = b.rows[i];
			c.name.textContent = p.name;
			c.sub.textContent = p.threads > 1 ? ' · ' + _('%d threads').format(p.threads) : '';
			c.bar.style.width = (mx > 0 && typeof p.rss_kb === 'number' ? Math.max(2, p.rss_kb / mx * 100) : 0).toFixed(1) + '%';
			c.bar.style.background = t.series[i % 8];
			c.mem.textContent = kb(p.rss_kb);
			c.cpu.textContent = p.cpu_pct != null ? p.cpu_pct.toFixed(1) + ' %' : (p.avg_pct != null ? p.avg_pct.toFixed(1) + ' % *' : '—');
		});
		b.note.textContent = r.placeholder ? _('Read every %d seconds while this section is on screen.').format(PROC_MS / 1000) : _('%d processes use %s. Each process\'s RAM usage includes shared libraries, so the rows can add up to more than the total.')
			.format(r.count, kb(r.rss_total_kb)) + ' ' + (avg ? _('* = average since the process started. Calculating the share over the last %d s requires a second reading.').format(PROC_MS / 1000)
			: _('CPU = its share of the processor over the last %s s.').format(r.interval_s != null ? String(r.interval_s) : String(PROC_MS / 1000)));
	},

	paintMemory: function() {
		const inv = this.P.inventory() || {}, t = ppt.tokens();
		const tot = typeof inv.mem_total_kb === 'number' ? inv.mem_total_kb : null;
		const fr = this.v('mem.free_kb'), ca = this.v('mem.cached_kb'), sh = this.v('mem.shmem_kb');
		if (tot === null || fr === null || ca === null) {
			/* a tick without a reading leaves the last drawing where it is (345 px against one line: the page jumped under a
			 * reader at its end); "waiting" is said only before the first reading */
			if (this.memT && this.memT.st && this.memT.st.node.parentNode === this.memBox)
				return;
			this.memT = { msg: putMsg(this.memBox, this.memT && this.memT.msg, 'ppg-empty', _('Waiting for data…')) };
			return;
		}
		const shm = sh || 0;
		const sq = { total: tot, fmt: 'mem.free_kb', parts: [
			{ label: _('programs and kernel'), raw: Math.max(0, tot - fr - ca), colour: t.series[0] },
			{ label: _('file cache'), raw: Math.max(0, ca - shm), colour: t.series[3] },
			{ label: _('/tmp and shared'), raw: shm, colour: t.series[7] },
			{ label: _('free'), raw: fr, colour: t.alpha(t.ok, 0.7) } ] };
		let b = this.memT;
		if (b && b.st && b.st.node.parentNode === this.memBox)
			b.st.update(sq);
		else {
			b = this.memT = { st: ppg.stack(sq), note: E('p', { 'class': 'ppg-note' }) };
			ppt.content(this.memBox, [ b.st.node, b.note ]);
		}
		b.note.textContent = _('Of %s for Linux. Linux can reclaim the file cache when programs need memory, but not files in /tmp.').format(ppm.format('mem.free_kb', tot));
	},

	/* ---------------------------------------------------------------- Software */
	secSoftware: function(sw, rel) {
		const P = this.P;
		this.swKv = E('div');
		this.swRest = E('div');
		this.sw = sw || {};
		this.rel = rel;
		return ppg.section({ id: 'software', icon: 'wrench', title: _('Software', 'on the stick'),
			lead: _('Every layer, from the kernel to this page.'),
			body: [ this.swKv, this.swRest ] });
	},

	paintSoftware: function() {
		const sw = this.sw || {}, rel = this.rel || {}, inv = this.P.inventory() || {};
		const osr = sw.openwrt || {}, pk = sw.packages || {};
		const up = typeof sw.uptime_s === 'number' ? sw.uptime_s : null;
		const upText = up === null ? null : (up >= 86400 ? _('%d days %d h').format(Math.floor(up / 86400), Math.floor(up % 86400 / 3600)) : _('%d h %d min').format(Math.floor(up / 3600), Math.floor(up % 3600 / 60)));
		const dev = rel.PETERPON_DEVIATIONS, fix = rel.PETERPON_FIXES;
		ppt.content(this.swKv, ppg.kv([
			[ 'Peter-Pon', rel.PETERPON_REVISION ? rel.PETERPON_REVISION + (rel.PETERPON_BUILD_DATE ? ' · ' + rel.PETERPON_BUILD_DATE : '') : null ],
			[ 'OpenWrt', [ osr.DISTRIB_ID, osr.DISTRIB_RELEASE, osr.DISTRIB_REVISION ].filter(function(x) { return x; }).join(' ') || osr.DISTRIB_DESCRIPTION || null ],   /* the DESCRIPTION names Peter-Pon */
			[ _('Kernel'), inv.kernel || sw.kernel || null ],
			[ _('GPON drivers'), _('our port of the 7.5.1 drivers') + ((dev || fix) ? ' · ' + _('%s deviations and %s fixes, each written down with its reason.').format(dev || '?', fix || '?') : '') ],
			[ _('Vendor base'), sw.iop_version || null, _('The MIB templates, configuration defaults and packet-engine firmware this image takes from Wacke Cao\'s firmware (基于新版固件修改, beta 2026.08.14). omcid and the GPON tools are this firmware\'s own.') ],
			[ 'omci-utils-ng', pk['omci-utils-ng'] || null ],
			[ 'luci-app-gpon', pk['luci-app-gpon'] || null ],
			[ _('Uptime'), upText ]
		]));
		const names = Object.keys(pk).sort();
		ppt.content(this.swRest, [
			inv.cmdline ? ppg.box(_('Kernel command line'), [ E('div', { 'class': 'pph-code' }, [ inv.cmdline ]) ]) : '',
			names.length ? gpon.details(_('Installed packages (%d)').format(names.length), [ E('div', { 'class': 'pph-scroll' }, [ E('table', { 'class': 'pph-tbl' },
				names.map(function(n) { return E('tr', {}, [ E('td', {}, [ n ]), E('td', { 'class': 'n' }, [ String(pk[n]) ]) ]); })) ]) ]) : ''
		]);
	},

	/* ---------------------------------------------------------------- Identity (GPON → Module Info, retired) */
	secIdentity: function(info) {
		return ppg.section({ id: 'identity', icon: 'key', title: _('Identity', 'stick identity'),
			lead: _('The module\'s stored identity, read from this unit\'s U-Boot environment.'),
			body: [
				E('div', { 'class': 'ppg-grid' }, [
					ppg.box(_('Module Identity'), [ ppg.kv([
						[ _('GPON SN'), info.gpon_sn, _('The serial number stored in this module\'s U-Boot environment (what the OLT receives).') ],
						[ _('LOID'), info.loid, _('The LOID the module sends: the one saved on the ONU Configuration page, else the one stored in the module.') ],
						[ _('LOID Password'), gpon.secret(info.loid_pwd), null ],
						[ _('PLOAM Password'), gpon.secret((info.ploam_pwd != null && info.ploam_pwd_fmt === 'hex') ? _('%s (hex)').format(info.ploam_pwd) : info.ploam_pwd),
						  _('The PLOAM password stored in the module.') ],
						[ _('Firmware'), info.firmware, _('The firmware image running on this module.') ],
							[ _('Active Partition'), info.active_bank, _('The flash partition the module booted from ("ram" when booted from RAM).') ]
					]) ]),
					ppg.box(_('Debug Information'), [ ppg.kv([
						[ _('OLT Vendor'), gpon.oltText(info), _('Vendor of the OLT, detected from the OMCI traffic (HWTC = Huawei, ALCL = Nokia/Alcatel-Lucent, ZTEG = ZTE). Empty until OMCI has started.') ],
						[ _('VLANs in Use'), info.vlan_info, _('VLAN IDs currently programmed in the packet engine (GPE).') ],
						[ _('Last Reboot Cause'), rebootWords(info), _('Why the module last restarted, as U-Boot recorded it at this boot: power-on, the reset pin, the watchdog, the operator, or a restart by software (with the reason the monitor wrote down).') ],
						[ _('Automatic Reboots'), gpon.rebootText(info), _('Consecutive reboots triggered by "Reboot When Not Registered" as of this boot. The option is on the Automatic Maintenance tab and is off by default. The monitor resets the stored count to 0 when the ONU reaches O5. Other reboots and restarts are excluded.') ]
					]) ])
				])
			] });
	},

	/* ---------------------------------------------------------------- the whole page */
	/* the GPON driver's five threaded interrupts — the CPU each thread uses and the longest run of its handler */
	paintIrq: function() {
		if (!this.irqBox)
			return;
		const self = this, names = [ 'gtc_ds', 'gtc_us', 'tmu', 'link', 'config' ];
		const rows = names.filter(function(n) { return self.v('irq.' + n + '.max_us') !== null || self.v('irq.' + n + '.cpu_pm') !== null; });
		if (!rows.length) {
			this.irqT = null;
			if (this.irqBox.firstChild)
				ppt.content(this.irqBox, '');
			return;
		}
		/* drawn again only when another set of threads has a reading; each reading goes into the cells */
		let b = this.irqT;
		if (!b || b.names !== rows.join(',') || b.wrap.parentNode !== this.irqBox) {
			b = this.irqT = { names: rows.join(','), cells: rows.map(function() { return [ E('td', { 'class': 'n' }), E('td', { 'class': 'n' }) ]; }) };
			ppt.content(this.irqBox, E('div', { 'class': 'pph-scroll' }, [ E('table', { 'class': 'pph-tbl' }, [ E('tr', {}, [ E('th', {}, [ _('GPON driver interrupt') ]),
				E('th', {}, [ _('CPU') ]), E('th', {}, [ _('Longest run') ]) ]) ].concat(rows.map(function(n, i) {
				return E('tr', {}, [ E('td', {}, [ n ]) ].concat(b.cells[i]));
			}))) ]));
			b.wrap = this.irqBox.firstChild;
		}
		rows.forEach(function(n, i) {
			b.cells[i][0].textContent = ppm.format('irq.' + n + '.cpu_pm', self.v('irq.' + n + '.cpu_pm'));
			b.cells[i][1].textContent = ppm.format('irq.' + n + '.max_us', self.v('irq.' + n + '.max_us'));
		});
	},

	paint: function() {
		const self = this;
		const vals = {};
		ppm.ids().forEach(function(id) { vals[id] = self.v(id); });
		const al = this.events && this.events.ngd_events && this.events.ngd_events.alarms;
		if (Array.isArray(al)) {
			/* the newest entry per alarm decides: a rogue-ONU or temperature alarm still raised turns the laser red */
			const seen = {};
			al.slice().sort(function(a, b) { return (b.mono_ms || 0) - (a.mono_ms || 0); }).forEach(function(a) { if (!(a.name in seen)) seen[a.name] = !!a.set; });
			if (seen.rogue_ont_p0 || seen.temperature_red || seen.temperature_yellow)
				vals.alarm = true;
		}
		this.stick.update(vals);
		this.paintIrq();
		if (this.svc && this.hw) {
			const inv = this.P.inventory() || {}, pk = this.P.peaks() || {};
			const sig = String(inv.onu_id) + '|' + Object.keys(pk).sort().map(function(k) { return k + '=' + (pk[k] && pk[k].v); }).join(',');
			if (sig !== this.qosSig) {
				this.qosSig = sig;
				this.paintModel();
			}
		}
		this.paintStepper();
		this.paintAlarms();
		this.paintPe();
		this.paintTraffic();
		this.paintMemory();
	},

	refresh: function() {
		const self = this;
		if (document.hidden || !this.root.isConnected)
			return Promise.resolve();
		const slowDue = !(this.refreshN++ % 4);       /* every 4th refresh = 60 s, and the first */
		const sfpOff = this.folds && this.folds.isFolded('sfp');
		return Promise.all([ L.resolveDefault(callEvents(slowDue), null), sfpOff ? Promise.resolve(null) : ppg.readJson(SFP_JSON) ]).then(function(q) {
			const ev = q[0] || {};
			const r = [ parseDoc(ev.events), q[1], slowDue ? parseDoc(ev.slow) : null ];
			self.events = (r[0] && r[0].schema === 'omci-ng/1' && r[0].ngd_events) ? r[0] : false;
			if (!sfpOff)
				self.sfp = (r[1] && r[1].schema === 'omci-ng/1' && r[1].sfp_i2c) ? r[1] : false;
			if (slowDue) {
				self.shState = (r[2] && r[2].schema === 'omci-ng/1' && r[2].live_slow) ? (r[2].live_slow.shaper_state || null) : null;
				self.tcg = (r[2] && r[2].schema === 'omci-ng/1' && r[2].live_slow) ? (r[2].live_slow.tcont_grant || null) : null;
				self.paintShapers();
				if (self.svc)
					self.paintModel();
				if (!(self.folds && self.folds.isFolded('traffic')))
					L.resolveDefault(callMacTable(), null).then(function(t) { self.macs = t; self.paintMacs(); });
			}
			self.paintEvents();
			self.paintOptKv();
			self.paintSfp();
			self.paintEngine();
			self.paint();
		});
	},

	render: function(data) {
		injectStyle();
		ppg.injectStyle();
		const info = data[0] || {}, sw = data[1] || {}, rel = data[2];
		const self = this;
		this.P = live.page();
		this.all = [];
		this.charts = [];
		this.events = null;
		this.sfp = null;
		this.info = info;
		this.svc = null;
		this.hw = null;
		this.uboot = null;
		this.shState = undefined;
		this.macs = undefined;
		this.tcg = null;
		this.refreshN = 0;
		this.svcKey = null;
		this.svcBars = null;
		this.procs = null;
		this.procSeen = false;
		this.procAt = 0;
		this.insp = pps.inspector();
		/* the stick as stick_id identifies it — its model, else its board family — not the stick this image
		   was built for (a firmware built for one stick runs on its sisters); the device tree's model only when stick_id cannot be read */
		Promise.all([ gpon.board(), gpon.stickId() ]).then(function(r) {
			if (!self.stick)
				return;
			self.stick.model(gpon.stickTitle(r[1], r[0]));
			self.stick.eeprom(gpon.stickEeprom(r[1]));
			self.sid = (r[1] && r[1].stick_id) || null;
		});
		gpon.flashPart().then(function(f) { if (self.stick && f && f.label) self.stick.flash(f.label); });   /* the part the kernel probed */
		gpon.clockInfo().then(function(c) {
			if (!c || c.error)
				return;
			self.clk = c;
			if (self.paintCpuKv) self.paintCpuKv();
			if (self.paintPe) self.paintPe();
			self.paintNor();
		});
		this.stick = gsvg.stick({ onblock: function(n) {
			const s = BLOCK_SEC[n];
			const el = s && document.getElementById('ppg-' + s);
			if (el) {
				self.bar.select(s);
				ppt.reveal(el, { behavior: ppt.reducedMotion() ? 'auto' : 'smooth', block: 'start' });
			}
		} });
		this.pill = ppg.livePill(this.P);
		this.bar = ppg.chipBar(SECTIONS.map(function(s) { return { id: s[0], icon: s[1], label: s[2] }; }), { label: _('Sections of this page') });
		const secs = [ this.secCpu(), this.secPe(), this.secGpon(), this.secOptics(), this.secSfp(), this.secTraffic(), this.secQos(), this.secFlash(),
			this.secMemory(), this.secSoftware(sw, rel), this.secIdentity(info) ];
		this.root = E('div', { 'class': 'pph' }, [
			E('div', { 'class': 'pph-hero' }, [
				E('div', {}, [ E('h2', {}, [ _('Under the hood') ]), E('p', { 'class': 'cbi-map-descr' }, [ _('A live look inside this module: what every part is doing right now.') ]) ]),
				this.pill.node
			]),
			E('div', { 'class': 'pph-stick' }, [ this.stick.node, E('p', { 'class': 'pph-hint' }, [ _('Click a part of the module to jump to its section.') ]) ]),
			this.bar.node
		].concat(secs));
		/* the reader folds the sections he does not follow (remembered per browser); a folded section's own reads stop — the
		 * process list (Memory), the learned addresses (Traffic), sfp_i2c.json (SFP host) — and run again when it is shown */
		this.folds = ppg.folds('hood.folded', this.bar, secs);
		/* a folded section's own painters wait until it is shown again, then draw once from the data of that moment (ppt.shown);
		 * the stick, the warning counts of folded sections and the shared poller go on as they are */
		[ [ 'paintIrq', this.irqBox ], [ 'paintCpuKv', this.cpuKv ], [ 'paintPe', this.peKv ], [ 'paintStepper', this.stepBox ],
			[ 'paintAlarms', this.alBox ], [ 'paintEvents', this.tlBox ], [ 'paintOptKv', this.optKv ], [ 'paintSfp', this.sfpBox ],
			[ 'paintTraffic', this.bigDs ], [ 'paintMacs', this.macBox ], [ 'paintShapers', this.shBox ], [ 'paintMemory', this.memBox ]
		].forEach(function(p) { self[p[0]] = ppt.shown(p[1], self[p[0]].bind(self)); });
		this.folds.onChange(function(id, f) {
			if (f) return;
			if (id === 'memory') { self.procAt = 0; self.procTick(); }
			else if (id === 'traffic' || id === 'sfp') { self.refreshN = 0; self.refresh(); }
		});
		/* one subscriber for the page-level pieces (the tiles, gauges and charts subscribe themselves: still ONE request per tick) */
		this.P.subscribe(ppm.ids(), function(P, ev) {
			if (ev.type === 'data' || ev.type === 'inventory') {
				self.paint();
				if (ev.type === 'inventory') { self.paintCpuKv(); self.paintSoftware(); self.paintEvents(); self.paintServices(); }
			}
		}, { slow: true });
		ppt.watch(function() { self.paint(); }, { node: this.root });
		this.paintSoftware();
		this.paintOptKv();
		this.paintEvents();
		this.paintFlash();
		this.paintSfp();
		this.paintModel();
		this.paintProcs();
		this.paint();
		/* after the first render: the slow reads, each once */
		window.setTimeout(function() {
			L.resolveDefault(callUbootState(), { error: 'rpc' }).then(function(u) { self.uboot = u || { error: 'rpc' }; self.paintFlash(); });
			L.resolveDefault(callFlashMap(), { error: 'rpc' }).then(function(r) {
				self.fmap = (r && r.flash_map && r.flash_map.map) || { error: (r && r.error) || 'rpc' };
				self.paintFlash();
			});
			L.resolveDefault(gpon.callServices(), { error: 'rpc' }).then(function(m) { self.svc = m || { error: 'rpc' }; self.paintModel(); });
			L.resolveDefault(ppq.callHw(), { error: 'rpc' }).then(function(h) { self.hw = h || { error: 'rpc' }; self.paintModel(); self.paintShapers(); });
			self.refresh();
		}, 0);
		this.timer = window.setInterval(function() { self.refresh(); }, REFRESH_MS);
		ppt.own(function() { window.clearInterval(self.timer); }, { node: this.root });
		/* the process list: only while the Memory section is on screen (checked every second, read every PROC_MS) */
		const memSec = secs[8];
		if (typeof IntersectionObserver !== 'undefined') {
			const io = new IntersectionObserver(function(es) {
				es.forEach(function(e) { self.procSeen = e.isIntersecting; });
				self.procTick();
			}, { threshold: 0 });
			io.observe(memSec);
			/* let go with the page — an observer is ended by no event of its own, and held the whole left view (DOM, data) */
			ppt.own(function() { io.disconnect(); }, { node: this.root });
		}
		else
			this.procSeen = true;
		this.procTimer = window.setInterval(function() { self.procTick(); }, 1000);
		ppt.own(function() { window.clearInterval(self.procTimer); }, { node: this.root });
		ppt.on(document, 'visibilitychange', function() { if (!document.hidden) self.refresh(); }, { node: this.root });
		return this.root;
	},

	handleSave: null,
	handleSaveApply: null,
	handleReset: null
});
