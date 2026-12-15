// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require tools.pp_theme as ppt';
'require tools.pp_metrics as ppm';


const NS = 'http://www.w3.org/2000/svg';
let uid = 0;

function injectStyle() {
	if (typeof document === 'undefined')
		return;
	ppt.css('gpon_svg', [
		'.gsvg { display:block; overflow:visible; color:var(--text-color-high, currentColor); font-family:inherit; max-width:100% }',
		'.gsvg text { fill:currentColor; font-size:' + FONT + 'px; dominant-baseline:auto }',
		'.gsvg .t { font-weight:bold; font-size:' + TITLE_FONT + 'px }',
		'.gsvg .s { fill:var(--pp-muted-fg, currentColor) }',
		'.gsvg .box { fill:var(--background-color-high, transparent); stroke:currentColor; stroke-opacity:.35; stroke-width:1.2 }',
		'.gsvg .tint { fill:currentColor; fill-opacity:.045; stroke:none }',
		'.gsvg .node:focus { outline:none } .gsvg .node:focus .box, .gsvg .badge:focus rect { stroke-opacity:1; stroke-width:2.2 }',
		'.gsvg .ln { fill:none; stroke:currentColor; stroke-opacity:.55; stroke-width:2 }',
		'.gsvg .ln.dashed { stroke-dasharray:6 4 }',
		'.gsvg .ln.fibre { stroke:var(--primary-color-high, #1976d2); stroke-opacity:.85; stroke-width:4 }',
		'.gsvg .ln.fibre.halo { stroke:var(--background-color-high, #fff); stroke-opacity:1; stroke-width:1.2 }',
		'.gsvg .ah { fill:currentColor; fill-opacity:.7; stroke:none }',
		'.gsvg .ah.fibre { fill:var(--primary-color-high, #1976d2); fill-opacity:.9 }',
		'.gsvg .dot.ok { fill:var(--success-color-high, #2e7d32) }',
		'.gsvg .dot.warn { fill:var(--warn-color-high, #ef6c00) }',
		'.gsvg .dot.err { fill:var(--error-color-high, #c62828) }',
		'.gsvg .dot.info { fill:var(--primary-color-high, #1976d2) }',
		'.gsvg .dot.off { fill:#8a8a8a }',
		'.gsvg .badge rect { fill:var(--pp-muted-fg, #5f6368); stroke:none }',
		'.gsvg-curves .ax { stroke:currentColor; stroke-opacity:.35; stroke-width:1 } .gsvg-curves .gr { stroke:currentColor; stroke-opacity:.09; stroke-width:1 }',
		'.gsvg-curves .tk { fill:var(--pp-muted-fg, currentColor); font-size:11.5px }',
		'.gsvg-curves .cv { fill:none; stroke-width:2.2; stroke-linejoin:round; stroke-linecap:round } .gsvg-curves .cv.dash { stroke-dasharray:7 4 }',
		'.gsvg-curves .mk { stroke:var(--pp-muted-fg, currentColor); stroke-width:1.4; stroke-dasharray:3 3 } .gsvg-curves .mkt { fill:var(--pp-muted-fg, currentColor); font-size:11.5px; font-weight:600 }',
		'.gsvg-curves .pt { stroke:var(--background-color-high, #fff); stroke-width:2 }',
		'.gsvg-curves .guide { stroke:currentColor; stroke-opacity:.55; stroke-width:1 } .gsvg-curves .rd rect { fill:var(--background-color-high, #fff); stroke:currentColor; stroke-opacity:.3 }',
		'.gsvg-curves .rd text { font-size:12px } .gsvg-curves:focus { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'.gsvg .badge.ok rect { fill:var(--pp-ok-fg, #2e7d32) } .gsvg .badge.warn rect { fill:var(--pp-warn-fg, #a64b00) }',
		'.gsvg .badge.err rect { fill:var(--pp-err-fg, #c62828) } .gsvg .badge.info rect { fill:var(--pp-info-fg, #1976d2) }',
		'.gsvg .badge text { fill:var(--pp-bg, #fff); font-size:12px; font-weight:bold }',
		'.gsvg .lbl { font-size:12px; fill:var(--pp-muted-fg, currentColor) }',
		'.gsvg .lbl-bg { fill:var(--background-color-high, #fff); fill-opacity:.9 }',
		/* lanes (serviceLanes) */
		'.gsvg-lanes .endc { fill:var(--background-color-high, #fff); stroke:currentColor; stroke-opacity:.45; stroke-width:1.5 }',
		'.gsvg-lanes .node.end:focus .endc { stroke-opacity:1; stroke-width:2.5 }',
		'.gsvg-lanes .ic { fill:none; stroke:currentColor; stroke-width:2; stroke-linecap:round; stroke-linejoin:round }',
		'.gsvg-lanes .sub { font-size:12px }',
		'.gsvg-lanes .pillar { stroke:currentColor; stroke-opacity:.18; stroke-width:2; stroke-dasharray:3 5; fill:none }',
		'.gsvg-lanes .pillar.mid { stroke-opacity:.3 }',
		'.gsvg .ln.st-err { stroke:var(--error-color-high, #c62828); stroke-dasharray:7 5 } .gsvg .ln.st-warn { stroke:var(--warn-color-high, #ef6c00) }',
		'.gsvg .ln.st-off { stroke:currentColor; stroke-opacity:.3; stroke-dasharray:7 5 }',
		/* the lane colours: the theme adapter's --pp-lane-* (tools/pp_theme.js, one home: ONU Configuration's route strip reads them too) */
		'.gsvg-lanes .lane { --lc:var(--pp-lane-0, #00897b) }',
		'.gsvg-lanes .lane.lt-1 { --lc:var(--pp-lane-1, #e65100) }',
		'.gsvg-lanes .lane.lt-2 { --lc:var(--pp-lane-2, #777) }',
		'.gsvg-lanes .lk-tv { --lc:var(--pp-lane-tv, #8e44ad) }',
		'.gsvg-lanes .lane:focus { outline:none } .gsvg-lanes .lane:focus .lane-line { stroke-width:9 }',
		'.gsvg-lanes .lane-ic { stroke:var(--lc) }',
		'.gsvg-lanes .lane-line { fill:none; stroke:var(--lc); stroke-width:6; stroke-linecap:round }',
		'.gsvg-lanes .lane-line.unknown, .gsvg-lanes .lane-line.empty { stroke-dasharray:2 9; stroke-opacity:.6 }',
		'.gsvg-lanes .lane-line.empty { stroke:currentColor; stroke-opacity:.35 }',
		'.gsvg-lanes .lane-stop { fill:var(--lc); stroke:var(--background-color-high, #fff); stroke-width:3 }',
		'.gsvg-lanes .lane-arrow { fill:none; stroke:var(--background-color-high, #fff); stroke-width:2.5; stroke-linecap:round; stroke-linejoin:round }',
		'.gsvg-lanes .pill.side rect { fill:var(--background-color-high, #fff); stroke:var(--lc); stroke-width:1.8 }',
		'.gsvg-lanes .pill.side text { font-size:12px; font-weight:bold }',
		/* the owner's delivery choice: the router-side label of a changeable service opens Change… */
		'.gsvg-lanes .pill.act { cursor:pointer }',
		'.gsvg-lanes .lane.act { cursor:pointer }',
		'.gsvg-lanes .pill.act:hover > rect, .gsvg-lanes .pill.act:focus-visible > rect { fill:color-mix(in oklch, var(--lc) 18%, var(--background-color-high, #fff)) }',
		'.gsvg-lanes .pill.act:focus-visible { outline:2px solid var(--lc); outline-offset:2px }',
		'.gsvg-lanes .pill.act .act-dot { fill:var(--background-color-high, #fff); stroke:var(--lc); stroke-width:1.8 }',
		'.gsvg-lanes .pill.act .ic { stroke:var(--lc); stroke-width:2.4 }',
		/* an operation pill: the lane colour pulled 40 % toward the pole (black on a light page, white on a dark one) under text
		 * in the page background — white on the plain lane orange was 2.47:1 */
		'.gsvg-lanes .pill.op rect { fill:var(--lc); fill:color-mix(in oklch, var(--lc) 60%, var(--pp-pole, #000)); ' +
			'stroke:var(--background-color-high, #fff); stroke-width:2 }',
		'.gsvg-lanes .pill.op text { font-size:12px; font-weight:bold; fill:var(--background-color-high, #fff) }',
		'.gsvg-lanes .sent { font-size:13px }',
		/* the engine's captions, the lane that stops at the module, the live flow */
		'.gsvg-lanes .cap { font-size:11.5px } .gsvg-lanes .cap.hl { font-weight:bold }',
		'.gsvg-lanes .head { font-size:11.5px; font-weight:bold; fill:var(--pp-muted-fg, currentColor) }',
		'.gsvg-lanes .lane-line.cut { stroke-dasharray:7 6; stroke-opacity:.5 }',
		'.gsvg-lanes .pill.stop rect { fill:var(--background-color-high, #fff); stroke:currentColor; stroke-opacity:.55; stroke-width:1.5; stroke-dasharray:3 3 }',
		'.gsvg-lanes .pill.stop text { font-size:12px; font-weight:bold }',
		'.gsvg-lanes .lane-flow { fill:none; stroke:var(--background-color-high, #fff); stroke-width:2.4; stroke-linecap:round; stroke-dasharray:.1 13; opacity:0 }',
		'.gsvg-lanes .lane-flow.on { opacity:.95; animation:gsvg-flow var(--fd, 2s) linear infinite }',
		'@keyframes gsvg-flow { to { stroke-dashoffset:-13.1 } }',
		'@media (prefers-reduced-motion: reduce) { .gsvg-lanes .lane-flow.on { animation:none } }',		/* full text colour:.9 fill-opacity was 4.49:1 on the legacy openwrt theme */
		/* frame strips (frameStrip): a chip per VLAN tag in the service's colour (--lc: the lane's, or laneClass()'s on a page's
		 * container or on the standalone drawing), pulled toward the pole as the operation pill is, so a chip's text keeps the
		 * operation pill's contrast */
		'.gsvg-lc { --lc:var(--pp-lane-0, #00897b) } .gsvg-lc.lt-1 { --lc:var(--pp-lane-1, #e65100) }',
		'.gsvg-lc.lt-2 { --lc:var(--pp-lane-2, #777) } .gsvg-lc.lk-tv { --lc:var(--pp-lane-tv, #8e44ad) }',
		'.gsvg .fr-chip text { font-size:12.5px; font-weight:bold }',
		'.gsvg .fr-chip.op rect { fill:var(--lc); fill:color-mix(in oklch, var(--lc) 60%, var(--pp-pole, #000)); stroke:none }',
		'.gsvg .fr-chip.op text { fill:var(--background-color-high, #fff) }',
		'.gsvg .fr-chip.own rect { fill:var(--background-color-high, #fff); stroke:var(--lc); ' +
			'stroke:color-mix(in oklch, var(--lc) 60%, var(--pp-pole, #000)); stroke-width:1.8 }',
		'.gsvg .fr-chip.own text { fill:var(--lc); fill:color-mix(in oklch, var(--lc) 60%, var(--pp-pole, #000)) }',
		'.gsvg .fr-chip.extra rect { fill:var(--background-color-high, #fff); stroke:var(--pp-warn-fg, #a64b00); stroke-width:1.8 }',
		'.gsvg .fr-chip.extra text { fill:var(--pp-warn-fg, #a64b00) }',
		'.gsvg .fr-chip.data rect { fill:color-mix(in srgb, currentColor 8%, var(--background-color-high, #fff)); stroke:none }',
		'.gsvg .fr-chip.data text { font-size:11.5px; font-weight:normal; fill:var(--pp-muted-fg, currentColor) }',
		/* a QinQ lane: its side pills hold the strips, its middle pill two lines (towards the operator · towards the router) */
		'.gsvg-lanes .pill.fr > rect { fill:var(--background-color-high, #fff); stroke:currentColor; stroke-opacity:.3; stroke-width:1 }',
		'.gsvg-lanes .pill.op.qq > rect { fill:var(--background-color-high, #fff); stroke:var(--lc); stroke-width:1.5 }',
		'.gsvg-lanes .pill.op.qq text { fill:currentColor } .gsvg-lanes .pill.op.qq text.qq2 { font-weight:normal; fill:var(--pp-muted-fg, currentColor) }',
		/* a halo in the background colour so the dotted pillars never run through a word */
		/* flash map (flashLayout) */
		'.gsvg-flash .kern { fill:var(--primary-color-high, #1976d2); fill-opacity:.22; stroke:none }',
		'.gsvg-flash .s { fill:currentColor }',
		'.gsvg-flash .win-br { fill:none; stroke-width:3; stroke-linecap:round; stroke-linejoin:round }',
		'.gsvg-flash .win.ok .win-br { stroke:var(--success-color-high, #2e7d32) } .gsvg-flash .win.err .win-br { stroke:var(--error-color-high, #c62828) }',
		'.gsvg-flash .win.ok .win-ah { fill:var(--success-color-high, #2e7d32) } .gsvg-flash .win.err .win-ah { fill:var(--error-color-high, #c62828) }',
		'.gsvg-flash .part.st-ok .box { stroke:var(--success-color-high, #2e7d32); stroke-opacity:.8 }',
		'.gsvg-flash .part:focus { outline:none } .gsvg-flash .part:focus .box { stroke-opacity:1; stroke-width:2.2 }',
		'.gsvg-flash .part.act { cursor:pointer } .gsvg-flash .part.act:hover .box { stroke-width:2.2 }',
		'.gsvg-flash .part.sel .box { stroke:var(--primary-color-high, #1976d2); stroke-opacity:1; stroke-width:3; ' +
			'fill:color-mix(in srgb, var(--primary-color-high, #1976d2) 8%, transparent) }',
		'.gsvg-flash .win:focus { outline:none } .gsvg-flash .win:focus .win-br { stroke-width:5 }',
		'.gsvg-lanes .sent, .gsvg-lanes .lane .t, .gsvg-lanes .end text, .gsvg-lanes .link .lbl { paint-order:stroke; ' +
			'stroke:var(--background-color-high, #fff); stroke-width:5px; stroke-linejoin:round }'
	]);
}

/* GSVG-PURE BEGIN */
const FONT = 13, TITLE_FONT = 14, LINE_H = 17, PAD = 10, EDGE = 8;

/* estimated width of a text in px: CJK / full-width characters one em, others 0.56 em (bold titles: 0.6) */
function textWidth(text, fontPx, bold) {
	const s = String(text == null ? '' : text);
	let w = 0;
	for (let i = 0; i < s.length; i++) {
		const c = s.charCodeAt(i);
		w += (c >= 0x2e80 && c <= 0xffdc) ? 1.0 : (bold ? 0.6 : 0.56);
	}
	return w * fontPx;
}

/* the longest prefix of <text> that fits <px> at <fontPx>, with "…" when cut; '' when not even "…" fits */
function fit(text, px, fontPx, bold) {
	const s = String(text == null ? '' : text);
	if (textWidth(s, fontPx, bold) <= px)
		return s;
	const ell = textWidth('…', fontPx, bold);
	if (ell > px)
		return '';
	let lo = 0, hi = s.length;
	while (lo < hi) {
		const mid = (lo + hi + 1) >> 1;
		if (textWidth(s.slice(0, mid), fontPx, bold) + ell <= px)
			lo = mid;
		else
			hi = mid - 1;
	}
	return s.slice(0, lo).replace(/\s+$/, '') + '…';
}

function nodeHeight(n) {
	const lines = (n.subtitle ? 1 : 0) + ((n.lines && n.lines.length) || 0);
	return PAD + LINE_H + lines * LINE_H + PAD - 2;
}

/* geometry for <spec> drawn <width> px wide. Wide: one COLUMN per stage, its boxes stacked; gaps between columns hold the
 * link labels. Narrow (a column would get less than minBox px): one ROW per stage, its boxes side by side. */
function layout(spec, width) {
	const stages = (spec && spec.stages) || [];
	const n = stages.length;
	const W = Math.max(200, Math.floor(width || 640));
	const minBox = (spec && spec.minBox) || 150;
	const gapH = (spec && spec.gap) || Math.max(70, Math.min(170, Math.floor(W * 0.14)));	/* spec.gap: a fixed column gap */
	/* spec.gaps[i]: the gap after column i (the QoS flow: narrow where no arrow carries a label, wide where one does) */
	const gaps = [], gx = [ 0 ];
	for (let i = 0; i + 1 < n; i++) {
		gaps.push((spec && spec.gaps && typeof spec.gaps[i] === 'number') ? spec.gaps[i] : gapH);
		gx.push(gx[i] + gaps[i]);
	}
	const colW = n ? (W - 2 * EDGE - (gx[n - 1] || 0)) / n : 0;
	const vertical = n > 1 && colW < minBox;
	/* spec.weights[i]: column i's share of the width (the QoS flow: its first column holds the services' names, the longest
	 * texts of the drawing). No column goes below minBox: where the shares would, every column gets minBox and the heavier
	 * ones the rest. The switch to rows above stays the equal columns' own, so a spec with weights changes no breakpoint */
	let colWs = null, colXs = null;
	if (!vertical && n && spec && Array.isArray(spec.weights)) {
		const wts = stages.map(function(st, i) { return spec.weights[i] > 0 ? spec.weights[i] : 1; });
		const sum = wts.reduce(function(a, w) { return a + w; }, 0), avail = colW * n;
		colWs = wts.map(function(w) { return avail * w / sum; });
		if (Math.min.apply(null, colWs) < minBox) {
			const least = Math.min.apply(null, wts), over = wts.map(function(w) { return w - least; });
			const osum = over.reduce(function(a, w) { return a + w; }, 0), rest = avail - n * minBox;
			colWs = wts.map(function(w, i) { return minBox + (osum > 0 ? rest * over[i] / osum : rest / n); });
		}
		colXs = [];
		colWs.reduce(function(x, w, i) { colXs.push(EDGE + x + gx[i]); return x + w; }, 0);
	}
	const boxes = {}, order = [];
	let height = 0;

	if (!vertical) {
		const vgap = 14;
		let tallest = 0;
		stages.forEach(function(st) {
			const h = st.reduce(function(a, nd) { return a + nodeHeight(nd); }, 0) + (st.length - 1) * vgap;
			tallest = Math.max(tallest, h);
		});
		stages.forEach(function(st, i) {
			const h = st.reduce(function(a, nd) { return a + nodeHeight(nd); }, 0) + (st.length - 1) * vgap;
			let y = EDGE + 18 + (tallest - h) / 2;            /* 18 px above for the labels of links that bend */
			const x = colXs ? colXs[i] : EDGE + i * colW + gx[i];
			st.forEach(function(nd) {
				const bh = nodeHeight(nd);
				boxes[nd.id] = { x: x, y: y, w: colWs ? colWs[i] : colW, h: bh, stage: i };
				order.push(nd.id);
				y += bh + vgap;
			});
		});
		height = EDGE + 18 + tallest + 34 + EDGE;               /* 34 px below for the link badges */
	}
	else {
		const gapV = 64, hgap = 10;
		let y = EDGE;
		stages.forEach(function(st, i) {
			const bw = (W - 2 * EDGE - (st.length - 1) * hgap) / st.length;
			const bh = st.reduce(function(a, nd) { return Math.max(a, nodeHeight(nd)); }, 0);
			st.forEach(function(nd, k) {
				boxes[nd.id] = { x: EDGE + k * (bw + hgap), y: y, w: bw, h: bh, stage: i };
				order.push(nd.id);
			});
			y += bh + (i < n - 1 ? gapV : 0);
		});
		height = y + EDGE;
	}

	const links = ((spec && spec.links) || []).map(function(l) {
		const a = boxes[l.from], b = boxes[l.to];
		if (!a || !b)
			return null;
		let x1, y1, x2, y2;
		if (!vertical) {
			const fwd = a.stage <= b.stage;
			x1 = fwd ? a.x + a.w : a.x; x2 = fwd ? b.x : b.x + b.w;
			y1 = a.y + Math.min(a.h / 2, 28); y2 = b.y + Math.min(b.h / 2, 28);
		}
		else {
			const down = a.stage <= b.stage;
			x1 = a.x + a.w / 2; x2 = b.x + b.w / 2;
			y1 = down ? a.y + a.h : a.y; y2 = down ? b.y : b.y + b.h;
		}
		return { link: l, x1: x1, y1: y1, x2: x2, y2: y2, mx: (x1 + x2) / 2, my: (y1 + y2) / 2, room: vertical ? W / 2 - 16 : Math.abs(x2 - x1) - 8, maxX: W - EDGE };
	}).filter(function(g) { return g != null; });

	return { vertical: vertical, width: W, height: Math.ceil(height), boxes: boxes, order: order, links: links };
}

/* a chain: nodes in order, links[i] (optional) between nodes[i] and nodes[i+1] */
function chain(nodes, links, extra) {
	const spec = Object.assign({}, extra || {});
	spec.stages = nodes.map(function(nd) { return [ nd ]; });
	spec.links = [];
	for (let i = 0; i + 1 < nodes.length; i++)
		spec.links.push(Object.assign({ from: nodes[i].id, to: nodes[i + 1].id }, (links && links[i]) || {}));
	return spec;
}
/* ---- LANES (the Connection page): the operator's OLT ═ this module ─ the router, one coloured lane per service of omcid's
 * Service Map */

/* <text> as lines of at most <px> at <fontPx>: breaks at spaces, and anywhere between CJK characters, never before CJK closing
 * punctuation (which may then pass the width by one character); a word longer than a line is cut with "…" (fit) */
function wrap(text, px, fontPx, bold) {
	const toks = String(text == null ? '' : text).match(/[⺀-ￜ]|[^\s⺀-ￜ]+|\s+/g) || [];
	const lines = [];
	let cur = '';
	toks.forEach(function(t) {
		if (/^\s+$/.test(t)) {
			if (cur !== '')
				cur += ' ';
			return;
		}
		const next = cur + t;
		/* CJK closing punctuation never starts a line: it stays on the line it closes, a little past the width */
		if (/^[。，、；：！？）」』》〉,.;:!?)]$/.test(t) && cur.trim() !== '') {
			cur = next;
			return;
		}
		if (textWidth(next, fontPx, bold) <= px || cur.trim() === '') {
			cur = (textWidth(next, fontPx, bold) <= px) ? next : fit(next, px, fontPx, bold);
			return;
		}
		lines.push(cur.replace(/\s+$/, ''));
		cur = (textWidth(t, fontPx, bold) <= px) ? t : fit(t, px, fontPx, bold);
	});
	if (cur.trim() !== '')
		lines.push(cur.replace(/\s+$/, ''));
	return lines;
}

/* the VLANs one side of a service carries, from the Service Map's us / ds rows: [ 'u' | '<vid>', … ] in first-seen order;
 * [] = the map says nothing about that side */
/* the VLANs one side of a service uses (key router_vid | olt_vid): 'u' = untagged, 'p' = priority-tagged (VID 0: a tag that carries
 * only the p-bits), 'any' = every VLAN (a port with no VLAN filter, a transparent router point). A multicast or broadcast service is
 * described by its DOWNSTREAM rows only (its us rows are the IGMP joins) */
function vidKey(v) {
	return (v == null) ? null : (v === 'untagged') ? 'u' : (v === 'any') ? 'any' : (+v === 0) ? 'p' : String(v);
}

function sideVids(svc, key) {
	const out = [];
	const rows = (svc.mc || svc.role === 'multicast' || svc.role === 'broadcast') ? (svc.ds || []) : [].concat(svc.us || [], svc.ds || []);
	rows.forEach(function(r) {
		const k = vidKey(r ? r[key] : null);
		if (k == null)
			return;
		if (out.indexOf(k) < 0)
			out.push(k);
	});
	return out;
}

function sideText(v) {
	if (!v.length)
		return '?';
	if (v.indexOf('any') >= 0)
		return _('any VLAN');
	if (v.length === 1)
		return (v[0] === 'u') ? _('untagged') : (v[0] === 'p') ? _('priority-tagged') : _('VLAN %d').format(+v[0]);
	if (v.indexOf('p') >= 0)
		return _('%s and priority-tagged').format(sideText(v.filter(function(x) { return x !== 'p'; })));
	const tagged = v.filter(function(x) { return x !== 'u'; });
	if (tagged.length < v.length)
		return (tagged.length === 1) ? _('untagged and VLAN %d').format(+tagged[0]) : _('untagged and VLANs %s').format(tagged.join(', '));
	return _('VLANs %s').format(tagged.join(', '));
}

/* what the module does between the router's side <r> and the operator's side <o> */
function laneOp(r, o) {
	if (!r.length || !o.length)
		return 'unknown';
	if (r.length > 1 || o.length > 1)
		return (r.join() === o.join()) ? 'keep' : 'translate';
	if (r[0] === o[0])
		return 'keep';
	/* 'set': whatever the router sends (untagged or any VLAN), the module sets one VLAN (an OLT's VLAN tagging operation, ME 78) */
	return (r[0] === 'any' && o[0] !== 'u' && o[0] !== 'any') ? 'set' : (r[0] === 'u') ? 'add' : (o[0] === 'u') ? 'remove' : 'translate';
}

function vlanOp(op) {
	switch (op) {
	case 'add': return _('+ tag');
	case 'remove': return _('− tag');
	case 'translate': return _('swap');
	case 'set': return _('set tag');
	case 'keep': return _('as is');
	}
	return '?';
}

/* the plain sentence for one lane, from the map's fields only */
function laneSentence(kind, r, o, op) {
	const anyV = r.indexOf('any') >= 0 || o.indexOf('any') >= 0;
	if (kind === 'tv') {
		if (anyV)
			return _('Multicast arrives from the OLT on any VLAN.');
		if (o.length === 1 && o[0] !== 'u')
			return (op === 'remove') ? _('Multicast arrives on VLAN %d; the module removes the tag for the router.').format(+o[0])
				: _('Multicast arrives from the OLT on VLAN %d.').format(+o[0]);
		return _('Multicast arrives from the OLT.');
	}
	if (r.length === 1 && o.length === 1 && op === 'set')
		return (o[0] === 'p') ? _('Whatever the router sends, the module marks it priority-tagged.')
			: _('Whatever the router sends, the module sets VLAN %d.').format(+o[0]);
	if (r.length === 1 && o.length === 1 && op === 'keep' && r[0] === 'any')
		return _('Frames of every VLAN pass unchanged.');
	if (r.length === 1 && o.length === 1 && (r[0] === 'p' || o[0] === 'p'))
		switch (op) {
		case 'keep': return _('Priority-tagged traffic passes unchanged.');
		case 'remove': return _('The router sends priority-tagged frames → the module removes the tag.');
		case 'add': return _('The router sends untagged → the module adds a priority tag.');
		case 'translate': return (r[0] === 'p') ? _('The router sends priority-tagged frames → the module sets VLAN %d.').format(+o[0])
			: _('The router sends VLAN %d → the module changes it to a priority tag.').format(+r[0]);
		}
	if (r.length === 1 && o.length === 1 && !anyV)
		switch (op) {
		case 'add': return _('The router sends untagged → the module adds VLAN %d.').format(+o[0]);
		case 'remove': return _('The router sends VLAN %d → the module removes the tag.').format(+r[0]);
		case 'translate': return _('The router sends VLAN %d → the module changes it to VLAN %d.').format(+r[0], +o[0]);
		case 'keep': return (r[0] === 'u') ? _('Untagged traffic passes unchanged.')
			: _('The router must send VLAN %d; the module passes it unchanged.').format(+r[0]);
		}
	if (op === 'translate' || op === 'keep')
		return _('The router uses %s; the operator receives %s.').format(sideText(r), sideText(o));
	return _('How this service uses VLANs is not known yet.');
}

function gemText(g) {
	const ids = (Array.isArray(g) ? g : []).filter(function(x) { return typeof x === 'number'; }).sort(function(a, b) { return a - b; });
	if (!ids.length)
		return null;
	/* consecutive ids as a range: 312–315 */
	const parts = [];
	for (let i = 0; i < ids.length; i++) {
		let j = i;
		while (j + 1 < ids.length && ids[j + 1] === ids[j] + 1)
			j++;
		parts.push(j > i ? ids[i] + '–' + ids[j] : String(ids[i]));
		i = j;
	}
	return parts.join(', ');
}

const LANE_STATUS = { yes: 'ok', no: 'err' };

/* the frame types a service's upstream rows admit (`us[].ethertype`, a row that filters on the Ethernet type): technical names, not
 * translated; [] = no row filters on it */
const ETHERTYPE = { ipv4: 'IPv4 (IPoE)', pppoe: 'PPPoE', arp: 'ARP', ipv6: 'IPv6', eapol: 'EAPOL (802.1X)' };   /* eapol: G.988 3/2020 code 5 */
function ethertypes(svc) {
	const out = [];
	(Array.isArray(svc.us) ? svc.us : []).forEach(function(r) {
		const e = (r && r.ethertype) ? (ETHERTYPE[r.ethertype] || String(r.ethertype)) : null;
		if (e && out.indexOf(e) < 0)
			out.push(e);
	});
	return out;
}

function laneBinding(map, svc) {
	const pt = (svc.plan && svc.plan.point && typeof svc.plan.point === 'object') ? svc.plan.point : null;
	if (pt)
		return { cls: pt['class'], inst: pt.inst, present: !!pt.present };
	const plan = (map && map.router_point && Array.isArray(map.router_point.plan)) ? map.router_point.plan : [];
	const own = plan.filter(function(p) { return p && svc.bridge != null && p.bridge === svc.bridge; });
	const b = own.filter(function(p) { return p.present; })[0] || own[0];
	return b ? { cls: b['class'], inst: b.inst, present: !!b.present } : null;
}

function purposeName(p) {
	switch (p) {
	case 'internet': return _('Internet');
	case 'tv': return _('TV');
	case 'voice': return _('Voice');
	case 'management': return _('Operator management');
	}
	return null;
}

/* the same-VLAN reason names what its lane shows: one VLAN, or several (a broadcast of the other port carries them all) */
function sameVlanText(svc) {
	const n = (svc && svc.plan && Array.isArray(svc.plan.vids)) ? svc.plan.vids.length : 1;
	return (n > 1) ? _('the router already gets these VLANs from other services') : _('the router already gets this VLAN from another service');
}

function reasonText(code, svc) {
	switch (code) {
	case 'needs_uni': return { text: _('needs an Ethernet port this module does not have'), normal: true };
	case 'needs_phone': return { text: _('needs a phone port this module does not have'), normal: true };
	case 'needs_rf': return { text: _('needs a TV coax output this module does not have'), normal: true };
	case 'module_ip_host': return { text: _('ends at the module: the operator manages its device with it'), normal: true };
	case 'no_bridge': return { text: _('the OLT connected it to no port'), normal: false };
	case 'no_router_point': return { text: _('not connected to the router\'s port'), normal: false };
	case 'no_gem_port': return { text: _('the OLT gave it no GEM port'), normal: false };
	case 'olt_incomplete': return { text: _('the OLT\'s set-up is incomplete'), normal: false };
	case 'owner_setting': return { text: _('a local VLAN setting replaced it'), normal: false };
	case 'owner_off': return { text: _('turned off in the settings'), normal: true };
	case 'no_vlan_match': return { text: _('no VLAN from the router reaches it'), normal: false };
	case 'duplicate_upstream': return { text: _('two services take the same VLAN'), normal: false };
	case 'pbit_gap': return { text: _('the OLT assigned no upstream channel for this priority'), normal: false };
	case 'same_vlan': return { text: sameVlanText(svc), normal: true };
	case 'other_bridge': return { text: _('set up for another port of the operator\'s ONT'), normal: true };
	case 'mgmt_vlan': return { text: _('ends at the module: it is the management VLAN set here'), normal: true };
	case 'router_filter': return { text: _('the VLAN filter of the router\'s port cannot take it'), normal: false };
	case 'not_realised': return { text: _('kept, not carried out'), normal: true };
	}
	return { text: (svc && svc.absent_uni) ? _('needs an Ethernet port this module does not have') : _('does not reach the router'), normal: !!(svc && svc.absent_uni) };
}

function tvTraffic(svc) {
	const t = (svc && svc.traffic && typeof svc.traffic === 'object') ? svc.traffic : null;
	if (t && t.state === 'unknown' && t.reason === 'not_read')
		return 'pending';
	if (!t || (t.state !== 'seen' && t.state !== 'not_seen'))
		return 'unknown';
	if (t.state === 'seen')
		return 'seen';
	const arr = (typeof t.arrived === 'number') ? t.arrived : 0, ch = (typeof t.channels === 'number') ? t.channels : 0;
	const fwd = (typeof t.forwarded === 'number') ? t.forwarded : 0;
	return (arr < 1000) ? 'waiting' : !ch ? 'arrives' : (fwd > 0) ? 'trickle' : 'blocked';
}

/* a local setting (ONU Configuration: PVID / VLAN translation) the compile placed on this service's VLANs */
function laneLocal(map, ov) {
	const lo = (map && map.local) || {};
	const rows = [].concat(lo.untag ? [ lo.untag ] : [], Array.isArray(lo.tvlan) ? lo.tvlan : []);
	return rows.some(function(r) { const k = r && r.placed ? vidKey(r.olt_vid) : null; return k != null && ov.indexOf(k) >= 0; });
}

function stackedLines(svc) {
	const st = Array.isArray(svc.stacked) ? svc.stacked : [];
	const nested = !!(svc.delivery && svc.delivery.choice === 'nested'), wrapped = !!(svc.delivery && svc.delivery.choice === 'wrapped');
	return st.map(function(x, i) {
		const ro = (x && typeof x.router_outer === 'number') ? x.router_outer : null;
		const oo = (x && typeof x.olt_outer === 'number') ? x.olt_outer : null;
		/* the owner's wrapped form leads the list: the router's untagged frames carried inside the operator's two VLANs */
		if (wrapped && i === 0 && ro == null && oo != null && typeof x.inner === 'number')
			return _('The module carries the router\'s untagged frames on VLAN %d inside the operator\'s VLAN %d. It adds both tags towards the operator and removes both towards the router.').format(x.inner, oo);
		/* the owner's nested form leads the list: the router's own VLAN carried inside the operator's */
		if (nested && i === 0 && ro == null && oo != null && typeof x.inner === 'number')
			return _('The module carries the router\'s VLAN %d inside the operator\'s VLAN %d. It adds the outer tag towards the operator and removes it towards the router.').format(x.inner, oo);
		/* the owner's form: olt_outer null — the module removes the outer tag before the operator */
		if (oo == null)
			return (ro != null && typeof x.inner === 'number')
				? _('The router gets this service double-tagged: outer VLAN %d, VLAN %d inside. The module removes the outer tag before the operator.').format(ro, x.inner)
				: null;
		return (ro == null) ? _('The router\'s other VLANs are carried inside the operator\'s VLAN %d: the module adds it over the router\'s own tag.').format(oo)
			: (ro === 0) ? _('Double-tagged frames with a priority-only outer tag: the outer tag becomes the operator\'s VLAN %d, the inner tag is kept.').format(oo)
			: _('Double-tagged frames: the router\'s outer VLAN %d is carried as the operator\'s VLAN %d, the inner tag is kept.').format(ro, oo);
	}).filter(function(t) { return t; });
}

function upLimitText(map, svc) {
	const r = (Array.isArray(svc.gem_ports) ? svc.gem_ports : []).map(function(g) { return g && g.rate_up; })
		.filter(function(x) { return x && +x.pir > 0 && x.pir_kbps != null; })[0];
	if (!r)
		return null;
	const k = Math.round(+r.pir_kbps / 100) / 10, td = map && map.td_unit;
	return _('Upload limit from the OLT: %s Mbit/s').format(String(k >= 100 ? Math.round(k) : k)) + ' ' +
		((td && td.unit === 'kbit') ? _('(its number %d, read in kbit/s)') : _('(its number %d, read in bytes per second)')).format(+r.pir);
}

/* ---- FRAME STRIPS (see the head of this file): chip sizes as drawn in the design — 22 px high, radius 5, 4 px apart, a VID chip
 * 8 px per digit plus 16, the data chip 46 px (wider for a longer translation); data 'short' = a 12 px stub without its word */
const CHIP = { H: 22, RX: 5, GAP: 4, DIGIT: 8, PAD: 16, MIN: 24, DATA: 46, STUB: 12, DATA_FONT: 11.5 };

/* a tag's VID as its chip shows it: '1'..'4094', or null (not a VLAN yet: the chip reads "?") */
function chipVid(v) {
	const s = String(v == null ? '' : v).trim();
	return (/^[0-9]+$/.test(s) && +s >= 1 && +s <= 4094) ? String(+s) : null;
}

/* the chips of a frame, left to right from x = 0 -> { w, h, chips: [ { kind, vid, text, x, w } ] }; data 'full' | 'short' | 'none' */
function frameLayout(tags, data) {
	const chips = [];
	let x = 0;
	(Array.isArray(tags) ? tags : []).forEach(function(t) {
		const vid = chipVid(t && t.vid), text = vid || '?';
		const w = Math.max(CHIP.MIN, text.length * CHIP.DIGIT + CHIP.PAD);
		chips.push({ kind: (t && (t.kind === 'own' || t.kind === 'extra')) ? t.kind : 'op', vid: vid, text: text, x: x, w: w });
		x += w + CHIP.GAP;
	});
	if (data !== 'none') {
		const text = (data === 'short') ? '' : _('data', 'the payload of an Ethernet frame');
		const w = (data === 'short') ? CHIP.STUB : Math.max(CHIP.DATA, Math.ceil(textWidth(text, CHIP.DATA_FONT)) + 16);
		chips.push({ kind: 'data', vid: null, text: text, x: x, w: w });
		x += w + CHIP.GAP;
	}
	return { w: Math.max(0, x - CHIP.GAP), h: CHIP.H, chips: chips };
}

/* a frame in words, outer tag first: "VLAN 1001 around VLAN 100" · "VLAN 30" · "untagged" */
function frameWords(tags) {
	const t = (Array.isArray(tags) ? tags : []).map(function(x) { return _('VLAN %s').format(chipVid(x && x.vid) || '?'); });
	return !t.length ? _('untagged') : t.reduceRight(function(inner, outer) { return _('%s around %s').format(outer, inner); });
}

/* the two frames of a delivery choice for the operator's VLAN v; x = the router's own VLAN ('vlan', 'nested'), the inner VLAN the
 * module adds ('wrapped') or the outer VLAN the router adds ('stacked') -> { router: [tags], operator: [tags] } | null (not
 * delivered, or a choice with no fixed frames) */
function deliveryFrames(choice, v, x) {
	const op = { kind: 'op', vid: v };
	switch (choice) {
	case 'tagged': return { router: [ op ], operator: [ op ] };
	case 'untagged': return { router: [], operator: [ op ] };
	case 'vlan': return { router: [ { kind: 'own', vid: x } ], operator: [ op ] };
	/* the module adds the operator's VLAN around the router's own */
	case 'nested': return { router: [ { kind: 'own', vid: x } ], operator: [ op, { kind: 'own', vid: x } ] };
	/* the router's untagged frames: the module adds the operator's VLAN with another of the operator's inside it */
	case 'wrapped': return { router: [], operator: [ op, { kind: 'op', vid: x } ] };
	/* the router adds an outer VLAN around the operator's; the module removes it */
	case 'stacked': return { router: [ { kind: 'extra', vid: x }, op ], operator: [ op ] };
	}
	return null;
}

/* a service the owner delivers with two tags on one side (services[].delivery.choice 'nested' / 'wrapped' / 'stacked') -> { kind, s
 * (the outer VLAN the module adds or removes), router, operator, lines: [ towards the operator, towards the router ], sentence } |
 * null */
function laneQinq(svc) {
	const d = (svc && svc.delivery && typeof svc.delivery === 'object') ? svc.delivery : {};
	const n = function(x) { const v = chipVid(x); return v ? +v : null; };
	if (d.choice === 'nested') {
		const st0 = Array.isArray(svc.stacked) ? svc.stacked[0] : null;
		const s = n(d.olt_vid), r = n(svc.router && svc.router.vid) || n(st0 && st0.inner);
		return (s && r && s !== r) ? Object.assign({ kind: 'nested', s: s,
			lines: [ _('adds %d towards the operator').format(s), _('removes %d towards the router').format(s) ],
			sentence: _('The router sends VLAN %d → the module adds VLAN %d around it.').format(r, s) }, deliveryFrames('nested', s, r)) : null;
	}
	if (d.choice === 'wrapped') {
		/* the inner VLAN the module adds: the owner's form leads stacked[] (router_outer null, olt_outer the service's VLAN) */
		const st0 = Array.isArray(svc.stacked) ? svc.stacked[0] : null;
		const s = n(d.olt_vid), r = (st0 && st0.router_outer == null && n(st0.olt_outer) === s) ? n(st0.inner) : null;
		return (s && r) ? Object.assign({ kind: 'wrapped', s: s,
			lines: [ _('adds both towards the operator'), _('removes both towards the router') ],
			sentence: _('The router sends untagged frames → the module adds VLAN %d with VLAN %d inside.').format(s, r) }, deliveryFrames('wrapped', s, r)) : null;
	}
	if (d.choice === 'stacked') {
		const v = n(d.olt_vid), s = n(d.outer);
		return (v && s) ? Object.assign({ kind: 'stacked', s: s,
			lines: [ _('removes %d towards the operator').format(s), _('adds %d towards the router').format(s) ],
			sentence: _('The router sends VLAN %d around VLAN %d → the module removes VLAN %d.').format(s, v, s) }, deliveryFrames('stacked', v, s)) : null;
	}
	return null;
}

function serviceLanes(map, o) {
	o = o || {};
	const svcs = (map && Array.isArray(map.services)) ? map.services : [];
	const titles = {};
	let tone = 0;
	/* a service's two sides: a service that does not reach the router is in no VLAN rule of the router's port, so it has no rows:
	 * its operator VLANs are the ones of the OLT's plan (services[].plan.vids) — never "?" for a VLAN the map names */
	const sides = function(svc) {
		const cut = svc.absent_uni || svc.delivered === 'no';
		const ov0 = sideVids(svc, 'olt_vid');
		const pv = (cut && !ov0.length && svc.plan && Array.isArray(svc.plan.vids)) ? svc.plan.vids.map(vidKey).filter(function(k) { return k != null; }) : [];
		return { cut: cut, pv: pv, r: sideVids(svc, 'router_vid'), ov: ov0.length ? ov0 : pv };
	};
	/* where the page would name a service by a number (no purpose, not TV or broadcast, not ONE router form, not one plan VLAN of
	 * a service not delivered), it names it by the OLT's VLAN(s) of it instead, one or two of them — unless another such service of
	 * the line would get the same name, or the OLT's side is not a plain VLAN: those keep the number */
	const byOlt = {}, used = {};
	svcs.forEach(function(svc) {
		const x = sides(svc);
		if (purposeName(svc.purpose) || svc.mc || svc.role === 'multicast' || svc.role === 'broadcast' ||
		    (x.r.length === 1 && x.r[0] !== 'any') || (x.cut && x.pv.length === 1 && /^[0-9]+$/.test(x.pv[0])))
			return;
		const on = x.ov.every(function(k) { return /^[0-9]+$/.test(k); }) ? x.ov.map(function(k) { return +k; }) : [];
		const t = (on.length === 1) ? _('Service on the OLT\'s VLAN %d').format(on[0])
			: (on.length === 2) ? _('Service on the OLT\'s VLANs %d, %d').format(on[0], on[1]) : null;
		if (t) {
			byOlt[String(svc.id)] = t;
			used[t] = (used[t] || 0) + 1;
		}
	});
	const lanes = svcs.map(function(svc) {
		const kind = (svc.mc || svc.role === 'multicast') ? 'tv' : 'other';
		const x = sides(svc), cut = x.cut, pv = x.pv, r = x.r, ov = x.ov;
		const op0 = laneOp(r, ov);
		const op = (kind === 'tv') ? ((op0 === 'add') ? 'remove' : (op0 === 'remove') ? 'add' : op0) : op0;
		/* short: the title also names the service's box in the QoS diagram (tools/pp_qos.js); the tip says the rest */
		const pn = purposeName(svc.purpose);
		const ob = byOlt[String(svc.id)];
		const title = (pn && kind !== 'tv') ? pn
			: (kind === 'tv') ? _('Multicast (TV)')
			: (svc.role === 'broadcast') ? _('Broadcast')
			: (r.length === 1 && r[0] !== 'any') ? ((r[0] === 'u') ? _('Untagged at the router') : (r[0] === 'p') ? _('Priority-tagged at the router')
				: _('VLAN %d at the router').format(+r[0]))
			: (cut && pv.length === 1 && /^[0-9]+$/.test(pv[0])) ? _('Operator VLAN %d').format(+pv[0])
			: (ob && used[ob] === 1) ? ob
			: _('Service %d').format(tone + 1);
		const gems = gemText(svc.gems);
		/* a service the OLT set up for an Ethernet port this module does not have (absent_uni) is neither working nor broken here */
		const why0 = (svc.absent_uni || svc.delivered === 'no') ? reasonText(svc.reason, svc) : null;
		/* a service this module never delivers by design (no phone port, no RF output, …) is neither working nor broken here */
		const st0 = (svc.absent_uni || (why0 && why0.normal) || svc.role === 'broadcast') ? null : (LANE_STATUS[svc.delivered] || null);
		/* a TV lane is 'ok' only on counted frames; set up without them it is information ('info'), and a warning when
		 * TV arrives and channels are held for the router, yet none passes */
		const tv = (kind === 'tv' && st0 === 'ok') ? tvTraffic(svc) : null;
		const st1 = !tv ? st0 : (tv === 'seen') ? 'ok' : (tv === 'blocked') ? 'warn' : 'info';
		const held = !(o.flaps && st1 === 'ok');
		const st = held ? st1 : 'info';
		const ig = (svc.igmp && typeof svc.igmp === 'object') ? svc.igmp : null;
		const ety = ethertypes(svc);
		const tip = [
			(kind === 'tv') ? _('Multicast, usually TV: the OLT sends each channel to the subscribers who join it.')
				: (svc.role === 'broadcast') ? _('The operator\'s broadcast: it reaches the router only, nothing goes back.') : null,
			(ig && ig.version != null) ? _('Channels are joined with IGMP version %d.').format(ig.version) : null,
			(kind === 'tv' && svc.bridge == null && !svc.absent_uni) ? _('The OLT created this multicast channel but connected it to no port.') : null,
			ety.length ? _('Only these frame types reach the operator: %s.').format(ety.join(', ')) : null,
			gems ? _('GEM ports %s: the operator\'s channels for this service.').format(gems) : null,
			(kind === 'tv') ? null : upLimitText(map, svc),
			svc.absent_uni ? _('The OLT set this service up for another Ethernet port. This module has one port, so it does not reach the router.')
				: !held ? _('Set up only for seconds at a time: the operator keeps disconnecting the module.')
				: (tv === 'seen') ? _('Delivered: TV traffic reaches the router.')
				: (tv === 'blocked') ? _('TV is configured for the router. The module receives TV traffic and holds channels for the router, but forwards no TV traffic to it.')
				: (tv === 'trickle') ? _('Set up for the router. Little TV traffic has reached it so far: too few frames for a programme being watched.')
				: (tv === 'arrives') ? _('TV is configured for the router, but no TV traffic has reached it yet. Incoming TV traffic may include other subscribers\' channels. The router has no active channel request.')
				: (tv === 'waiting') ? _('Set up for the router. No TV traffic has reached it yet: a channel passes once the router asks for it.')
				: (tv === 'pending') ? _('Set up for the router. The module has not counted its TV traffic yet.')
				: tv ? _('Set up for the router. The module cannot count its TV traffic, so it cannot tell whether TV reaches the router.')
				: (st === 'ok') ? ((kind === 'tv' || svc.role === 'broadcast') ? _('Delivered: it reaches the router.')
					: _('Delivered both ways: the router\'s traffic reaches the operator on this service, and the replies come back.'))
				: (st === 'err') ? _('Not delivered: the findings below say what is missing.')
				: (cut && why0) ? _('It does not reach the router: %s.').format(why0.text)
				: _('Not known yet whether this service reaches the router.')
		].concat(cut ? [] : stackedLines(svc)).filter(function(x) { return x; }).join('\n');
		titles[String(svc.id)] = title;
		/* the engine's three columns under the lane: what the OLT set up (its GEM ports and the point it bound them
		 * to) · what the module decided (rerouted / a local setting) · what the router gets (the live rate, or why nothing) */
		const bind = laneBinding(map, svc);
		const where = !bind ? null : !bind.present ? _('on a port this module lacks')
			: (bind.cls === 329) ? _('on the VEIP') : (bind.cls === 11) ? _('on the Ethernet port') : null;
		const plan = gems ? (where ? _('GEM %s · %s').format(gems, where) : _('GEM %s').format(gems)) : (where || '');
		const olt = (svc.plan && Array.isArray(svc.plan.olt)) ? svc.plan.olt : null;
		const decision = (cut && svc.decision === 'owner_override') ? _('local setting')
			: cut ? null
			: (svc.decision === 'routed' || (svc.decision == null && bind && !bind.present)) ? _('rerouted to its port')
			: (svc.decision === 'owner_override' || (svc.decision == null && laneLocal(map, ov))) ? _('local setting')
			: (svc.decision === 'admitted') ? _('passed on by the module')
			: (svc.decision === 'passed' && olt && !olt.length && op !== 'unknown') ? _('passed on for the router')
			: null;
		const why = cut ? why0.text : null;
		/* the owner's QinQ choices: each side's frame in words (the strips are drawn from qq), the module's two steps in the middle */
		const qq = (cut || kind === 'tv') ? null : laneQinq(svc);
		const lane = { id: String(svc.id), members: [ String(svc.id) ], kind: kind, tone: (kind === 'other') ? (tone++ % 3) : 0,
			title: title, name: title, left: sideText(ov), right: cut ? ((svc.reason === 'owner_off') ? _('off') : '') : sideText(r), mid: cut ? _('not delivered') : vlanOp(op), op: op,
			dir: (kind === 'tv') ? 'down' : 'both',
			text: (pv.length && pv.every(function(k) { return /^[0-9]+$/.test(k); })) ? _('The operator carries this service on %s.').format(sideText(pv))
				: laneSentence(kind, r, ov, op),
			status: st, tip: tip, gems: gems,
			cut: cut, plan: plan, planHl: !!(bind && !bind.present), decision: decision, why: why,
			aside: !!(cut && (svc.absent_uni || (why0 && why0.normal))) };
		if (qq) {
			lane.left = frameWords(qq.operator);
			lane.right = frameWords(qq.router);
			lane.mid = qq.lines.join('; ');
			lane.text = qq.sentence;
			lane.qq = { kind: qq.kind, router: qq.router, operator: qq.operator, lines: qq.lines };
		}
		return lane;
	});
	/* what the router gets comes first: a service that is not delivered by design (another port of the operator's ONT, a VLAN the
	 * router already gets, …) is information and goes after the services in use — each keeps its own colour */
	lanes.sort(function(a, b) { return (a.aside ? 1 : 0) - (b.aside ? 1 : 0); });
	const spec = {
		kind: 'lanes',
		title: o.title || _('What the OLT provisioned'),
		ends: [
			Object.assign({ id: 'olt', icon: 'building', title: _('The operator'), subtitle: _('OLT'),
				tip: _('The OLT at the other end of the fibre. Its VLAN numbers are on the left of each lane.') }, o.olt || {}),
			Object.assign({ id: 'onu', icon: 'stick', title: _('This module'), subtitle: _('GPON module'),
				tip: _('Between the two sides the module keeps, adds, changes or removes the VLAN tag, as each lane shows.') }, o.onu || {}),
			Object.assign({ id: 'lan', icon: 'router', title: _('The router'), subtitle: _('Ethernet'),
				tip: _('The router behind this module. Its VLAN numbers are on the right of each lane.') +
					((map && map.double_tagged === 'dropped') ? '\n' + _('Double-tagged frames from the router that no service names are dropped, as the OLT set it up.') : '') }, o.router || {})
		],
		links: [ Object.assign({ label: _('fibre'), style: 'fibre' }, o.fibre || {}), Object.assign({ label: _('cable'), style: 'solid' }, o.cable || {}) ],
		lanes: lanes,
		titles: titles,
		heads: [ _('What the OLT set up'), _('What the module does'), _('What the router gets') ],
		empty: o.empty || _('No service is set up yet.')
	};
	spec.desc = o.desc || lanes.map(function(l) { return l.title + ': ' + l.text; }).join(' ') || spec.empty;
	return spec;
}

const LANE = { R: 24, TOP: 8, LINE: 17, TITLE: 14, PILL: 12, SENT: 13, EDGE: 8, INDENT: 24, CAP: 11.5, CAPLINE: 14 };
/* the live rate's longest form under the router's third (the Connection page's ratePair): the lines its caption keeps */
const RATE_SAMPLE = '↓ 999.9 Mbit/s · ↑ 999.9 Mbit/s';

/* geometry of a lanes spec drawn <width> px wide (PURE): { width, height, xs: [3 x], ends: [{x, y, r, title, subtitle}],
 * links: [{x1, x2, y, label}], lanes: [{ y, lineY, title, text: [lines], left: {x, w, text}, right: {…}, mid: {x, w, text} }],
 * pillars: { y1, y2 } } — the same layout at every width (fixed font sizes); texts cut ("…") or wrapped to fit (a lane's captions
 * and sentence wrap; caps[].lines, rateLines: the lines kept for the live rate) */
function laneLayout(spec, width) {
	const W = Math.max(280, Math.floor(width || 640));
	const E0 = LANE.EDGE, R = LANE.R;
	const cw = Math.min(190, (W - 2 * E0) / 3);
	const xs = [ E0 + cw / 2, W / 2, W - E0 - cw / 2 ];
	/* on a narrow drawing the lanes run edge to edge (not from node centre to node centre), so the pills keep room */
	const lx = (W < 600) ? [ E0 + 6, W - E0 - 6 ] : [ xs[0], xs[2] ];
	const ends = ((spec && spec.ends) || []).slice(0, 3).map(function(e, i) {
		return { x: xs[i], y: LANE.TOP + R, r: R, title: fit(e.title, cw - 4, LANE.TITLE, true), subtitle: fit(e.subtitle || '', cw - 4, 12),
			full: e, titleY: LANE.TOP + 2 * R + 20, subY: LANE.TOP + 2 * R + 36 };
	});
	const links = ((spec && spec.links) || []).slice(0, 2).map(function(l, i) {
		const x1 = xs[i] + R + 6, x2 = xs[i + 1] - R - 6;
		return { x1: x1, x2: x2, y: LANE.TOP + R, label: fit(l.label || '', Math.max(0, x2 - x1 - 4), 12), style: l.style || 'solid', status: l.status || null, full: l };
	});
	let y = LANE.TOP + 2 * R + 36 + 22;
	/* the three columns named over the lanes — the engine's own steps (the OLT's plan, the module's decision, the delivery) */
	/* only where a third has room for its words: below 600 px the three end nodes already name the columns */
	const heads = (spec && spec.heads && (spec.lanes || []).length && W >= 600) ? spec.heads.slice(0, 3).map(function(h, i) {
		const cx = [ (lx[0] + xs[1]) / 2, xs[1], (xs[1] + lx[1]) / 2 ][i];
		return { x: cx, y: y + 4, text: fit(h || '', Math.max(40, (lx[1] - lx[0]) / 3 - 8), LANE.CAP, true) };
	}) : [];
	if (heads.length)
		y += 22;
	const lanes = ((spec && spec.lanes) || []).map(function(l) {
		const ly = { y: y, full: l };
		ly.title = fit(l.title, W - 2 * E0 - LANE.INDENT, LANE.TITLE, true);
		if (l.qq && !l.cut) {
			qqLayout(ly, l, spec, W, xs, lx);
			y += ly.h;
			return ly;
		}
		const midW = Math.min(cw - 16, Math.max(40, textWidth(l.mid || '', LANE.PILL, true) + 18));
		ly.mid = { x: xs[1], w: midW, lines: wrap(l.mid || '', midW - 10, LANE.PILL, true) };
		const room = function(a, b) { return Math.max(24, (b - a) - midW / 2 - 18); };
		const lw = Math.min(room(lx[0], xs[1]), textWidth(l.left || '', LANE.PILL, true) + 18);
		const rtxt = l.right || ((l.cut && spec && spec.change && spec.change[l.id]) ? _('off') : '');
		const rw = Math.min(room(xs[1], lx[1]), textWidth(rtxt, LANE.PILL, true) + 18);
		ly.x0 = lx[0];
		ly.x2 = lx[1];
		ly.left = { x: (lx[0] + xs[1] - midW / 2) / 2, w: lw, lines: wrap(l.left || '', lw - 10, LANE.PILL, true) };
		ly.right = { x: (xs[1] + midW / 2 + lx[1]) / 2, w: rw, lines: wrap(rtxt, rw - 10, LANE.PILL, true) };
		/* a pill's text wraps and the pill grows: the lane line moves down by half the growth, what is under it by all of it */
		const grow = (Math.max(1, ly.left.lines.length, ly.right.lines.length, ly.mid.lines.length) - 1) * LANE.CAPLINE;
		ly.lineY = y + 34 + grow / 2;
		/* one caption under each third — the OLT's plan, the module's decision, what the router gets (a cut lane:
		 * why it gets nothing) — each wrapped inside its third; the lane grows by the lines of its longest one */
		const third = Math.max(40, (lx[1] - lx[0]) / 3 - 8);
		ly.capY = ly.lineY + 24 + grow / 2;
		ly.caps = [
			{ x: ly.left.x, lines: wrap(l.plan || '', third, LANE.CAP), hl: !!l.planHl },
			{ x: xs[1], lines: wrap(l.decision || '', third, LANE.CAP), hl: true },
			{ x: ly.right.x, lines: wrap(l.cut ? (l.why || '') : '', third, LANE.CAP), hl: false, rate: !l.cut }
		];
		ly.rateLines = (!l.cut && textWidth(RATE_SAMPLE, LANE.CAP) > third) ? 2 : 1;
		const capN = Math.max.apply(null, ly.caps.map(function(c) { return c.rate ? ly.rateLines : Math.max(1, c.lines.length); }));
		ly.third = third;
		ly.cutX = xs[1] - midW / 2;
		ly.text = wrap(l.text || '', W - 2 * E0 - LANE.INDENT, LANE.SENT);
		ly.textY = ly.lineY + 46 + grow / 2 + (capN - 1) * LANE.CAPLINE;
		ly.h = 34 + 46 + grow + (capN - 1) * LANE.CAPLINE + Math.max(0, ly.text.length - 1) * LANE.LINE + 22;
		y += ly.h;
		return ly;
	});
	let emptyY = null, emptyText = [];
	if (!lanes.length) {
		emptyText = wrap((spec && spec.empty) || '', W - 2 * E0 - 16, FONT);
		emptyY = y + 14;
		y += 34 + emptyText.length * LANE.LINE;
	}
	return { width: W, height: Math.ceil(y + E0), xs: xs, cw: cw, ends: ends, links: links, lanes: lanes, heads: heads, emptyY: emptyY, emptyText: emptyText,
		pillars: { y1: LANE.TOP + 2 * R + 44, y2: lanes.length ? lanes[lanes.length - 1].lineY : emptyY + emptyText.length * LANE.LINE + 6 } };
}

/* a QinQ lane's geometry (laneLayout's lane <ly> for lane <l>, xs / lx as there): the operator's strip in the left pill, the router's
 * in the right one (with room for the change pencil when it has one), the module's two lines in the middle pill. Where the strips
 * and the middle pill (up to 300 px, its lines on one row each if it can) do not fit side by side, the strips go on a row of their
 * own ABOVE the lane, at its two ends, and the middle pill takes the lane's width. The arrows point at the side they go to: the
 * operator is on the left in every page (the drawing stays left-to-right, ppt.coords) */
function qqLayout(ly, l, spec, W, xs, lx) {
	const y = ly.y, act = !!(spec && spec.change && spec.change[l.id]), pen = act ? 27 : 0;
	const qa = [ '◂ ' + l.qq.lines[0], l.qq.lines[1] + ' ▸' ];
	const ow = frameLayout(l.qq.operator, 'full').w + 12, rw = frameLayout(l.qq.router, 'full').w + 12;
	const half = xs[1] - lx[0];
	const midText = Math.max(textWidth(qa[0], LANE.PILL, true), textWidth(qa[1], LANE.PILL)) + 24;
	const want = Math.min(midText, 300, (lx[1] - lx[0]) / 3);
	/* side by side: both strips inside their room (laneLayout's: from the lane's end to 18 px short of the middle pill) and the
	 * pencil inside the drawing */
	const wide = 2 * (half - 18 - Math.max(ow, rw)) >= want && (xs[1] + want / 2 + lx[1]) / 2 + rw / 2 + pen <= W - LANE.EDGE;
	const midW = wide ? want : Math.min(midText, lx[1] - lx[0] - 16);
	const l1 = wrap(qa[0], midW - 20, LANE.PILL, true), l2 = wrap(qa[1], midW - 20, LANE.PILL);
	const midH = 26 + (l1.length + l2.length - 1) * LANE.CAPLINE;
	ly.qq = { wide: wide };
	ly.mid = { x: xs[1], w: midW, h: midH, l1: l1, l2: l2, lines: l1.concat(l2) };
	ly.x0 = lx[0];
	ly.x2 = lx[1];
	let up, down;
	if (wide) {
		/* what reaches past a one-line pill (22 px), above and below the lane: the strip pills are 34 px high */
		up = down = Math.max(17, midH / 2) - 11;
		ly.lineY = y + 34 + up;
		ly.left = { x: (lx[0] + xs[1] - midW / 2) / 2, y: ly.lineY, w: ow, tags: l.qq.operator, data: 'full', lines: [] };
		ly.right = { x: (xs[1] + midW / 2 + lx[1]) / 2, y: ly.lineY, w: rw, tags: l.qq.router, data: 'full', lines: [] };
	}
	else {
		const rowY = y + 23 + 17;
		ly.lineY = rowY + 17 + 8 + midH / 2;
		up = ly.lineY - (y + 34);
		down = midH / 2 - 11;
		ly.left = { x: lx[0] + ow / 2, y: rowY, w: ow, tags: l.qq.operator, data: 'full', lines: [] };
		ly.right = { x: lx[1] - pen - rw / 2, y: rowY, w: rw, tags: l.qq.router, data: 'full', lines: [] };
	}
	const third = Math.max(40, (lx[1] - lx[0]) / 3 - 8);
	const cx = wide ? [ ly.left.x, xs[1], ly.right.x ] : [ lx[0] + third / 2 + 4, xs[1], lx[1] - third / 2 - 4 ];
	ly.capY = ly.lineY + 24 + down;
	ly.caps = [
		{ x: cx[0], lines: wrap(l.plan || '', third, LANE.CAP), hl: !!l.planHl },
		{ x: cx[1], lines: wrap(l.decision || '', third, LANE.CAP), hl: true },
		{ x: cx[2], lines: [], hl: false, rate: true }
	];
	ly.rateLines = (textWidth(RATE_SAMPLE, LANE.CAP) > third) ? 2 : 1;
	const capN = Math.max.apply(null, ly.caps.map(function(c) { return c.rate ? ly.rateLines : Math.max(1, c.lines.length); }));
	ly.third = third;
	ly.cutX = xs[1] - midW / 2;
	ly.text = wrap(l.text || '', W - 2 * LANE.EDGE - LANE.INDENT, LANE.SENT);
	ly.textY = ly.lineY + 46 + down + (capN - 1) * LANE.CAPLINE;
	ly.h = 34 + 46 + up + down + (capN - 1) * LANE.CAPLINE + Math.max(0, ly.text.length - 1) * LANE.LINE + 22;
	return ly;
}
const FLASH = { EDGE: 8, BAR_Y: 22, BAR_H: 58, MIN_PX: 66, WIN_H: 9, ROW: 34 };

function flashLayout(spec, width) {
	const parts = spec.parts || [], W = Math.max(200, width) - 2 * FLASH.EDGE;
	const small = parts.filter(function(p) { return p.size * W / (spec.total || 1) < FLASH.MIN_PX; });
	const bigBytes = parts.filter(function(p) { return small.indexOf(p) < 0; }).reduce(function(a, p) { return a + p.size; }, 0) || 1;
	const rest = W - small.length * FLASH.MIN_PX;
	const boxes = {};
	let x = FLASH.EDGE;
	parts.forEach(function(p) {
		const w = small.indexOf(p) >= 0 ? FLASH.MIN_PX : rest * p.size / bigBytes;
		boxes[p.id] = { x: x, y: FLASH.BAR_Y, w: w, h: FLASH.BAR_H, offs: p.offs, size: p.size };
		x += w;
	});
	const at = function(b, off) { return b.x + b.w * Math.max(0, Math.min(1, (off - b.offs) / (b.size || 1))); };
	const wins = [];
	(spec.windows || []).forEach(function(wd, i) {
		const b = boxes[wd.part];
		if (!b) return;
		const end = wd.offs + wd.size, kend = wd.offs + (wd.kernel || 0);
		/* the caption starts under its part, or further left when it would not fit from there to the drawing's edge (a phone:
		 * the running image sits in the right half and the caption's two sizes are its point); cut only when the whole
		 * width is too narrow for it */
		const lx = Math.max(FLASH.EDGE, Math.min(b.x + 4, W + FLASH.EDGE - Math.max(160, Math.ceil(textWidth(wd.label, 12)) + 2)));
		wins.push({ full: wd, y: FLASH.BAR_Y + FLASH.BAR_H + 16 + i * FLASH.ROW, x1: at(b, wd.offs), x2: at(b, end),
			kx1: at(b, wd.offs), kx2: at(b, kend), over: end > b.offs + b.size, cut: (wd.kernel || 0) > wd.size,
			labelX: lx, labelW: W + FLASH.EDGE - lx });
	});
	const height = FLASH.BAR_Y + FLASH.BAR_H + 16 + wins.length * FLASH.ROW + 6;
	return { width: W + 2 * FLASH.EDGE, height: height, boxes: boxes, windows: wins };
}
function servicesText(titles) {
	const t = (titles || []).filter(function(x) { return x; });
	if (!t.length)
		return null;
	if (t.length > 2)
		return _('%d services').format(t.length);
	return t.join(' + ');
}

/* the Service Map in brief: serviceLanes() over the services that reach a router (the broadcast one left out, as the
 * Connection page's Service set up caption does) reduced to what a summary draws — each lane's kind, tone, cut and status, and
 * the counts: err = lanes not delivered (a fault), design = lanes cut by design (a port the module lacks: neither working nor
 * broken), unknown = not known yet, held = the others. One reduction, so a summary and the lanes never disagree. */
function laneBrief(map) {
	/* not_available = omcid compiled no Service Map yet (the OLT set up nothing): an empty map, as the Connection page reads it */
	const m = (map && typeof map === 'object' && (!map.error || map.error === 'not_available')) ? map : null;
	const svcs = (m && !m.error && Array.isArray(m.services)) ? m.services.filter(function(s) { return s && s.role !== 'broadcast'; }) : [];
	const spec = serviceLanes({ services: svcs, router_point: m ? m.router_point : null, local: m ? m.local : null });
	const lanes = spec.lanes.map(function(l) {
		return { kind: l.kind, tone: l.tone, cut: !!l.cut, status: l.status || null, title: l.title };
	});
	const n = function(fn) { return lanes.filter(fn).length; };
	const titles = lanes.map(function(l) { return l.title; });
	return { known: !!m, lanes: lanes, titles: titles, total: lanes.length,
		err: n(function(l) { return l.status === 'err'; }),
		design: n(function(l) { return l.status == null && l.cut; }),
		unknown: n(function(l) { return l.status == null && !l.cut; }),
		held: n(function(l) { return l.status != null && l.status !== 'err'; }),
		text: servicesText(titles) };
}
/* GSVG-PURE END */

/* ---------------------------------------------------------------- drawing */
function el(tag, attrs, kids) {
	const e = document.createElementNS(NS, tag);
	for (const k in (attrs || {}))
		if (attrs[k] != null)
			e.setAttribute(k, attrs[k]);
	if (tag === 'svg')
		ppt.coords(e);                 /* every drawing here places its texts by x: left-to-right in any page (pp_theme.js) */
	(kids || []).forEach(function(c) {
		if (c != null)
			e.appendChild(typeof c === 'string' ? document.createTextNode(c) : c);
	});
	return e;
}

function lineText(l) {
	return (l && typeof l === 'object') ? String(l.text == null ? '' : l.text) : String(l == null ? '' : l);
}

function drawNode(nd, g) {
	const all = [ nd.title, nd.subtitle ].concat((nd.lines || []).map(lineText)).filter(function(t) { return t; });
	const label = all.join(', ') + (nd.tip ? ' (' + nd.tip + ')' : '');
	const grp = el('g', { 'class': 'node', 'tabindex': '0', 'role': 'group', 'aria-label': label }, [
		el('title', {}, [ all.join('\n') + (nd.tip ? '\n' + nd.tip : '') ]),
		el('rect', { 'class': 'box', 'x': g.x, 'y': g.y, 'width': g.w, 'height': g.h, 'rx': 8 }),
		el('rect', { 'class': 'tint', 'x': g.x, 'y': g.y, 'width': g.w, 'height': g.h, 'rx': 8 })
	]);
	const inner = g.w - 2 * PAD;
	let y = g.y + PAD + TITLE_FONT - 1, tx = g.x + PAD;
	if (nd.status) {
		grp.appendChild(el('circle', { 'class': 'dot ' + nd.status, 'cx': g.x + PAD + 5, 'cy': y - 5, 'r': 5 }));
		tx += 16;
	}
	grp.appendChild(el('text', { 'class': 't', 'x': tx, 'y': y }, [ fit(nd.title, inner - (tx - g.x - PAD), TITLE_FONT, true) ]));
	if (nd.subtitle) {
		y += LINE_H;
		grp.appendChild(el('text', { 'class': 's', 'x': g.x + PAD, 'y': y }, [ fit(nd.subtitle, inner, FONT) ]));
	}
	(nd.lines || []).forEach(function(l) {
		y += LINE_H;
		const st = (l && typeof l === 'object') ? l.status : null;
		let x = g.x + PAD;
		if (st) {
			grp.appendChild(el('circle', { 'class': 'dot ' + st, 'cx': x + 4, 'cy': y - 4, 'r': 4 }));
			x += 12;
		}
		grp.appendChild(el('text', { 'x': x, 'y': y }, [ fit(lineText(l), inner - (x - g.x - PAD), FONT) ]));
	});
	return grp;
}

function arrowHead(x, y, dx, dy, cls) {
	const len = Math.sqrt(dx * dx + dy * dy) || 1, ux = dx / len, uy = dy / len, s = 9;
	const p = [ [ x, y ], [ x - ux * s - uy * s * 0.55, y - uy * s + ux * s * 0.55 ], [ x - ux * s + uy * s * 0.55, y - uy * s - ux * s * 0.55 ] ];
	return el('path', { 'class': 'ah ' + (cls || ''), 'd': 'M' + p.map(function(q) { return q[0].toFixed(1) + ',' + q[1].toFixed(1); }).join('L') + 'Z' });
}

function drawBadge(b, cx, cy, maxw) {
	const text = fit(b.text, Math.max(20, maxw - 16), 12, true);
	const w = Math.min(maxw, textWidth(text, 12, true) + 16), h = 20;
	return el('g', { 'class': 'badge ' + (b.status || ''), 'tabindex': '0', 'role': 'note', 'aria-label': b.text + (b.tip ? ' (' + b.tip + ')' : '') }, [
		el('title', {}, [ b.text + (b.tip ? '\n' + b.tip : '') ]),
		el('rect', { 'x': cx - w / 2, 'y': cy - h / 2, 'width': w, 'height': h, 'rx': 10 }),
		el('text', { 'x': cx, 'y': cy + 4, 'text-anchor': 'middle' }, [ text ])
	]);
}

function drawLink(g, vertical) {
	const l = g.link, style = l.style || 'solid', arrow = l.arrow || 'none';
	const grp = el('g', { 'class': 'link' });
	let d;
	if (!vertical && Math.abs(g.y1 - g.y2) > 1)
		d = 'M' + g.x1 + ',' + g.y1 + ' C' + g.mx + ',' + g.y1 + ' ' + g.mx + ',' + g.y2 + ' ' + g.x2 + ',' + g.y2;
	else if (vertical && Math.abs(g.x1 - g.x2) > 1)
		d = 'M' + g.x1 + ',' + g.y1 + ' C' + g.x1 + ',' + g.my + ' ' + g.x2 + ',' + g.my + ' ' + g.x2 + ',' + g.y2;
	else
		d = 'M' + g.x1 + ',' + g.y1 + ' L' + g.x2 + ',' + g.y2;
	if (l.tip || l.label)
		grp.appendChild(el('title', {}, [ [ l.label, l.tip ].filter(function(x) { return x; }).join('\n') ]));
	grp.appendChild(el('path', { 'class': 'ln ' + style, 'd': d }));
	if (style === 'fibre')
		grp.appendChild(el('path', { 'class': 'ln fibre halo', 'd': d }));
	const dx = vertical ? 0 : (g.x2 - g.x1), dy = vertical ? (g.y2 - g.y1) : 0;
	if (arrow === 'end' || arrow === 'both')
		grp.appendChild(arrowHead(g.x2, g.y2, dx, dy, style === 'fibre' ? 'fibre' : ''));
	if (arrow === 'start' || arrow === 'both')
		grp.appendChild(arrowHead(g.x1, g.y1, -dx, -dy, style === 'fibre' ? 'fibre' : ''));
	if (l.label) {
		const t = fit(l.label, Math.max(30, g.room), 12);
		const tw = textWidth(t, 12);
		/* vertical: beside the link, but never past the drawing's right edge (a link from the rightmost box of a row) */
		let lx = vertical ? Math.max(EDGE, Math.min(g.mx + 12, (g.maxX || Infinity) - tw - 3)) : g.mx - tw / 2, ly = vertical ? g.my + 4 : Math.min(g.y1, g.y2) - 8;
		if (!vertical && l.labelAt === 'end') { lx = g.x2 - tw - 12; ly = g.y2 - 7; }
		else if (!vertical && l.labelAt === 'start') { lx = g.x1 + 6; ly = g.y1 - 7; }
		grp.appendChild(el('rect', { 'class': 'lbl-bg', 'x': lx - 3, 'y': ly - 12, 'width': tw + 6, 'height': 16, 'rx': 3 }));
		grp.appendChild(el('text', { 'class': 'lbl', 'x': lx, 'y': ly }, [ t ]));
	}
	if (l.badge && l.badge.text) {
		if (vertical)
			grp.appendChild(drawBadge(l.badge, g.mx - Math.min(g.room, 170) / 2 - 12, g.my, Math.min(g.room, 170)));
		else
			grp.appendChild(drawBadge(l.badge, g.mx, Math.max(g.y1, g.y2) + 20, Math.max(40, g.room)));
	}
	return grp;
}

/* ---------------------------------------------------------------- drawing: lanes */
const LANE_ICONS = {
	pencil: '<path d="M4 20h4L18.5 9.5a2.1 2.1 0 0 0-4-4L4 16z"/><path d="M13.5 6.5l4 4"/>',
	building: '<path d="M4 21V6.5L12 3l8 3.5V21M2 21h20M9.5 21v-4h5v4M8 8.5h2M14 8.5h2M8 12.5h2M14 12.5h2"/>',
	stick: '<rect x="2" y="8" width="15" height="8" rx="1.5"/><path d="M17 10h4.5v4H17M5 12h6"/>',
	router: '<rect x="3" y="12.5" width="18" height="7" rx="2"/><path d="M7 16h.1M10.5 16h.1M8 12.5L6 6.5M16 12.5l2-6"/>',
	tv: '<rect x="3" y="5" width="18" height="12" rx="2"/><path d="M8.5 21h7M12 17v4"/>',
	other: '<path d="M4 6.5h9M18 6.5h2M4 12h3M11 12h9M4 17.5h11M19 17.5h1"/><circle cx="15.5" cy="6.5" r="2.3"/><circle cx="8.8" cy="12" r="2.3"/><circle cx="17" cy="17.5" r="2.3"/>'
};

function iconAt(name, cx, cy, px, cls) {
	const g = el('g', { 'class': 'ic ' + (cls || ''), 'transform': 'translate(' + (cx - px / 2).toFixed(1) + ',' + (cy - px / 2).toFixed(1) + ') scale(' + (px / 24).toFixed(3) + ')',
		'aria-hidden': 'true' });
	g.innerHTML = LANE_ICONS[name] || LANE_ICONS.other;
	return g;
}

function pill(p, y, cls) {
	const n = Math.max(1, p.lines.length), h = 22 + (n - 1) * LANE.CAPLINE;
	return el('g', { 'class': 'pill ' + (cls || '') }, [
		el('rect', { 'x': (p.x - p.w / 2).toFixed(1), 'y': (y - h / 2).toFixed(1), 'width': p.w.toFixed(1), 'height': h, 'rx': 11 }),
		el('text', { 'x': p.x.toFixed(1), 'y': (y + 4 - (n - 1) * LANE.CAPLINE / 2).toFixed(1), 'text-anchor': 'middle' }, capLines(p.x, p.lines))
	]);
}

/* the router-side label as a button — click, Enter or Space opens the page's Change… for that service; a pencil
 * beside it says it can be changed (spec.change[id] = its accessible name, spec.onchange(id) = the action) */
function actPill(p, y, label, act) {
	return actOn(pill(p, y, 'side act'), p.x + p.w / 2 + 16, y, label, act);
}

/* a pill group <g> made a button, its pencil centred at (px, y) */
function actOn(g, px, y, label, act) {
	g.setAttribute('tabindex', '0');
	g.setAttribute('role', 'button');
	g.setAttribute('aria-label', label);
	g.insertBefore(el('title', {}, [ label ]), g.firstChild);
	g.appendChild(el('circle', { 'class': 'act-dot', 'cx': px.toFixed(1), 'cy': y, 'r': 11 }));
	g.appendChild(iconAt('pencil', px, y, 13));
	g.addEventListener('click', function(ev) { ev.stopPropagation(); act(); });
	g.addEventListener('keydown', function(ev) {
		if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); ev.stopPropagation(); act(); }
	});
	return g;
}

