// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require rpc';
'require tools.gpon as gpon';
'require tools.gpon_svg as gsvg';
'require tools.pp_metrics as ppm';
'require tools.pp_theme as ppt';


const callHwOnly = rpc.declare({ object: 'luci.gpon', method: 'qos_hw_get' });
const callProv = rpc.declare({ object: 'luci.gpon', method: 'qos_prov_get' });
/* the chip's answer and, on a good one, which provider limit set which meter / shaper (prov; an error leaves it out) */
function callHw() {
	return callHwOnly().then(function(h) {
		if (!h || h.error)
			return h;
		return L.resolveDefault(callProv(), null).then(function(p) {
			if (p && !p.error && p.complete)
				h.prov = p;
			return h;
		});
	});
}
const WHY_NOT = { td_after_user: _('the OLT sent it after the GEM port, so it was never applied'), td_rejected: _('refused: outside the limits the module accepts'),
	tm_option: _('the MIB tells the module to apply no limits'), td_missing: _('it names a limit that does not exist'), direction: _('not in this GEM port\'s direction') };
/* the provider-limit lines for one GEM port (ME 268's upstream / downstream traffic descriptor) from qos_prov's uses[] */
function provLines(prov, port) {
	const out = [];
	let warn = false;
	((prov && prov.descriptors) || []).forEach(function(d) {
		(d.uses || []).forEach(function(u) {
			if (u.class !== 268 || u.gem_port !== port)
				return;
			const arrow = u.dir === 'us' ? '↑ ' : '↓ ';
			if (u.applied !== 'yes') {
				warn = true;
				out.push(arrow + _('limit not applied: %s').format(WHY_NOT[u.why_not] || u.why_not || '?'));
			}
			else if (u.hw && u.hw.kind === 'meter')
				out.push(arrow + (u.match === 'differs' ? (warn = true, _('meter %d differs from the limit').format(u.hw.idx)) : _('meter %d holds the limit').format(u.hw.idx)));
			else if (u.hw && u.hw.kind === 'shaper')
				out.push(arrow + (u.match === 'differs' ? (warn = true, _('shaper %d differs from the limit').format(u.hw.idx)) : _('shaper %d holds the limit').format(u.hw.idx)));
			else if (u.match === 'ambiguous')
				out.push(arrow + _('a meter holds the limit (the chip does not say which)'));
		});
	});
	return { text: out.join(' · '), warn: warn };
}
const HW_DIR = { 1: 'up', 2: 'down', 3: 'both' };
const NARROW_PX = 560;

function injectStyle() {
	ppt.css('pp_qos', [
		'.ppq { min-width:0 }',
		'.ppq-lead { margin:0 0 .7em; line-height:1.5 }',
		'.ppq-flow { width:100%; min-height:60px; border-radius:12px; padding:.5em .3em .2em; box-sizing:border-box; margin:0 0 .4em; ' +
			'border:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		'.ppq h4 { margin:1.1em 0 .45em; font-size:.98em; font-weight:650; display:flex; flex-wrap:wrap; align-items:center; gap:.5em }',
		'.ppq-note { font-size:12.5px; line-height:1.45; color:var(--pp-muted-fg, #5f6b7a); margin:.35em 0 0 }',
		'.ppq-words { display:grid; grid-template-columns:max-content minmax(0, 1fr); gap:.35em 1em; margin:.2em 0; font-size:13px; line-height:1.45 }',
		'.ppq-words dt { font-weight:650; margin:0 } .ppq-words dd { margin:0; min-width:0 }',
		'@media (max-width: 480px) { .ppq-words { grid-template-columns:minmax(0, 1fr) } .ppq-words dd { margin:0 0 .4em } }',
		'.ppq-scroll { overflow-x:auto; max-width:100% }',
		/* footstrap's sticky table heading inside a scrolling box slid over the first row — it sticks to the box's top here */
		'.ppq-scroll :is(.th, th) { top:0 !important }',
		/* a phone scrolls the tables sideways instead of breaking every word (min-width) */
		'.ppq-t { display:table; width:100%; min-width:600px; border-collapse:collapse; font-size:13px } .ppq-t th, .ppq-t td { text-align:left; padding:.42em .7em .42em 0; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)); vertical-align:top; overflow-wrap:break-word }',
		'.ppq-t th { font-size:12px; font-weight:600; color:var(--pp-muted-fg, #5f6b7a); white-space:nowrap }',
		'.ppq-t td.n { font-variant-numeric:tabular-nums; white-space:nowrap } .ppq-t small { display:block; color:var(--pp-muted-fg, #5f6b7a); font-size:12px }',
		'.ppq-t tr.warn td:first-child { box-shadow:inset 3px 0 0 var(--warn-color-high, #ef6c00) }',
		'.ppq-tag { display:inline-block; font-size:11.5px; font-weight:600; line-height:1.3; padding:.1em .55em; border-radius:999px; white-space:nowrap; ' +
			'border:1px solid currentColor; color:var(--pp-muted-fg, #5f6b7a) }',
		'.ppq-tag.ok { color:var(--pp-ok-fg, #2e7d32) } .ppq-tag.warn { color:var(--pp-warn-fg, #b45309) } .ppq-tag.info { color:var(--pp-info-fg, #1976d2) }',
		'.ppq-chips { display:flex; flex-wrap:wrap; gap:.35em; margin:.2em 0 .1em } .ppq-chips span { font-size:12px; padding:.12em .55em; border-radius:6px; ' +
			'background:color-mix(in srgb, currentColor 7%, transparent); font-variant-numeric:tabular-nums }',
		'.ppq-count { margin:.1em 0 .6em } .ppq-count span { font-size:12.5px; padding:.2em .65em; border-radius:999px; background:transparent; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.35)) }',
		'.ppq-cards { display:flex; flex-direction:column; gap:.55em; margin:0 0 .6em }',
		'.ppq-card { border-radius:12px; padding:.6em .75em; border:1px solid var(--border-color-medium, rgba(127,127,127,.3)); font-size:13px; line-height:1.45; min-width:0 }',
		'.ppq-card.warn { border-left:4px solid var(--warn-color-high, #ef6c00) }',
		'.ppq-card-h { display:flex; flex-wrap:wrap; align-items:center; gap:.2em .6em; margin:0 0 .2em } .ppq-card-h b { font-size:14px }',
		'.ppq-sub { color:var(--pp-muted-fg, #5f6b7a); font-size:12.5px }',
		'.ppq-path { overflow-wrap:anywhere } .ppq-lim { display:flex; flex-wrap:wrap; gap:.1em 1em; color:var(--pp-muted-fg, #5f6b7a); font-size:12.5px }',
		'.ppq-none { border-radius:12px; padding:.9em 1em; line-height:1.5; border:1px dashed var(--border-color-medium, rgba(127,127,127,.4)); margin:0 0 .6em }',
		'.ppq-none b { display:block; margin:0 0 .2em }',
		/* per-service bars */
		'.ppq-sb { display:flex; flex-direction:column; gap:.55em; font-size:13px }',
		'.ppq-sb-r { display:grid; grid-template-columns:minmax(0, 11em) minmax(0, 1fr) minmax(0, 1fr); gap:.35em 1em; align-items:center }',
		'.ppq-sb-l { overflow:hidden; text-overflow:ellipsis; white-space:nowrap; font-weight:600 } .ppq-sb-l small { display:block; font-weight:400; color:var(--pp-muted-fg, #5f6b7a) }',
		'.ppq-sb-c { display:grid; grid-template-columns:1.1em minmax(0, 1fr) minmax(5.6em, auto); gap:.45em; align-items:center }',
		'.ppq-sb-c b { font-weight:700 } .ppq-sb-c b.ds { color:var(--ppq-ds, inherit) } .ppq-sb-c b.us { color:var(--ppq-us, inherit) }',
		'.ppq-sb-t { height:9px; border-radius:5px; background:color-mix(in srgb, currentColor 8%, transparent); overflow:hidden }',
		'.ppq-sb-f { height:100%; width:0; border-radius:5px; transition:width .5s cubic-bezier(.2,.8,.2,1) }',
		'.ppq-sb-v { text-align:right; font-variant-numeric:tabular-nums; white-space:nowrap; font-weight:600 }',
		'@media (max-width: 600px) { .ppq-sb-r { grid-template-columns:minmax(0, 1fr) } }',
		'@media (prefers-reduced-motion: reduce) { .ppq-sb-f { transition:none } }'
	]);
}

