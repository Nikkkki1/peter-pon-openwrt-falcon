// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require tools.pp_theme as ppt';
'require tools.pp_metrics as ppm';
'require tools.gpon as gpon';


const WIN_LABEL = { '5m': _('5 min'), '1h': _('1 hour'), '24h': _('24 hours') };
const WIN_MS = { '5m': 300000, '1h': 3600000, '24h': 86400000 };
const TIME_STEPS = [ 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200, 10800, 21600, 43200 ].map(function(s) { return s * 1000; });

function injectStyle() {
	ppt.css('pp_chart', [
		'.ppc { position:relative; border-radius:14px; padding:.9em 1em .7em; margin:0 0 1.2em; box-sizing:border-box; min-width:0; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.28)); background:var(--background-color-high, transparent); ' +
			'box-shadow:0 1px 2px rgba(0,0,0,.04), 0 4px 16px rgba(0,0,0,.04) }',
		'.ppc-head { display:flex; flex-wrap:wrap; align-items:center; gap:.5em .9em; margin:0 0 .55em }',
		'.ppc-title { margin:0; font-size:1.05em; font-weight:600; flex:1 1 auto; min-width:8em }',
		'.ppc-tools { display:flex; align-items:center; gap:.4em; flex-wrap:wrap }',
		'.ppc-seg { display:inline-flex; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); border-radius:8px; overflow:hidden }',
		'.ppc-seg button, .ppc-btn { font:inherit; font-size:12.5px; line-height:1; padding:.45em .7em; margin:0; border:0; cursor:pointer; ' +
			'background:transparent; color:inherit; min-height:0; height:auto; box-shadow:none; text-transform:none; letter-spacing:normal }',
		'.ppc-seg button + button { border-left:1px solid var(--border-color-medium, rgba(127,127,127,.35)) }',
		'.ppc-seg button[aria-pressed="true"] { background:var(--primary-color-high, #1976d2); color:var(--on-primary-color, #fff); font-weight:600 }',
		'.ppc-btn { display:inline-flex; align-items:center; gap:.35em; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); border-radius:8px }',
		'.ppc-btn .gpa-icon { width:14px; height:14px }',
		'.ppc-btn[aria-pressed="true"] { background:color-mix(in srgb, var(--warn-color-high, #ef6c00) 16%, transparent); ' +
			'border-color:var(--warn-color-high, #ef6c00) }',
		'.ppc-seg button:focus-visible, .ppc-btn:focus-visible, .ppc-chip:focus-visible, .ppc-plot:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'.ppc-legend { display:flex; flex-wrap:wrap; gap:.4em; margin:0 0 .5em; min-width:0 }',
		'.ppc-chip { display:inline-flex; align-items:center; gap:.45em; font:inherit; font-size:12.5px; line-height:1.2; padding:.3em .65em .3em .5em; ' +
			'margin:0; cursor:pointer; border-radius:999px; color:inherit; background:transparent; min-height:0; height:auto; max-width:100%; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); box-shadow:none; text-transform:none; transition:opacity .15s, background .15s }',
		'.ppc-chip[aria-pressed="false"] { opacity:.5 } .ppc-chip[aria-pressed="false"] .ppc-dot { background:transparent !important }',
		'.ppc-chip:hover { background:color-mix(in srgb, currentColor 6%, transparent) }',
		'.ppc-dot { width:10px; height:10px; border-radius:50%; flex:none; border:2px solid; box-sizing:border-box }',
		'.ppc-chip-l { overflow:hidden; text-overflow:ellipsis; white-space:nowrap }',
		'.ppc-chip-v { font-variant-numeric:tabular-nums; font-weight:600; white-space:nowrap }',
		'.ppc-side { display:inline-flex; opacity:.55; margin-left:-.15em } .ppc-side svg { display:block }',
		'.ppc-plot { position:relative; width:100%; touch-action:pan-y; outline:none; border-radius:6px }',
		'.ppc-plot canvas { position:absolute; left:0; top:0; display:block }',
		'.ppc-tip { position:absolute; z-index:5; pointer-events:none; min-width:11em; max-width:min(22em, 90%); padding:.55em .7em; border-radius:10px; ' +
			'font-size:12.5px; line-height:1.35; background:var(--background-color-high, #fff); color:var(--text-color-highest, #1f2328); ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); box-shadow:0 8px 24px rgba(0,0,0,.16); font-variant-numeric:tabular-nums }',
		'.ppc-tip[hidden], .ppc-empty[hidden], .ppc-paused[hidden] { display:none }',
		'.ppc-tip-t { font-weight:600; margin-bottom:.3em; color:var(--pp-muted-fg, #5f6368) }',
		'.ppc-tip-r { display:flex; align-items:center; gap:.5em; white-space:nowrap } .ppc-tip-r .ppc-tip-l { flex:1 1 auto; overflow:hidden; text-overflow:ellipsis }',
		'.ppc-tip-r b { font-weight:600; margin-left:.8em }',
		'.ppc-tip-e { margin-top:.35em; padding-top:.3em; border-top:1px solid var(--border-color-low, rgba(127,127,127,.2)); white-space:normal }',
		'.ppc-empty { position:absolute; inset:0; display:flex; align-items:center; justify-content:center; text-align:center; padding:1em; ' +
			'font-size:13px; color:var(--pp-muted-fg, #5f6368); pointer-events:none }',
		'.ppc-paused { position:absolute; top:6px; left:50%; transform:translateX(-50%); font-size:11.5px; font-weight:600; padding:.15em .6em; border-radius:999px; ' +
			'pointer-events:none; background:color-mix(in srgb, var(--warn-color-high, #ef6c00) 18%, var(--background-color-high, #fff)); ' +
			'border:1px solid var(--warn-color-high, #ef6c00) }',
		'.ppc-sr { position:absolute; width:1px; height:1px; margin:-1px; padding:0; overflow:hidden; clip:rect(0 0 0 0); white-space:nowrap; border:0 }',
		'@media (prefers-reduced-motion: reduce) { .ppc-chip { transition:none } }',
		'@media (max-width: 480px) { .ppc { padding:.7em .6em .5em; border-radius:12px } .ppc-tools { width:100% } }'
	]);
}