/* a frame strip (frameLayout's chips) with its left edge at x, centred on y */
function frameStrip(tags, x, y, data) {
	const f = frameLayout(tags, data);
	return el('g', { 'class': 'fr' }, f.chips.map(function(c) {
		return el('g', { 'class': 'fr-chip ' + c.kind, 'data-kind': c.kind, 'data-vid': (c.kind === 'data') ? null : (c.vid || '?') }, [
			el('rect', { 'x': (x + c.x).toFixed(1), 'y': (y - CHIP.H / 2).toFixed(1), 'width': c.w, 'height': CHIP.H, 'rx': CHIP.RX }),
			c.text ? el('text', { 'x': (x + c.x + c.w / 2).toFixed(1), 'y': (y + 4.5).toFixed(1), 'text-anchor': 'middle' }, [ c.text ]) : null
		]);
	}));
}

/* a QinQ lane's side pill (qqLayout's left / right): the strip centred in a capsule 34 px high */
function framePill(p, cls) {
	const f = frameLayout(p.tags, p.data);
	return el('g', { 'class': 'pill fr' + (cls ? ' ' + cls : '') }, [
		el('rect', { 'x': (p.x - p.w / 2).toFixed(1), 'y': (p.y - 17).toFixed(1), 'width': p.w.toFixed(1), 'height': 34, 'rx': 17 }),
		frameStrip(p.tags, p.x - f.w / 2, p.y, p.data)
	]);
}