/* ---------------------------------------------------------------- pure helpers */
function num3(x) {
	return x >= 100 ? String(Math.round(x)) : (x >= 10 ? x.toFixed(1) : x.toFixed(2)).replace(/\.?0+$/, '');
}

/* G.988 rates are BYTES per second; people read bit/s. -> { div, unit } for the scale of <bps> */
function scaleOf(bps) {
	const b = bps * 8;
	return b >= 1e9 ? { div: 1e9, unit: 'Gbit/s' } : b >= 1e6 ? { div: 1e6, unit: 'Mbit/s' } : b >= 1e3 ? { div: 1e3, unit: 'kbit/s' } : { div: 1, unit: 'bit/s' };
}

function rate(bps) {
	if (typeof bps !== 'number' || !isFinite(bps) || bps < 0)
		return null;
	const k = scaleOf(bps);
	return (k.div === 1 ? String(Math.round(bps * 8)) : num3(bps * 8 / k.div)) + ' ' + k.unit;
}

/* a traffic descriptor on an arrow, short: "≤ 100 Mbit/s", "10–20 Mbit/s" (both in the PIR's unit), "2 Mbit/s" */
function tdShort(td) {
	if (!td || typeof td !== 'object')
		return null;
	const c = td.cir, p = td.pir;
	if (p > 0 && c > 0 && c < p) {
		const k = scaleOf(p);
		return num3(c * 8 / k.div) + '–' + num3(p * 8 / k.div) + ' ' + k.unit;
	}
	if (p > 0 && c > 0) return rate(c);
	if (p > 0) return '≤ ' + rate(p);
	if (c > 0) return '≥ ' + rate(c);
	return null;
}

/* the same in words (tables, tooltips) */
function tdWords(td) {
	if (!td || typeof td !== 'object')
		return null;
	const c = td.cir, p = td.pir;
	if (p > 0 && c > 0 && c < p) return _('guaranteed %s, at most %s').format(rate(c), rate(p));
	if (p > 0 && c > 0) return _('exactly %s').format(rate(c));
	if (p > 0) return _('at most %s').format(rate(p));
	if (c > 0) return _('guaranteed %s').format(rate(c));
	return _('no rate set');
}

/* a Service Map rate (rate_up / rate_down: the OLT's numbers, read in the map's td_unit) as the { cir, pir } pair in bytes per
 * second the two above read: gpon.rateKbit's kbit/s (the app's one conversion; pir = omcid's pir_kbps) × 125 */
function tdOf(map, r) {
	const k = gpon.rateKbit(map, r);
	return k ? { cir: k.cir == null ? null : k.cir * 125, pir: k.pir == null ? null : k.pir * 125 } : null;
}

function dirWord(d) {
	switch (d) {
	case 'both': return _('both ways');
	case 'up': return _('upstream only');
	case 'down': return _('downstream only');
	}
	return d ? String(d) : null;
}

function policyWord(p, weight) {
	if (p === 'strict') return _('strict priority');
	if (p === 'weighted') return weight != null ? _('weighted, weight %d').format(weight) : _('weighted');
	return null;
}

function mapOk(map) {
	return !!map && !map.error && Array.isArray(map.services);
}

function hwOk(hw) {
	return !!hw && !hw.error && Array.isArray(hw.tconts) && Array.isArray(hw.gem_ports);
}

/* the Service Map's provisioning, by GEM port ID: { gems: [ { id, g (the gem_ports entry, null for a GEM port on a T-CONT outside
 * every service), svcs: [service id] } ], tconts: { inst: { inst, alloc_id, used } }, names } */