/* 1-2-2.5-5 × 10^k, the smallest ≥ raw */
function niceStep(raw) {
	if (!(raw > 0))
		return 1;
	const p = Math.pow(10, Math.floor(Math.log10(raw)));
	const f = raw / p;
	return (f <= 1 ? 1 : f <= 2 ? 2 : f <= 2.5 ? 2.5 : f <= 5 ? 5 : 10) * p;
}

function pad2(n) {
	return (n < 10 ? '0' : '') + n;
}

function clock(t, secs) {
	const d = new Date(t);
	return pad2(d.getHours()) + ':' + pad2(d.getMinutes()) + (secs ? ':' + pad2(d.getSeconds()) : '');
}

function dateTime(t, win) {
	const d = new Date(t);
	const s = clock(t, true);
	return win > 3600000 ? d.getFullYear() + '-' + pad2(d.getMonth() + 1) + '-' + pad2(d.getDate()) + ' ' + s : s;
}

/* Fritsch–Carlson monotone cubic through pts [[x,y]…] (one segment, no nulls) */
function monotonePath(ctx, pts, moveFirst) {
	const n = pts.length;
	if (moveFirst)
		ctx.moveTo(pts[0][0], pts[0][1]);
	if (n === 1)
		return;
	if (n === 2) {
		ctx.lineTo(pts[1][0], pts[1][1]);
		return;
	}
	const dx = [], d = [], m = [];
	for (let i = 0; i < n - 1; i++) {
		dx[i] = pts[i + 1][0] - pts[i][0];
		d[i] = dx[i] ? (pts[i + 1][1] - pts[i][1]) / dx[i] : 0;
	}
	m[0] = d[0];
	m[n - 1] = d[n - 2];
	for (let i = 1; i < n - 1; i++)
		m[i] = (d[i - 1] * d[i] <= 0) ? 0 : (3 * (dx[i - 1] + dx[i])) / ((2 * dx[i] + dx[i - 1]) / d[i - 1] + (dx[i] + 2 * dx[i - 1]) / d[i]);
	for (let i = 0; i < n - 1; i++) {
		const h = dx[i] / 3;
		ctx.bezierCurveTo(pts[i][0] + h, pts[i][1] + m[i] * h, pts[i + 1][0] - h, pts[i + 1][1] - m[i + 1] * h, pts[i + 1][0], pts[i + 1][1]);
	}
}

function stepPath(ctx, pts, moveFirst) {
	if (moveFirst)
		ctx.moveTo(pts[0][0], pts[0][1]);
	for (let i = 1; i < pts.length; i++) {
		ctx.lineTo(pts[i][0], pts[i - 1][1]);
		ctx.lineTo(pts[i][0], pts[i][1]);
	}
}

/* [ [ [x,y], … ], … ] — the runs of non-null points */
function segments(h, xOf, yOf) {
	const out = [];
	let cur = null;
	for (let i = 0; i < h.t.length; i++) {
		const v = h.v[i];
		if (v === null || v === undefined) {
			cur = null;
			continue;
		}
		if (!cur) {
			cur = [];
			out.push(cur);
		}
		cur.push([ xOf(h.t[i]), yOf(v) ]);
	}
	return out;
}