/* a QinQ lane's middle pill: the step towards the operator (bold), then the step towards the router */
function qqPill(p, y) {
	const n = p.l1.length + p.l2.length, y0 = y + 4 - (n - 1) * LANE.CAPLINE / 2;
	return el('g', { 'class': 'pill op qq' }, [
		el('rect', { 'x': (p.x - p.w / 2).toFixed(1), 'y': (y - p.h / 2).toFixed(1), 'width': p.w.toFixed(1), 'height': p.h, 'rx': Math.min(20, p.h / 2) }),
		el('text', { 'class': 'qq1', 'x': p.x.toFixed(1), 'y': y0.toFixed(1), 'text-anchor': 'middle' }, capLines(p.x, p.l1)),
		el('text', { 'class': 'qq2', 'x': p.x.toFixed(1), 'y': (y0 + p.l1.length * LANE.CAPLINE).toFixed(1), 'text-anchor': 'middle' }, capLines(p.x, p.l2))
	]);
}

/* the class that gives an element (and the frame strips inside it) a lane's colour: lane = a serviceLanes() lane, or { tone, kind } */
function laneClass(lane) {
	injectStyle();
	const l = lane || {};
	return 'gsvg-lc' + ((l.kind === 'tv') ? ' lk-tv' : l.tone ? ' lt-' + l.tone : '');
}