function provOf(map) {
	const out = { gems: [], tconts: {}, names: {} };
	if (!mapOk(map))
		return out;
	out.names = gsvg.serviceLanes(map).titles || {};
	const byId = {};
	const tc = function(t, used) {
		if (!t || t.inst == null)
			return;
		const x = out.tconts[t.inst] || (out.tconts[t.inst] = { inst: t.inst, alloc_id: null, used: false });
		if (t.alloc_id != null) x.alloc_id = t.alloc_id;
		x.used = x.used || used;
	};
	map.services.forEach(function(sv) {
		(Array.isArray(sv && sv.gem_ports) ? sv.gem_ports : []).forEach(function(g) {
			if (!g || g.id == null)
				return;
			const e = byId[g.id] || (byId[g.id] = { id: g.id, g: g, svcs: [] });
			if (e.svcs.indexOf(sv.id) < 0) e.svcs.push(sv.id);
			tc(g.tcont, true);
		});
	});
	(Array.isArray(map.tconts) ? map.tconts : []).forEach(function(t) {
		tc(t, false);
		(Array.isArray(t.gems) ? t.gems : []).forEach(function(id) {
			if (!byId[id]) byId[id] = { id: id, g: null, svcs: [], tcont: t.inst };
		});
	});
	out.gems = Object.keys(byId).map(function(k) { return byId[k]; }).sort(function(a, b) { return a.id - b.id; });
	return out;
}

function svcLabel(pv, svcs) {
	return (svcs || []).map(function(id) { return pv.names[id] || id; }).join(' + ') || null;
}

/* the two sides joined: T-CONTs by Alloc-ID, GEM ports by port ID */
function match(map, hw, o) {
	const onuId = (o && typeof o.onuId === 'number') ? o.onuId : null;
	const pv = provOf(map);
	const ok = hwOk(hw);
	const hT = {}, hG = {};
	if (ok) {
		hw.tconts.forEach(function(t) { if (t && t.alloc_id != null) hT[t.alloc_id] = t; });
		hw.gem_ports.forEach(function(g) { if (g && g.id != null) hG[g.id] = g; });
	}
	const qOn = function(port) { return ok && port != null ? (hw.queues || []).filter(function(x) { return x.egress_port === port; }) : []; };
	const tconts = [], gems = [];
	let diffs = 0;
	const seenA = {};
	Object.keys(pv.tconts).map(function(k) { return pv.tconts[k]; }).filter(function(t) { return t.alloc_id != null; })
		.sort(function(a, b) { return a.alloc_id - b.alloc_id; }).forEach(function(t) {
			seenA[t.alloc_id] = true;
			const h = hT[t.alloc_id] || null;
			const st = !ok ? 'unknown' : (h ? 'ok' : 'missing');
			if (st === 'missing') diffs++;
			tconts.push({ alloc: t.alloc_id, omci: t, hw: h, queues: h ? qOn(h.egress_port) : [], state: st,
				gems: pv.gems.filter(function(e) { return (e.g && e.g.tcont && e.g.tcont.inst === t.inst) || e.tcont === t.inst; }).map(function(e) { return e.id; }) });
		});
	if (ok)
		hw.tconts.forEach(function(h) {
			if (h && h.alloc_id != null && !seenA[h.alloc_id]) {
				const omcc = onuId !== null && h.alloc_id === onuId;
				if (!omcc) diffs++;
				tconts.push({ alloc: h.alloc_id, omci: null, hw: h, queues: qOn(h.egress_port), state: omcc ? 'omcc' : 'extra', gems: [] });
			}
		});
	const seenG = {};
	/* the chip's upstream path of a GEM port (US GEM port table: queue → egress port → T-CONT index) — the T-CONT it
	   really sends through, compared by Alloc-ID with the one OMCI names (ME 268 → ME 262) */
	const tByIdx = {};
	if (ok) hw.tconts.forEach(function(t) { if (t && typeof t.idx === 'number') tByIdx[t.idx] = t; });
	pv.gems.forEach(function(e) {
		seenG[e.id] = true;
		const g = e.g, h = hG[e.id] || null;
		let st = !ok ? 'unknown' : (h ? 'ok' : 'missing');
		if (h && g && HW_DIR[h.direction] && g.direction && HW_DIR[h.direction] !== g.direction)
			st = 'direction';
		const chipT = (h && h.us && typeof h.us.tcont === 'number') ? tByIdx[h.us.tcont] : null;
		const omciA = (g && g.tcont) ? g.tcont.alloc_id : null;
		if (st === 'ok' && chipT && omciA != null && chipT.alloc_id != null && chipT.alloc_id !== omciA)
			st = 'path';
		if (st === 'missing' || st === 'direction' || st === 'path') diffs++;
		gems.push({ port: e.id, omci: g, hw: h, state: st, service: svcLabel(pv, e.svcs), chipAlloc: chipT ? chipT.alloc_id : null });
	});
	if (ok)
		hw.gem_ports.forEach(function(h) {
			if (h && h.id != null && !seenG[h.id]) {
				const mgmt = !!h.is_omci;
				if (!mgmt) diffs++;
				gems.push({ port: h.id, omci: null, hw: h, state: mgmt ? 'mgmt' : 'extra', service: mgmt ? _('OMCI (management)') : null });
			}
		});
	gems.sort(function(a, b) { return a.port - b.port; });
	return { ok: ok, tconts: tconts, gems: gems, diffs: diffs };
}

/* the sampler's GEM index -> the GEM port ID -> the service's name */
function gemMap(map, hw, inUse) {
	const pv = provOf(map);
	const byPort = {};
	pv.gems.forEach(function(e) { byPort[e.id] = e.svcs; });
	const out = [], seen = {};
	if (hwOk(hw))
		hw.gem_ports.forEach(function(g) {
			if (!g || typeof g.idx !== 'number' || g.idx < 0 || g.idx >= ppm.GEM_IDX_N || seen[g.idx])
				return;
			seen[g.idx] = true;
			const ids = byPort[g.id] || [];
			out.push({ idx: g.idx, portId: g.id, omci: !!g.is_omci, service: ids[0] || null,
				label: g.is_omci ? _('OMCI (management)') : (svcLabel(pv, ids) || _('GEM port %d').format(g.id)) });
		});
	(Array.isArray(inUse) ? inUse : []).forEach(function(i) {
		if (typeof i === 'number' && i >= 0 && i < ppm.GEM_IDX_N && !seen[i]) {
			seen[i] = true;
			out.push({ idx: i, portId: null, omci: false, service: null, label: _('GEM index %d').format(i) });
		}
	});
	return out.sort(function(a, b) { return (a.omci - b.omci) || (a.idx - b.idx); });
}