/* index of the sample nearest t (h.t sorted); -1 when empty */
function nearest(h, t) {
	let lo = 0, hi = h.t.length - 1;
	if (hi < 0)
		return -1;
	while (hi - lo > 1) {
		const mid = (lo + hi) >> 1;
		if (h.t[mid] < t) lo = mid; else hi = mid;
	}
	return Math.abs(h.t[lo] - t) <= Math.abs(h.t[hi] - t) ? lo : hi;
}

function create(o) {
	injectStyle();
	const live = o.live;
	const windows = o.windows || [ '5m', '1h', '24h' ];
	let win = o.window || windows[0];
	const height = o.height || 260;
	const series = [];
	const used = {};
	(o.series || []).forEach(function(s) {
		const m = ppm.get(s.id) || {};
		let slot = s.colour != null ? s.colour : (m.colour || 0);
		for (let k = 0; k < 8 && used[slot]; k++)
			slot = (slot + 1) % 8;
		used[slot] = true;
		series.push({ id: s.id, axis: s.axis === 'right' ? 'right' : 'left', slot: slot, label: s.label || m.label || s.id, kind: m.kind || 'gauge', on: true });
	});
	const evId = o.events === undefined ? 'pon.state' : o.events;

	/* refreeze: paused on a window chosen while its SLOW read was still on its way (a window switch, or a chart made paused) —
	 * the view is frozen again, once, when that read lands */
	let paused = false, frozen = null, refreeze = false, hover = null, raf = null, dirtyBase = true, lay = null, tok = null, err = null;

	const base = E('canvas', { 'aria-hidden': 'true' });
	const over = E('canvas', { 'aria-hidden': 'true' });
	const tip = E('div', { 'class': 'ppc-tip', 'hidden': '' });
	const empty = E('div', { 'class': 'ppc-empty' }, [ _('Waiting for data…') ]);
	const pausedTag = E('div', { 'class': 'ppc-paused', 'hidden': '' }, [ _('Paused') ]);
	const sr = E('div', { 'class': 'ppc-sr', 'aria-live': 'polite' });
	const plot = E('div', { 'class': 'ppc-plot', 'tabindex': '0', 'role': 'img', 'style': 'height:' + height + 'px' }, [ base, over, empty, pausedTag, tip ]);

	const chips = series.map(function(s) {
		const dot = E('span', { 'class': 'ppc-dot' });
		const val = E('span', { 'class': 'ppc-chip-v' }, [ '—' ]);
		const side = (series.some(function(x) { return x.axis === 'right'; }) && series.some(function(x) { return x.axis === 'left'; })) ?
			E('span', { 'class': 'ppc-side', 'title': s.axis === 'left' ? _('left axis') : _('right axis') }, [ E('<svg xmlns="http://www.w3.org/2000/svg" ' +
				'viewBox="0 0 12 12" width="11" height="11" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" aria-hidden="true">' +
				(s.axis === 'left' ? '<path d="M2.5 1.5v9M2.5 4h2.5M2.5 7.5h2.5"/>' : '<path d="M9.5 1.5v9M9.5 4H7M9.5 7.5H7"/>') + '</svg>') ]) : '';
		const b = E('button', { 'type': 'button', 'class': 'ppc-chip', 'aria-pressed': 'true', 'data-id': s.id,
			'title': (ppm.get(s.id) || {}).desc || '' }, [ dot, E('span', { 'class': 'ppc-chip-l' }, [ s.label ]), val, side ]);
		b.addEventListener('click', function() { toggle(s.id); });
		s.chip = b;
		s.dot = dot;
		s.val = val;
		return b;
	});

	const segBtns = {};
	const seg = E('div', { 'class': 'ppc-seg', 'role': 'group', 'aria-label': _('Time window') }, windows.map(function(w) {
		const b = E('button', { 'type': 'button', 'aria-pressed': w === win ? 'true' : 'false', 'data-win': w }, [ WIN_LABEL[w] || w ]);
		b.addEventListener('click', function() { setWindow(w); });
		segBtns[w] = b;
		return b;
	}));
	const pauseBtn = E('button', { 'type': 'button', 'class': 'ppc-btn', 'aria-pressed': 'false' }, [ gpon.icon('clock', 14), E('span', {}, [ _('Pause') ]) ]);
	pauseBtn.addEventListener('click', function() { pause(!paused); });
	const csvBtn = E('button', { 'type': 'button', 'class': 'ppc-btn', 'title': _('Download the shown data as CSV') }, [ gpon.icon('download', 14), E('span', {}, [ 'CSV' ]) ]);
	csvBtn.addEventListener('click', function() {
		gpon.saveFile('peterpon-' + series.map(function(s) { return s.id; }).join('+') + '-' + win + '.csv', csv(), 'text/csv');
	});

	const node = E('div', { 'class': 'ppc' }, [
		E('div', { 'class': 'ppc-head' }, [
			o.title ? E('h4', { 'class': 'ppc-title' }, [ o.title ]) : '',
			E('div', { 'class': 'ppc-tools' }, [ seg, pauseBtn, csvBtn ])
		]),
		E('div', { 'class': 'ppc-legend' }, chips),
		plot, sr
	]);

	function hist(id) {
		if (frozen && frozen[id])
			return frozen[id];
		return live ? live.history(id, WIN_MS[win] || win) : { t: [], v: [], g: [] };
	}

	function events(start, end) {
		if (Array.isArray(evId))
			return evId.filter(function(e) { return e.t >= start && e.t <= end; });
		if (!evId)
			return [];
		const h = hist(evId);
		const out = [];
		let prev = null;
		for (let i = 0; i < h.t.length; i++) {
			const v = h.v[i];
			if (v === null || v === undefined)
				continue;
			if (prev !== null && v !== prev && h.t[i] >= start)
				out.push({ t: h.t[i], from: prev, to: v, label: ppm.stateShort(prev) + ' → ' + ppm.stateShort(v), level: ppm.health(evId, v) || 'info' });
			prev = v;
		}
		return out;
	}

	function axisOf(side, data, plotH) {
		const ss = series.filter(function(s) { return s.on && s.axis === side; });
		if (!ss.length)
			return null;
		const id0 = ss[0].id, m = ppm.get(id0) || {};
		let lo = Infinity, hi = -Infinity;
		ss.forEach(function(s) {
			data[s.id].v.forEach(function(r) {
				const v = ppm.value(s.id, r);
				if (v === null) return;
				if (v < lo) lo = v;
				if (v > hi) hi = v;
			});
		});
		const has = lo !== Infinity;
		if (!has) { lo = 0; hi = 1; }
		if (m.kind === 'state') { lo = m.min != null ? m.min : 0; hi = m.max != null ? m.max : 7; }
		const au = ppm.axisUnit(id0, Math.max(Math.abs(lo), Math.abs(hi)));
		let l = lo / au.div, h = hi / au.div;
		const minH = m.min != null ? m.min / au.div : null, maxH = m.max != null ? m.max / au.div : null;
		if (m.kind !== 'state') {
			if (minH !== null && l >= minH) l = minH;
			const span = (h - l) || Math.abs(h) || 1;
			h = h + span * 0.12;
			if (maxH !== null && h > maxH) h = maxH;
		}
		if (h <= l) h = l + 1;
		const n = Math.max(2, Math.floor(plotH / 42));
		const step = m.kind === 'state' ? (plotH < 140 ? 2 : 1) : niceStep((h - l) / n);
		l = Math.floor(l / step + 1e-9) * step;
		h = Math.ceil(h / step - 1e-9) * step;
		const ticks = [];
		for (let v = l; v <= h + step * 1e-6; v += step)
			ticks.push(v);
		return { side: side, id: id0, div: au.div, unit: au.unit, lo: l, hi: h, step: step, ticks: ticks, has: has,
			labels: ticks.map(function(v) { return ppm.tickLabel(id0, v, step); }) };
	}

	function timeTicks(start, end, plotW) {
		const span = end - start, maxN = Math.max(2, Math.floor(plotW / 86));
		let step = TIME_STEPS[TIME_STEPS.length - 1];
		for (let i = 0; i < TIME_STEPS.length; i++)
			if (span / TIME_STEPS[i] <= maxN) { step = TIME_STEPS[i]; break; }
		const tz = new Date(start).getTimezoneOffset() * 60000;
		const out = [];
		for (let t = Math.ceil((start - tz) / step) * step + tz; t <= end; t += step)
			out.push(t);
		return { step: step, ticks: out, secs: step < 60000 };
	}

	function compute() {
		const W = Math.max(40, plot.clientWidth), H = height;
		const data = {};
		series.forEach(function(s) { data[s.id] = hist(s.id); });
		let end = null;
		series.forEach(function(s) { const e = data[s.id].end; if (e !== null && e !== undefined && (end === null || e > end)) end = e; });
		const has = series.some(function(s) { return s.on && data[s.id].v.some(function(v) { return v !== null; }); });
		if (end === null)
			end = Date.now();
		const winMs = WIN_MS[win] || win;
		const start = end - winMs;
		const ctx = base.getContext('2d');
		ctx.font = font(11.5);
		const padT = 20, padB = 24;
		const L = axisOf('left', data, H - padT - padB), R = axisOf('right', data, H - padT - padB);
		const wOf = function(A) { return A ? Math.max.apply(null, A.labels.map(function(l) { return ctx.measureText(l).width; }).concat([ ctx.measureText(A.unit).width ])) + 12 : 10; };
		const padL = wOf(L), padR = wOf(R);
		const px = { l: padL, r: W - padR, t: padT, b: H - padB };
		px.w = Math.max(10, px.r - px.l);
		px.h = Math.max(10, px.b - px.t);
		const xOf = function(t) { return px.l + (t - start) / winMs * px.w; };
		const yOfA = function(A) { return function(v) { return px.b - (v - A.lo) / (A.hi - A.lo) * px.h; }; };
		const T = timeTicks(start, end, px.w);
		return { W: W, H: H, px: px, start: start, end: end, win: winMs, data: data, L: L, R: R, T: T, has: has,
			xOf: xOf, yL: L ? yOfA(L) : null, yR: R ? yOfA(R) : null, ev: events(start, end) };
	}

	function font(px, bold) {
		const fam = getComputedStyle(node).fontFamily || 'sans-serif';
		return (bold ? '600 ' : '') + px + 'px ' + fam;
	}

	function colour(s) {
		return tok.series[s.slot % tok.series.length];
	}

	function yFor(s, raw) {
		const A = s.axis === 'right' ? lay.R : lay.L;
		const y = s.axis === 'right' ? lay.yR : lay.yL;
		const v = ppm.value(s.id, raw);
		return (A && v !== null) ? y(v / A.div) : null;
	}

	function sizeCanvas(c, W, H, dpr) {
		const w = Math.round(W * dpr), h = Math.round(H * dpr);
		if (c.width !== w || c.height !== h) {
			c.width = w;
			c.height = h;
		}
		c.style.width = W + 'px';
		c.style.height = H + 'px';
		const ctx = c.getContext('2d');
		ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
		ctx.clearRect(0, 0, W, H);
		return ctx;
	}

	function drawBase() {
		tok = ppt.tokens(node);
		lay = compute();
		const dpr = window.devicePixelRatio || 1;
		const ctx = sizeCanvas(base, lay.W, lay.H, dpr);
		const px = lay.px;
		series.forEach(function(s) {
			s.dot.style.borderColor = colour(s);
			s.dot.style.background = colour(s);
		});
		empty.hidden = lay.has;
		empty.textContent = err && !lay.has ? _('No data: %s').format(err) : (series.some(function(s) { return s.on; }) ? _('Waiting for data…') : _('All series are hidden. Click a name above to show it.'));
		if (!series.some(function(s) { return s.on; }))
			empty.hidden = false;
		/* horizontal grid + axes */
		ctx.lineWidth = 1;
		const G = lay.L || lay.R;
		ctx.font = font(11.5);
		ctx.textBaseline = 'middle';
		if (G) {
			G.ticks.forEach(function(v) {
				const y = Math.round((G === lay.L ? lay.yL : lay.yR)(v)) + 0.5;
				ctx.strokeStyle = tok.grid;
				ctx.beginPath();
				ctx.moveTo(px.l, y);
				ctx.lineTo(px.r, y);
				ctx.stroke();
			});
		}
		[ lay.L, lay.R ].forEach(function(A) {
			if (!A)
				return;
			const y = A === lay.L ? lay.yL : lay.yR;
			ctx.fillStyle = tok.muted;
			ctx.textAlign = A === lay.L ? 'right' : 'left';
			const x = A === lay.L ? px.l - 7 : px.r + 7;
			A.ticks.forEach(function(v, i) { ctx.fillText(A.labels[i], x, y(v)); });
			ctx.font = font(11, true);
			ctx.textBaseline = 'alphabetic';
			ctx.fillText(A.unit, x, px.t - 8);
			ctx.font = font(11.5);
			ctx.textBaseline = 'middle';
		});
		/* time axis */
		ctx.strokeStyle = tok.alpha(tok.fg, tok.dark ? 0.22 : 0.18);
		ctx.beginPath();
		ctx.moveTo(px.l, px.b + 0.5);
		ctx.lineTo(px.r, px.b + 0.5);
		ctx.stroke();
		ctx.textAlign = 'center';
		ctx.textBaseline = 'top';
		ctx.fillStyle = tok.muted;
		lay.T.ticks.forEach(function(t) {
			const x = Math.round(lay.xOf(t)) + 0.5;
			ctx.strokeStyle = tok.alpha(tok.fg, tok.dark ? 0.06 : 0.05);
			ctx.beginPath();
			ctx.moveTo(x, px.t);
			ctx.lineTo(x, px.b);
			ctx.stroke();
			const label = clock(t, lay.T.secs);
			const w = ctx.measureText(label).width / 2;
			if (x - w >= 0 && x + w <= lay.W)
				ctx.fillText(label, x, px.b + 7);
		});
		/* event markers */
		lay.ev.forEach(function(e) {
			const x = Math.round(lay.xOf(e.t)) + 0.5;
			const c = e.to != null && tok.state[e.to] ? tok.state[e.to] : (tok[e.level] || tok.primary);
			ctx.save();
			ctx.strokeStyle = tok.alpha(c, 0.55);
			ctx.setLineDash([ 3, 3 ]);
			ctx.beginPath();
			ctx.moveTo(x, px.t);
			ctx.lineTo(x, px.b);
			ctx.stroke();
			ctx.restore();
			ctx.fillStyle = c;
			ctx.beginPath();
			ctx.moveTo(x, px.b - 7);
			ctx.lineTo(x + 5, px.b);
			ctx.lineTo(x - 5, px.b);
			ctx.closePath();
			ctx.fill();
		});
		/* series: area under the first visible one, then every line */
		ctx.save();
		ctx.beginPath();
		ctx.rect(px.l, px.t - 4, px.w, px.h + 8);
		ctx.clip();
		const vis = series.filter(function(s) { return s.on && (s.axis === 'right' ? lay.R : lay.L); });
		vis.forEach(function(s, k) {
			const A = s.axis === 'right' ? lay.R : lay.L, y = s.axis === 'right' ? lay.yR : lay.yL;
			const segs = segments(lay.data[s.id], lay.xOf, function(r) { return y(ppm.value(s.id, r) / A.div); });
			const c = colour(s), path = s.kind === 'state' ? stepPath : monotonePath;
			if (k === 0) {
				const g = ctx.createLinearGradient(0, px.t, 0, px.b);
				g.addColorStop(0, tok.alpha(c, tok.dark ? 0.34 : 0.26));
				g.addColorStop(1, tok.alpha(c, 0));
				ctx.fillStyle = g;
				segs.forEach(function(p) {
					if (p.length < 2) return;
					ctx.beginPath();
					path(ctx, p, true);
					ctx.lineTo(p[p.length - 1][0], px.b);
					ctx.lineTo(p[0][0], px.b);
					ctx.closePath();
					ctx.fill();
				});
			}
			ctx.strokeStyle = c;
			ctx.fillStyle = c;
			ctx.lineWidth = k === 0 ? 2.25 : 1.75;
			ctx.lineJoin = 'round';
			ctx.lineCap = 'round';
			segs.forEach(function(p) {
				if (p.length === 1) {
					ctx.beginPath();
					ctx.arc(p[0][0], p[0][1], 2.2, 0, Math.PI * 2);
					ctx.fill();
					return;
				}
				ctx.beginPath();
				path(ctx, p, true);
				ctx.stroke();
			});
		});
		ctx.restore();
		/* legend values + the accessible summary */
		const txt = [];
		series.forEach(function(s) {
			const h = lay.data[s.id];
			let r = null;
			for (let i = h.v.length - 1; i >= 0; i--) if (h.v[i] !== null) { r = h.v[i]; break; }
			s.val.textContent = ppm.format(s.id, r);
			txt.push(s.label + ' ' + ppm.format(s.id, r));
		});
		plot.setAttribute('aria-label', (o.title ? o.title + ': ' : '') + txt.join(', '));
		dirtyBase = false;
	}

	function hitTest(x) {
		if (!lay)
			return null;
		const px = lay.px;
		if (x < px.l - 4 || x > px.r + 4)
			return null;
		const t = lay.start + (Math.min(Math.max(x, px.l), px.r) - px.l) / px.w * lay.win;
		/* snap to the nearest real sample of any visible series */
		let best = null;
		series.forEach(function(s) {
			if (!s.on) return;
			const h = lay.data[s.id], i = nearest(h, t);
			if (i < 0) return;
			for (let j = i, k = 0; k < 3 && j >= 0 && j < h.t.length; k++) {
				if (!(h.g && h.g[j]) && h.v[j] !== null) {
					if (best === null || Math.abs(h.t[j] - t) < Math.abs(best - t)) best = h.t[j];
					break;
				}
				j = (h.t[j] < t) ? j + 1 : j - 1;
			}
		});
		if (best === null)
			return null;
		const out = { t: best, x: lay.xOf(best), values: {}, events: [] };
		series.forEach(function(s) {
			const h = lay.data[s.id], i = nearest(h, best);
			const tol = (h.period || 1000) * 0.51;
			out.values[s.id] = (i >= 0 && Math.abs(h.t[i] - best) <= tol && !(h.g && h.g[i])) ? h.v[i] : null;
		});
		lay.ev.forEach(function(e) {
			if (Math.abs(lay.xOf(e.t) - out.x) <= 6 || Math.abs(e.t - best) <= (lay.data[series[0].id].period || 1000) / 2)
				out.events.push(e);
		});
		return out;
	}

	function drawOver() {
		if (!lay)
			return;
		const dpr = window.devicePixelRatio || 1;
		const ctx = sizeCanvas(over, lay.W, lay.H, dpr);
		const hit = hover === null ? null : hitTest(hover);
		if (!hit) {
			tip.hidden = true;
			return;
		}
		const px = lay.px, x = Math.round(hit.x) + 0.5;
		ctx.strokeStyle = tok.alpha(tok.fg, 0.35);
		ctx.lineWidth = 1;
		ctx.beginPath();
		ctx.moveTo(x, px.t);
		ctx.lineTo(x, px.b);
		ctx.stroke();
		const rows = [];
		series.forEach(function(s) {
			if (!s.on) return;
			const r = hit.values[s.id];
			const y = r === null ? null : yFor(s, r);
			if (y !== null) {
				ctx.beginPath();
				ctx.arc(hit.x, y, 4.5, 0, Math.PI * 2);
				ctx.fillStyle = tok.bg;
				ctx.fill();
				ctx.lineWidth = 2.25;
				ctx.strokeStyle = colour(s);
				ctx.stroke();
			}
			rows.push(E('div', { 'class': 'ppc-tip-r' }, [
				E('span', { 'class': 'ppc-dot', 'style': 'border-color:' + colour(s) + ';background:' + colour(s) }),
				E('span', { 'class': 'ppc-tip-l' }, [ s.label ]),
				E('b', {}, [ r === null ? _('no data') : ppm.format(s.id, r) ])
			]));
		});
		const evs = hit.events.map(function(e) { return E('div', { 'class': 'ppc-tip-e' }, [ e.label ]); });
		tip.replaceChildren(E('div', { 'class': 'ppc-tip-t' }, [ dateTime(hit.t, lay.win) ]), ...rows, ...evs);
		tip.hidden = false;
		const tw = tip.offsetWidth, th = tip.offsetHeight;
		let left = hit.x + 14;
		if (left + tw > lay.W - 2)
			left = Math.max(2, hit.x - 14 - tw);
		tip.style.left = left + 'px';
		tip.style.top = Math.max(2, Math.min(px.t + 4, lay.H - th - 2)) + 'px';
	}

	/* drawn while the chart is shown: in a folded section it waits until the section is shown again (ppt.shown) */
	const paint = ppt.shown(node, function() {
		if (dirtyBase || !lay)
			drawBase();
		drawOver();
	});

	function draw() {
		raf = null;
		if (!node.isConnected && !o.detached)
			return;
		paint();
	}

	function schedule(baseToo) {
		if (baseToo)
			dirtyBase = true;
		if (raf === null)
			raf = window.requestAnimationFrame(draw);
	}

	function toggle(id, on) {
		const s = series.filter(function(x) { return x.id === id; })[0];
		if (!s)
			return false;
		s.on = on === undefined ? !s.on : !!on;
		s.chip.setAttribute('aria-pressed', s.on ? 'true' : 'false');
		schedule(true);
		return s.on;
	}

	function snapshot() {
		frozen = {};
		series.forEach(function(s) { frozen[s.id] = live.history(s.id, WIN_MS[win] || win); });
		if (typeof evId === 'string' && !frozen[evId])
			frozen[evId] = live.history(evId, WIN_MS[win] || win);
	}

	/* a SLOW read the shown window needs: asked at once -> true while it is due or on its way */
	function demand() {
		return !!(live && live.demand && live.demand());
	}

	function setWindow(w) {
		win = w;
		Object.keys(segBtns).forEach(function(k) { segBtns[k].setAttribute('aria-pressed', k === w ? 'true' : 'false'); });
		const asked = demand();
		if (paused) {
			snapshot();
			refreeze = asked;
		}
		schedule(true);
	}

	function pause(p) {
		paused = !!p;
		pauseBtn.setAttribute('aria-pressed', paused ? 'true' : 'false');
		pauseBtn.lastChild.textContent = paused ? _('Resume') : _('Pause');
		pausedTag.hidden = !paused;
		if (paused)
			snapshot();
		else {
			frozen = null;
			refreeze = false;
		}
		sr.textContent = paused ? _('Chart paused') : _('Chart follows live data');
		schedule(true);
	}

	function csv() {
		const vis = series.filter(function(s) { return s.on; });
		const q = function(s) { return (/[",\n]/).test(s) ? '"' + s.replace(/"/g, '""') + '"' : s; };
		const head = [ 'time' ].concat(vis.map(function(s) { const u = ppm.unitOf(s.id); return q(s.label + (u ? ' (' + u + ')' : '') + ' [' + s.id + ']'); }));
		const rows = {};
		vis.forEach(function(s, k) {
			const h = hist(s.id), m = ppm.get(s.id) || { dec: 0 };
			for (let i = 0; i < h.t.length; i++) {
				if (h.g && h.g[i]) continue;
				const key = Math.round(h.t[i]);
				rows[key] = rows[key] || vis.map(function() { return ''; });
				const v = ppm.value(s.id, h.v[i]);
				rows[key][k] = v === null ? '' : v.toFixed(m.dec || 0);
			}
		});
		const lines = [ head.join(',') ];
		Object.keys(rows).map(Number).sort(function(a, b) { return a - b; }).forEach(function(t) {
			lines.push(new Date(t).toISOString() + ',' + rows[t].join(','));
		});
		return lines.join('\n') + '\n';
	}

	/* pointer + keyboard */
	plot.addEventListener('pointermove', function(ev) {
		const r = plot.getBoundingClientRect();
		hover = ev.clientX - r.left;
		schedule(false);
	});
	plot.addEventListener('pointerleave', function() { hover = null; schedule(false); });
	plot.addEventListener('keydown', function(ev) {
		if (!lay) return;
		if (ev.key === 'Escape') { hover = null; schedule(false); return; }
		if (ev.key !== 'ArrowLeft' && ev.key !== 'ArrowRight') return;
		ev.preventDefault();
		const h = lay.data[(series.filter(function(s) { return s.on; })[0] || series[0]).id];
		const cur = hover === null ? h.t.length - 1 : nearest(h, lay.start + (hover - lay.px.l) / lay.px.w * lay.win);
		let i = cur + (ev.key === 'ArrowLeft' ? -1 : 1);
		while (i > 0 && i < h.t.length - 1 && h.g && h.g[i]) i += ev.key === 'ArrowLeft' ? -1 : 1;
		i = Math.max(0, Math.min(h.t.length - 1, i));
		if (i >= 0 && h.t.length) {
			hover = lay.xOf(h.t[i]);
			schedule(false);
			const hit = hitTest(hover);
			if (hit) sr.textContent = dateTime(hit.t, lay.win) + ': ' + series.filter(function(s) { return s.on; }).map(function(s) { return s.label + ' ' + ppm.format(s.id, hit.values[s.id]); }).join(', ');
		}
	});
	plot.addEventListener('blur', function() { hover = null; schedule(false); });

	const ro = window.ResizeObserver ? new ResizeObserver(function() { schedule(true); }) : null;
	if (ro) ro.observe(plot);
	const unwatch = ppt.watch(function() { schedule(true); });
	const unsub = live ? live.subscribe(series.map(function(s) { return s.id; }).concat(typeof evId === 'string' ? [ evId ] : []), function(P, ev) {
		if (ev.type === 'error') { err = ev.error; schedule(true); return; }
		if (ev.type !== 'data') return;
		err = null;
		if (paused && refreeze && ev.slowRead) {
			refreeze = false;
			snapshot();
			schedule(true);
		}
		if (!paused) schedule(true);
	}, { window: function() { return WIN_MS[win] || win; } }) : function() {};

	schedule(true);
	if (o.paused) {
		pause(true);
		refreeze = demand();
	}

	return {
		node: node,
		draw: function() { dirtyBase = true; if (raf !== null) { window.cancelAnimationFrame(raf); raf = null; } draw(); },
		update: function() { schedule(true); },
		hitTest: hitTest,
		xOf: function(t) { return lay ? lay.xOf(t) : null; },
		hover: function(x) { hover = x; drawOver(); return hover === null ? null : hitTest(x); },
		tooltip: function() { return tip; },
		toggle: toggle,
		setWindow: setWindow,
		pause: pause,
		paused: function() { return paused; },
		csv: csv,
		layout: function() { return lay; },
		plot: plot,
		destroy: function() { if (ro) ro.disconnect(); unwatch(); unsub(); if (raf !== null) window.cancelAnimationFrame(raf); }
	};
}

return baseclass.extend({
	create: create
});