/* one frame as a small drawing for a page: o = { tone, kind (its own lane colour, laneClass; without them the drawing takes the
 * colour of the element it is in), label (its accessible name; default the frame in words), data } — the chips keep left-to-right
 * order (outer tag first) in every page, as the lanes do */
function frameSvg(tags, o) {
	injectStyle();
	o = o || {};
	const data = o.data || 'full', f = frameLayout(tags, data), w = Math.ceil(f.w) + 2, h = CHIP.H + 2;
	const label = o.label || frameWords(tags);
	return el('svg', { 'class': 'gsvg gsvg-fr' + ((o.tone != null || o.kind) ? ' ' + laneClass(o) : ''), 'xmlns': NS, 'role': 'img',
		'width': w, 'height': h, 'viewBox': '-1 -1 ' + w + ' ' + h, 'aria-label': label }, [
		el('title', {}, [ label ]),
		frameStrip(tags, 0, CHIP.H / 2, data)
	]);
}

function renderLanes(spec, width) {
	injectStyle();
	const L = laneLayout(spec, width);
	const id = 'gsvg' + (++uid);
	const svg = el('svg', {
		'class': 'gsvg gsvg-lanes', 'xmlns': NS, 'role': 'img', 'width': L.width, 'height': L.height,
		'viewBox': '0 0 ' + L.width + ' ' + L.height, 'aria-labelledby': id + 't ' + id + 'd'
	}, [
		el('title', { 'id': id + 't' }, [ spec.title || '' ]),
		el('desc', { 'id': id + 'd' }, [ spec.desc || '' ])
	]);
	/* the three pillars the lanes cross */
	L.xs.forEach(function(x, i) {
		svg.appendChild(el('path', { 'class': 'pillar' + (i === 1 ? ' mid' : ''), 'd': 'M' + x + ',' + L.pillars.y1 + ' L' + x + ',' + L.pillars.y2 }));
	});
	L.links.forEach(function(k) {
		const g = el('g', { 'class': 'link' }, [
			el('title', {}, [ k.full.label || '' ]),
			el('path', { 'class': 'ln ' + k.style + (k.status ? ' st-' + k.status : ''), 'd': 'M' + k.x1 + ',' + k.y + ' L' + k.x2 + ',' + k.y })
		]);
		if (k.style === 'fibre')
			g.appendChild(el('path', { 'class': 'ln fibre halo', 'd': 'M' + k.x1 + ',' + k.y + ' L' + k.x2 + ',' + k.y }));
		if (k.label)
			g.appendChild(el('text', { 'class': 'lbl', 'x': (k.x1 + k.x2) / 2, 'y': k.y - 9, 'text-anchor': 'middle' }, [ k.label ]));
		svg.appendChild(g);
	});
	L.ends.forEach(function(e) {
		const f = e.full;
		svg.appendChild(el('g', { 'class': 'node end' + (f.status ? ' st-' + f.status : ''), 'tabindex': '0', 'role': 'group',
			'aria-label': [ f.title, f.subtitle ].filter(function(x) { return x; }).join(', ') }, [
			el('title', {}, [ [ f.title, f.subtitle, f.tip ].filter(function(x) { return x; }).join('\n') ]),
			el('circle', { 'class': 'endc', 'cx': e.x, 'cy': e.y, 'r': e.r }),
			iconAt(f.icon, e.x, e.y, 26),
			f.status ? el('circle', { 'class': 'dot ' + f.status, 'cx': e.x + e.r * 0.72, 'cy': e.y + e.r * 0.72, 'r': 6 }) : null,
			el('text', { 'class': 't', 'x': e.x, 'y': e.titleY, 'text-anchor': 'middle' }, [ e.title ]),
			e.subtitle ? el('text', { 'class': 's sub', 'x': e.x, 'y': e.subY, 'text-anchor': 'middle' }, [ e.subtitle ]) : null
		]));
	});
	L.heads.forEach(function(h) {
		svg.appendChild(el('text', { 'class': 'head', 'x': h.x.toFixed(1), 'y': h.y, 'text-anchor': 'middle' }, [ h.text ]));
	});
	L.lanes.forEach(function(ly) {
		const l = ly.full, x0 = ly.x0, x2 = ly.x2, y = ly.lineY;
		const g = el('g', { 'class': 'lane lk-' + (l.kind || 'other') + (l.tone ? ' lt-' + l.tone : '') + (l.status ? ' st-' + l.status : ''), 'tabindex': '0', 'role': 'group',
			'aria-label': [ l.title, l.left + ' ⇄ ' + l.right, l.text ].join('. ') }, [
			el('title', {}, [ l.title + '\n' + l.left + ' → ' + (l.mid || '') + ' → ' + l.right + '\n' + (l.text || '') + (l.tip ? '\n' + l.tip : '') ]),
			iconAt(l.kind || 'other', LANE.EDGE + 10, ly.y + 11, 20, 'lane-ic'),
			el('text', { 'class': 't', 'x': LANE.EDGE + LANE.INDENT, 'y': ly.y + 16 }, [ ly.title ])
		]);
		if (l.kind === 'tv' && spec.ontv) {
			g.setAttribute('role', 'button');
			g.setAttribute('class', g.getAttribute('class') + ' act');
			g.addEventListener('click', function() { spec.ontv(); });
			g.addEventListener('keydown', function(ev) { if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); spec.ontv(); } });
		}
		if (l.status === 'warn' || l.status === 'err')
			g.appendChild(el('circle', { 'class': 'dot ' + l.status, 'cx': LANE.EDGE + LANE.INDENT + textWidth(ly.title, LANE.TITLE, true) * 1.08 + 12, 'cy': ly.y + 11, 'r': 5 }));
		if (l.cut) {
			/* a service the OLT set up that the module does not deliver runs from the OLT and stops at the module */
			g.appendChild(el('path', { 'class': 'lane-line cut', 'd': 'M' + x0 + ',' + y + ' L' + ly.cutX + ',' + y }));
			g.appendChild(el('circle', { 'class': 'lane-stop', 'cx': x0, 'cy': y, 'r': 6 }));
			g.appendChild(pill(ly.left, y, 'side'));
			g.appendChild(pill(ly.mid, y, 'stop'));
			if (spec.onchange && spec.change && spec.change[l.id])
				g.appendChild(actPill(ly.right, y, spec.change[l.id], function() { spec.onchange(l.id); }));
		}
		else {
			g.appendChild(el('path', { 'class': 'lane-line' + ((l.op === 'unknown' || l.op === 'unset' || l.op === 'blocked') ? ' unknown' : ''), 'd': 'M' + x0 + ',' + y + ' L' + x2 + ',' + y }));
			/* the live traffic: dots running along the lane, ↓ to the router above the centre line, ↑ to the operator
			 * below it; off until setFlow() is given a rate — the page feeds it from its live poller */
			if (l.dir !== 'up')
				g.appendChild(el('path', { 'class': 'lane-flow dn', 'data-lane': l.id, 'd': 'M' + x0 + ',' + (y - 1.5) + ' L' + x2 + ',' + (y - 1.5) }));
			if (l.dir === 'both')
				g.appendChild(el('path', { 'class': 'lane-flow up', 'data-lane': l.id, 'd': 'M' + x2 + ',' + (y + 1.5) + ' L' + x0 + ',' + (y + 1.5) }));
			g.appendChild(el('circle', { 'class': 'lane-stop', 'cx': x0, 'cy': y, 'r': 6 }));
			g.appendChild(el('circle', { 'class': 'lane-stop', 'cx': x2, 'cy': y, 'r': 6 }));
			if (l.dir === 'down')
				g.appendChild(el('path', { 'class': 'lane-arrow', 'd': 'M' + (x2 - 22) + ',' + (y - 6) + ' L' + (x2 - 12) + ',' + y + ' L' + (x2 - 22) + ',' + (y + 6) }));
			else if (l.dir === 'up')
				g.appendChild(el('path', { 'class': 'lane-arrow', 'd': 'M' + (x0 + 22) + ',' + (y - 6) + ' L' + (x0 + 12) + ',' + y + ' L' + (x0 + 22) + ',' + (y + 6) }));
			if (ly.qq) {
				/* a QinQ lane: the frames at both ends, the module's two steps in the middle */
				g.appendChild(framePill(ly.left));
				g.appendChild((spec.onchange && spec.change && spec.change[l.id])
					? actOn(framePill(ly.right, 'act'), ly.right.x + ly.right.w / 2 + 16, ly.right.y, spec.change[l.id], function() { spec.onchange(l.id); })
					: framePill(ly.right));
				g.appendChild(qqPill(ly.mid, y));
			}
			else {
				g.appendChild(pill(ly.left, y, 'side'));
				g.appendChild((spec.onchange && spec.change && spec.change[l.id]) ? actPill(ly.right, y, spec.change[l.id], function() { spec.onchange(l.id); })
					: pill(ly.right, y, 'side'));
				g.appendChild(pill(ly.mid, y, 'op'));
			}
		}
		ly.caps.forEach(function(c) {
			if (c.lines.length || c.rate)
				g.appendChild(el('text', { 'class': 'cap' + (c.hl ? ' hl' : ''), 'x': c.x.toFixed(1), 'y': ly.capY, 'text-anchor': 'middle',
					'data-lane-rate': c.rate ? l.id : null, 'data-w': c.rate ? ly.third.toFixed(0) : null, 'data-n': c.rate ? String(ly.rateLines) : null },
					capLines(c.x, c.lines)));
		});
		ly.text.forEach(function(t, i) {
			g.appendChild(el('text', { 'class': 'sent', 'x': LANE.EDGE + LANE.INDENT, 'y': ly.textY + i * LANE.LINE }, [ t ]));
		});
		svg.appendChild(g);
	});
	if (L.emptyY != null) {
		const ly = L.emptyY + L.emptyText.length * LANE.LINE + 6;
		svg.appendChild(el('path', { 'class': 'lane-line empty', 'd': 'M' + L.xs[0] + ',' + ly + ' L' + L.xs[2] + ',' + ly }));
		L.emptyText.forEach(function(t, i) {
			svg.appendChild(el('text', { 'class': 's sent', 'x': L.width / 2, 'y': L.emptyY + i * LANE.LINE, 'text-anchor': 'middle' }, [ t ]));
		});
	}
	return svg;
}