/* the three words a reader meets first, in plain language — the tips of every GEM port / T-CONT box */
const WORD_GEM = _('A GEM port is a numbered channel that carries service traffic over the fibre.');
const WORD_TCONT = _('A T-CONT groups upstream traffic. The module transmits only in the time slots granted by the OLT.');
const WORD_ALLOC = _('The Alloc-ID identifies the T-CONT in the OLT\'s schedule of upstream time slots.');
const WORD_CHIP = _('"In the chip": what the OLT provisioned over OMCI is configured in the packet engine, the hardware that forwards the traffic. "Not in the chip": it was provisioned but is not configured.');
const WORD_GRANT = _('Everything the module sends in the upstream time the OLT grants it: user data, the bandwidth reports and the idle fill. Its peak is what the OLT allows.');
const WORD_PEAK = _('Peak: the highest one-second rate on this GEM port since boot. After a speed test it approximates the subscription\'s rate.');
const WORD_CAP = _('The OLT sets this limit on the module. It enforces subscription speeds separately without sending them to the module. The highest measured rate indicates those speeds.');

/* a GEM port's highest rates since boot, from the sampler's peaks (per GEM INDEX: the chip's index of that port id) ->
 * { up, dn } in kbit/s, null when unknown */
function peakOf(hw, peaks, portId) {
	if (!hwOk(hw) || !peaks)
		return null;
	const h = hw.gem_ports.filter(function(g) { return g && g.id === portId && typeof g.idx === 'number'; })[0];
	if (!h)
		return null;
	const v = function(dir) { const p = peaks['gem.' + h.idx + '.' + dir + '_kbps']; return (p && typeof p.v === 'number' && p.v > 0) ? p.v : null; };
	const up = v('tx'), dn = v('rx');
	return (up === null && dn === null) ? null : { up: up, dn: dn };
}

function kbps(v) {
	return v == null ? null : rate(v * 125);       /* kbit/s -> bytes/s, the unit rate() reads */
}

/* the p-bits on a service → GEM arrow: "p-bits 0,1", or nothing when the mapper sends every priority there (or there is none) */
function pbitsText(pb) {
	if (!Array.isArray(pb) || !pb.length || pb.length === 8)
		return null;
	return (pb.length > 1 ? _('p-bits %s') : _('p-bit %s')).format(pb.join(','));
}

/* the flow diagram: services → GEM ports → queues → T-CONTs */
function flowSpec(map, hw, o) {
	const pv = provOf(map);
	if (!pv.gems.length && !Object.keys(pv.tconts).some(function(k) { return pv.tconts[k].alloc_id != null; }))
		return null;
	o = o || {};
	const mt = match(map, hw, o);
	const gState = {}, tState = {};
	mt.gems.forEach(function(r) { gState[r.port] = r.state; });
	mt.tconts.forEach(function(r) { tState[r.alloc] = r.state; });
	const S = [], G = [], Q = [], T = [], links = [];
	const have = {};
	const add = function(list, nd) { if (!have[nd.id]) { have[nd.id] = true; list.push(nd); } };
	const link = function(l) { if (!links.some(function(x) { return x.from === l.from && x.to === l.to; })) links.push(l); };
	const hwLine = function(st) {
		switch (st) {
		case 'ok': return { text: _('in the chip'), status: 'ok' };
		case 'missing': return { text: _('not in the chip'), status: 'warn' };
		case 'direction': return { text: _('chip: another direction'), status: 'warn' };
		case 'path': return { text: _('sent through another T-CONT'), status: 'warn' };
		}
		return null;
	};
	const capTip = function(td) { return td ? _('The operator\'s limit upstream: %s').format(tdWords(td)) + '\n' + WORD_CAP : null; };
	(map.services || []).forEach(function(sv) {
		const gp = (Array.isArray(sv.gem_ports) ? sv.gem_ports : []).filter(function(g) { return g && g.id != null; });
		if (!gp.length)
			return;
		const both = gp.some(function(g) { return g.direction === 'both' || g.direction === 'up'; });
		add(S, { id: 's:' + sv.id, title: pv.names[sv.id] || sv.id, subtitle: sv.mc ? _('multicast') : dirWord(both ? 'both' : 'down') });
		gp.forEach(function(g) {
			link({ from: 's:' + sv.id, to: 'g:' + g.id, arrow: 'end', labelAt: 'end', label: pbitsText(g.pbits),
				tip: pbitsText(g.pbits) ? _('The router\'s 802.1p priority bits choose the GEM port.') : null });
		});
	});
	pv.gems.forEach(function(e) {
		const g = e.g || {};
		const lines = [];
		const dn = tdShort(tdOf(map, g.rate_down));
		if (dn) lines.push('↓ ' + dn);
		else if (g.direction === 'down') lines.push(dirWord('down'));
		else if (!e.g) lines.push(_('no service'));
		const hl = hwLine(gState[e.id]);
		if (hl) lines.push(hl);
		const pk = peakOf(hw, o.peaks, e.id);
		if (pk && pk.up !== null) lines.push(_('peak ↑ %s').format(kbps(pk.up)));
		else if (pk && pk.dn !== null && g.direction === 'down') lines.push(_('peak ↓ %s').format(kbps(pk.dn)));
		add(G, { id: 'g:' + e.id, title: _('GEM port %d').format(e.id), lines: lines, status: hl && hl.status === 'warn' ? 'warn' : null,
			tip: [ WORD_GEM, g.rate_up ? _('Up: %s').format(tdWords(tdOf(map, g.rate_up))) : null, g.rate_down ? _('Down: %s').format(tdWords(tdOf(map, g.rate_down))) : null,
				pk ? WORD_PEAK : null, hl ? WORD_CHIP : null ].filter(function(x) { return x; }).join('\n') });
		const up = tdShort(tdOf(map, g.rate_up));
		const tI = g.tcont ? g.tcont.inst : e.tcont;
		if (g.queue && g.direction !== 'down') {
			add(Q, { id: 'q:' + g.queue.inst, prio: g.queue.priority, title: _('Queue P%d').format(g.queue.priority), subtitle: policyWord(g.queue.policy, g.queue.weight) || null });
			link({ from: 'g:' + e.id, to: 'q:' + g.queue.inst, arrow: 'end', labelAt: 'start', label: up ? '↑ ' + up : null, tip: capTip(tdOf(map, g.rate_up)) });
			if (tI != null)
				link({ from: 'q:' + g.queue.inst, to: 't:' + tI, arrow: 'end' });
		}
		else if (tI != null && g.direction !== 'down')
			link({ from: 'g:' + e.id, to: 't:' + tI, arrow: 'end', labelAt: 'start', label: up ? '↑ ' + up : null, tip: capTip(tdOf(map, g.rate_up)) });
	});
	Object.keys(pv.tconts).map(function(k) { return pv.tconts[k]; }).sort(function(a, b) { return (a.alloc_id || 0) - (b.alloc_id || 0); }).forEach(function(t) {
		if (!t.used && t.alloc_id == null)
			return;
		const lines = [];
		if (!t.used) lines.push(_('no service'));
		const hl = t.alloc_id != null ? hwLine(tState[t.alloc_id]) : null;
		if (hl) lines.push(hl);
		add(T, { id: 't:' + t.inst, title: 'T-CONT', subtitle: t.alloc_id != null ? 'Alloc-ID ' + t.alloc_id : _('no Alloc-ID'), lines: lines,
			status: hl && hl.status === 'warn' ? 'warn' : null, tip: [ WORD_TCONT, WORD_ALLOC, hl ? WORD_CHIP : null ].filter(function(x) { return x; }).join('\n') });
	});
	/* a link to a node never drawn (a T-CONT with neither a service nor an Alloc-ID) is left out */
	const drawn = links.filter(function(l) { return have[l.from] && have[l.to]; });
	Q.sort(function(a, b) { return (a.prio - b.prio) || (+a.id.slice(2) - +b.id.slice(2)); });
	const all = [ [ S, 96 ], [ G, 128 ], [ Q, 44 ], [ T, 0 ] ].filter(function(x) { return x[0].length; });
	const stages = all.map(function(x) { return x[0]; });
	/* the gap after a column: room for "p-bit N" after the services, wide after the GEM ports (the upstream limits), narrow elsewhere */
	const gaps = all.slice(0, -1).map(function(x) { return x[1]; });
	const descr = G.map(function(n) { return n.title + (n.tip ? ' (' + n.tip + ')' : ''); }).join('; ');
	return { title: _('What the OLT provisioned: services, GEM ports, queues and T-CONTs'), desc: descr, stages: stages, links: drawn,
		/* the services' column is half as wide again: their names are the longest texts of the drawing */
		minBox: 118, gaps: gaps, weights: all.map(function(x) { return x[0] === S ? 1.5 : 1; }) };
}