/* a caption's lines as tspans under its x (the first on the text's own y, each next LANE.CAPLINE lower) */
function capLines(x, lines) {
	return lines.map(function(t, i) { return el('tspan', { 'x': x.toFixed(1), 'dy': i ? LANE.CAPLINE : 0 }, [ t ]); });
}

/* the live traffic on the lanes drawn inside <root>: rates = { <lane id>: { down, up } } (kbit/s, null = not counted),
 * fmt(down, up) -> the caption under the router's third (or null). A lane with a rate > 0 in a direction runs its dots that way, faster
 * as the rate grows (one dot gap per 2 s at 1 kbit/s down to 0.25 s at 100 Mbit/s and more); 0 or null stops them. The animation is CSS:
 * no timer, and none at all under prefers-reduced-motion */
function laneFlow(root, rates, fmt) {
	if (!root || !root.querySelectorAll)
		return;
	const dur = function(k) { return (2 - 1.75 * Math.min(1, Math.log10(1 + k) / 5)).toFixed(2) + 's'; };
	Object.keys(rates || {}).forEach(function(id) {
		const r = rates[id] || {}, sel = String(id).replace(/["\\]/g, '');
		[ [ 'dn', r.down ], [ 'up', r.up ] ].forEach(function(d) {
			root.querySelectorAll('.lane-flow.' + d[0] + '[data-lane="' + sel + '"]').forEach(function(p) {
				const on = typeof d[1] === 'number' && d[1] > 0;
				p.classList.toggle('on', on);
				if (on)
					p.style.setProperty('--fd', dur(d[1]));
			});
		});
		const t = fmt ? fmt(r.down, r.up) : null;
		root.querySelectorAll('.cap[data-lane-rate="' + sel + '"]').forEach(function(c) {
			/* wrapped into the lines its lane keeps for it (data-n); the last cut with "…" only past them */
			const w = +c.getAttribute('data-w') || 120, n = Math.max(1, +c.getAttribute('data-n') || 1);
			let ls = t ? wrap(t, w, LANE.CAP) : [];
			if (ls.length > n)
				ls = ls.slice(0, n - 1).concat([ fit(ls.slice(n - 1).join(' '), w, LANE.CAP) ]);
			while (c.firstChild)
				c.removeChild(c.firstChild);
			capLines(+c.getAttribute('x') || 0, ls).forEach(function(s) { c.appendChild(s); });
		});
	});
}

/* ---------------------------------------------------------------- drawing: flash map */
function renderFlash(spec, width) {
	injectStyle();
	const L = flashLayout(spec, width);
	const id = 'gsvg' + (++uid);
	const act = typeof spec.onpart === 'function';
	const svg = el('svg', {
		'class': 'gsvg gsvg-flash', 'xmlns': NS, 'role': act ? 'group' : 'img', 'width': L.width, 'height': L.height,
		'viewBox': '0 0 ' + L.width + ' ' + L.height, 'aria-labelledby': id + 't ' + id + 'd'
	}, [
		el('title', { 'id': id + 't' }, [ spec.title || '' ]),
		el('desc', { 'id': id + 'd' }, [ spec.desc || '' ])
	]);
	(spec.parts || []).forEach(function(p) {
		const b = L.boxes[p.id];
		const g = el('g', { 'class': 'node part' + (p.status ? ' st-' + p.status : '') + (act ? ' act' : '') + (act && spec.selected === p.id ? ' sel' : ''),
			'tabindex': '0', 'role': act ? 'button' : 'group', 'aria-pressed': (act && p.toggle) ? String(spec.selected === p.id) : null,
			'aria-label': [ p.label, p.sub, p.tip ].filter(function(x) { return x; }).join(', ') }, [
			el('title', {}, [ [ p.label, p.sub, p.tip ].filter(function(x) { return x; }).join('\n') ]),
			el('rect', { 'class': 'box', 'x': b.x.toFixed(1), 'y': b.y, 'width': Math.max(1, b.w - 2).toFixed(1), 'height': b.h, 'rx': 6 })
		]);
		(spec.windows || []).forEach(function(wd, i) {
			if (wd.part !== p.id || !wd.kernel) return;
			const w = L.windows.filter(function(x) { return x.full === wd; })[0];
			if (w) g.appendChild(el('rect', { 'class': 'kern', 'x': w.kx1.toFixed(1), 'y': b.y + 1, 'width': Math.max(1, w.kx2 - w.kx1 - 2).toFixed(1),
				'height': b.h - 2, 'rx': 5 }));
		});
		if (p.status)
			g.appendChild(el('circle', { 'class': 'dot ' + p.status, 'cx': b.x + 9, 'cy': b.y + 11, 'r': 4.5 }));
		g.appendChild(el('text', { 'class': 't', 'x': b.x + (p.status ? 17 : 6), 'y': b.y + 16 }, [ fit(p.label, b.w - (p.status ? 21 : 10), TITLE_FONT, true) ]));
		if (p.sub)
			g.appendChild(el('text', { 'class': 's', 'x': b.x + 6, 'y': b.y + 34 }, [ fit(p.sub, b.w - 10, 12) ]));
		if (p.sub2)
			g.appendChild(el('text', { 'class': 's', 'x': b.x + 6, 'y': b.y + 50 }, [ fit(p.sub2, b.w - 10, 12) ]));
		if (act) {
			g.addEventListener('click', function() { spec.onpart(p.id); });
			g.addEventListener('keydown', function(ev) {
				if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); spec.onpart(p.id); }
			});
		}
		svg.appendChild(g);
	});
	L.windows.forEach(function(w) {
		const cls = w.cut || w.over ? 'err' : 'ok', y = w.y;
		const g = el('g', { 'class': 'win ' + cls, 'tabindex': '0', 'role': 'note', 'aria-label': [ w.full.label, w.full.tip ].filter(function(x) { return x; }).join('. ') }, [
			el('title', {}, [ [ w.full.label, w.full.tip ].filter(function(x) { return x; }).join('\n') ]),
			el('path', { 'class': 'win-br', 'd': 'M' + w.x1.toFixed(1) + ',' + (y - 6) + ' L' + w.x1.toFixed(1) + ',' + y + ' L' + w.x2.toFixed(1) + ',' + y +
				(w.over ? '' : ' L' + w.x2.toFixed(1) + ',' + (y - 6)) })
		]);
		if (w.over)
			g.appendChild(arrowHead(w.x2 + 2, y, 1, 0, 'win-ah'));
		g.appendChild(el('text', { 'class': 'lbl', 'x': w.labelX.toFixed(1), 'y': y + 16 }, [ fit(w.full.label, Math.max(40, w.labelW), 12) ]));
		svg.appendChild(g);
	});
	return svg;
}

/* a "nice" step for an axis of span <span> with about <n> ticks */
function niceStep(span, n) {
	const raw = span / Math.max(1, n), p = Math.pow(10, Math.floor(Math.log10(raw))), f = raw / p;
	return (f <= 1 ? 1 : f <= 2 ? 2 : f <= 2.5 ? 2.5 : f <= 5 ? 5 : 10) * p;
}

function renderCurves(spec, width) {
	injectStyle();
	const t = ppt.tokens();
	const W = Math.max(260, width), H = spec.height || (W < 480 ? 220 : 270);
	const narrow = W < 480, mL = narrow ? 40 : 48, mR = 12, mT = 14, mB = 30;
	const pw = W - mL - mR, ph = H - mT - mB;
	const xs = spec.x || {}, ys = spec.y || {};
	const all = [];
	(spec.series || []).forEach(function(sr) { (sr.points || []).forEach(function(p) { if (isFinite(p[1])) all.push(p[1]); }); });
	(spec.dots || []).forEach(function(d) { if (isFinite(d.y)) all.push(d.y); });
	let y0 = ys.min != null ? ys.min : Math.min.apply(null, all.concat([ 0 ])), y1 = ys.max != null ? ys.max : Math.max.apply(null, all.concat([ 1 ]));
	const yStep = niceStep(y1 - y0 || 1, narrow ? 4 : 5);
	y0 = Math.floor(y0 / yStep) * yStep;
	y1 = Math.ceil(y1 / yStep) * yStep;
	const x0 = xs.min, x1 = xs.max;
	const X = function(v) { return mL + (v - x0) / ((x1 - x0) || 1) * pw; };
	const Y = function(v) { return mT + ph - (v - y0) / ((y1 - y0) || 1) * ph; };
	const fx = xs.fmt || function(v) { return String(v); }, fy = ys.fmt || function(v) { return String(+v.toFixed(2)); };
	const id = 'gsvg' + (++uid);
	const svg = el('svg', { 'class': 'gsvg gsvg-curves', 'xmlns': NS, 'role': 'img', 'width': W, 'height': H, 'viewBox': '0 0 ' + W + ' ' + H,
		'aria-labelledby': id + 't ' + id + 'd', 'tabindex': '0' }, [
		el('title', { 'id': id + 't' }, [ spec.title || '' ]), el('desc', { 'id': id + 'd' }, [ spec.desc || '' ]) ]);
	/* grid + ticks */
	for (let v = y0; v <= y1 + yStep / 2; v += yStep) {
		svg.appendChild(el('line', { 'class': 'gr', 'x1': mL, 'x2': W - mR, 'y1': Y(v).toFixed(1), 'y2': Y(v).toFixed(1) }));
		svg.appendChild(el('text', { 'class': 'tk', 'x': mL - 6, 'y': (Y(v) + 4).toFixed(1), 'text-anchor': 'end' }, [ fy(v) ]));
	}
	const xStep = xs.step || niceStep(x1 - x0, narrow ? 4 : 7);
	for (let v = Math.ceil(x0 / xStep) * xStep; v <= x1; v += xStep) {
		svg.appendChild(el('line', { 'class': 'gr', 'x1': X(v).toFixed(1), 'x2': X(v).toFixed(1), 'y1': mT, 'y2': mT + ph }));
		svg.appendChild(el('text', { 'class': 'tk', 'x': X(v).toFixed(1), 'y': H - 10, 'text-anchor': 'middle' }, [ fx(v) ]));
	}
	svg.appendChild(el('line', { 'class': 'ax', 'x1': mL, 'x2': W - mR, 'y1': mT + ph, 'y2': mT + ph }));
	if (ys.unit)
		svg.appendChild(el('text', { 'class': 'tk', 'x': 4, 'y': mT + 2, 'dominant-baseline': 'hanging' }, [ ys.unit ]));
	/* the series */
	(spec.series || []).forEach(function(sr) {
		const pts = (sr.points || []).filter(function(p) { return p[0] >= x0 && p[0] <= x1 && isFinite(p[1]); });
		if (!pts.length) return;
		const c = t.series[(sr.colour || 0) % t.series.length];
		svg.appendChild(el('path', { 'class': 'cv' + (sr.dash ? ' dash' : ''), 'stroke': c,
			'd': pts.map(function(p, i) { return (i ? 'L' : 'M') + X(p[0]).toFixed(1) + ',' + Y(p[1]).toFixed(1); }).join('') }, [ el('title', {}, [ sr.label ]) ]));
	});
	(spec.marks || []).forEach(function(m) {
		if (!(m.x >= x0 && m.x <= x1)) return;
		svg.appendChild(el('line', { 'class': 'mk', 'x1': X(m.x).toFixed(1), 'x2': X(m.x).toFixed(1), 'y1': mT, 'y2': mT + ph }));
		svg.appendChild(el('text', { 'class': 'mkt', 'x': (X(m.x) + 4).toFixed(1), 'y': mT + 12 }, [ m.label ]));
	});
	(spec.dots || []).forEach(function(d) {
		if (!(d.x >= x0 && d.x <= x1)) return;
		svg.appendChild(el('circle', { 'class': 'pt', 'cx': X(d.x).toFixed(1), 'cy': Y(d.y).toFixed(1), 'r': 4.5, 'fill': t.series[(d.colour || 0) % t.series.length] },
			[ el('title', {}, [ d.label ]) ]));
	});
	/* the hover readout: the nearest x of the first series, every series' value there */
	const xsAll = ((spec.series || [])[0] || { points: [] }).points.map(function(p) { return p[0]; }).filter(function(v) { return v >= x0 && v <= x1; });
	if (xsAll.length) {
		const guide = el('line', { 'class': 'guide', 'y1': mT, 'y2': mT + ph, 'visibility': 'hidden' });
		const rd = el('g', { 'class': 'rd', 'visibility': 'hidden' });
		svg.appendChild(guide);
		svg.appendChild(rd);
		let at = -1;
		const show = function(i) {
			at = Math.max(0, Math.min(xsAll.length - 1, i));
			const xv = xsAll[at], gx = X(xv);
			guide.setAttribute('x1', gx.toFixed(1)); guide.setAttribute('x2', gx.toFixed(1));
			while (rd.firstChild) rd.removeChild(rd.firstChild);
			const rows = [ fx(xv) ].concat((spec.series || []).map(function(sr) {
				const p = (sr.points || []).filter(function(q) { return q[0] === xv; })[0];
				return p ? sr.label + ': ' + fy(p[1]) + (ys.unit ? ' ' + ys.unit : '') : null;
			}).filter(function(x) { return x; }));
			const bw = Math.min(pw, Math.max.apply(null, rows.map(function(r) { return textWidth(r, 12); })) + 16), bh = rows.length * 16 + 8;
			const bx = gx + 10 + bw > W - mR ? gx - 10 - bw : gx + 10;
			rd.appendChild(el('rect', { 'x': bx.toFixed(1), 'y': mT + 4, 'width': bw.toFixed(1), 'height': bh, 'rx': 6 }));
			rows.forEach(function(r, i) {
				const sr = i ? (spec.series || []).filter(function(q) { return r.indexOf(q.label + ':') === 0; })[0] : null;
				rd.appendChild(el('text', { 'x': (bx + 8).toFixed(1), 'y': mT + 20 + i * 16, 'font-weight': i ? null : 'bold',
					'fill': sr ? t.series[(sr.colour || 0) % t.series.length] : null }, [ r ]));
			});
			guide.setAttribute('visibility', 'visible'); rd.setAttribute('visibility', 'visible');
		};
		const hide = function() { guide.setAttribute('visibility', 'hidden'); rd.setAttribute('visibility', 'hidden'); };
		const nearest = function(px) {
			const v = x0 + (px - mL) / pw * (x1 - x0);
			let best = 0;
			xsAll.forEach(function(x, i) { if (Math.abs(x - v) < Math.abs(xsAll[best] - v)) best = i; });
			return best;
		};
		svg.addEventListener('pointermove', function(ev) {
			const r = svg.getBoundingClientRect();
			show(nearest((ev.clientX - r.left) * W / (r.width || W)));
		});
		svg.addEventListener('pointerleave', hide);
		svg.addEventListener('blur', hide);
		svg.addEventListener('keydown', function(ev) {
			if (ev.key !== 'ArrowLeft' && ev.key !== 'ArrowRight') return;
			ev.preventDefault();
			const stepN = Math.max(1, Math.round(xsAll.length / 40));
			show(at < 0 ? Math.floor(xsAll.length / 2) : at + (ev.key === 'ArrowRight' ? stepN : -stepN));
		});
	}
	return svg;
}

function render(spec, width) {
	if (spec && spec.kind === 'curves')
		return renderCurves(spec, width);
	if (spec && spec.kind === 'lanes')
		return renderLanes(spec, width);
	if (spec && spec.kind === 'flash')
		return renderFlash(spec, width);
	injectStyle();
	const L = layout(spec, width);
	const id = 'gsvg' + (++uid);
	const svg = el('svg', {
		'class': 'gsvg', 'xmlns': NS, 'role': 'img', 'width': L.width, 'height': L.height,
		'viewBox': '0 0 ' + L.width + ' ' + L.height, 'aria-labelledby': id + 't ' + id + 'd'
	}, [
		el('title', { 'id': id + 't' }, [ spec.title || '' ]),
		el('desc', { 'id': id + 'd' }, [ spec.desc || '' ])
	]);
	L.links.forEach(function(g) { svg.appendChild(drawLink(g, L.vertical)); });
	(spec.stages || []).forEach(function(st) {
		st.forEach(function(nd) { svg.appendChild(drawNode(nd, L.boxes[nd.id])); });
	});
	return svg;
}

/* draw <spec> into <container> at its own width, and again when that width changes (a phone turned, a side menu opened) */
function mount(container, spec) {
	let cur = spec, lastW = -1, raf = 0;
	const draw = function(force) {
		const w = Math.floor(container.getBoundingClientRect().width) || 640;
		if (!force && w === lastW)
			return;
		lastW = w;
		while (container.firstChild)
			container.removeChild(container.firstChild);
		container.appendChild(render(cur, w));
		container.dispatchEvent(new CustomEvent('gsvg:drawn', { bubbles: true }));
	};
	if (typeof ResizeObserver !== 'undefined')
		new ResizeObserver(function() {
			if (!raf)
				raf = window.requestAnimationFrame(function() { raf = 0; draw(false); });
		}).observe(container);
	else
		ppt.on(window, 'resize', function() { draw(false); }, { node: container });
	draw(true);
	return {
		update: function(s) { cur = s; draw(true); },
		svg: function() { return container.querySelector('svg'); }
	};
}

const SK_FAST = { ds: [ 4.8, 0.7 ], us: [ 4.2, 0.55 ], data: [ 2.6, 0.4 ] };
let skStyled = false, skUid = 0;

function skStyle() {
	if (skStyled || typeof document === 'undefined')
		return;
	skStyled = true;
	const css = [
		'.sk { position:relative; width:100%; min-width:0; box-sizing:border-box; color:var(--sk-fg) }',
		'.sk svg { display:block; width:100%; height:auto; overflow:visible; font-family:inherit }',
		'.sk.sk-small { max-width:340px }',
		'.sk text { fill:var(--sk-fg); font-size:13px }',
		'.sk .sk-t { font-weight:650; font-size:14px }',
		'.sk .sk-v { fill:var(--sk-fg2); font-variant-numeric:tabular-nums }',
		'.sk .sk-v.sk-big { font-size:15px; font-weight:600; fill:var(--sk-fg) }',
		'.sk .sk-lbl { font-size:11px; fill:var(--sk-muted) }',
		'.sk .sk-eng { font-size:11px; fill:var(--sk-muted); letter-spacing:.08em }',
		'.sk .sk-halo { paint-order:stroke; stroke:var(--sk-bg); stroke-width:4px; stroke-linejoin:round }',
		'.sk .sk-shell { stroke:var(--sk-border); stroke-width:1.4 }',
		'.sk .sk-shell-hi { fill:none; stroke:var(--sk-hi); stroke-width:1.5 }',
		'.sk .sk-pcb { fill:var(--sk-pcb); stroke:var(--sk-pcb-edge); stroke-width:1 }',
		'.sk .sk-soc { fill:var(--sk-soc); stroke:var(--sk-soc-edge); stroke-width:1.3; stroke-dasharray:6 4 }',
		'.sk .sk-box { fill:var(--sk-box); stroke:var(--sk-box-edge); stroke-width:1.2 }',
		'.sk .sk-sub { fill:var(--sk-sub); stroke:var(--sk-box-edge); stroke-width:1 }',
		'.sk .sk-pin { fill:var(--sk-pin) }',
		'.sk .sk-blk { cursor:pointer } .sk .sk-blk:focus { outline:none }',
		'.sk .sk-blk:hover .sk-box, .sk .sk-blk:focus .sk-box, .sk .sk-blk:hover .sk-hit, .sk .sk-blk:focus .sk-hit { stroke:var(--sk-primary); stroke-width:2.2 }',
		'.sk .sk-hit { fill:transparent; stroke:transparent; stroke-width:2 }',
		'.sk .sk-ring { fill:none; stroke-width:2.4 } .sk .sk-dot { stroke:none }',
		'.sk .sk-h-ok .sk-ring { stroke:var(--sk-ok) } .sk .sk-h-ok .sk-dot { fill:var(--sk-ok) }',
		'.sk .sk-h-warn .sk-ring { stroke:var(--sk-warn) } .sk .sk-h-warn .sk-dot { fill:var(--sk-warn) }',
		'.sk .sk-h-err .sk-ring { stroke:var(--sk-err) } .sk .sk-h-err .sk-dot { fill:var(--sk-err) }',
		'.sk .sk-h-unknown .sk-ring { stroke:var(--sk-faint); stroke-dasharray:2 2.6 } .sk .sk-h-unknown .sk-dot { fill:none }',
		'.sk .sk-h-none { display:none }',
		'.sk .sk-jacket { fill:none; stroke:var(--sk-jacket); stroke-width:7; stroke-linecap:round }',
		'.sk .sk-core { fill:none; stroke:var(--sk-ds); stroke-width:2; stroke-linecap:round; opacity:calc(var(--sk-ds-glow, .5) * .55) }',
		'.sk .sk-conn { fill:var(--sk-conn); stroke:var(--sk-conn-edge); stroke-width:1.2 }',
		'.sk .sk-ferrule { fill:var(--sk-sub); stroke:var(--sk-box-edge); stroke-width:1 }',
		'.sk .sk-filter { stroke:var(--sk-filter); stroke-width:3; stroke-linecap:round }',
		'.sk .sk-can { fill:var(--sk-can); stroke:var(--sk-box-edge); stroke-width:1.1 }',
		'.sk .sk-gold { fill:var(--sk-gold); stroke:var(--sk-gold-edge); stroke-width:.8 }',
		'.sk .sk-rail { fill:none; stroke:var(--sk-rail); stroke-width:1.4 }',
		'.sk .sk-bus { fill:none; stroke:var(--sk-rail); stroke-width:1.2; stroke-dasharray:3 4 }',
		'.sk .sk-sa { opacity:.42 } .sk .sk-sa.ds { fill:var(--sk-ds) } .sk .sk-sa.us { fill:var(--sk-us-cur) }',
		/* the light */
		'.sk .sk-p { fill:var(--sk-ds); opacity:0; will-change:transform, opacity; ' +
			'animation:sk-ds 3s linear infinite; animation-delay:calc(3s * var(--k) * -1) }',
		'.sk .sk-lane-ds { opacity:var(--sk-ds-glow, .6) }',
		'.sk .sk-p .sk-halo-c { fill-opacity:.28 }',
		'.sk .sk-q { fill:var(--sk-us-cur); opacity:0; will-change:transform, opacity; ' +
			'animation:sk-mv 3s linear infinite; animation-delay:calc(3s * var(--k) * -1) }',
		'.sk .sk-q .sk-halo-c { fill-opacity:.3 }',
		'.sk .sk-d { opacity:0; will-change:transform, opacity; animation:sk-mv 2s linear infinite; ' +
			'animation-delay:calc(2s * var(--k) * -1) }',
		'.sk .sk-d.ds { fill:var(--sk-ds) }',
		'.sk .sk-d.us { fill:var(--sk-us) }',
		'.sk .sk-pdglow { opacity:var(--sk-ds-glow, .6); transform-box:fill-box; transform-origin:center; ' +
			'animation:sk-breathe 1.5s ease-in-out infinite alternate }',
		'.sk .sk-ldglow { transform-box:fill-box; transform-origin:center; ' +
			'animation:sk-flick .5s ease-in-out infinite alternate }',
		'.sk .sk-pd { fill:var(--sk-can); stroke:var(--sk-ds); stroke-width:1.6 }',
		'.sk .sk-ld { fill:var(--sk-can); stroke:var(--sk-us-cur); stroke-width:1.6 }',
		'.sk .sk-nm-ds { fill:var(--sk-ds-ink); font-weight:600 } .sk .sk-nm-us { fill:var(--sk-us-ink); font-weight:600 }',
		'@keyframes sk-ds { 0% { transform:translate(var(--x0), var(--y0)); opacity:0 } 7% { opacity:1 } ' +
			'74% { transform:translate(var(--x1), var(--y1)) } 90% { opacity:1 } 100% { transform:translate(var(--x2), var(--y2)); opacity:0 } }',
		'@keyframes sk-mv { 0% { transform:translate(var(--x0), var(--y0)); opacity:0 } 8% { opacity:1 } 88% { opacity:1 } ' +
			'100% { transform:translate(var(--x1), var(--y1)); opacity:0 } }',
		'@keyframes sk-breathe { from { transform:scale(.8) } to { transform:scale(1.15) } }',
		'@keyframes sk-flick { from { opacity:.3 } to { opacity:.95 } }',
		/* states */
		/* hidden AND stopped: Chrome keeps the CSS animations of an SVG element under a display:none <g> running */
		'.sk.sk-nolight .sk-lane-ds, .sk.sk-nolight .sk-pdglow, .sk.sk-nolight .sk-core, .sk.sk-nolight .sk-sa.ds { display:none }',
		'.sk.sk-nolight .sk-p, .sk.sk-nolight .sk-pdglow, .sk.sk-laseroff .sk-q, .sk.sk-laseroff .sk-ldglow, ' +
			'.sk.sk-dd-idle .sk-d.ds, .sk.sk-du-idle .sk-d.us { animation:none }',
		'.sk.sk-laseroff .sk-lane-us, .sk.sk-laseroff .sk-ldglow, .sk.sk-laseroff .sk-sa.us { display:none }',
		'.sk.sk-laseroff .sk-ld { stroke:var(--sk-faint) }',
		'.sk.sk-dd-idle .sk-d.ds, .sk.sk-du-idle .sk-d.us { display:none }',
		'.sk.sk-dd-idle .sk-sa.dd, .sk.sk-du-idle .sk-sa.du { opacity:.25 }',
		'.sk.sk-paused .sk-p, .sk.sk-paused .sk-q, .sk.sk-paused .sk-d, .sk.sk-paused .sk-pdglow, .sk.sk-paused .sk-ldglow { animation-play-state:paused }',
		'@media (prefers-reduced-motion: reduce) {' +
			' .sk .sk-p, .sk .sk-q, .sk .sk-d { animation:none; display:none }' +
			' .sk .sk-pdglow, .sk .sk-ldglow { animation:none }' +
			' .sk .sk-sa { opacity:.95 } .sk.sk-dd-idle .sk-sa.dd, .sk.sk-du-idle .sk-sa.du { opacity:.3 } }',
		/* legend + card */
		'.sk-leg { display:flex; flex-wrap:wrap; align-items:center; gap:.3em 1.1em; font-size:12.5px; margin:.35em 0 0; color:var(--sk-muted) }',
		'.sk-leg span { display:inline-flex; align-items:center; gap:.4em; white-space:nowrap }',
		'.sk-sw { width:18px; height:6px; border-radius:3px; flex:none }',
		'.sk-tip { position:absolute; z-index:6; pointer-events:none; min-width:12em; max-width:min(22em, calc(100% - 8px)); box-sizing:border-box; ' +
			'padding:.55em .75em .6em; border-radius:10px; font-size:12.5px; line-height:1.45; background:var(--sk-bg); color:var(--sk-fg); ' +
			'border:1px solid var(--sk-border); box-shadow:0 8px 24px var(--sk-shadow) }',
		'.sk-tip[hidden] { display:none } .sk-tip b { display:block; font-weight:650; margin:0 0 .2em }',
		'.sk-tip table { border-collapse:collapse; width:100% } .sk-tip td { padding:.08em 0; vertical-align:top }',
		'.sk-tip td + td { text-align:right; padding-left:1em; font-variant-numeric:tabular-nums; white-space:nowrap }',
		'.sk-tip p { margin:.35em 0 0; color:var(--sk-muted) }'
	].join('\n');
	const st = document.createElement('style');
	st.setAttribute('type', 'text/css');
	st.setAttribute('data-gsvg', 'stick');
	st.appendChild(document.createTextNode(css));
	document.querySelector('head').appendChild(st);
}

/* the CSS durations of each moving group (seconds: the trip at playback rate 1 — the CSS above) and its members */
const SK_BASE = { ds: 3, us: 3, dd: 2, du: 2 };
const SK_GROUPS = [ [ '.sk-p, .sk-pdglow', 'ds' ], [ '.sk-q, .sk-ldglow', 'us' ], [ '.sk-d.ds', 'dd' ], [ '.sk-d.us', 'du' ] ];

/* each group's speed as a playback rate: the trip duration `dur[g]` is SK_BASE[g] / rate. updatePlaybackRate keeps the
 * animation's current position, so the particles never jump; a CSS animation (re)created by a class change starts at rate 1,
 * which is why update() applies this after its class toggles. No Web Animations API (old browsers): the base speed. */
function skRates(node, dur) {
	if (typeof Element === 'undefined' || typeof Element.prototype.getAnimations !== 'function')
		return;
	SK_GROUPS.forEach(function(g) {
		const d = dur[g[1]];
		if (!(d > 0))
			return;
		const r = SK_BASE[g[1]] / d;
		node.querySelectorAll(g[0]).forEach(function(el) {
			el.getAnimations().forEach(function(a) {
				if (Math.abs(a.playbackRate - r) > 1e-6)
					a.updatePlaybackRate(r);
			});
		});
	});
}

/* seconds per trip for a rate in bit/s: log scale from 1 kbit/s (slow) to 1 Gbit/s (fast) */
function skDur(kbps, span) {
	const f = (typeof kbps === 'number' && kbps > 0) ? Math.max(0, Math.min(1, Math.log10(kbps) / 6)) : 0;
	return +(span[0] - (span[0] - span[1]) * f).toFixed(3);
}

/* the brightness of the downstream light for an RX power in nW: −28 dBm → 0.25, −8 dBm → 1 (unknown: 0.55) */
function skGlow(nw) {
	if (typeof nw !== 'number' || !isFinite(nw))
		return 0.55;
	if (nw <= 0)
		return 0;
	const d = 10 * Math.log10(nw / 1e6);
	return +Math.max(0.25, Math.min(1, 0.25 + (d + 28) / 20 * 0.75)).toFixed(3);
}

function skWorst(levels) {
	const L = levels.filter(function(l) { return l; });
	if (!L.length) return null;
	if (L.indexOf('err') >= 0) return 'err';
	if (L.indexOf('warn') >= 0) return 'warn';
	if (L.indexOf('ok') >= 0) return 'ok';
	return 'unknown';
}

/* the edge connector's EEPROM line follows stick_id's verdict (gpon.stickEeprom): emulated only when stick_id says so */
function skEeprom(v) {
	return (v === 'emulated') ? _('emulated by the EEPROM engine (thread context 2)')
		: (v === 'chip') ? _('A physical EEPROM chip answers the router.')
		: (v === 'undecided') ? _('Not decided yet: it listens and decides on the router\'s first read.')
		: (v === 'not_measured') ? _('Not measured since boot.')
		: '—';
}

/* the model of every block for a set of values: { name: { title, sub?, lines: [text], narrow?: [text], health, tip: [[label, value]],
 * note? } } — `sub` is a second, muted name ("PON MAC"), drawn on its own line where the block is tall enough; `narrow` replaces
 * `lines` in the tall layout's narrow column */
function skModel(v, x) {
	const F = function(id) { return ppm.format(id, v[id]); };
	const H = function(id) { return ppm.health(id, v[id]); };
	const n = function(id) { return (typeof v[id] === 'number' && isFinite(v[id])) ? v[id] : null; };
	const st = n('pon.state');
	const rows = function(ids) { return ids.map(function(id) { return [ ppm.get(id).label, F(id) ]; }); };
	const laserOn = n('optic.tx_on') !== null ? n('optic.tx_on') === 1 : (st !== null ? (st !== 0 && st !== 1 && st !== 7) : null);
	const linkUp = n('uni.link') !== null ? n('uni.link') >= 2 : null;
	return {
		fibre: { title: _('Fibre'), lines: [ n('optic.rx_nw') === 0 ? _('No light') : F('optic.rx_nw') ], health: H('optic.rx_nw'),
			tip: [ [ _('Receive power'), n('optic.rx_nw') === 0 ? _('No light') : F('optic.rx_nw') ], [ ppm.get('pon.los').label, F('pon.los') ], [ ppm.get('pon.lol').label, F('pon.lol') ] ],
			note: _('Light arrives at 1490 nm and leaves at 1310 nm, on the same fibre.') },
		bosa: { title: 'BOSA', sub: _('optics'), lines: [ laserOn === false ? _('Laser off') : _('Laser %s').format(F('optic.tx_nw')) ],
			health: skWorst([ laserOn ? H('optic.tx_nw') : null, H('optic.laser_c100') ]),
			tip: rows([ 'optic.tx_nw', 'optic.bias_ua', 'optic.mod_ua', 'optic.laser_c100' ]),
			note: _('The laser and the photodiode share one small can at the end of the fibre.') },
		gtc: { title: 'GTC', sub: _('PON MAC'), lines: [ ppm.stateShort(st) + ' · ' + ppm.stateWord(st) ], health: H('pon.state'),
			tip: [ [ ppm.get('pon.state').label, ppm.stateLabel(st) ], [ ppm.get('pon.prev_state').label, F('pon.prev_state') ],
				[ ppm.get('gtc.fec_corr_ps').label, F('gtc.fec_corr_ps') ], [ ppm.get('gtc.bip_ps').label, F('gtc.bip_ps') ] ] },
		gpe: { title: 'GPE', sub: _('packet engine'), lines: [ '↓ ' + F('uni.tx_kbps'), '↑ ' + F('uni.rx_kbps') ], health: H('gtc.drop_ps'),
			tip: rows([ 'uni.tx_pps', 'uni.rx_pps', 'gtc.drop_ps' ]) },
		sgmii: { title: 'SGMII', sub: _('host lane'), lines: [ F('uni.link') ], health: H('uni.link'), tip: rows([ 'uni.link', 'uni.duplex' ]) },
		edge: { title: _('Edge connector'), lines: [ F('optic.vcc_mv') ], health: H('optic.vcc_mv'),
			tip: [ [ ppm.get('optic.vcc_mv').label, F('optic.vcc_mv') ], [ _('Module EEPROM'), skEeprom(x && x.eeprom) ] ] },
		router: { title: _('The router'), lines: [ linkUp === null ? '—' : (linkUp ? _('connected') : _('no link')) ], health: null,
			tip: rows([ 'uni.link', 'uni.tx_kbps', 'uni.rx_kbps' ]) },
		cpu: { title: 'CPU', sub: 'MIPS 34Kc', lines: [ F('cpu.util_pm') ], health: skWorst([ H('cpu.util_pm'), H('soc.die_c100') ]),
			tip: rows([ 'cpu.load1_x100', 'cpu.ctxt_hz', 'cpu.irq_hz', 'soc.die_c100' ]) },
		ram: { title: 'RAM', sub: '64 MB', lines: [ _('%s available').format(F('mem.avail_kb')) ], narrow: [ F('mem.avail_kb'), _('available') ],
			health: H('mem.avail_kb'), tip: rows([ 'mem.avail_kb', 'mem.free_kb', 'mem.cached_kb', 'mem.shmem_kb' ]) },
		flash: { title: _('Flash'), sub: '16 MB', lines: [ 'SPI NOR' ], health: null,
			tip: [ [ _('Chip'), (x && x.flash) || '—' ], [ _('Holds'), _('U-Boot, its settings, one or two image slots') ] ] },
		_laserOn: laserOn,
		_light: !(n('pon.los') === 1 || n('optic.rx_nw') === 0),
		_alarm: !!v.alarm || H('optic.laser_c100') === 'err' || H('soc.die_c100') === 'err'
	};
}