/* ---------------------------------------------------------------- the panel */
function tag(text, lvl) {
	return E('span', { 'class': 'ppq-tag' + (lvl ? ' ' + lvl : '') }, [ text ]);
}

function stateTag(st) {
	switch (st) {
	case 'ok': return tag(_('matches'), 'ok');
	case 'missing': return tag(_('not in the chip'), 'warn');
	case 'extra': return tag(_('only in the chip'), 'warn');
	case 'direction': return tag(_('direction differs'), 'warn');
	case 'path': return tag(_('sent through another T-CONT'), 'warn');
	case 'mgmt': return tag(_('management channel'), 'info');
	case 'omcc': return tag(_('the OMCI channel\'s own (Alloc-ID = ONU-ID)'), 'info');
	}
	return tag(_('not checked'));
}

function table(head, rows) {
	return E('div', { 'class': 'ppq-scroll' }, [ E('table', { 'class': 'ppq-t' }, [ E('tr', {}, head.map(function(h) { return E('th', {}, [ h ]); })) ].concat(rows)) ]);
}

function cell(v, sub, cls) {
	return E('td', { 'class': cls || '' }, [ v == null || v === '' ? '—' : v, sub ? E('small', {}, [ sub ]) : '' ]);
}

function panel() {
	injectStyle();
	const lead = E('div', {}, [ E('p', { 'class': 'ppq-lead' }, [ _('Reading the OLT configuration…') ]) ]);
	const flow = E('div', { 'class': 'ppq-flow', 'hidden': 'hidden' });
	const legend = E('p', { 'class': 'ppq-note', 'hidden': 'hidden' }, [ _('The arrows show upstream traffic. Priority bits select the GEM port. Traffic waits in a queue until the OLT grants its T-CONT time to transmit. Labels show limits the OLT sets on the module (↑ up, ↓ down). The OLT enforces subscription speeds.') ]);
	const cards = E('div', { 'class': 'ppq-cards', 'hidden': 'hidden' });
	const hwBox = E('div');
	const tables = E('div');
	/* the words of the diagram for a reader on a phone too (the boxes' tips need a mouse) */
	const words = gpon.details(_('What these words mean'), [ E('dl', { 'class': 'ppq-words' }, [
		E('dt', {}, [ _('GEM port') ]), E('dd', {}, [ WORD_GEM ]),
		E('dt', {}, [ 'T-CONT' ]), E('dd', {}, [ WORD_TCONT ]),
		E('dt', {}, [ 'Alloc-ID' ]), E('dd', {}, [ WORD_ALLOC ]),
		E('dt', {}, [ _('In the chip') ]), E('dd', {}, [ WORD_CHIP ]),
		E('dt', {}, [ _('↑ / ↓ limits') ]), E('dd', {}, [ WORD_CAP ])
	]) ]);
	words.hidden = true;
	const node = E('div', { 'class': 'ppq' }, [ lead, flow, legend, words, cards, hwBox, tables ]);
	let mount = null, last = null, narrow = false;
	/* below NARROW_PX of its own width the panel draws one card per GEM port instead of the diagram (a five-column flow cut to
	   ~110 px boxes is not readable at 390 px); the cards carry the same facts */
	const isNarrow = function() { const w = node.getBoundingClientRect().width; return w > 0 && w < NARROW_PX; };
	if (typeof ResizeObserver !== 'undefined')
		new ResizeObserver(function() {
			if (last && isNarrow() !== narrow) update(last[0], last[1], last[2]);
		}).observe(node);

	/* one card per GEM port: service · GEM port · chip state, then p-bits → queue → T-CONT, then the two limits */
	function cardsView(map, hw) {
		const pv = provOf(map);
		const mt = match(map, hw, last && last[2]), st = {};
		mt.gems.forEach(function(r) { st[r.port] = r.state; });
		return pv.gems.map(function(e) {
			const g = e.g || {}, x = g.queue, t = g.tcont;
			const path = [ pbitsText(g.pbits),
				x ? _('queue, priority %d').format(x.priority) + (policyWord(x.policy, x.weight) ? ' (' + policyWord(x.policy, x.weight) + ')' : '') : null,
				t ? 'T-CONT' + (t.alloc_id != null ? ' ' + t.alloc_id : '') : null ].filter(function(v) { return v; });
			const svc = svcLabel(pv, e.svcs);
			const pk = peakOf(hw, last && last[2] && last[2].peaks, e.id);
			return E('div', { 'class': 'ppq-card' + ((st[e.id] === 'missing' || st[e.id] === 'direction' || st[e.id] === 'path') ? ' warn' : ''), 'data-port': String(e.id) }, [
				E('div', { 'class': 'ppq-card-h' }, [ E('b', {}, [ svc || _('GEM port %d').format(e.id) ]),
					svc ? E('span', { 'class': 'ppq-sub' }, [ _('GEM port %d').format(e.id) ]) : '', st[e.id] ? stateTag(st[e.id]) : '' ]),
				path.length ? E('div', { 'class': 'ppq-path' }, [ path.join(' → ') ]) : '',
				e.g ? E('div', { 'class': 'ppq-lim' }, [ E('span', {}, [ '↑ ', g.rate_up ? tdWords(tdOf(map, g.rate_up)) : (g.direction === 'down' ? _('downstream only') : _('no limit set')) ]),
					E('span', {}, [ '↓ ', g.rate_down ? tdWords(tdOf(map, g.rate_down)) : _('no limit set') ]) ]) : '',
				pk ? E('div', { 'class': 'ppq-lim' }, [ _('Peak since boot:'), pk.up !== null ? E('span', {}, [ '↑ ', kbps(pk.up) ]) : '',
					pk.dn !== null ? E('span', {}, [ '↓ ', kbps(pk.dn) ]) : '' ]) : '',
				e.g ? E('div', { 'class': 'ppq-sub' }, [ gpon.mibLink(268, g.ctp) ].concat(
					t ? [ ' · ', gpon.mibLink(262, t.inst, _('its T-CONT in the MIB')) ] : [])) : '' ]);
		});
	}

	function hwPart(map, hw) {
		if (hw == null)
			return [ E('h4', {}, [ _('What the chip does') ]), E('p', { 'class': 'ppq-note' }, [ _('Reading what the chip was programmed with…') ]) ];
		if (!hwOk(hw))
			return [ E('h4', {}, [ _('What the chip does') ]), E('p', { 'class': 'ppq-note' }, [ hw.error === 'no_device' ? _('The chip\'s settings cannot be read: the GPON driver is not loaded.')
				: _('The chip\'s settings could not be read (%s).').format(hw.error || '?') ]) ];
		const mt = match(map, hw, last && last[2]);
		const kids = [ E('h4', {}, [ _('What the chip does'), mt.diffs ? tag(_('Differences: %d').format(mt.diffs), 'warn') : ((mt.tconts.length || mt.gems.length) ? tag(_('matches'), 'ok') : '') ]) ];
		const ports = {};
		(hw.queues || []).forEach(function(x) { if (x.egress_port != null) ports[x.egress_port] = true; });
		const shp = (hw.shapers || []).map(function(s) { return rate(s.pir); }).filter(function(x) { return x; });
		const uniq = shp.filter(function(x, i) { return shp.indexOf(x) === i; }).slice(0, 6);
		kids.push(E('p', { 'class': 'ppq-note' }, [ _('In the packet engine now:') + (typeof hw.age_s === 'number' && hw.age_s > 0 ? ' ' + _('(read %d s ago)').format(hw.age_s) : '') ]),
			E('div', { 'class': 'ppq-chips ppq-count' }, [ [ _('T-CONTs: %d'), hw.tconts.length ], [ _('GEM ports: %d'), hw.gem_ports.length ],
				[ _('Queues: %d'), (hw.queues || []).length ], [ _('Egress ports: %d'), Object.keys(ports).length ], [ _('Schedulers: %d'), (hw.schedulers || []).length ],
				[ _('Shapers: %d'), (hw.shapers || []).length ], [ _('Meters: %d'), (hw.meters || []).length ] ].map(function(x) { return E('span', {}, [ x[0].format(x[1]) ]); })));
		if (!mt.tconts.length && !mt.gems.length)
			return kids;
		if (mt.tconts.length)
			kids.push(table([ 'Alloc-ID', _('The operator requested'), _('The chip has'), '' ], mt.tconts.map(function(r) {
				const h = r.hw;
				const ws = r.queues.map(function(x) { return x.weight; });
				return E('tr', { 'class': [ 'ok', 'unknown', 'omcc' ].indexOf(r.state) >= 0 ? '' : 'warn' }, [
					cell(String(r.alloc), null, 'n'),
					r.omci ? cell(r.gems.length ? _('GEM ports %s').format(r.gems.join(', ')) : _('no GEM port')) : cell(null),
					h ? cell(_('T-CONT %d on egress port %s').format(h.idx, h.egress_port != null ? String(h.egress_port) : '—'),
						r.queues.length ? _('%d queues, weights %s').format(r.queues.length, ws.join(' ')) : _('no queue on that port')) : cell(null),
					E('td', {}, [ stateTag(r.state) ]) ]);
			})));
		if (mt.gems.length)
			kids.push(table([ _('GEM port'), _('Service', 'ISP service'), _('The operator requested'), _('The chip has'), '' ], mt.gems.map(function(r) {
				const o = r.omci, h = r.hw;
				const flags = h ? [ HW_DIR[h.direction] ? dirWord(HW_DIR[h.direction]) : null, h.is_mc ? _('multicast') : null, h.encryption ? _('encrypted') : null ]
					.filter(function(x) { return x; }).join(' · ') : null;
				/* where the chip sends it — its upstream queue and the T-CONT (by Alloc-ID) */
				const via = (h && h.us && typeof h.us.queue === 'number') ? (r.chipAlloc != null ? _('queue %d → T-CONT, Alloc-ID %d').format(h.us.queue, r.chipAlloc)
					: _('queue %d').format(h.us.queue)) : null;
				const pl = provLines(hw.prov, r.port);
				return E('tr', { 'class': [ 'ok', 'unknown', 'mgmt', 'omcc' ].indexOf(r.state) >= 0 && !pl.warn ? '' : 'warn' }, [
					cell(String(r.port), null, 'n'), cell(r.service),
					o ? cell(dirWord(o.direction), [ o.rate_up ? '↑ ' + tdWords(tdOf(map, o.rate_up)) : null, o.rate_down ? '↓ ' + tdWords(tdOf(map, o.rate_down)) : null ].filter(function(x) { return x; }).join(' · ') || null) : cell(null),
					h ? cell(_('index %d').format(h.idx), [ via, flags, pl.text ].filter(function(x) { return x; }).join(' · ') || null) : cell(null),
					E('td', {}, [ stateTag(r.state) ]) ]);
			})));
		if (uniq.length)
			kids.push(E('div', {}, [ E('p', { 'class': 'ppq-note' }, [ _('Peak rates the chip\'s shapers are set to:') ]), E('div', { 'class': 'ppq-chips' }, uniq.map(function(x) { return E('span', {}, [ x ]); })) ]));
		const pv = hw.prov;
		kids.push(E('p', { 'class': 'ppq-note' }, [ _('Matched by Alloc-ID and GEM port number; each GEM port\'s T-CONT is the one the chip really sends it through.') + ' ' +
			(!pv ? _('Could not determine which limit programmed each meter.')
			 : pv.td_target === 'meter' ? _('The operator\'s limits are applied as meters (policers) on the GEM ports, each checked against the meter the chip holds; the shapers are the chip\'s own settings.')
			 : pv.td_target === 'shaper' ? _('The operator\'s limits are applied as the shapers of the priority queues, each checked against the shaper the chip holds.')
			 : _('The MIB tells the module to apply no rate limits.')) ]));
		return kids;
	}

	function tableView(map, hw, o) {
		const pv = provOf(map);
		const peaks = o && o.peaks;
		const rows = pv.gems.filter(function(e) { return e.g; }).map(function(e) {
			const g = e.g, x = g.queue, t = g.tcont;
			const pk = peakOf(hw, peaks, e.id);
			return E('tr', {}, [ cell(svcLabel(pv, e.svcs)), cell(gpon.mibLink(268, g.ctp, String(e.id)), null, 'n'),
				cell(Array.isArray(g.pbits) ? g.pbits.join(',') : null), cell(g.rate_up ? tdWords(tdOf(map, g.rate_up)) : null), cell(g.rate_down ? tdWords(tdOf(map, g.rate_down)) : null),
				cell(pk ? [ pk.up !== null ? '↑ ' + kbps(pk.up) : null, pk.dn !== null ? '↓ ' + kbps(pk.dn) : null ].filter(function(x) { return x; }).join(' · ') : null),
				cell(x ? _('priority %d').format(x.priority) : null, x ? policyWord(x.policy, x.weight) : null),
				cell(t ? gpon.mibLink(262, t.inst, t.alloc_id != null ? String(t.alloc_id) : _('no Alloc-ID')) : null, null, 'n') ]);
		});
		const qs = {}, order = [];
		pv.gems.forEach(function(e) {
			const g = e.g;
			if (!g || !g.queue || g.direction === 'down')
				return;
			const k = g.queue.inst;
			if (!qs[k]) { qs[k] = { q: g.queue, alloc: g.tcont ? g.tcont.alloc_id : null, ports: [] }; order.push(k); }
			qs[k].ports.push(e.id);
		});
		const qrows = order.map(function(k) {
			const r = qs[k];
			const ups = r.ports.map(function(port) { const pk = peakOf(hw, peaks, port); return pk && pk.up !== null ? { port: port, up: pk.up } : null; })
				.filter(function(v) { return v; });
			const upCell = !ups.length ? null : ups.length === 1 && r.ports.length === 1 ? '↑ ' + kbps(ups[0].up)
				: ups.map(function(v) { return '↑ ' + kbps(v.up) + ' (' + v.port + ')'; }).join(' · ');
			return E('tr', {}, [ cell(r.alloc != null ? String(r.alloc) : null, null, 'n'), cell(String(r.q.priority), null, 'n'), cell(policyWord(r.q.policy, r.q.weight)),
				cell(r.ports.join(', ')), cell(upCell) ]);
		});
		const kids = [];
		if (rows.length)
			kids.push(table([ _('Service', 'ISP service'), _('GEM port'), _('802.1p'), _('Upstream limit'), _('Downstream limit'), _('Peak since boot'), _('Queue'), 'Alloc-ID' ], rows));
		if (qrows.length)
			kids.push(E('h4', {}, [ _('Upstream queues') ]), table([ 'Alloc-ID', _('Priority'), _('Scheduling'), _('GEM ports'), _('Peak since boot') ], qrows));
		return kids.length ? gpon.details(_('QoS tables'), kids, { 'class': 'ppq-tables' }) : '';
	}

	function update(map, hw, o) {
		last = [ map, hw, o ];
		narrow = isNarrow();
		const clear = function(n) { while (n.firstChild) n.removeChild(n.firstChild); };
		clear(hwBox);
		clear(tables);
		clear(cards);
		flow.hidden = true;
		legend.hidden = true;
		words.hidden = true;
		cards.hidden = true;
		const say = function(t) { clear(lead); lead.appendChild(E('p', { 'class': 'ppq-lead' }, [ t ])); };
		if (!map) {
			say(_('Reading the OLT configuration…'));
			return;
		}
		/* not_available: omcid has compiled no Service Map yet — no OLT has provisioned anything: the same as an empty one */
		if (!mapOk(map) && map.error !== 'not_available') {
			say(_('The services could not be read.'));
			hwPart(map, hw).forEach(function(k) { hwBox.appendChild(k); });
			return;
		}
		const spec = mapOk(map) ? flowSpec(map, hw, o) : null;
		if (!spec) {
			clear(lead);
			lead.appendChild(E('div', { 'class': 'ppq-none' }, [ E('b', {}, [ _('No QoS configuration from the OLT yet.') ]),
				_('No T-CONT has an Alloc-ID and there is no GEM port or bandwidth limit: they arrive once the module is registered on the fibre and the operator configures it.') ]));
		}
		else {
			words.hidden = false;
			const pv = provOf(map);
			const asg = Object.keys(pv.tconts).filter(function(k) { return pv.tconts[k].alloc_id != null; });
			const lims = pv.gems.filter(function(e) { return e.g && (e.g.rate_up || e.g.rate_down); }).length;
			clear(lead);
			lead.appendChild(E('div', { 'class': 'ppq-chips ppq-count' }, [
				E('span', {}, [ _('GEM ports: %d').format(pv.gems.length) ]), E('span', {}, [ _('T-CONTs with an Alloc-ID: %d').format(asg.length) ]),
				E('span', { 'title': WORD_CAP }, [ _('GEM ports with a bandwidth limit: %d').format(lims) ]) ]));
			/* the most upstream the operator has GRANTED since the module started — the ceiling of the subscription
			   once a speed test ran (the limits above are only the caps set on the module) */
			const gp = o && o.peaks && o.peaks['pon.us_grant_kbps'];
			if (gp && typeof gp.v === 'number' && gp.v > 0)
				lead.appendChild(E('p', { 'class': 'ppq-lead', 'title': WORD_GRANT }, [ _('The highest upstream rate granted by the OLT since boot is %s.').format(kbps(gp.v)), ' ',
					E('span', { 'class': 'ppq-sub' }, [ _('After a speed test, this figure approximates the subscription\'s upload rate.') ]) ]));
			if (narrow) {
				cards.hidden = false;
				cardsView(map, hw).forEach(function(c) { cards.appendChild(c); });
			}
			else {
				flow.hidden = false;
				legend.hidden = false;
				if (mount) mount.update(spec);
				else mount = gsvg.mount(flow, spec);
			}
			tables.appendChild(tableView(map, hw, o));
		}
		hwPart(map, hw).forEach(function(k) { hwBox.appendChild(k); });
	}

	return { node: node, update: update };
}