function stick(o) {
	o = o || {};
	skStyle();
	const id = 'sk' + (++skUid);
	const node = E('div', { 'class': 'sk' + (o.small ? ' sk-small' : ''), 'data-stick': o.small ? 'small' : 'big' });
	const tipEl = E('div', { 'class': 'sk-tip', 'role': 'tooltip', 'id': id + '-tip', 'hidden': 'hidden' });
	let values = {}, kind = null, refs = null, tipFor = null, ro = null, stopWatch = null, raf = 0, rateKey = null;
	let mdl = String(o.model || '');
	let eepV = o.eeprom || null;               /* stick_id's EEPROM verdict (gpon.stickEeprom), null = unknown */
	let flashLbl = String(o.flash || '');           /* the flash part the kernel probed (gpon.flashPart), never a name from memory */
	const engrave = function() { return (mdl !== '' ? mdl.toUpperCase() + ' · ' : '') + 'GPON SFP'; };
	const shortName = function() { const w = mdl.split(/\s+/); return w.length > 1 ? w.slice(1).join(' ') : mdl; };

	/* ---- colours: every one from the theme tokens */
	function applyTokens() {
		const t = ppt.tokens(node), a = t.alpha;
		const P = {
			fg: t.fg, fg2: t.fg2, muted: t.muted, faint: t.faint, border: t.border, bg: t.bg, primary: t.primary,
			ok: t.ok, warn: t.warn, err: t.err,
			shell1: a(t.fg, t.dark ? 0.16 : 0.09), shell2: a(t.fg, t.dark ? 0.07 : 0.035), hi: t.dark ? a(t.fg, 0.16) : a(t.bg, 0.95),
			pcb: a(t.ok, t.dark ? 0.10 : 0.065), 'pcb-edge': a(t.ok, t.dark ? 0.30 : 0.28), trace: a(t.ok, t.dark ? 0.28 : 0.22),
			soc: a(t.primary, 0.035), 'soc-edge': a(t.primary, 0.5),
			box: a(t.bg, 0.94), 'box-edge': a(t.fg, t.dark ? 0.32 : 0.26), sub: a(t.fg, t.dark ? 0.08 : 0.045), pin: a(t.fg, 0.35),
			jacket: a(t.fg, t.dark ? 0.30 : 0.22), conn: a(t.series[5], t.dark ? 0.45 : 0.55), 'conn-edge': t.series[5],
			filter: a(t.fg, 0.55), can: a(t.fg, t.dark ? 0.18 : 0.10), gold: a(t.series[3], 0.75), 'gold-edge': t.series[3],
			rail: a(t.fg, t.dark ? 0.24 : 0.18), shadow: a('rgb(0,0,0)', t.dark ? 0.5 : 0.16),
			ds: t.series[6], us: t.series[3], 'ds-ink': t.series[6], 'us-ink': t.series[3]
		};
		for (const k in P)
			node.style.setProperty('--sk-' + k, P[k]);
		node.style.setProperty('--sk-us-cur', node.classList.contains('sk-alarm') ? t.err : t.series[3]);
		node._skTok = t;
	}

	/* ---- drawing primitives */
	function S(tag, at, kids) {
		return el(tag, at, kids);
	}
	function px(v) { return v.toFixed(1) + 'px'; }

	/* a block: its box (or only a hit area), title (+ sub line), value lines, health ring; refs for update().
	 * opt: hitOnly · cls · rx · pad · font · tfont · lh (line step) · nlines · big (first value larger) · subLine (the sub name on its
	 *      own muted line; else "title · sub") · narrow (use the model's `narrow` lines) · noText · noRing · ringX/ringY ·
	 *      ringBottom · tx/ty (text origin) · tw/lw (title / line widths) · halo (a background halo around the text) */
	function block(svg, name, g, opt) {
		opt = opt || {};
		const grp = S('g', { 'class': 'sk-blk', 'data-block': name, 'tabindex': '0', 'role': 'button' });
		if (opt.hitOnly)
			grp.appendChild(S('rect', { 'class': 'sk-hit', 'x': g.x, 'y': g.y, 'width': g.w, 'height': g.h, 'rx': 8 }));
		else
			grp.appendChild(S('rect', { 'class': opt.cls || 'sk-box', 'x': g.x, 'y': g.y, 'width': g.w, 'height': g.h, 'rx': opt.rx || 10 }));
		const f = opt.font || 13, tf = opt.tfont || 14, pad = opt.pad || 11, lh = opt.lh || 19;
		const ringX = opt.ringX != null ? opt.ringX : g.x + g.w - pad - 6;
		const ringY = opt.ringY != null ? opt.ringY : (opt.ringBottom ? g.y + g.h - pad - 5 : g.y + pad + 6);
		const r = { g: grp, box: g, title: null, sub: null, lines: [], ring: null, w: opt.lw != null ? opt.lw : g.w - 2 * pad,
			tw: opt.tw != null ? opt.tw : g.w - 2 * pad - ((opt.noRing || opt.ringBottom) ? 0 : 18), font: f, tfont: tf, narrow: !!opt.narrow };
		const hc = opt.halo ? ' sk-halo' : '';
		if (!opt.noText) {
			const tx = opt.tx != null ? opt.tx : g.x + pad;
			let y = opt.ty != null ? opt.ty : g.y + pad + tf - 2;
			r.title = S('text', { 'class': 'sk-t' + hc, 'x': tx, 'y': y, 'style': 'font-size:' + tf + 'px' });
			grp.appendChild(r.title);
			if (opt.subLine) {
				y += lh - 2;
				r.sub = S('text', { 'class': 'sk-lbl' + hc, 'x': tx, 'y': y, 'style': 'font-size:' + (f - 1) + 'px' });
				grp.appendChild(r.sub);
			}
			for (let i = 0; i < (opt.nlines || 1); i++) {
				const big = i === 0 && opt.big;
				y += lh + (big ? 2 : 0);
				const t = S('text', { 'class': 'sk-v' + (big ? ' sk-big' : '') + hc, 'x': tx, 'y': y, 'style': 'font-size:' + (big ? f + 2 : f) + 'px' });
				r.lines.push(t);
				grp.appendChild(t);
			}
		}
		if (!opt.noRing) {
			r.ring = S('g', { 'class': 'sk-h sk-h-none' }, [ S('circle', { 'class': 'sk-ring', 'cx': ringX, 'cy': ringY, 'r': 6.5 }),
				S('circle', { 'class': 'sk-dot', 'cx': ringX, 'cy': ringY, 'r': 2.8 }) ]);
			grp.appendChild(r.ring);
		}
		grp.addEventListener('pointerenter', function() { showTip(name); });
		grp.addEventListener('pointerleave', function() { hideTip(name); });
		grp.addEventListener('focus', function() { showTip(name); });
		grp.addEventListener('blur', function() { hideTip(name); });
		grp.addEventListener('click', function() { if (o.onblock) o.onblock(name); });
		grp.addEventListener('keydown', function(ev) {
			if (ev.key === 'Enter' || ev.key === ' ') {
				ev.preventDefault();
				if (o.onblock) o.onblock(name);
			}
		});
		svg.appendChild(grp);
		refs.blocks[name] = r;
		return r;
	}

	/* chip pins along the top and bottom edge of g */
	function pins(svg, g, n) {
		const step = (g.w - 20) / (n - 1);
		for (let i = 0; i < n; i++) {
			svg.appendChild(S('rect', { 'class': 'sk-pin', 'x': (g.x + 10 + i * step - 1.5).toFixed(1), 'y': g.y - 4, 'width': 3, 'height': 4, 'rx': 0.8 }));
			svg.appendChild(S('rect', { 'class': 'sk-pin', 'x': (g.x + 10 + i * step - 1.5).toFixed(1), 'y': g.y + g.h, 'width': 3, 'height': 4, 'rx': 0.8 }));
		}
	}

	/* the moving light */
	function laneDs(svg, p0, p1, p2, n, r) {
		const lane = S('g', { 'class': 'sk-lane-ds', 'aria-hidden': 'true',
			'style': '--x0:' + px(p0[0]) + ';--y0:' + px(p0[1]) + ';--x1:' + px(p1[0]) + ';--y1:' + px(p1[1]) + ';--x2:' + px(p2[0]) + ';--y2:' + px(p2[1]) });
		for (let k = 0; k < n; k++)
			lane.appendChild(S('g', { 'class': 'sk-p', 'style': '--k:' + (k / n).toFixed(3) }, [
				S('circle', { 'class': 'sk-halo-c', 'cx': 0, 'cy': 0, 'r': r * 2.4 }), S('circle', { 'cx': 0, 'cy': 0, 'r': r }) ]));
		svg.appendChild(lane);
	}
	function laneMove(svg, cls, p0, p1, n, shape) {
		const lane = S('g', { 'class': cls, 'aria-hidden': 'true',
			'style': '--x0:' + px(p0[0]) + ';--y0:' + px(p0[1]) + ';--x1:' + px(p1[0]) + ';--y1:' + px(p1[1]) });
		for (let k = 0; k < n; k++)
			lane.appendChild(shape(k / n));
		svg.appendChild(lane);
	}
	function pulses(svg, p0, p1, n, horiz) {
		laneMove(svg, 'sk-lane-us', p0, p1, n, function(k) {
			const w = horiz ? 16 : 5, h = horiz ? 5 : 16;
			return S('g', { 'class': 'sk-q', 'style': '--k:' + k.toFixed(3) }, [
				S('rect', { 'class': 'sk-halo-c', 'x': -w / 2 - 3, 'y': -h / 2 - 3, 'width': w + 6, 'height': h + 6, 'rx': 5 }),
				S('rect', { 'x': -w / 2, 'y': -h / 2, 'width': w, 'height': h, 'rx': 2.5 }) ]);
		});
	}
	/* one data segment: ↓ dots toward the router, ↑ dots back, a rail and static arrowheads each way */
	function dataSeg(svg, a, b, off) {
		const dx = b[0] - a[0], dy = b[1] - a[1], L = Math.sqrt(dx * dx + dy * dy) || 1, ux = dx / L, uy = dy / L;
		const nx = -uy * off, ny = ux * off;
		const A1 = [ a[0] - nx, a[1] - ny ], B1 = [ b[0] - nx, b[1] - ny ], A2 = [ a[0] + nx, a[1] + ny ], B2 = [ b[0] + nx, b[1] + ny ];
		svg.appendChild(S('path', { 'class': 'sk-rail', 'd': 'M' + A1.join(',') + 'L' + B1.join(',') + 'M' + A2.join(',') + 'L' + B2.join(',') }));
		svg.appendChild(skArrow(B1[0] - ux * 1, B1[1] - uy * 1, ux, uy, 'sk-sa ds dd'));
		svg.appendChild(skArrow(A2[0] + ux * 1, A2[1] + uy * 1, -ux, -uy, 'sk-sa us du'));
		const n = Math.max(1, Math.min(3, Math.round(L / 24)));
		laneMove(svg, 'sk-lane-dd', A1, B1, n, function(k) { return S('circle', { 'class': 'sk-d ds', 'r': 2.6, 'style': '--k:' + k.toFixed(3) }); });
		laneMove(svg, 'sk-lane-du', B2, A2, n, function(k) { return S('circle', { 'class': 'sk-d us', 'r': 2.6, 'style': '--k:' + k.toFixed(3) }); });
	}

	function defs(svg) {
		svg.appendChild(S('defs', {}, [
			S('linearGradient', { 'id': id + '-shell', 'x1': 0, 'y1': 0, 'x2': 0, 'y2': 1 }, [
				S('stop', { 'offset': 0, 'style': 'stop-color:var(--sk-shell1)' }), S('stop', { 'offset': 1, 'style': 'stop-color:var(--sk-shell2)' }) ]),
			S('radialGradient', { 'id': id + '-gds' }, [
				S('stop', { 'offset': 0, 'style': 'stop-color:var(--sk-ds);stop-opacity:.95' }),
				S('stop', { 'offset': .45, 'style': 'stop-color:var(--sk-ds);stop-opacity:.45' }),
				S('stop', { 'offset': 1, 'style': 'stop-color:var(--sk-ds);stop-opacity:0' }) ]),
			S('radialGradient', { 'id': id + '-gus' }, [
				S('stop', { 'offset': 0, 'style': 'stop-color:var(--sk-us-cur);stop-opacity:.95' }),
				S('stop', { 'offset': .45, 'style': 'stop-color:var(--sk-us-cur);stop-opacity:.45' }),
				S('stop', { 'offset': 1, 'style': 'stop-color:var(--sk-us-cur);stop-opacity:0' }) ])
		]));
	}

	function glow(svg, cls, cx, cy, r) {
		const g = cls === 'sk-pdglow' ? '-gds' : '-gus';
		svg.appendChild(S('circle', { 'class': cls, 'cx': cx, 'cy': cy, 'r': r, 'fill': 'url(#' + id + g + ')', 'aria-hidden': 'true' }));
	}

	/* -> the drawing's root <g> (its parentNode is the <svg>). Nothing is a direct child of the <svg> but <defs> and this <g>:
	 * footstrap's `#view div[style]>svg>text[style] { fill:… !important }` would otherwise repaint our labels in its text colour. */
	function svgRoot(W, H) {
		const s = S('svg', { 'class': 'gsvg-stick', 'xmlns': NS, 'viewBox': '0 0 ' + W + ' ' + H, 'role': 'group',
			'aria-label': o.title || _('The module, cut open: live light and data through each part') });
		defs(s);
		const g = S('g', { 'class': 'sk-root' });
		s.appendChild(g);
		return g;
	}

	/* two-line label ("photodiode" / "1490 nm ↓") */
	function label2(svg, x, y, cls, l1, l2, font, anchor, w) {
		svg.appendChild(S('text', { 'class': 'sk-lbl ' + cls, 'x': x, 'y': y, 'text-anchor': anchor || null, 'style': 'font-size:' + font + 'px' },
			[ fit(l1, w, font) ]));
		svg.appendChild(S('text', { 'class': 'sk-lbl ' + cls, 'x': x, 'y': y + font + 2, 'text-anchor': anchor || null, 'style': 'font-size:' + font + 'px' },
			[ l2 ]));
	}

	/* ---- WIDE: 1130 × 400, the data path left to right at y = 300 */
	function buildWide() {
		const W = 1130, H = 400, FY = 300, svg = svgRoot(W, H);
		/* fibre + connector (outside the shell) */
		svg.appendChild(S('path', { 'class': 'sk-jacket', 'd': 'M-6,' + FY + 'L78,' + FY }));
		svg.appendChild(S('path', { 'class': 'sk-core', 'd': 'M-6,' + FY + 'L300,' + FY }));
		svg.appendChild(S('rect', { 'class': 'sk-conn', 'x': 70, 'y': FY - 19, 'width': 66, 'height': 38, 'rx': 6 }));
		svg.appendChild(S('rect', { 'class': 'sk-ferrule', 'x': 128, 'y': FY - 6, 'width': 30, 'height': 12, 'rx': 3 }));
		block(svg, 'fibre', { x: 0, y: FY - 92, w: 138, h: 128 }, { hitOnly: true, tx: 4, ty: FY - 66, big: true, halo: true, lh: 21,
			ringX: 126, ringY: FY - 72, tw: 106, lw: 128 });
		/* shell + cut-away */
		svg.appendChild(S('rect', { 'class': 'sk-shell', 'x': 140, 'y': 22, 'width': 822, 'height': 364, 'rx': 22, 'fill': 'url(#' + id + '-shell)' }));
		svg.appendChild(S('path', { 'class': 'sk-shell-hi', 'd': 'M164,24.5L938,24.5' }));
		svg.appendChild(S('rect', { 'class': 'sk-pcb', 'x': 156, 'y': 40, 'width': 792, 'height': 330, 'rx': 14 }));
		svg.appendChild(S('text', { 'class': 'sk-eng sk-model', 'x': 944, 'y': 383, 'text-anchor': 'end' }, [ engrave() ]));
		/* RAM + flash (outside the SoC) */
		const ram = { x: 172, y: 70, w: 178, h: 58 }, fl = { x: 172, y: 142, w: 178, h: 58 };
		pins(svg, ram, 9);
		pins(svg, fl, 9);
		block(svg, 'ram', ram, { rx: 6, pad: 10, font: 12.5, tfont: 13.5, lh: 20 });
		block(svg, 'flash', fl, { rx: 6, pad: 10, font: 12.5, tfont: 13.5, lh: 20 });
		/* the SoC: CPU above the data path */
		svg.appendChild(S('rect', { 'class': 'sk-soc', 'x': 380, 'y': 54, 'width': 528, 'height': 308, 'rx': 14 }));
		svg.appendChild(S('text', { 'class': 'sk-lbl sk-halo', 'x': 394, 'y': 58 }, [ 'Lantiq FALC ON SoC' ]));
		svg.appendChild(S('path', { 'class': 'sk-bus', 'd': 'M462,196V250M659,196V250M841,196V250M350,99H394M350,171H394' }));
		const cpu = block(svg, 'cpu', { x: 394, y: 70, w: 500, h: 126 }, { big: true, lw: 300 });
		svg.appendChild(S('rect', { 'class': 'sk-sub', 'x': 406, 'y': 128, 'width': 232, 'height': 56, 'rx': 7 }));
		svg.appendChild(S('rect', { 'class': 'sk-sub', 'x': 650, 'y': 128, 'width': 232, 'height': 56, 'rx': 7 }));
		[ S('text', { 'class': 'sk-t', 'x': 418, 'y': 150, 'style': 'font-size:13px' }, [ fit(_('VPE0 · Linux CPU0'), 208, 13, true) ]),
			S('text', { 'class': 'sk-v', 'x': 418, 'y': 172, 'style': 'font-size:12.5px' }, [ fit(_('the GPON drivers'), 208, 12.5) ]),
			S('text', { 'class': 'sk-t', 'x': 662, 'y': 150, 'style': 'font-size:13px' }, [ fit(_('VPE1 · Linux CPU1'), 208, 13, true) ]),
			S('text', { 'class': 'sk-v', 'x': 662, 'y': 172, 'style': 'font-size:12.5px' }, [ fit(_('+ the SFP EEPROM engine'), 208, 12.5) ])
		].forEach(function(t) { cpu.g.appendChild(t); });
		/* BOSA: the fibre ends at a WDM filter; downstream turns into the photodiode, the laser shines back up the fibre */
		block(svg, 'bosa', { x: 172, y: 214, w: 180, h: 150 }, { font: 12.5, lh: 20 });
		svg.appendChild(S('path', { 'class': 'sk-core', 'd': 'M172,' + FY + 'L300,' + FY }));
		svg.appendChild(S('path', { 'class': 'sk-filter', 'd': 'M206,' + (FY - 14) + 'L226,' + (FY + 14) }));
		svg.appendChild(S('rect', { 'class': 'sk-can', 'x': 300, 'y': FY - 14, 'width': 40, 'height': 28, 'rx': 6 }));
		svg.appendChild(S('circle', { 'class': 'sk-ld', 'cx': 300, 'cy': FY, 'r': 5 }));
		glow(svg, 'sk-ldglow', 296, FY, 19);
		svg.appendChild(S('rect', { 'class': 'sk-can', 'x': 202, 'y': FY + 30, 'width': 28, 'height': 24, 'rx': 5 }));
		svg.appendChild(S('circle', { 'class': 'sk-pd', 'cx': 216, 'cy': FY + 30, 'r': 5 }));
		glow(svg, 'sk-pdglow', 216, FY + 30, 16);
		label2(svg, 340, FY - 36, 'sk-nm-us', _('laser'), '1310 nm ↑', 11, 'end', 90);
		label2(svg, 240, FY + 38, 'sk-nm-ds', _('photodiode'), '1490 nm ↓', 11, null, 104);
		/* the light */
		/* the two directions share the fibre; drawn 3 px apart so each stays readable */
		laneDs(svg, [ -4, FY - 3 ], [ 216, FY - 3 ], [ 216, FY + 28 ], 8, 3.4);
		pulses(svg, [ 292, FY + 3 ], [ -8, FY + 3 ], 5, true);
		svg.appendChild(skArrow(60, FY - 12, 1, 0, 'sk-sa ds'));
		svg.appendChild(skArrow(16, FY + 12, -1, 0, 'sk-sa us'));
		/* the data path */
		dataSeg(svg, [ 352, FY ], [ 394, FY ], 7);
		dataSeg(svg, [ 530, FY ], [ 566, FY ], 7);
		dataSeg(svg, [ 752, FY ], [ 788, FY ], 7);
		dataSeg(svg, [ 894, FY ], [ 950, FY ], 7);
		dataSeg(svg, [ 992, FY ], [ 1016, FY ], 7);
		const d = { font: 12.5, tfont: 14, lh: 19, subLine: true };
		block(svg, 'gtc', { x: 394, y: 250, w: 136, h: 100 }, d);
		block(svg, 'gpe', { x: 566, y: 250, w: 186, h: 100 }, Object.assign({ nlines: 2 }, d));
		block(svg, 'sgmii', { x: 788, y: 250, w: 106, h: 100 }, Object.assign({ big: true }, d));
		/* the edge connector: gold fingers out of the shell's far end */
		for (let i = 0; i < 6; i++)
			svg.appendChild(S('rect', { 'class': 'sk-gold', 'x': 950, 'y': 262 + i * 13, 'width': 42, 'height': 8, 'rx': 2 }));
		block(svg, 'edge', { x: 944, y: 228, w: 54, h: 124 }, { hitOnly: true, noText: true, ringX: 971, ringY: 244 });
		svg.appendChild(S('text', { 'class': 'sk-lbl', 'x': 971, 'y': 368, 'text-anchor': 'middle' }, [ fit(_('SFP edge'), 64, 11) ]));
		block(svg, 'router', { x: 1016, y: 256, w: 112, h: 88 }, { noRing: true, tfont: 13, lh: 21 });
		return { svg: svg.parentNode, W: W, H: H };
	}

	/* ---- TALL: 360 × 650, the data path top to bottom, the control plane in a right-hand column */
	function buildTall() {
		const W = 360, H = 650, FX = 176, svg = svgRoot(W, H);
		const f = { font: 12, tfont: 13, lh: 18, pad: 9 };
		svg.appendChild(S('path', { 'class': 'sk-jacket', 'd': 'M' + FX + ',-6L' + FX + ',30' }));
		svg.appendChild(S('path', { 'class': 'sk-core', 'd': 'M' + FX + ',-6L' + FX + ',186' }));
		svg.appendChild(S('rect', { 'class': 'sk-conn', 'x': FX - 18, 'y': 16, 'width': 36, 'height': 44, 'rx': 6 }));
		block(svg, 'fibre', { x: 18, y: 0, w: 136, h: 56 }, Object.assign({}, f, { hitOnly: true, tx: 24, ty: 18, big: true, halo: true,
			ringX: 144, ringY: 13, tw: 104, lw: 124 }));
		svg.appendChild(S('rect', { 'class': 'sk-shell', 'x': 10, 'y': 56, 'width': 340, 'height': 510, 'rx': 20, 'fill': 'url(#' + id + '-shell)' }));
		svg.appendChild(S('path', { 'class': 'sk-shell-hi', 'd': 'M30,58.5L330,58.5' }));
		svg.appendChild(S('rect', { 'class': 'sk-pcb', 'x': 20, 'y': 68, 'width': 320, 'height': 488, 'rx': 12 }));
		svg.appendChild(S('text', { 'class': 'sk-eng sk-model', 'x': 0, 'y': 0, 'text-anchor': 'middle', 'style': 'font-size:9.5px',
			'transform': 'translate(347.5 312) rotate(-90)' }, [ engrave() ]));
		/* BOSA */
		block(svg, 'bosa', { x: 28, y: 76, w: 184, h: 164 }, Object.assign({}, f, { tw: 112, lw: 124 }));
		svg.appendChild(S('path', { 'class': 'sk-core', 'd': 'M' + FX + ',76L' + FX + ',186' }));
		svg.appendChild(S('path', { 'class': 'sk-filter', 'd': 'M' + (FX - 13) + ',142L' + (FX + 13) + ',162' }));
		svg.appendChild(S('rect', { 'class': 'sk-can', 'x': FX - 13, 'y': 190, 'width': 26, 'height': 38, 'rx': 6 }));
		svg.appendChild(S('circle', { 'class': 'sk-ld', 'cx': FX, 'cy': 190, 'r': 5 }));
		glow(svg, 'sk-ldglow', FX, 186, 19);
		svg.appendChild(S('rect', { 'class': 'sk-can', 'x': 104, 'y': 140, 'width': 26, 'height': 24, 'rx': 5 }));
		svg.appendChild(S('circle', { 'class': 'sk-pd', 'cx': 130, 'cy': 152, 'r': 5 }));
		glow(svg, 'sk-pdglow', 130, 152, 16);
		label2(svg, 40, 186, 'sk-nm-ds', _('photodiode'), '1490 nm ↓', 10.5, null, 110);
		label2(svg, FX - 20, 206, 'sk-nm-us', _('laser'), '1310 nm ↑', 10.5, 'end', 80);
		laneDs(svg, [ FX - 3, -4 ], [ FX - 3, 152 ], [ 132, 152 ], 7, 3.2);
		pulses(svg, [ FX + 3, 184 ], [ FX + 3, -8 ], 4, false);
		svg.appendChild(skArrow(FX - 12, 46, 0, 1, 'sk-sa ds'));
		svg.appendChild(skArrow(FX + 12, 20, 0, -1, 'sk-sa us'));
		/* RAM + flash beside the BOSA */
		const cf = Object.assign({}, f, { rx: 6, pad: 8, font: 11.5, tfont: 11.5, lh: 17, ringBottom: true });
		const ram = { x: 226, y: 84, w: 106, h: 64 }, fl = { x: 226, y: 170, w: 106, h: 64 };
		pins(svg, ram, 6);
		pins(svg, fl, 6);
		block(svg, 'ram', ram, Object.assign({ narrow: true, nlines: 2 }, cf));
		block(svg, 'flash', fl, cf);
		/* the SoC */
		svg.appendChild(S('rect', { 'class': 'sk-soc', 'x': 20, 'y': 252, 'width': 320, 'height': 268, 'rx': 12 }));
		svg.appendChild(S('text', { 'class': 'sk-lbl sk-halo', 'x': 330, 'y': 256, 'text-anchor': 'end' }, [ 'Lantiq FALC ON SoC' ]));
		dataSeg(svg, [ 120, 240 ], [ 120, 266 ], 8);
		dataSeg(svg, [ 120, 328 ], [ 120, 356 ], 8);
		dataSeg(svg, [ 120, 428 ], [ 120, 456 ], 8);
		dataSeg(svg, [ 120, 510 ], [ 120, 548 ], 8);
		dataSeg(svg, [ 120, 580 ], [ 120, 600 ], 8);
		const df = Object.assign({}, f, { tfont: 12.5 });
		block(svg, 'gtc', { x: 28, y: 266, w: 184, h: 62 }, df);
		block(svg, 'gpe', { x: 28, y: 356, w: 184, h: 72 }, Object.assign({ nlines: 2 }, df));
		block(svg, 'sgmii', { x: 28, y: 456, w: 184, h: 54 }, df);
		const cpu = block(svg, 'cpu', { x: 226, y: 266, w: 106, h: 244 }, Object.assign({}, f, { big: true, font: 12, tfont: 12.5, subLine: true }));
		svg.appendChild(S('rect', { 'class': 'sk-sub', 'x': 234, 'y': 334, 'width': 90, 'height': 78, 'rx': 7 }));
		svg.appendChild(S('rect', { 'class': 'sk-sub', 'x': 234, 'y': 420, 'width': 90, 'height': 82, 'rx': 7 }));
		const t = function(x, y, cls, text, fs) { return S('text', { 'class': cls, 'x': x, 'y': y, 'style': 'font-size:' + fs + 'px' }, text == null ? [] : [ text ]); };
		[ t(242, 354, 'sk-t', 'VPE0', 12), t(242, 372, 'sk-v', fit(_('Linux CPU0'), 76, 11.5), 11.5),
			t(242, 390, 'sk-v', fit(_('GPON drivers'), 76, 11.5), 11.5), t(242, 440, 'sk-t', 'VPE1', 12),
			t(242, 458, 'sk-v', fit(_('Linux CPU1'), 76, 11.5), 11.5), t(242, 476, 'sk-v', fit(_('+ EEPROM'), 76, 11.5), 11.5)
		].forEach(function(x) { cpu.g.appendChild(x); });
		/* the edge connector at the bottom end */
		for (let i = 0; i < 6; i++)
			svg.appendChild(S('rect', { 'class': 'sk-gold', 'x': 70 + i * 17, 'y': 548, 'width': 11, 'height': 32, 'rx': 2 }));
		block(svg, 'edge', { x: 62, y: 540, w: 116, h: 46 }, { hitOnly: true, noText: true, ringX: 192, ringY: 560 });
		svg.appendChild(S('text', { 'class': 'sk-lbl', 'x': 204, 'y': 582, 'style': 'font-size:10.5px' }, [ fit(_('SFP edge'), 60, 10.5) ]));
		block(svg, 'router', { x: 36, y: 600, w: 168, h: 48 }, Object.assign({}, f, { noRing: true, lh: 18 }));
		return { svg: svg.parentNode, W: W, H: H };
	}

	/* ---- SMALL: 300 × 116, fibre + BOSA + edge connector (the Overview card) */
	function buildSmall() {
		const W = 300, H = 116, FY = 60, svg = svgRoot(W, H);
		svg.parentNode.setAttribute('aria-label', o.title || _('Optical signals received and transmitted by the module'));
		svg.appendChild(S('path', { 'class': 'sk-jacket', 'd': 'M-6,' + FY + 'L36,' + FY }));
		svg.appendChild(S('path', { 'class': 'sk-core', 'd': 'M-6,' + FY + 'L150,' + FY }));
		svg.appendChild(S('rect', { 'class': 'sk-conn', 'x': 30, 'y': FY - 15, 'width': 34, 'height': 30, 'rx': 5 }));
		svg.appendChild(S('rect', { 'class': 'sk-shell', 'x': 60, 'y': 20, 'width': 222, 'height': 80, 'rx': 12, 'fill': 'url(#' + id + '-shell)' }));
		svg.appendChild(S('path', { 'class': 'sk-shell-hi', 'd': 'M72,22.5L270,22.5' }));
		svg.appendChild(S('rect', { 'class': 'sk-pcb', 'x': 68, 'y': 28, 'width': 128, 'height': 64, 'rx': 8 }));
		svg.appendChild(S('path', { 'class': 'sk-core', 'd': 'M60,' + FY + 'L150,' + FY }));
		svg.appendChild(S('path', { 'class': 'sk-filter', 'd': 'M94,' + (FY - 10) + 'L110,' + (FY + 10) }));
		svg.appendChild(S('rect', { 'class': 'sk-can', 'x': 150, 'y': FY - 11, 'width': 30, 'height': 22, 'rx': 5 }));
		svg.appendChild(S('circle', { 'class': 'sk-ld', 'cx': 150, 'cy': FY, 'r': 4 }));
		glow(svg, 'sk-ldglow', 147, FY, 16);
		svg.appendChild(S('rect', { 'class': 'sk-can', 'x': 91, 'y': FY + 17, 'width': 22, 'height': 14, 'rx': 4 }));
		svg.appendChild(S('circle', { 'class': 'sk-pd', 'cx': 102, 'cy': FY + 17, 'r': 4 }));
		glow(svg, 'sk-pdglow', 102, FY + 17, 13);
		svg.appendChild(S('text', { 'class': 'sk-lbl sk-nm-ds', 'x': 118, 'y': FY + 28, 'style': 'font-size:10px' }, [ '1490 nm ↓' ]));
		svg.appendChild(S('text', { 'class': 'sk-lbl sk-nm-us', 'x': 182, 'y': FY - 16, 'text-anchor': 'end', 'style': 'font-size:10px' }, [ '1310 nm ↑' ]));
		svg.appendChild(S('text', { 'class': 'sk-eng sk-model-short', 'x': 238, 'y': FY + 4, 'text-anchor': 'middle', 'style': 'font-size:10px' }, [ shortName() ]));
		for (let i = 0; i < 4; i++)
			svg.appendChild(S('rect', { 'class': 'sk-gold', 'x': 282, 'y': 38 + i * 12, 'width': 16, 'height': 7, 'rx': 1.5 }));
		laneDs(svg, [ -4, FY - 2.5 ], [ 102, FY - 2.5 ], [ 102, FY + 15 ], 6, 2.8);
		pulses(svg, [ 144, FY + 2.5 ], [ -8, FY + 2.5 ], 4, true);
		svg.appendChild(skArrow(26, FY - 11, 1, 0, 'sk-sa ds'));
		svg.appendChild(skArrow(6, FY + 11, -1, 0, 'sk-sa us'));
		return { svg: svg.parentNode, W: W, H: H };
	}

	/* ---- the tooltip card */
	function showTip(name) {
		if (!refs || !refs.blocks[name])
			return;
		tipFor = name;
		const m = skModel(values, { flash: flashLbl, eeprom: eepV })[name];
		while (tipEl.firstChild) tipEl.removeChild(tipEl.firstChild);
		tipEl.appendChild(E('b', {}, [ m.title ]));
		tipEl.appendChild(E('table', {}, m.tip.map(function(r) { return E('tr', {}, [ E('td', {}, [ r[0] ]), E('td', {}, [ r[1] ]) ]); })));
		if (m.note)
			tipEl.appendChild(E('p', {}, [ m.note ]));
		tipEl.removeAttribute('hidden');
		const br = refs.blocks[name].g.getBoundingClientRect(), nr = node.getBoundingClientRect();
		const tw = tipEl.offsetWidth, th = tipEl.offsetHeight;
		let x = br.left - nr.left + br.width / 2 - tw / 2, y = br.top - nr.top - th - 8;
		if (y < 0) y = br.bottom - nr.top + 8;
		x = Math.max(4, Math.min(nr.width - tw - 4, x));
		tipEl.style.left = Math.round(x) + 'px';
		tipEl.style.top = Math.round(y) + 'px';
		refs.blocks[name].g.setAttribute('aria-describedby', id + '-tip');
	}
	function hideTip(name) {
		if (name && tipFor !== name)
			return;
		tipFor = null;
		tipEl.setAttribute('hidden', 'hidden');
	}

	/* ---- (re)build for the container's width */
	function kindFor(w) {
		return o.small ? 'small' : (w >= 700 ? 'wide' : 'tall');
	}
	function build(k) {
		kind = k;
		refs = { blocks: {} };
		const b = k === 'small' ? buildSmall() : (k === 'wide' ? buildWide() : buildTall());
		refs.svg = b.svg;
		refs.W = b.W;
		refs.H = b.H;
		while (node.firstChild) node.removeChild(node.firstChild);
		node.appendChild(b.svg);
		if (!o.small) {
			node.appendChild(E('div', { 'class': 'sk-leg' }, [
				E('span', {}, [ E('span', { 'class': 'sk-sw', 'style': 'background:var(--sk-ds)' }), _('1490 nm · light down') ]),
				E('span', {}, [ E('span', { 'class': 'sk-sw', 'style': 'background:var(--sk-us)' }), _('1310 nm · laser up') ])
			]));
		}
		node.appendChild(tipEl);
		node.setAttribute('data-layout', k);
		paint();
	}
	function measure() {
		raf = 0;
		const w = Math.floor(node.getBoundingClientRect().width);
		if (!w)
			return;
		const k = kindFor(w);
		if (k !== kind) {
			build(k);
			rateKey = null;                          /* new particles run at rate 1 until paint() sets theirs */
			applyTokens();
			paint();
			return;
		}
		applyTokens();
	}

	/* ---- values -> texts, rings, classes, CSS variables */
	function paint() {
		if (!refs)
			return;
		const m = skModel(values, { flash: flashLbl, eeprom: eepV });
		for (const name in refs.blocks) {
			const r = refs.blocks[name], b = m[name];
			if (!b) continue;
			const lines = (r.narrow && b.narrow) ? b.narrow : b.lines;
			if (r.title) {
				const tw = (b.health || !r.ring) ? r.tw : r.w;
				r.title.textContent = fit(r.sub || !b.sub ? b.title : b.title + ' · ' + b.sub, tw, r.tfont, true);
			}
			if (r.sub)
				r.sub.textContent = fit(b.sub || '', r.w, r.font - 1);
			r.lines.forEach(function(t, i) { t.textContent = fit(lines[i] || '', r.w, t === r.lines[0] && /sk-big/.test(t.getAttribute('class')) ? r.font + 2 : r.font); });
			if (r.ring)
				r.ring.setAttribute('class', 'sk-h sk-h-' + (b.health || 'none'));
			r.g.setAttribute('aria-label', b.title + (b.sub ? ' (' + b.sub + ')' : '') + ': ' + b.lines.join(', ') +
				(b.health ? ' — ' + ({ ok: _('Normal', 'reading level'), warn: _('Needs attention'), err: _('Problem'), unknown: _('No data') }[b.health]) : '') +
				'. ' + b.tip.map(function(x) { return x[0] + ' ' + x[1]; }).join(', '));
			r.g.setAttribute('data-health', b.health || '');
		}
		const n = function(id) { return (typeof values[id] === 'number' && isFinite(values[id])) ? values[id] : null; };
		node.classList.toggle('sk-nolight', !m._light);
		node.classList.toggle('sk-laseroff', m._laserOn === false);
		node.classList.toggle('sk-alarm', m._alarm);
		node.classList.toggle('sk-dd-idle', !(n('uni.tx_kbps') > 0));
		node.classList.toggle('sk-du-idle', !(n('uni.rx_kbps') > 0));
		const dur = { ds: skDur(n('uni.tx_kbps'), SK_FAST.ds), us: skDur(n('uni.rx_kbps'), SK_FAST.us),
			dd: skDur(n('uni.tx_kbps'), SK_FAST.data), du: skDur(n('uni.rx_kbps'), SK_FAST.data) };
		node.style.setProperty('--sk-ds-dur', dur.ds + 's');
		node.style.setProperty('--sk-us-dur', dur.us + 's');
		node.style.setProperty('--sk-dd-dur', dur.dd + 's');
		node.style.setProperty('--sk-du-dur', dur.du + 's');
		/* the speed as a playback rate — after the class toggles above (a class that re-creates an animation starts it at
		 * rate 1); skipped when neither the speeds nor the classes (nor the drawing: build) changed */
		const key = [ dur.ds, dur.us, dur.dd, dur.du, node.getAttribute('class') ].join(' ');
		if (key !== rateKey) {
			rateKey = key;
			skRates(node, dur);
		}
		node.style.setProperty('--sk-ds-glow', String(skGlow(n('optic.rx_nw'))));
		if (node._skTok)
			node.style.setProperty('--sk-us-cur', m._alarm ? node._skTok.err : node._skTok.series[3]);
		if (tipFor)
			showTip(tipFor);
	}

	function onVis() {
		node.classList.toggle('sk-paused', !!document.hidden);
	}

	build(kindFor(o.small ? 300 : (o.width || 1000)));
	applyTokens();
	onVis();
	const stopVis = ppt.on(document, 'visibilitychange', onVis, { global: !!o.global, node: node });
	if (typeof ResizeObserver !== 'undefined') {
		ro = new ResizeObserver(function() { if (!raf) raf = window.requestAnimationFrame(measure); });
		ro.observe(node);
	}
	stopWatch = ppt.watch(function() { applyTokens(); paint(); }, { global: !!o.global, node: node });

	return {
		node: node,
		update: function(v) {
			values = Object.assign({}, v || {});
			if (!node._skTok) applyTokens();
			paint();
		},
		flash: function(label) {
			flashLbl = String(label || '');
			if (tipFor === 'flash') showTip('flash');
		},
		eeprom: function(verdict) {
			eepV = verdict || null;
			if (tipFor === 'edge') showTip('edge');
		},
		model: function(name) {
			mdl = String(name || '');
			node.querySelectorAll('.sk-model').forEach(function(t) { t.textContent = engrave(); });
			node.querySelectorAll('.sk-model-short').forEach(function(t) { t.textContent = shortName(); });
		},
		layout: function() { return { kind: kind, W: refs ? refs.W : 0, H: refs ? refs.H : 0 }; },
		/* for tests and pages: the classes and the CSS variables update() set */
		state: function() {
			const cs = node.style;
			return { light: !node.classList.contains('sk-nolight'), laser: !node.classList.contains('sk-laseroff'),
				alarm: node.classList.contains('sk-alarm'), paused: node.classList.contains('sk-paused'),
				dsDur: cs.getPropertyValue('--sk-ds-dur'), usDur: cs.getPropertyValue('--sk-us-dur'), ddDur: cs.getPropertyValue('--sk-dd-dur'),
				duDur: cs.getPropertyValue('--sk-du-dur'), glow: cs.getPropertyValue('--sk-ds-glow') };
		},
		blocks: function() {
			const out = {};
			if (refs) for (const k in refs.blocks) out[k] = { health: refs.blocks[k].g.getAttribute('data-health') || null,
				text: refs.blocks[k].lines.map(function(t) { return t.textContent; }) };
			return out;
		},
		refresh: function() { measure(); },
		destroy: function() {
			if (ro) ro.disconnect();
			if (stopWatch) stopWatch();
			stopVis();
		}
	};
}

function skArrow(x, y, dx, dy, cls) {
	const s = 6, p = [ [ x, y ], [ x - dx * s - dy * s * 0.6, y - dy * s + dx * s * 0.6 ], [ x - dx * s + dy * s * 0.6, y - dy * s - dx * s * 0.6 ] ];
	return el('path', { 'class': cls, 'd': 'M' + p.map(function(q) { return q[0].toFixed(1) + ',' + q[1].toFixed(1); }).join('L') + 'Z', 'aria-hidden': 'true' });
}

return baseclass.extend({
	stick: stick,
	serviceLanes: serviceLanes,
	laneBrief: laneBrief,
	purposeName: purposeName,
	laneFlow: laneFlow,
	deliveryFrames: deliveryFrames,
	frameSvg: frameSvg,
	frameWords: frameWords,
	laneClass: laneClass,
	vidKey: vidKey,
	vlanText: sideText,
	mount: mount,
	fit: fit,
	el: el
});