/* ---------------------------------------------------------------- live bars per service */
function serviceBars(o) {
	injectStyle();
	const node = E('div', { 'class': 'ppq-sb' });
	const rows = (o.rows || []).map(function(r) {
		const mk = function(dir) {
			const f = E('div', { 'class': 'ppq-sb-f' }), v = E('span', { 'class': 'ppq-sb-v' }, [ '—' ]);
			return { f: f, v: v, id: 'gem.' + r.idx + '.' + (dir === 'ds' ? 'rx' : 'tx') + '_kbps',
				el: E('div', { 'class': 'ppq-sb-c', 'title': dir === 'ds' ? _('down, from the OLT') : _('up, to the OLT') }, [
					E('b', { 'class': dir, 'aria-hidden': 'true' }, [ dir === 'ds' ? '↓' : '↑' ]), E('div', { 'class': 'ppq-sb-t' }, [ f ]), v ]) };
		};
		const ds = mk('ds'), us = mk('us');
		const el = E('div', { 'class': 'ppq-sb-r', 'data-idx': String(r.idx) }, [
			E('span', { 'class': 'ppq-sb-l', 'title': r.label }, [ r.label, E('small', {}, [ r.portId != null ? _('GEM port %d').format(r.portId) : _('GEM index %d').format(r.idx) ]) ]), ds.el, us.el ]);
		node.appendChild(el);
		return { ds: ds, us: us };
	});
	function update() {
		const t = ppt.tokens(node);
		node.style.setProperty('--ppq-ds', t.series[6]);
		node.style.setProperty('--ppq-us', t.series[3]);
		const val = function(id) { const l = o.live.latest(id); return l && typeof l.v === 'number' ? l.v : null; };
		let mx = 0;
		rows.forEach(function(r) { [ r.ds, r.us ].forEach(function(c) { c.raw = val(c.id); if (c.raw > mx) mx = c.raw; }); });
		rows.forEach(function(r) {
			[ [ r.ds, 6 ], [ r.us, 3 ] ].forEach(function(p) {
				const c = p[0];
				c.v.textContent = ppm.format(c.id, c.raw);
				c.f.style.width = (c.raw > 0 && mx > 0 ? Math.max(2, c.raw / mx * 100) : 0).toFixed(1) + '%';
				c.f.style.background = t.series[p[1]];
			});
		});
	}
	const ids = [];
	rows.forEach(function(r) { ids.push(r.ds.id, r.us.id); });
	const later = ppt.shown(node, update);
	const off = o.live.subscribe(ids, function(P, ev) { if (ev.type === 'data') later(); });
	const stop = ppt.watch(later);
	update();
	return { node: node, update: update, destroy: function() { if (typeof off === 'function') off(); if (typeof stop === 'function') stop(); } };
}

return baseclass.extend({
	callHw: callHw,
	callHwOnly: callHwOnly,
	panel: panel,
	gemMap: gemMap,
	prov: provOf,
	serviceBars: serviceBars
});
