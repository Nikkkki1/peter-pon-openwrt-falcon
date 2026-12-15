// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require tools.gpon as gpon';
'require tools.gpon_svg as gsvg';
'require tools.pp_theme as ppt';


const fit = gsvg.fit, svgEl = gsvg.el;

/* PP-MIB-PURE BEGIN */
const MIB_FONT = 13, MIB_SMALL = 12;
// the short label of a class (translated); the G.988 name stays English (it is the standard's)
function shortLabel(c) {
	switch (+c) {
	case 2: return _('ONU data');
	case 5: return _('Cardholder');
	case 6: return _('Circuit pack');
	case 7: return _('Software image');
	case 11: return _('Ethernet port');
	case 24: return _('Ethernet counters');
	case 45: return _('MAC bridge');
	case 46: return _('Bridge state');
	case 47: return _('Bridge port');
	case 48: return _('Bridge port state');
	case 49: return _('MAC filter');
	case 50: return _('Learned MAC addresses');
	case 51: return _('Bridge counters');
	case 52: return _('Bridge port counters');
	case 79: return _('Port filters');
	case 83: return _('Craft port (LCT)');
	case 84: return _('VLAN filter');
	case 89: return _('Ethernet counters 2');
	case 130: return _('802.1p mapper');
	case 131: return _('OLT identity');
	case 133: return _('Power shedding');
	case 134: return _('IP host');
	case 136: return _('TCP/UDP settings');
	case 148: return _('Credentials');
	case 157: return _('Long text');
	case 158: return _('Remote debug');
	case 160: return _('Equipment extension');
	case 171: return _('VLAN rules');
	case 256: return _('ONU identity');
	case 257: return _('ONU capabilities');
	case 262: return _('T-CONT');
	case 263: return _('Fibre (ANI-G)');
	case 264: return _('Port settings');
	case 266: return _('GEM interworking');
	case 268: return _('GEM port');
	case 272: return _('GAL profile');
	case 273: case 274: return _('Thresholds');
	case 277: return _('Priority queue');
	case 278: return _('Scheduler');
	case 280: return _('Traffic limit');
	case 281: return _('Multicast interworking');
	case 296: return _('Ethernet counters 3');
	case 297: return _('Port mapping');
	case 309: return _('Multicast profile');
	case 310: return _('Multicast subscriber');
	case 329: return _('Virtual Ethernet port (VEIP)');
	case 334: return _('Ethernet frame counters');
	case 336: return _('Power management');
	case 341: return _('GEM port counters');
	case 347: return _('IPv6 host');
	case 65529: return _('Capability (CTC)');
	case 65530: return _('LOID (CTC)');
	}
	return null;
}

function originWord(o) {
	switch (o) {
	case 'template': return _('MIB template');
	case 'olt': return _('The operator (OLT)');
	case 'ours': return _('This firmware\'s tools');
	case 'onu': return _('omcid itself');
	}
	return _('Unknown origin');
}

function hx2(v) { return ('0' + (v >>> 0).toString(16)).slice(-2); }
function hex4(v) { return '0x' + ('000' + ((+v) >>> 0).toString(16)).slice(-4); }
function hbytes(h) { const o = []; h = h || ''; for (let i = 0; i + 1 < h.length; i += 2) o.push(parseInt(h.substr(i, 2), 16)); return o; }
function beInt(h) { return (h && h.length <= 12) ? parseInt(h, 16) : null; }
function asciiOf(h) {
	const b = hbytes(h);
	let s = '';
	for (let i = 0; i < b.length; i++) {
		if (b[i] === 0) break;
		s += (b[i] >= 32 && b[i] < 127) ? String.fromCharCode(b[i]) : '?';
	}
	s = s.replace(/ +$/, '');
	return s.length ? s : null;
}
function meKey(c, i) { return c + '/' + i; }
function meName(idx, c, i) {
	const sh = shortLabel(c);
	return '%s %s'.format(sh || _('ME %d').format(c), hex4(i));
}

function meIndex(doc) {
	const s = (doc && doc.mib) || {}, byKey = {}, from = {}, to = {}, refused = {};
	(s.mes || []).forEach(function(me) { byKey[meKey(me['class'], me.inst)] = me; });
	(s.links || []).forEach(function(l) {
		const f = meKey(l[0], l[1]), t = meKey(l[3], l[4]);
		const x = { from: f, attr: l[2], to: t, toCls: l[3], toInst: l[4], exists: l[5] === 1, stored: l[5] === 2 };
		(from[f] = from[f] || []).push(x);
		(to[t] = to[t] || []).push(x);
	});
	(s.refused || []).forEach(function(r) { (refused[meKey(r['class'], r.inst)] = refused[meKey(r['class'], r.inst)] || []).push(r); });
	return { doc: doc, s: s, byKey: byKey, from: from, to: to, refused: refused, classes: s.classes || {} };
}

function classMeta(idx, c) { return idx.classes[c] || idx.classes[String(c)] || { name: null, g988: null, attrs: [] }; }
function attrMeta(idx, c, n, a) {
	if (a && a.hdr) return { n: +n, name: a.hdr.name, size: a.hdr.size, props: a.hdr.props, fmt: a.hdr.fmt };
	const m = classMeta(idx, c).attrs[n - 1];
	return m || { n: +n, name: _('attribute %d').format(n), size: null, props: '', fmt: '' };
}
function linkOf(idx, me, n) {
	return (idx.from[meKey(me['class'], me.inst)] || []).filter(function(l) { return l.attr === +n; })[0] || null;
}
function attrInt(me, n) { const a = me && me.attrs && me.attrs[n]; return (a && typeof a.v === 'number') ? a.v : (a && a.raw ? beInt(a.raw) : null); }

// ---- enumerations (G.988; codes named in words) ----
function enumText(c, n, v) {
	const k = c + '.' + n;
	const T = {
		'47.3': { 1: _('Ethernet port (PPTP)'), 2: _('ATM interworking'), 3: _('802.1p mapper'), 4: _('IP host'), 5: _('GEM interworking TP'),
			6: _('multicast GEM interworking TP'), 7: _('xDSL port'), 8: _('VDSL port'), 9: _('Ethernet flow'), 11: _('virtual Ethernet port (VEIP)'),
			12: _('MoCA port') },
		'171.1': { 0: _('MAC bridge port'), 1: _('802.1p mapper'), 2: _('Ethernet port (PPTP)'), 3: _('IP host'), 4: _('xDSL port'),
			5: _('GEM interworking TP'), 6: _('multicast GEM interworking TP'), 7: _('MoCA port'), 9: _('Ethernet flow'),
			10: _('virtual Ethernet port (VEIP)'), 11: _('MPLS pseudowire') },
		'171.5': { 0: _('the inverse of the upstream rules'), 1: _('none: frames pass as they are') },
		'268.3': { 1: _('upstream'), 2: _('downstream'), 3: _('both ways') },
		'266.2': { 0: _('circuit emulation (TDM)'), 1: _('MAC bridged LAN'), 3: _('IP data'), 4: _('video return path'),
			5: _('802.1p mapper'), 6: _('downstream broadcast'), 7: _('MPLS pseudowire') },
		'262.3': { 0: _('no policy'), 1: _('strict priority'), 2: _('weighted round robin') },
		'278.3': { 0: _('no policy'), 1: _('strict priority'), 2: _('weighted round robin') },
		'130.10': { 0: _('the p-bit comes from DSCP'), 1: _('the default p-bit') },
		'130.13': { 0: _('bridging'), 1: _('Ethernet port (PPTP)'), 2: _('IP host'), 3: _('Ethernet flow'), 4: _('xDSL port'), 6: _('MoCA port'),
			7: _('virtual Ethernet port (VEIP)') },
		'309.1': { 1: 'IGMPv1', 2: 'IGMPv2', 3: 'IGMPv3', 16: 'MLDv1', 17: 'MLDv2' },
		'309.2': { 0: _('snooping'), 1: _('snooping with proxy reporting'), 2: _('IGMP proxy') },
		'310.1': { 0: _('MAC bridge port'), 1: _('802.1p mapper') },
		'256.4': { 0: _('priority controlled'), 1: _('rate controlled'), 2: _('priority and rate controlled') },
		'7.2': { 0: _('no'), 1: _('yes') }, '7.3': { 0: _('no'), 1: _('yes') }, '7.4': { 0: _('no'), 1: _('yes') },
		'45.2': { 0: _('off'), 1: _('on') }, '45.3': { 0: _('off'), 1: _('on') }, '45.8': { 0: _('flooded'), 1: _('discarded') }
	};
	const ADMIN = { 0: _('unlocked'), 1: _('locked') }, OPER = { 0: _('enabled'), 1: _('disabled') };
	const admin = { '11.5': 1, '256.7': 1, '329.1': 1, '264.2': 1, '6.6': 1 }, oper = { '11.6': 1, '329.2': 1, '256.8': 1, '6.7': 1, '266.6': 1, '281.6': 1 };
	if (T[k] && T[k][v] != null) return T[k][v];
	if (admin[k]) return ADMIN[v] || null;
	if (oper[k]) return OPER[v] || null;
	return null;
}

// ---- G.988 9.3.13: one 16-byte received-frame VLAN tagging row ----
function rule171(h) {
	const b = hbytes(h);
	if (b.length !== 16) return null;
	const w = function(o) { return ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0; };
	const w1 = w(0), w2 = w(4), w3 = w(8), w4 = w(12);
	const r = {
		raw: h,
		f: { outer: { prio: (w1 >>> 28) & 15, vid: (w1 >>> 15) & 0x1fff, tpid: (w1 >>> 12) & 7 },
			inner: { prio: (w2 >>> 28) & 15, vid: (w2 >>> 15) & 0x1fff, tpid: (w2 >>> 12) & 7 }, ethertype: w2 & 15 },
		t: { remove: (w3 >>> 30) & 3, outer: { prio: (w3 >>> 16) & 15, vid: (w3 >>> 3) & 0x1fff, tpid: w3 & 7 },
			inner: { prio: (w4 >>> 16) & 15, vid: (w4 >>> 3) & 0x1fff, tpid: w4 & 7 } }
	};
	r.category = (r.f.outer.prio === 15) ? (r.f.inner.prio === 15 ? 0 : 1) : 2;
	const key = h.substr(0, 16), transparent = h.substr(16) === '000f0000000f0000';
	r.dflt = transparent && (key === 'f8000000f8000000' || key === 'f8000000e8000000' || key === 'e8000000e8000000');
	return r;
}

function tagWords(t, kind) {
	const vid = (t.vid <= 4094) ? _('VLAN %d').format(t.vid) : (t.vid === 4096) ? _('the VLAN of the inner tag') :
		(t.vid === 4097) ? _('the VLAN of the outer tag') : _('VLAN code %d').format(t.vid);
	const pr = (t.prio <= 7) ? _('priority %d').format(t.prio) : (t.prio === 8) ? _('the inner priority') : (t.prio === 9) ? _('the outer priority') :
		(t.prio === 10) ? _('the priority from DSCP') : null;
	return pr ? '%s, %s'.format(vid, pr) : vid;
}

function ruleWords(r) {
	if (!r) return null;
	const f = r.f, t = r.t, eth = { 1: 'IPoE', 2: 'PPPoE', 3: 'ARP', 4: 'IPv6', 5: 'EAPOL' }[f.ethertype];   /* 5: G.988 3/2020 */
	let m;
	const one = function(x) {
		if (x.prio === 14) return null;
		let s = (x.vid <= 4094) ? _('VLAN %d').format(x.vid) : _('any VLAN');
		if (x.prio <= 7) s += ', ' + _('priority %d').format(x.prio);
		return s;
	};
	if (r.category === 0) m = _('untagged frames');
	else if (r.category === 1) m = one(f.inner) ? _('frames tagged %s').format(one(f.inner)) : _('any other tagged frame');
	else m = (one(f.outer) || one(f.inner)) ? _('double-tagged frames (outer %s, inner %s)').format(one(f.outer) || _('any VLAN'), one(f.inner) || _('any VLAN'))
		: _('any other double-tagged frame');
	if (eth) m += ' ' + _('carrying %s').format(eth);
	let a;
	if (t.remove === 3) a = _('dropped');
	else {
		const parts = [];
		const keep = Math.max(0, r.category - t.remove);
		if (t.remove > 0) parts.push(N_(Math.min(t.remove, r.category), '%d tag removed', '%d tags removed').format(Math.min(t.remove, r.category)));
		if (t.outer.prio !== 15) parts.push(_('a tag added: %s').format(tagWords(t.outer)));
		if (t.inner.prio !== 15) parts.push(_('a tag added: %s').format(tagWords(t.inner)));
		a = parts.length ? parts.join(' · ') : (keep ? _('unchanged') : _('pass as they are'));
	}
	return { match: m, action: a, dflt: r.dflt };
}

// ---- G.988 9.3.11 VLAN tagging filter data: Table 9.3.11-1 (model.uc FWD84: investigate, untagged pass, tagged, both ways) ----
const FWD84 = [ [ null, 1, 'pass', 0 ], [ null, 1, 'drop', 0 ], [ null, 0, 'pass', 0 ], [ 'vid', 1, 'pos', 1 ], [ 'vid', 0, 'pos', 1 ],
	[ 'vid', 1, 'neg', 0 ], [ 'vid', 0, 'neg', 0 ], [ 'prio', 1, 'pos', 1 ], [ 'prio', 0, 'pos', 1 ], [ 'prio', 1, 'neg', 0 ], [ 'prio', 0, 'neg', 0 ],
	[ 'tci', 1, 'pos', 1 ], [ 'tci', 0, 'pos', 1 ], [ 'tci', 1, 'neg', 0 ], [ 'tci', 0, 'neg', 0 ], [ 'vid', 1, 'pos', 1 ], [ 'vid', 0, 'pos', 1 ],
	[ 'prio', 1, 'pos', 1 ], [ 'prio', 0, 'pos', 1 ], [ 'tci', 1, 'pos', 1 ], [ 'tci', 0, 'pos', 1 ], [ null, 0, 'pass', 0 ], [ 'vid', 1, 'pos', 0 ],
	[ 'vid', 0, 'pos', 0 ], [ 'prio', 1, 'pos', 0 ], [ 'prio', 0, 'pos', 0 ], [ 'tci', 1, 'pos', 0 ], [ 'tci', 0, 'pos', 0 ], [ 'vid', 1, 'pos', 1 ],
	[ 'vid', 0, 'pos', 1 ], [ 'prio', 1, 'pos', 1 ], [ 'prio', 0, 'pos', 1 ], [ 'tci', 1, 'pos', 1 ], [ 'tci', 0, 'pos', 1 ] ];

function vtfd(me) {
	const a = me && me.attrs && me.attrs[1], b = hbytes(a && a.raw), n = attrInt(me, 3), op = attrInt(me, 2);
	const tcis = [], vids = [];
	for (let k = 0; k < Math.min(n || 0, 12) && 2 * k + 1 < b.length; k++)
		tcis.push((b[2 * k] << 8) | b[2 * k + 1]);
	tcis.forEach(function(t) { if (vids.indexOf(t & 0xfff) < 0) vids.push(t & 0xfff); });
	const d = (op != null) ? FWD84[op] : null;
	let words;
	const list = vids.length ? vids.join(', ') : '';
	if (!d) words = (op == null) ? null : _('forward operation 0x%02x (not in G.988)').format(op);
	else {
		const tag = (d[2] === 'pass') ? _('tagged frames pass') : (d[2] === 'drop') ? _('tagged frames are dropped') :
			(d[2] === 'pos') ? (list ? _('only %s pass').format(listWords(d[0], vids, tcis)) : _('no tagged frame passes (empty list)')) :
			(list ? _('%s are dropped, other tagged frames pass').format(listWords(d[0], vids, tcis)) : _('tagged frames pass'));
		words = tag + '; ' + (d[1] ? _('untagged frames pass') : _('untagged frames are dropped')) + (d[3] ? ' · ' + _('both directions') : '');
	}
	return { vids: vids, tcis: tcis, op: op, entries: n, words: words };
}
function listWords(inv, vids, tcis) {
	if (inv === 'prio') return _('priorities %s').format(tcis.map(function(t) { return t >> 13; }).join(', '));
	if (inv === 'tci') return tcis.map(function(t) { return _('VLAN %d priority %d').format(t & 0xfff, t >> 13); }).join(', ');
	return (vids.length === 1 ? _('VLAN %s') : _('VLANs %s')).format(vids.join(', '));
}

function macText(h) { const b = hbytes(h); return b.length === 6 ? b.map(hx2).join(':') : null; }
function ipText(h) { const b = hbytes(h); return b.length === 4 ? b.join('.') : null; }
function rateText(bps) {
	if (bps == null) return null;
	const b = bps * 8;
	if (b >= 1e6 && b % 1e6 === 0) return '%d Mbit/s'.format(b / 1e6);
	if (b >= 1e3 && b % 1e3 === 0) return '%d kbit/s'.format(b / 1e3);
	return '%d bit/s'.format(b);
}
// G.988 9.3.27 attr 7/8: a 24-byte ACL row (row part 0): control, GEM port, VLAN, source IP, destination range, bandwidth
function aclWords(h) {
	const b = hbytes(h);
	if (b.length !== 24) return null;
	const ctl = (b[0] << 8) | b[1];
	if ((ctl >> 11) & 7) return _('row part %d').format((ctl >> 11) & 7);
	return _('GEM port %d · VLAN %d · groups %s – %s · source %s').format((b[2] << 8) | b[3], (b[4] << 8) | b[5],
		b.slice(10, 14).join('.'), b.slice(14, 18).join('.'), b.slice(6, 10).join('.'));
}

// one attribute decoded for the detail panel and the search
function attrView(idx, me, n) {
	const a = (me.attrs || {})[n] || null, m = attrMeta(idx, me['class'], n, a), c = +me['class'];
	const o = { n: +n, name: m.name, size: m.size, props: m.props || '', fmt: m.fmt || '', present: !!a, printed: !!a,
		cls: a ? a['class'] : null, secret: !!(a && a.secret), masked: !!(a && a.masked), raw: a ? (a.raw != null ? a.raw : null) : null,
		rows: a && a.rows ? a.rows : null, text: null, kind: 'bytes', link: null, rowsText: null, error: a ? a.error || null : null };
	if (!a) return o;
	const v = (typeof a.v === 'number') ? a.v : null;
	const lk = linkOf(idx, me, n);
	if (o.rows) {
		o.kind = 'table';
		if (c === 171 && +n === 6) o.rowsText = o.rows.map(function(h) { const w = ruleWords(rule171(h)); return w ? (w.dflt ? _('(default)') + ' ' : '') + w.match + ' → ' + w.action : h; });
		else if (c === 309 && (+n === 7 || +n === 8)) o.rowsText = o.rows.map(function(h) { return aclWords(h) || h; });
		o.text = o.rows.length ? N_(o.rows.length, '%d row', '%d rows').format(o.rows.length) : _('empty table');
		return o;
	}
	if (c === 277 && +n === 6 && v != null) {
		// the related port: upstream = T-CONT [31:16] + priority, downstream = the UNI's slot/port + priority (a link when it resolves)
		const up = !!(me.inst & 0x8000);
		o.kind = lk ? 'ptr' : 'enum';
		o.link = lk ? { key: lk.to, cls: lk.toCls, inst: lk.toInst, exists: lk.exists } : null;
		o.text = up ? _('T-CONT %s, priority %d').format(hex4(v >>> 16), v & 0xffff) : _('port %s, priority %d').format(hex4(v >>> 16), v & 0xffff);
		return o;
	}
	if (lk) {
		o.kind = 'ptr';
		o.link = { key: lk.to, cls: lk.toCls, inst: lk.toInst, exists: lk.exists };
		o.text = lk.exists ? '→ ' + meName(idx, lk.toCls, lk.toInst)
			: lk.stored ? _('→ %s: kept as the OLT set it').format(meName(idx, lk.toCls, lk.toInst))
			: _('→ %s: not in the MIB').format(meName(idx, lk.toCls, lk.toInst));
		return o;
	}
	const en = (v != null) ? enumText(c, n, v) : null;
	if (en != null) { o.kind = 'enum'; o.text = '%s (%d)'.format(en, v); return o; }
	if (c === 84 && +n === 1) { const f = vtfd(me); o.kind = 'list'; o.text = f.vids.length ? f.tcis.map(function(t) { return _('VLAN %d priority %d').format(t & 0xfff, t >> 13); }).join(', ') : _('no entry'); return o; }
	if (c === 84 && +n === 2) { const f = vtfd(me); o.kind = 'enum'; o.text = (f.words || '') + ' (0x%02x)'.format(v); return o; }
	if (c === 280 && +n <= 2 && v != null) { o.kind = 'int'; o.text = '%s (%d B/s)'.format(rateText(v), v); return o; }
	if (c === 263 && (+n === 10 || +n === 14) && v != null) { o.kind = 'int'; o.text = '%s dBm (%d)'.format((v * 0.002).toFixed(2), v); return o; }
	if ((c === 134 && +n >= 4 && +n <= 13) && o.raw && o.raw.length === 8) { o.kind = 'text'; o.text = ipText(o.raw); return o; }
	if (o.raw && o.raw.length === 12 && /mac/i.test(m.name || '')) { o.kind = 'text'; o.text = macText(o.raw); return o; }
	if (v != null) { o.kind = 'int'; o.text = String(v); return o; }
	if (typeof a.v === 'string') { o.kind = 'text'; o.text = '"' + a.v + '"'; return o; }
	if (m.fmt === 'STR' && o.raw != null) { const t = asciiOf(o.raw); o.kind = 'text'; o.text = (t != null) ? '"' + t + '"' : _('(empty)'); return o; }
	return o;
}

function meAttrs(idx, me) {
	const meta = classMeta(idx, me['class']).attrs || [];
	const ns = {};
	Object.keys(me.attrs || {}).forEach(function(n) { ns[+n] = true; });
	meta.forEach(function(x, i) { ns[i + 1] = true; });
	return Object.keys(ns).map(Number).sort(function(a, b) { return a - b; }).map(function(n) { return attrView(idx, me, n); });
}

// ---- the box of an ME in the graph (the column header names the kind, so the title is the ME's own value), and its one-line
// summary in the list ----
function meLabel(idx, me) {
	const c = +me['class'], i = me.inst, v = function(n) { return attrInt(me, n); };
	const sh = shortLabel(c) || classMeta(idx, c).g988 || classMeta(idx, c).name || _('ME %d').format(c);
	let title = sh, sub = '';
	const pol = function(x) { return x === 2 ? 'WRR' : x === 1 ? _('strict priority') : ''; };
	const tp = function(cls) { return { 11: 'PPTP', 329: 'VEIP', 130: _('mapper'), 266: _('GEM interworking'), 281: _('multicast IW'), 134: _('IP host') }[cls] || shortLabel(cls); };
	switch (c) {
	// (the box's title is the value a provider's log names it by: the Alloc-ID, the GEM port ID, else its instance id)
	case 262: { const al = v(1); title = (al == null || al === 0xff || al === 0xffff) ? _('no Alloc-ID') : _('Alloc-ID %d').format(al);
		sub = hex4(i) + (pol(v(3)) ? ' · ' + pol(v(3)) : ''); break; }
	case 268: title = _('GEM %d').format(v(1)); sub = hex4(i) + ' · ' + (enumText(268, 3, v(3)) || ''); break;
	case 266: title = hex4(i); sub = enumText(266, 2, v(2)) || _('GEM interworking'); break;
	case 281: title = hex4(i); sub = _('multicast'); break;
	case 130: { const g = {}, pb = []; for (let p = 2; p <= 9; p++) { const x = v(p); if (x != null && x !== 0xffff) { g[x] = 1; pb.push(p - 2); } }
		title = hex4(i);
		sub = (pb.length ? _('p-bits %s').format(pb.length === 8 ? '0–7' : pb.join(',')) : _('no p-bit mapped')) + ' → ' +
			N_(Object.keys(g).length, '%d GEM path', '%d GEM paths').format(Object.keys(g).length); break; }
	case 47: { const l = linkOf(idx, me, 4);
		title = hex4(i);
		sub = l ? (l.exists ? '→ %s %s'.format(tp(l.toCls), hex4(l.toInst)) : _('→ %s %s (missing)').format(tp(l.toCls), hex4(l.toInst)))
			: (enumText(47, 3, v(3)) || _('TP type %d').format(v(3))); break; }
	case 45: title = _('MAC bridge %s').format(hex4(i)); sub = ''; break;
	case 11: title = 'PPTP ' + hex4(i); sub = _('Ethernet') + ' · ' + (enumText(11, 5, v(5)) || ''); break;
	case 329: title = 'VEIP ' + hex4(i); sub = _('virtual port') + ' · ' + (enumText(329, 1, v(1)) || ''); break;
	// (the module's own IP stack is ONE IP host, the one omcid binds to the host interface — the document's iphost; any other is
	// answered and stored, with no interface: no sub-line)
	case 134: title = _('IP host %s').format(hex4(i)); sub = (idx.s && idx.s.iphost === i) ? _('the module\'s own IP stack') : ''; break;
	case 263: title = _('Fibre'); sub = 'ANI-G ' + hex4(i); break;
	case 84: { const f = vtfd(me); title = f.vids.length ? _('VLAN filter: %s').format(f.vids.join(', ')) : _('VLAN filter'); sub = f.words || ''; break; }
	case 171: { const rows = ((me.attrs || {})[6] || {}).rows || []; const nd = rows.map(rule171).filter(function(r) { return r && !r.dflt; });
		const w = nd.length ? ruleWords(nd[0]) : null;
		title = _('VLAN rules: %d').format(rows.length); sub = w ? w.match + ' → ' + w.action : _('only the default rules'); break; }
	case 310: title = _('Multicast subscriber'); sub = hex4(i); break;
	}
	return { short: sh, title: title, sub: sub };
}

function meSummary(idx, me) {
	const c = +me['class'], v = function(n) { return attrInt(me, n); };
	const lk = function(n) { const l = linkOf(idx, me, n); return l ? (l.exists ? meName(idx, l.toCls, l.toInst) : _('%s (missing)').format(meName(idx, l.toCls, l.toInst))) : null; };
	const parts = [];
	switch (c) {
	case 47: parts.push(_('TP: %s').format(lk(4) || (enumText(47, 3, v(3)) || '?') + ' ' + hex4(v(4) || 0)), lk(1) || _('no bridge')); break;
	case 268: parts.push(_('port %d').format(v(1)), enumText(268, 3, v(3)) || '?'); if (lk(2)) parts.push(lk(2)); break;
	case 262: { const al = v(1); parts.push((al == null || al === 0xff || al === 0xffff) ? _('no Alloc-ID') : _('Alloc-ID %d').format(al), enumText(262, 3, v(3)) || ''); break; }
	case 266: parts.push(lk(1) || '?', enumText(266, 2, v(2)) || ''); if (lk(3)) parts.push(lk(3)); break;
	case 281: parts.push(lk(1) || '?', _('multicast')); break;
	case 130: { const g = {}; for (let p = 0; p < 8; p++) { const l = linkOf(idx, me, p + 2); if (l) (g[l.to] = g[l.to] || []).push(p); }
		Object.keys(g).forEach(function(k) { const l = idx.byKey[k]; parts.push(_('p-bits %s → %s').format(g[k].join(','), l ? meName(idx, l['class'], l.inst) : k)); });
		if (!parts.length) parts.push(_('no GEM path')); break; }
	case 84: { const f = vtfd(me); parts.push(f.words || '?'); break; }
	case 171: { parts.push(_('on %s').format(lk(7) || '?')); const rows = ((me.attrs || {})[6] || {}).rows || [];
		parts.push(N_(rows.length, '%d rule', '%d rules').format(rows.length));
		const nd = rows.map(rule171).filter(function(r) { return r && !r.dflt; })[0];
		if (nd) { const w = ruleWords(nd); parts.push(w.match + ' → ' + w.action); } break; }
	case 277: { const rp = v(6); if (rp != null) parts.push((me.inst & 0x8000) ? _('upstream · T-CONT %s · priority %d').format(hex4(rp >>> 16), rp & 0xffff)
		: _('downstream · port %s · priority %d').format(hex4(rp >>> 16), rp & 0xffff)); if (lk(7)) parts.push(lk(7)); break; }
	case 278: parts.push(lk(1) || _('no T-CONT'), enumText(278, 3, v(3)) || ''); break;
	case 280: parts.push('CIR %s'.format(rateText(v(1)) || '?'), 'PIR %s'.format(rateText(v(2)) || '?')); break;
	case 11: parts.push(_('admin %s').format(enumText(11, 5, v(5)) || '?'), _('operation %s').format(enumText(11, 6, v(6)) || '?')); break;
	case 329: parts.push(_('admin %s').format(enumText(329, 1, v(1)) || '?')); break;
	case 7: { const a = me.attrs || {}; parts.push((a[1] && a[1].v) ? '"%s"'.format(a[1].v) : _('no version'));
		if (v(3) === 1) parts.push(_('active')); if (v(2) === 1) parts.push(_('committed')); break; }
	case 256: { const a = me.attrs || {}; parts.push(_('vendor %s').format((a[1] && a[1].v) || '?'), _('version %s').format((a[2] && a[2].v) || '?')); break; }
	case 257: { const a = me.attrs || {}; parts.push(_('equipment %s').format((a[1] && a[1].v) || '?'), 'OMCC 0x%02x'.format(v(2) || 0)); break; }
	case 131: { const a = me.attrs || {}; parts.push(_('vendor %s').format((a[1] && a[1].v) || _('not set')), _('equipment %s').format((a[2] && a[2].v) || _('not set'))); break; }
	case 263: parts.push(_('GEM block %d bytes').format(v(3) || 0)); break;
	case 2: parts.push(_('MIB data sync %d').format(v(1) || 0)); break;
	default: {
		const av = meAttrs(idx, me).filter(function(x) { return x.present; }).slice(0, 2);
		av.forEach(function(x) { parts.push('%s %s'.format(x.name, x.text != null ? x.text : (x.raw != null ? x.raw : '…'))); });
	}
	}
	return parts.filter(function(x) { return x; }).join(' · ');
}

// ---- the graph ----
// columns (wide layout, left → right as traffic flows from the fibre): the ANI-G bar, then these; the MAC bridges are bars between
// the provider-side and the user-side bridge ports
const MCOL_OF = { 262: 'tcont', 268: 'ctp', 266: 'ctp', 281: 'ctp', 130: 'mapper', 45: 'bridge', 11: 'uni', 329: 'uni', 134: 'uni' };
const ANI_TP = { 3: 1, 5: 1, 6: 1 };
// a refused request on an ME that does not exist is drawn as a ghost for these classes (84: on its bridge port)
const GHOSTED = { 47: 1, 84: 1, 11: 1, 329: 1, 268: 1, 266: 1, 281: 1, 130: 1, 45: 1, 262: 1, 171: 1 };

function portSide(me) { return ANI_TP[attrInt(me, 3)] ? 'aport' : 'uport'; }

function graphModel(idx, o) {
	o = o || {};
	const s = idx.s, nodes = {}, order = [], edges = [], edgeSeen = {}, groups = {};
	const changed = o.changed || {};
	const add = function(n) { if (!nodes[n.id]) { nodes[n.id] = n; order.push(n.id); } return nodes[n.id]; };
	const edge = function(a, b, kind, dangling) {
		if (!a || !b || a === b) return;
		const k = (a < b) ? a + '>' + b : b + '>' + a;          // one edge per pair (a mapper's p-bit and its GEM IW TP's service pointer)
		if (edgeSeen[k]) return;
		edgeSeen[k] = 1;
		edges.push({ from: a, to: b, kind: kind || 'ptr', dangling: !!dangling });
	};
	const meNode = function(me, col) {
		const key = meKey(me['class'], me.inst), lb = meLabel(idx, me), rf = idx.refused[key] || [];
		return add({ id: key, key: key, col: col, cls: +me['class'], inst: me.inst, title: lb.title, sub: lb.sub, short: lb.short,
			origin: me.origin, hidden: me.upload === false, refused: rf.length, refusal: rf[0] || null, changed: !!changed[key],
			chips: [], ghost: false, members: null });
	};
	const ghostNode = function(c, inst, col, why) {
		const id = 'ghost:' + meKey(c, inst);
		const n = add({ id: id, key: meKey(c, inst), col: col, cls: c, inst: inst, title: (c === 45) ? meName(idx, c, inst) :
				(c === 11 || c === 329) ? meName(idx, c, inst) : hex4(inst),
			sub: why, origin: null, ghost: true,
			hidden: false, refused: 0, changed: false, chips: [], members: null });
		return n;
	};
	const colOf = function(me) { const c = +me['class']; return c === 47 ? portSide(me) : MCOL_OF[c]; };
	const nodeIdFor = {};                                  // ME key -> the node that stands for it (a group, a chip's host)
	// T-CONTs: the assigned ones (or ones a GEM port points at) one by one, the rest folded
	const pointedT = {};
	(s.links || []).forEach(function(l) { if (l[0] === 268 && l[3] === 262 && l[5] === 1) pointedT[meKey(262, l[4])] = 1; });
	const unused = [];
	(s.mes || []).forEach(function(me) {
		if (+me['class'] !== 262) return;
		const al = attrInt(me, 1), key = meKey(262, me.inst);
		if ((al == null || al === 0xff || al === 0xffff) && !pointedT[key]) unused.push(me);
		else nodeIdFor[key] = meNode(me, 'tcont').id;
	});
	if (unused.length) {
		const g = add({ id: 'g:tcont-unused', key: null, col: 'tcont', cls: 262, inst: null, title: N_(unused.length, '%d unused', '%d unused').format(unused.length),
			sub: _('no Alloc-ID from the OLT'), origin: unused[0].origin, ghost: false, hidden: false, refused: 0,
			changed: unused.some(function(m) { return changed[meKey(262, m.inst)]; }), chips: [], members: unused.map(function(m) { return meKey(262, m.inst); }) });
		groups[g.id] = g;
		unused.forEach(function(m) { nodeIdFor[meKey(262, m.inst)] = g.id; });
	}
	// priority queues: upstream ones folded per T-CONT (the node of that T-CONT, or the unused group), downstream ones as a chip on their port
	const qOf = {}, dsQ = {};
	(s.mes || []).forEach(function(me) {
		if (+me['class'] !== 277) return;
		const rp = attrInt(me, 6), key = meKey(277, me.inst);
		if (me.inst & 0x8000) {
			const t = (rp != null) ? nodeIdFor[meKey(262, rp >>> 16)] : null;
			const k = t || 'none';
			(qOf[k] = qOf[k] || []).push(me);
		} else (dsQ[rp != null ? hex4(rp >>> 16) : '?'] = dsQ[rp != null ? hex4(rp >>> 16) : '?'] || []).push(me);
		void key;
	});
	const usedQ = {};
	(s.links || []).forEach(function(l) { if (l[0] === 268 && l[3] === 277 && l[5] === 1) usedQ[meKey(277, l[4])] = 1; });
	Object.keys(qOf).forEach(function(t) {
		const list = qOf[t], tn = nodes[t];
		const used = list.filter(function(q) { return usedQ[meKey(277, q.inst)]; });
		const sch = {};
		(s.links || []).forEach(function(l) { if (l[0] === 277 && l[3] === 278 && list.some(function(q) { return q.inst === l[1]; })) sch[l[4]] = 1; });
		// the queues of a T-CONT are a chip on its box (a click lists them); the GEM ports' queue pointers end at the T-CONT
		const g = { id: 'g:q:' + t, key: 'g:q:' + t, cls: 277, inst: null, title: N_(list.length, '%d queue', '%d queues').format(list.length),
			sub: used.length ? _('in use: %s').format(used.map(function(q) { return hex4(q.inst); }).join(', ')) :
				(t !== 'g:tcont-unused' && Object.keys(sch).length ? _('scheduler %s').format(Object.keys(sch).map(function(x) { return hex4(+x); }).join(', ')) : _('none in use')),
			origin: list[0].origin, ghost: false, refused: 0, changed: list.some(function(q) { return changed[meKey(277, q.inst)]; }),
			members: list.map(function(q) { return meKey(277, q.inst); }), group: true };
		groups[g.id] = g;
		if (tn) { tn.chips.push(g); list.forEach(function(q) { nodeIdFor[meKey(277, q.inst)] = t; }); }
	});
	// the service MEs
	(s.mes || []).forEach(function(me) {
		const c = +me['class'], col = colOf(me);
		if (!col || c === 262 || c === 277 || c === 266 || c === 281) return;
		if (c === 134 && !(idx.to[meKey(134, me.inst)] || []).length) return;     // an IP host nobody uses is not a service
		nodeIdFor[meKey(c, me.inst)] = meNode(me, col).id;
	});
	// a GEM interworking TP (266, multicast 281) belongs to its GEM port: a chip on that GEM port's box (one column less, and the
	// pair reads as one thing — "GEM 540 · interworking 0x0001 via the 802.1p mapper"); one whose GEM port is missing sits on a ghost
	(s.mes || []).forEach(function(me) {
		const c = +me['class'], key = meKey(c, me.inst);
		if (c !== 266 && c !== 281) return;
		const lb = meLabel(idx, me), rf = idx.refused[key] || [];
		const chip = { key: key, cls: c, inst: me.inst, title: (c === 281 ? _('multicast IW %s') : _('IW %s')).format(hex4(me.inst)), sub: lb.sub,
			origin: me.origin, refused: rf.length, ghost: false, changed: !!changed[key] };
		const l = (idx.from[key] || []).filter(function(x) { return x.attr === 1; })[0];
		if (l && l.exists && nodeIdFor[l.to]) { nodes[nodeIdFor[l.to]].chips.push(chip); nodeIdFor[key] = nodeIdFor[l.to]; return; }
		if (l && !l.exists) { const g = ghostNode(268, l.toInst, 'ctp', (l.stored ? _('kept as the OLT set it: %s') : _('not in the MIB: %s')).format(shortLabel(268))); g.chips.push(chip); nodeIdFor[key] = g.id; return; }
		nodeIdFor[key] = meNode(me, 'ctp').id;
	});
	const ani = (s.mes || []).filter(function(me) { return +me['class'] === 263; })[0];
	if (ani) nodeIdFor[meKey(263, ani.inst)] = add({ id: meKey(263, ani.inst), key: meKey(263, ani.inst), col: 'ani', cls: 263, inst: ani.inst,
		title: _('Fibre'), sub: 'ANI-G ' + hex4(ani.inst), origin: ani.origin, ghost: false, hidden: false, refused: 0, changed: !!changed[meKey(263, ani.inst)],
		chips: [], members: null, bar: true }).id;
	Object.keys(nodes).forEach(function(id) { if (nodes[id].col === 'bridge') nodes[id].bar = true; });
	// chips: VLAN filters (same id as their port), VLAN rules (on their associated ME), multicast subscriber (on its port / mapper)
	const chipOn = function(hostKey, chip) {
		let hid = nodeIdFor[hostKey];
		if (!hid) return false;
		nodes[hid].chips.push(chip);
		return true;
	};
	(s.mes || []).forEach(function(me) {
		const c = +me['class'], key = meKey(c, me.inst);
		if (c !== 84 && c !== 171 && c !== 310) return;
		const lb = meLabel(idx, me), rf = idx.refused[key] || [];
		const chip = { key: key, cls: c, inst: me.inst, title: lb.title, sub: lb.sub, origin: me.origin, refused: rf.length, ghost: false,
			changed: !!changed[key] };
		const tgt = (idx.from[key] || []).filter(function(l) { return c === 171 ? l.attr === 7 : l.attr === 0; })[0];
		if (tgt && tgt.exists && chipOn(tgt.to, chip)) { nodeIdFor[key] = nodeIdFor[tgt.to]; return; }
		if (tgt && !tgt.exists) {
			// the ME it belongs to does not exist: a ghost of that ME carries the chip
			const gm = ghostNode(tgt.toCls, tgt.toInst, MCOL_OF[tgt.toCls] || (tgt.toCls === 47 ? 'uport' : 'uport'), _('not in the MIB'));
			gm.chips.push(chip);
			nodeIdFor[key] = gm.id;
		}
	});
	Object.keys(dsQ).forEach(function(port) {
		const list = dsQ[port], host = Object.keys(nodes).filter(function(id) { const n = nodes[id]; return n.col === 'uni' && !n.ghost && hex4(n.inst) === port; })[0];
		if (host) { const g = { id: 'g:dq:' + host, key: 'g:dq:' + host, cls: 277, inst: null, title: N_(list.length, '%d downstream queue', '%d downstream queues').format(list.length),
			sub: '', origin: list[0].origin, refused: 0, ghost: false, changed: false, members: list.map(function(q) { return meKey(277, q.inst); }), group: true };
			groups[g.id] = g; nodes[host].chips.push(g);
			list.forEach(function(q) { nodeIdFor[meKey(277, q.inst)] = host; }); }
	});
	// edges from the links
	const nid = function(k) { return nodeIdFor[k] || null; };
	(s.links || []).forEach(function(l) {
		const fk = meKey(l[0], l[1]), tk = meKey(l[3], l[4]), a = nid(fk);
		if (!a || l[0] === 84 || l[0] === 171 || l[0] === 310) return;              // chips: drawn on their host
		if (l[0] === 277 || l[3] === 280 || l[3] === 272 || l[3] === 273 || l[3] === 278) return;  // folded / not drawn
		if ((l[0] === 266 || l[0] === 281) && l[2] === 1) return;   // an interworking TP's GEM port: the chip sits on it
		if (l[3] === 45 && l[0] !== 47) return;           // a GEM IW TP's service pointer to the bridge: its bridge port draws that path
		if (l[0] === 47 && l[3] === 45 && !l[5]) { edge(a, ghostNode(45, l[4], 'bridge', _('no such MAC bridge')).id, 'ptr', true); return; }
		if (!l[5]) {
			const col = (l[3] === 47) ? 'uport' : MCOL_OF[l[3]];
			if (!col) return;
			const g = ghostNode(l[3], l[4], col, _('not in the MIB: %s').format(shortLabel(l[3]) || _('ME %d').format(l[3])));
			edge(a, g.id, 'ptr', true);
			return;
		}
		const b = nid(tk);
		if (b) edge(a, b, 'ptr', false);
	});
	if (ani) Object.keys(nodes).forEach(function(id) {
		const n = nodes[id];
		if (n.col === 'tcont') edge(meKey(263, ani.inst), id, 'fibre');
		if (n.col === 'ctp' && !n.ghost && !edges.some(function(e) { return (e.from === id || e.to === id) && nodes[e.from === id ? e.to : e.from] && nodes[e.from === id ? e.to : e.from].col === 'tcont'; }))
			edge(meKey(263, ani.inst), id, 'fibre');                       // a downstream-only GEM port comes straight from the fibre
	});
	// ghosts for refused requests on MEs that do not exist (the OLT addressed them), grouped by class + result
	const runs = {};
	(s.refused || []).forEach(function(r) {
		if (r.exists || !GHOSTED[r['class']]) return;
		if (r['class'] === 84) {
			const pk = meKey(47, r.inst), host = nid(pk) || ghostNode(47, r.inst, 'uport', _('no such bridge port')).id;
			nodes[host].chips.push({ key: null, cls: 84, inst: r.inst, title: _('VLAN filter %s').format(hex4(r.inst)),
				sub: _('refused: %s').format(r.result_name || r.result), origin: 'olt', refused: 1, ghost: true, changed: false, refusal: r });
			nodes[host].refusedChip = true;
			return;
		}
		const k = r['class'] + '/' + r.result;
		(runs[k] = runs[k] || []).push(r);
	});
	Object.keys(runs).forEach(function(k) {
		const list = runs[k], c = list[0]['class'], insts = [];
		list.forEach(function(r) { if (insts.indexOf(r.inst) < 0) insts.push(r.inst); });
		insts.sort(function(a, b) { return a - b; });
		const col = (c === 47) ? 'uport' : MCOL_OF[c];
		if (!col) return;
		const types = [];
		list.forEach(function(r) { if (types.indexOf(r.type) < 0) types.push(r.type); });
		const id = 'ghost:refused:' + k;
		const title = insts.length > 1 ? '%s %s–%s'.format(c === 11 ? 'PPTP' : (shortLabel(c) || _('ME %d').format(c)), hex4(insts[0]), hex4(insts[insts.length - 1]))
			: '%s %s'.format(c === 11 ? 'PPTP' : (shortLabel(c) || _('ME %d').format(c)), hex4(insts[0]));
		groups[id] = add({ id: id, key: null, col: col, cls: c, inst: insts[0], title: title,
			sub: _('%s refused: %s').format(types.join(' / '), list[0].result_name || list[0].result), origin: 'olt', ghost: true, hidden: false,
			refused: list.length, refusal: list[0], changed: false, chips: [], members: insts.map(function(i) { return meKey(c, i); }), refusedGroup: list });
	});
	return { nodes: nodes, order: order, edges: edges, map: nodeIdFor, groups: groups };
}

// ---- layout: columns (wide) or rows (narrow); each column ordered by the barycentre of its neighbours, two sweeps ----
const MCOLS = [ 'tcont', 'ctp', 'mapper', 'aport', 'bridge', 'uport', 'uni' ];
const NODE_H = 46;
function nodeH(n) { return (n.bar ? 0 : NODE_H) + (n.chips.length ? n.chips.length * 22 + 2 : 0); }
function colTitle(c) {
	switch (c) {
	case 'tcont': return _('T-CONTs');
	case 'ctp': return _('GEM ports');
	case 'mapper': return _('802.1p mappers');
	case 'aport': return _('Bridge ports');
	case 'uport': return _('Bridge ports');
	case 'uni': return _('The module\'s ports');
	}
	return '';
}

function graphLayout(model, width) {
	const W = Math.max(300, Math.floor(width || 1100)), nodes = model.nodes;
	const cols = {};
	MCOLS.concat([ 'ani' ]).forEach(function(c) { cols[c] = []; });
	model.order.forEach(function(id) { const n = nodes[id]; if (cols[n.col]) cols[n.col].push(id); });
	const used = MCOLS.filter(function(c) { return cols[c].length; });
	const nbr = {};
	model.edges.forEach(function(e) { (nbr[e.from] = nbr[e.from] || []).push(e.to); (nbr[e.to] = nbr[e.to] || []).push(e.from); });
	const rank = {};
	const setRank = function() { MCOLS.forEach(function(c) { cols[c].forEach(function(id, i) { rank[id] = i; }); }); };
	MCOLS.forEach(function(c) { cols[c].sort(function(a, b) { const x = nodes[a], y = nodes[b]; return (x.ghost - y.ghost) || ((x.inst || 0) - (y.inst || 0)); }); });
	setRank();
	const bary = function(id, side) {
		const ci = MCOLS.indexOf(nodes[id].col), ns = (nbr[id] || []).filter(function(o) { const k = MCOLS.indexOf(nodes[o].col); return side < 0 ? k < ci : k > ci; });
		return ns.length ? ns.reduce(function(a, o) { return a + (rank[o] || 0); }, 0) / ns.length : rank[id];
	};
	for (let pass = 0; pass < 2; pass++) {
		for (let k = MCOLS.length - 2; k >= 0; k--) { const c = MCOLS[k]; cols[c].sort(function(a, b) { return bary(a, 1) - bary(b, 1); }); setRank(); }
		for (let k = 1; k < MCOLS.length; k++) { const c = MCOLS[k]; cols[c].sort(function(a, b) { return bary(a, -1) - bary(b, -1); }); setRank(); }
	}
	const pos = {}, paths = [];
	const vertical = W < 760;
	const BAR = 26, GAP = vertical ? 16 : Math.max(16, Math.min(34, Math.floor(W / 46))), VG = 14, TOP = vertical ? 10 : 32;
	const heads = [];
	if (!vertical) {
		const boxCols = used.filter(function(c) { return c !== 'bridge'; });
		const bars = (cols.ani.length ? 1 : 0) + (used.indexOf('bridge') >= 0 ? 1 : 0);
		const nGap = boxCols.length + bars - 1 + (cols.ani.length ? 0 : 0);
		const colW = Math.min(230, Math.floor((W - 16 - bars * BAR - Math.max(0, nGap) * GAP) / Math.max(1, boxCols.length)));
		// a sparse MIB (few columns) is centred, its boxes no wider than 230 px
		let x = Math.max(8, Math.floor((W - (bars * BAR + Math.max(0, nGap) * GAP + boxCols.length * colW)) / 2)), tallest = 0;
		const xs = {};
		if (cols.ani.length) { xs.ani = x; x += BAR + GAP; }
		used.forEach(function(c) { xs[c] = x; x += (c === 'bridge' ? BAR : colW) + GAP; });
		// heights: stack, the columns centred on the tallest
		used.forEach(function(c) { if (c === 'bridge') return; const h = cols[c].reduce(function(a, id) { return a + nodeH(nodes[id]); }, 0) + (cols[c].length - 1) * VG; tallest = Math.max(tallest, h); });
		tallest = Math.max(tallest, 60);
		used.forEach(function(c) {
			if (c === 'bridge') return;
			const h = cols[c].reduce(function(a, id) { return a + nodeH(nodes[id]); }, 0) + (cols[c].length - 1) * VG;
			let y = TOP + (tallest - h) / 2;
			cols[c].forEach(function(id) { pos[id] = { x: xs[c], y: y, w: colW, h: nodeH(nodes[id]) }; y += nodeH(nodes[id]) + VG; });
		});
		// the bridges: bars that span their ports; the fibre: a bar the height of the drawing
		const bridges = cols.bridge;
		bridges.forEach(function(id, k) {
			const ys = (nbr[id] || []).map(function(o) { return pos[o]; }).filter(function(p) { return p; });
			const y0 = ys.length ? Math.min.apply(null, ys.map(function(p) { return p.y; })) - 6 : TOP + k * 70;
			const y1 = ys.length ? Math.max.apply(null, ys.map(function(p) { return p.y + Math.min(p.h, 42); })) + 6 : y0 + 60;
			// tall enough for its rotated label ("MAC bridge 0x0001", ~7.4 px a character at 12 px bold)
			const need = Math.ceil(String(nodes[id].title || '').length * 7.4 + 22), h = Math.max(need, y1 - y0);
			pos[id] = { x: xs.bridge, y: Math.max(TOP, Math.min(y0 - (h - (y1 - y0)) / 2, TOP + tallest - h)), w: BAR, h: h };
		});
		if (cols.ani.length) pos[cols.ani[0]] = { x: xs.ani, y: TOP, w: BAR, h: tallest };
		used.forEach(function(c) { if (c !== 'bridge') heads.push({ x: xs[c], w: colW, y: 18, text: colTitle(c) }); });
		const height = TOP + tallest + 44;            // room under the drawing for the zoom buttons
		model.edges.forEach(function(e) {
			const a = pos[e.from], b = pos[e.to];
			if (!a || !b) return;
			let p = a, q = b;
			if (p.x > q.x) { p = b; q = a; }
			const pb = nodes[p === a ? e.from : e.to], qb = nodes[q === a ? e.from : e.to];
			const x1 = p.x + p.w, x2 = q.x;
			const y1 = pb.bar ? Math.max(p.y + 8, Math.min(p.y + p.h - 8, q.y + NODE_H / 2)) : p.y + NODE_H / 2;
			const y2 = qb.bar ? Math.max(q.y + 8, Math.min(q.y + q.h - 8, y1)) : q.y + NODE_H / 2;
			const mx = (x1 + x2) / 2;
			paths.push({ from: e.from, to: e.to, kind: e.kind, dangling: e.dangling,
				d: 'M%s,%s C%s,%s %s,%s %s,%s'.format(x1.toFixed(1), y1.toFixed(1), mx.toFixed(1), y1.toFixed(1), mx.toFixed(1), y2.toFixed(1), x2.toFixed(1), y2.toFixed(1)) });
		});
		return { vertical: false, width: W, height: Math.ceil(height), pos: pos, paths: paths, colW: colW, heads: heads };
	}
	// narrow: one row band per column, its boxes two to a line
	let y = 8;
	const per = W >= 520 ? 3 : 2, bw = Math.floor((W - 16 - (per - 1) * 10) / per);
	if (cols.ani.length) { pos[cols.ani[0]] = { x: 8, y: y, w: W - 16, h: 22 }; y += 22 + 30; }
	used.forEach(function(c) {
		if (c === 'bridge') {
			cols[c].forEach(function(id) { pos[id] = { x: 8, y: y, w: W - 16, h: 22 }; y += 22 + 30; });
			return;
		}
		let rowH = 0;
		heads.push({ x: 8, y: y + 12, w: W - 16, text: colTitle(c) });
		y += 20;
		cols[c].forEach(function(id, i) {
			const k = i % per;
			if (k === 0 && i) { y += rowH + 10; rowH = 0; }
			pos[id] = { x: 8 + k * (bw + 10), y: y, w: bw, h: nodeH(nodes[id]) };
			rowH = Math.max(rowH, nodeH(nodes[id]));
		});
		y += rowH + 30;
	});
	model.edges.forEach(function(e) {
		const a = pos[e.from], b = pos[e.to];
		if (!a || !b) return;
		let p = a, q = b, pn = nodes[e.from], qn = nodes[e.to];
		if (p.y > q.y) { p = b; q = a; const t = pn; pn = qn; qn = t; }
		const x1 = pn.bar ? Math.max(p.x + 10, Math.min(p.x + p.w - 10, q.x + q.w / 2)) : p.x + p.w / 2, y1 = p.y + p.h;
		const x2 = qn.bar ? Math.max(q.x + 10, Math.min(q.x + q.w - 10, x1)) : q.x + q.w / 2, y2 = q.y;
		const my = (y1 + y2) / 2;
		paths.push({ from: e.from, to: e.to, kind: e.kind, dangling: e.dangling,
			d: 'M%s,%s C%s,%s %s,%s %s,%s'.format(x1.toFixed(1), y1.toFixed(1), x1.toFixed(1), my.toFixed(1), x2.toFixed(1), my.toFixed(1), x2.toFixed(1), y2.toFixed(1)) });
	});
	return { vertical: true, width: W, height: Math.ceil(y), pos: pos, paths: paths, colW: bw, heads: heads };
}

// ---- search, deep links, snapshots ----
function haystack(idx, me) {
	if (me._hay) return me._hay;
	const c = +me['class'], m = classMeta(idx, c);
	const parts = [ 'me ' + c, String(c), m.name || '', m.g988 || '', shortLabel(c) || '', String(me.inst), hex4(me.inst), hex4(me.inst).substr(2),
		c + '.' + me.inst, c + '.' + hex4(me.inst), originWord(me.origin), me.origin || '' ];
	meAttrs(idx, me).forEach(function(a) {
		parts.push(a.name || '');
		if (a.raw != null) parts.push(a.raw);
		if (a.text != null) parts.push(a.text);
		(a.rows || []).forEach(function(r) { parts.push(r); });
		(a.rowsText || []).forEach(function(r) { parts.push(r); });
	});
	parts.push(meSummary(idx, me), meLabel(idx, me).title);
	if (c === 268) parts.push('gem port ' + attrInt(me, 1));
	if (c === 262) parts.push('t-cont alloc-id ' + attrInt(me, 1));
	me._hay = parts.join('\n').toLowerCase();
	return me._hay;
}

function meMatches(idx, me, q) {
	const hay = haystack(idx, me);
	if (hay.indexOf(q) >= 0) return true;
	// a hex instance typed without 0x / a decimal one: "5901", "22785"
	return false;
}

function searchKeys(idx, q) {
	q = String(q || '').trim().toLowerCase();
	const out = new Set();
	if (!q) return null;
	(idx.s.mes || []).forEach(function(me) { if (meMatches(idx, me, q)) out.add(meKey(me['class'], me.inst)); });
	return out;
}

function parseInst(s) { return /^0x[0-9a-f]+$/i.test(s) ? parseInt(s, 16) : parseInt(s, 10); }
function parseMeHash(h) {
	const m = String(h || '').match(/(?:^|[#&])me=(\d+)\.(0x[0-9a-fA-F]+|\d+)(?:&|$)/);
	if (!m) return null;
	return { cls: +m[1], inst: parseInst(m[2]) };
}
function meHash(c, i) { return '#me=' + c + '.' + hex4(i); }

function snapshotOf(doc) {
	const s = (doc && doc.mib) || {}, mes = {};
	(s.mes || []).forEach(function(me) {
		const a = {};
		Object.keys(me.attrs || {}).forEach(function(n) { const x = me.attrs[n]; a[n] = x.rows ? x.rows.join('|') : (x.raw != null ? x.raw : ''); });
		mes[meKey(me['class'], me.inst)] = a;
	});
	return { v: 1, at: Date.now(), key: s.cache_key || null, sync: s.mib_sync, mes: mes };
}

function snapshotDiff(snap, idx) {
	const changed = {}, added = [], removed = [];
	if (!snap || !snap.mes) return null;
	Object.keys(idx.byKey).forEach(function(k) {
		const was = snap.mes[k], me = idx.byKey[k];
		if (!was) { added.push(k); changed[k] = [ '*' ]; return; }
		const ns = [];
		Object.keys(me.attrs || {}).forEach(function(n) {
			const x = me.attrs[n], v = x.rows ? x.rows.join('|') : (x.raw != null ? x.raw : '');
			if (was[n] !== v) ns.push(+n);
		});
		if (ns.length) changed[k] = ns;
	});
	Object.keys(snap.mes).forEach(function(k) { if (!idx.byKey[k]) removed.push(k); });
	return { changed: changed, added: added, removed: removed };
}

function templateChanges(idx) {
	const changed = {};
	(idx.s.mes || []).forEach(function(me) {
		const d = me.template && me.template.diff;
		if (!d) return;
		const ns = Object.keys(d).filter(function(n) { return !d[n].unconverted; }).map(Number);
		if (ns.length) changed[meKey(me['class'], me.inst)] = ns;
	});
	return { changed: changed, added: [], removed: [] };
}

function counts(idx) {
	const s = idx.s, o = { refused: (s.refused || []).length, dangling: (s.links || []).filter(function(l) { return !l[5]; }).length,
		hidden: (s.mes || []).filter(function(me) { return me.upload === false; }).length };
	return o;
}
/* PP-MIB-PURE END */

/* ================================================================================================================ drawing */
function injectStyle() {
	ppt.css('pp_mib', [
		/* the origin colours: a stripe and a chip border carry them, the TEXT stays the page's (or --pp-*-fg) */
		'.pm { --pm-olt:var(--primary-color-high, #1976d2); --pm-ours:#8e44ad; --pm-ours:color-mix(in oklch, var(--primary-color-high, #1976d2) 50%, var(--error-color-high, #c62828));' +
			' --pm-tpl:var(--text-color-medium, #8a8a8a); --pm-onu:#00897b; --pm-onu:color-mix(in oklch, var(--primary-color-high, #1976d2) 40%, var(--success-color-high, #2e7d32));' +
			' --pm-unk:#9e9e9e; --pm-err:var(--error-color-high, #c62828); min-width:0 }',
		'.pm-o-olt { --pm-c:var(--pm-olt) } .pm-o-ours { --pm-c:var(--pm-ours) } .pm-o-template { --pm-c:var(--pm-tpl) } .pm-o-onu { --pm-c:var(--pm-onu) }',
		'.pm-o-unknown, .pm-o-null { --pm-c:var(--pm-unk) }',
		/* header strip */
		'.pm-head { display:grid; grid-template-columns:repeat(auto-fit, minmax(170px, 1fr)); gap:.7em; margin:0 0 1em }',
		'.pm-stat { border-radius:12px; padding:.7em .9em; border:1px solid var(--border-color-medium, rgba(127,127,127,.3)); min-width:0 }',
		'.pm-stat b { display:block; font-size:1.35em; font-variant-numeric:tabular-nums; line-height:1.2; overflow-wrap:anywhere }',
		'.pm-stat span { display:block; font-size:12.5px; color:var(--pp-muted-fg, #5f6368); line-height:1.35 }',
		'.pm-origins { display:flex; flex-wrap:wrap; gap:.3em; margin-top:.25em }',
		'.pm-chip { display:inline-flex; align-items:center; gap:.35em; font-size:12px; line-height:1.3; padding:.12em .55em .12em .45em; border-radius:999px; ' +
			'border:1px solid var(--pm-c, currentColor); background:transparent; background:color-mix(in srgb, var(--pm-c, currentColor) 10%, transparent); ' +
			'color:inherit; white-space:nowrap; font-weight:500 }',
		'.pm-chip::before { content:""; width:.62em; height:.62em; border-radius:50%; background:var(--pm-c, currentColor); flex:none }',
		'.pm-chip.pm-flag { --pm-c:var(--pm-err) } .pm-chip.pm-flag.pm-hid { --pm-c:var(--pm-tpl) } .pm-chip.pm-flag.pm-chg { --pm-c:var(--warn-color-high, #ef6c00) }',
		'button.pm-chip { cursor:pointer; font:inherit; font-size:12px } button.pm-chip[aria-pressed="true"] { box-shadow:0 0 0 2px var(--pm-c) }',
		'button.pm-chip:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		/* toolbar */
		'.pm-bar { display:flex; flex-wrap:wrap; gap:.6em; align-items:center; margin:0 0 .8em }',
		'.pm-search { flex:1 1 18em; min-width:12em; position:relative }',
		'.pm-search input { width:100%; box-sizing:border-box; padding-left:2.1em !important }',
		'.pm-search .gpa-icon { position:absolute; left:.6em; top:50%; margin-top:-.5em; width:1em; height:1em; color:var(--pp-muted-fg, #5f6368) }',
		'.pm-found { font-size:12.5px; color:var(--pp-muted-fg, #5f6368); white-space:nowrap }',
		'.pm-note { font-size:12.5px; color:var(--pp-muted-fg, #5f6368); line-height:1.45; margin:.3em 0 0 }',
		/* the graph */
		'.pm-gwrap { position:relative; border-radius:14px; border:1px solid var(--border-color-medium, rgba(127,127,127,.3)); overflow:hidden; margin:0 0 .5em; ' +
			'background:transparent; background:color-mix(in srgb, currentColor 2%, transparent); touch-action:none }',
		'.pm-gtools { position:absolute; right:.5em; bottom:.5em; display:flex; gap:.3em; z-index:2 }',
		'.pm-gtools button { min-width:2em; height:2em; padding:0 .4em !important; display:inline-flex !important; align-items:center; justify-content:center; line-height:1 }',
		'.pm-g { display:block; width:100%; color:var(--text-color-high, currentColor); cursor:grab; user-select:none }',
		'.pm-g.pm-drag { cursor:grabbing }',
		'.pm-g text { fill:currentColor; font-size:' + MIB_FONT + 'px }',
		'.pm-g .hd { font-size:11.5px; font-weight:700; letter-spacing:.04em; fill:var(--pp-muted-fg, currentColor) }',   /* no upper-casing: it made "T-CONTs" read "T-CONTS" */
		'.pm-g .col { fill:currentColor; fill-opacity:.025; stroke:none }',
		'.pm-g .t { font-weight:600 } .pm-g .s, .pm-g .id { font-size:' + MIB_SMALL + 'px; fill:var(--pp-muted-fg, currentColor) } .pm-g .id { font-family:monospace }',
		'.pm-g .box { fill:var(--background-color-high, #fff); stroke:currentColor; stroke-opacity:.28; stroke-width:1.2 }',
		'.pm-g .stripe { fill:var(--pm-c) }',
		'.pm-g .tint { fill:var(--pm-c); fill-opacity:.07; stroke:none }',
		'.pm-g .nd { cursor:pointer } .pm-g .nd:focus { outline:none } .pm-g .nd:focus .box, .pm-g .nd.sel .box { stroke:var(--primary-color-high, #1976d2); stroke-opacity:1; stroke-width:2.4 }',
		'.pm-g .halo { fill:none; stroke:none } .pm-g .nd.sel .halo { fill:none; stroke:var(--primary-color-high, #1976d2); stroke-opacity:.25; stroke-width:7 }',
		'.pm-g .nd.dim { opacity:.28 } .pm-g .ln.dim { opacity:.15 }',
		'.pm-g .ghost .box { fill:none; stroke:var(--pm-err); stroke-opacity:1; stroke-dasharray:6 4; stroke-width:1.6 } .pm-g .ghost .t { fill:var(--pp-err-fg, #c62828) }',
		'.pm-g .bar .box { fill:var(--pm-c); fill-opacity:.16; stroke:var(--pm-c); stroke-opacity:.8 } .pm-g .bar text { font-size:12px; font-weight:600 }',
		'.pm-g .chip rect.c { fill:var(--pm-c); fill-opacity:.12; stroke:var(--pm-c); stroke-width:1 } .pm-g .chip.gchip rect.c { fill:none; stroke:var(--pm-err); stroke-dasharray:4 3 }',
		'.pm-g .chip text { font-size:11.5px } .pm-g .chip:focus { outline:none } .pm-g .chip:focus rect.c, .pm-g .chip.sel rect.c { stroke-width:2.2; stroke:var(--primary-color-high, #1976d2) }',
		'.pm-g .ln { fill:none; stroke:currentColor; stroke-opacity:.38; stroke-width:1.6 } .pm-g .ln.fibre { stroke:var(--primary-color-high, #1976d2); stroke-opacity:.55; stroke-width:2.2 }',
		'.pm-g .ln.dang { stroke:var(--pm-err); stroke-opacity:.95; stroke-dasharray:6 4; stroke-width:1.8 } .pm-g .ln.hot { stroke:var(--primary-color-high, #1976d2); stroke-opacity:.95; stroke-width:2.6 }',
		'.pm-g .bdg circle { stroke:var(--background-color-high, #fff); stroke-width:2 } .pm-g .bdg.r circle { fill:var(--pp-err-fg, #c62828) } .pm-g .bdg.h circle { fill:var(--pp-muted-fg, #666) }',
		'.pm-g .bdg.c circle { fill:var(--pp-warn-fg, #a64b00) } .pm-g .bdg path { fill:none; stroke:var(--pp-bg, #fff); stroke-width:1.8; stroke-linecap:round }',
		'.pm-legend { display:flex; flex-wrap:wrap; gap:.4em 1em; font-size:12.5px; color:inherit; margin:.35em 0 1.1em; align-items:center }',
		'.pm-legend i { display:inline-block; width:14px; height:10px; border-radius:3px; background:var(--pm-c); margin-right:.35em; vertical-align:-1px }',
		'.pm-legend i.g { background:none; border:1.6px dashed var(--pm-err) } .pm-legend i.d { height:0; border-top:2px dashed var(--pm-err); border-radius:0; background:none }',
		'.pm-tip { position:absolute; z-index:5; pointer-events:none; max-width:300px; padding:.55em .7em; border-radius:10px; font-size:12.5px; line-height:1.45; ' +
			'background:var(--background-color-high, #fff); color:var(--text-color-high, #222); border:1px solid var(--border-color-medium, rgba(127,127,127,.4)); ' +
			'box-shadow:0 6px 24px rgba(0,0,0,.18) }',
		'.pm-tip b { display:block; font-size:13px } .pm-tip span { display:block; color:var(--pp-muted-fg, #5f6368); overflow-wrap:anywhere }',
		/* list + detail */
		'.pm-main { display:grid; grid-template-columns:minmax(0, 5fr) minmax(0, 7fr); gap:1em; align-items:start }',
		'@media (max-width: 900px) { .pm-main { grid-template-columns:minmax(0, 1fr) } }',
		'.pm-list { border-radius:14px; border:1px solid var(--border-color-medium, rgba(127,127,127,.3)); overflow:hidden; min-width:0 }',
		'.pm-scroll { max-height:min(72vh, 760px); overflow:auto; overscroll-behavior:contain }',
		'.pm-filters { display:flex; flex-wrap:wrap; gap:.35em; padding:.6em .7em; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		'.pm-grp > summary { list-style:none; cursor:pointer; display:flex; gap:.5em; align-items:baseline; padding:.45em .8em; font-weight:600; ' +
			'border-top:1px solid var(--border-color-low, rgba(127,127,127,.2)) } .pm-grp > summary::-webkit-details-marker { display:none }',
		'.pm-grp > summary small { font-weight:normal; color:var(--pp-muted-fg, #5f6368); overflow:hidden; text-overflow:ellipsis; white-space:nowrap; min-width:0; flex:1 }',
		'.pm-grp > summary .n { font-variant-numeric:tabular-nums; font-weight:600; flex:none }',
		'.pm-grp > summary:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:-2px }',
		'.pm-row { display:grid; grid-template-columns:5.5em minmax(0, 1fr) auto; gap:.2em .6em; align-items:center; padding:.38em .8em .38em .9em; cursor:pointer; ' +
			'border:0; background:none; width:100%; text-align:left; font:inherit; color:inherit; position:relative; box-sizing:border-box }',
		'.pm-row::before { content:""; position:absolute; left:0; top:4px; bottom:4px; width:3px; border-radius:2px; background:var(--pm-c) }',
		'.pm-row:hover { background:color-mix(in srgb, currentColor 5%, transparent) } .pm-row[aria-selected="true"] { background:color-mix(in srgb, var(--primary-color-high, #1976d2) 13%, transparent) }',
		'.pm-row:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:-2px }',
		'.pm-row .i { font-family:monospace; font-size:12.5px } .pm-row .sm { font-size:12.5px; overflow:hidden; text-overflow:ellipsis; white-space:nowrap; min-width:0 }',
		'.pm-row .fl { display:flex; gap:.25em } .pm-row .fl .pm-chip { font-size:11px; padding:0 .45em }',
		'.pm-empty { padding:1em; color:var(--pp-muted-fg, #5f6368) }',
		'.pm-detail { border-radius:14px; border:1px solid var(--border-color-medium, rgba(127,127,127,.3)); padding:1em 1.1em; position:sticky; top:.5em; min-width:0 }',
		'.pm-detail h3 { margin:0 0 .15em; font-size:1.2em; line-height:1.3; display:flex; flex-wrap:wrap; gap:.3em .6em; align-items:baseline }',
		'.pm-detail h3 code { font-size:.82em } .pm-detail .g { font-size:12.5px; color:var(--pp-muted-fg, #5f6368); margin:0 0 .6em }',
		'.pm-detail h4 { margin:1em 0 .4em; font-size:1em; font-weight:650 }',
		'.pm-meta { display:flex; flex-wrap:wrap; gap:.35em; margin:.2em 0 .5em }',
		'.pm-at { width:100%; border-collapse:collapse; font-size:13px; table-layout:fixed }',
		'.pm-at th { text-align:left; font-size:11.5px; font-weight:600; color:var(--pp-muted-fg, #5f6368); padding:.3em .4em; border-bottom:1px solid var(--border-color-medium, rgba(127,127,127,.3)) }',
		'.pm-at td { padding:.38em .4em; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)); vertical-align:top; overflow-wrap:anywhere }',
		'.pm-at td.n { font-variant-numeric:tabular-nums; width:2.8em; white-space:nowrap; overflow-wrap:normal } .pm-at td.nm small { display:block; color:var(--pp-muted-fg, #5f6368); font-size:11.5px }',
		'.pm-at code { font-size:12px; overflow-wrap:anywhere; word-break:break-all } .pm-at tr.chg td { background:color-mix(in srgb, var(--warn-color-high, #ef6c00) 14%, transparent) }',
		'.pm-at tr.np td { color:var(--pp-muted-fg, #5f6368) } .pm-at .pr { display:inline-flex; gap:1px; flex-wrap:wrap } .pm-at .pr span { font-family:monospace; font-size:11px; ' +
			'padding:0 .25em; border-radius:3px; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)) }',
		'.pm-at .rows { margin:.25em 0 0; padding-left:1.1em } .pm-at .rows li { margin:.15em 0 } .pm-at .rows code { display:block; color:var(--pp-muted-fg, #5f6368) }',
		'.pm-link, .pmv-page .gpa-notice a { overflow-wrap:normal; word-break:normal } .pm-link { background:none; border:0; padding:0; font:inherit; color:var(--pp-info-fg, #1976d2); text-decoration:underline; text-underline-offset:2px; cursor:pointer; text-align:left }',
		'.pm-link.miss { color:var(--pp-err-fg, #c62828) }',
		'.pm-hist { list-style:none; margin:0; padding:0; font-size:13px } .pm-hist li { padding:.35em 0; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)) }',
		'.pm-hist .w { display:flex; flex-wrap:wrap; gap:.25em .6em; align-items:baseline } .pm-hist code { font-size:12px; display:block; overflow-wrap:anywhere; color:var(--pp-muted-fg, #5f6368) }',
		'.pm-hist .bad { color:var(--pp-err-fg, #c62828); font-weight:600 } .pm-hist .ok { color:var(--pp-ok-fg, #2e7d32) }',
		'.pm-lock { color:var(--pp-warn-fg, #a64b00); font-size:11.5px; font-weight:600; white-space:nowrap }',
		'@media (prefers-reduced-motion: reduce) { .pm-g * { transition:none !important } }'
	], ppt.adapt);
}


const BADGE_GLYPH = {
	r: 'M-2.6,-2.6L2.6,2.6M2.6,-2.6L-2.6,2.6',
	h: 'M-3.2,0C-1.6,-2.2 1.6,-2.2 3.2,0M-2.6,2.4L2.6,-2.4',
	c: 'M0,-2.8V0.6M0,2.4V2.5'
};

/* the graph: an SVG drawn at its container's width, re-laid out on resize; pan (drag), zoom (buttons, ctrl + wheel, pinch),
 * keyboard (arrows between boxes, Enter selects, + / - / 0 zoom), a hover card; selecting a box calls o.onSelect(key) */
function graphView(idx, o) {
	injectStyle();
	o = o || {};
	const wrap = E('div', { 'class': 'pm-gwrap' });
	const tip = E('div', { 'class': 'pm-tip', 'hidden': 'hidden' });
	let model = null, lay = null, svg = null, zoom = 1, tx = 0, ty = 0, sel = o.selected || null, match = null, lastW = 0, focusId = null;
	const tools = E('div', { 'class': 'pm-gtools' }, [
		E('button', { 'class': 'btn cbi-button-neutral', 'title': _('Zoom in'), 'aria-label': _('Zoom in'), 'click': function() { zoomBy(1.25); } }, [ '+' ]),
		E('button', { 'class': 'btn cbi-button-neutral', 'title': _('Zoom out'), 'aria-label': _('Zoom out'), 'click': function() { zoomBy(0.8); } }, [ '−' ]),
		E('button', { 'class': 'btn cbi-button-neutral', 'title': _('Fit the drawing'), 'aria-label': _('Fit the drawing'), 'click': function() { zoom = 1; tx = ty = 0; apply(); } }, [ '⤢' ])
	]);
	wrap.appendChild(tools);
	wrap.appendChild(tip);
	let root = null;
	const apply = function() {
		if (root) root.setAttribute('transform', 'translate(%s,%s) scale(%s)'.format(tx.toFixed(1), ty.toFixed(1), zoom.toFixed(3)));
	};
	const zoomBy = function(f, cx, cy) {
		const nz = Math.max(0.5, Math.min(3, zoom * f));
		const w = lay ? lay.width : 0, h = lay ? lay.height : 0;
		cx = (cx == null) ? w / 2 : cx; cy = (cy == null) ? h / 2 : cy;
		tx = cx - (cx - tx) * nz / zoom; ty = cy - (cy - ty) * nz / zoom;
		zoom = nz;
		apply();
	};
	const nodeLabel = function(n) {
		const pre = n.ghost ? _('Not in the MIB:') + ' ' : '';
		const extra = [];
		if (n.origin && !n.ghost) extra.push(originWord(n.origin));
		if (n.hidden) extra.push(_('hidden from the MIB upload'));
		if (n.refused) extra.push(N_(n.refused, 'refused %d time', 'refused %d times').format(n.refused));
		if (n.changed) extra.push(_('changed since the last view'));
		n.chips.forEach(function(c) { extra.push(c.title + (c.sub ? ' (' + c.sub + ')' : '')); });
		return pre + n.title + (n.sub ? ', ' + n.sub : '') + (extra.length ? ' — ' + extra.join('; ') : '');
	};
	const showTip = function(n, ev) {
		const box = wrap.getBoundingClientRect();
		const lines = [];
		if (n.key && idx.byKey[n.key]) lines.push(meSummary(idx, idx.byKey[n.key]));
		if (n.ghost) lines.push(n.sub);
		if (n.members) lines.push(n.members.slice(0, 8).map(function(k) { return hex4(+k.split('/')[1]); }).join(', ') + (n.members.length > 8 ? ' …' : ''));
		if (n.origin && !n.ghost) lines.push(originWord(n.origin));
		ppt.content(tip, [ E('b', {}, [ n.title ]) ].concat(lines.filter(function(x) { return x; }).map(function(t) { return E('span', {}, [ t ]); })));
		tip.removeAttribute('hidden');
		const x = ev.clientX - box.left + 14, y = ev.clientY - box.top + 14;
		tip.style.left = Math.min(x, box.width - 310) + 'px';
		tip.style.top = Math.min(y, box.height - 10) + 'px';
	};
	const hideTip = function() { tip.setAttribute('hidden', 'hidden'); };
	const select = function(id, notify, focus) {
		sel = id;
		if (svg) svg.querySelectorAll('.nd, .chip').forEach(function(g) {
			const on = g.getAttribute('data-id') === id || (g.getAttribute('data-key') && g.getAttribute('data-key') === id);
			g.classList.toggle('sel', !!on);
			if (on && focus) g.focus();
		});
		if (svg) svg.querySelectorAll('path.ln').forEach(function(p) { p.classList.toggle('hot', !!id && (p.getAttribute('data-a') === id || p.getAttribute('data-b') === id)); });
		if (notify && o.onSelect) o.onSelect(id);
	};
	const nodeFor = function(key) {
		if (!model || !key) return null;
		if (model.nodes[key]) return key;
		if (model.nodes['ghost:' + key]) return 'ghost:' + key;
		return model.map[key] || null;
	};
	const neighbour = function(id, dx, dy) {
		const p = lay.pos[id];
		if (!p) return null;
		let best = null, bd = 1e9;
		Object.keys(lay.pos).forEach(function(k) {
			if (k === id) return;
			const q = lay.pos[k], cx = q.x + q.w / 2 - (p.x + p.w / 2), cy = q.y + Math.min(q.h, NODE_H) / 2 - (p.y + Math.min(p.h, NODE_H) / 2);
			if ((dx > 0 && cx <= 4) || (dx < 0 && cx >= -4) || (dy > 0 && cy <= 4) || (dy < 0 && cy >= -4)) return;
			const d = dx ? Math.abs(cx) + 2.5 * Math.abs(cy) : Math.abs(cy) + 2.5 * Math.abs(cx);
			if (d < bd) { bd = d; best = k; }
		});
		return best;
	};
	const draw = function() {
		const w = Math.max(300, wrap.clientWidth || o.width || 1100);
		lastW = w;
		lay = graphLayout(model, w);
		const nodes = model.nodes;
		svg = svgEl('svg', { 'class': 'pm-g', 'width': lay.width, 'height': lay.height, 'viewBox': '0 0 %d %d'.format(lay.width, lay.height),
			'role': 'group', 'aria-label': _('OLT provisioning as a graph: %d boxes').format(Object.keys(lay.pos).length) });
		root = svgEl('g', {});
		svg.appendChild(root);
		const lns = svgEl('g', {}), nds = svgEl('g', {}), hds = svgEl('g', { 'aria-hidden': 'true' });
		root.appendChild(hds); root.appendChild(lns); root.appendChild(nds);
		(lay.heads || []).forEach(function(h) {
			hds.appendChild(svgEl('text', { 'class': 'hd', 'x': h.x + (lay.vertical ? 0 : 2), 'y': h.y }, [ fit(h.text, h.w, 11.5, true) ]));
			if (!lay.vertical) hds.appendChild(svgEl('rect', { 'class': 'col', 'x': h.x - 6, 'y': 26, 'width': h.w + 12, 'height': lay.height - 32, 'rx': 10 }));
		});
		lay.paths.forEach(function(p) {
			const dim = match && !(match.has(nodes[p.from].key) || match.has(nodes[p.to].key));
			lns.appendChild(svgEl('path', { 'class': 'ln' + (p.dangling ? ' dang' : '') + (p.kind === 'fibre' ? ' fibre' : '') + (dim ? ' dim' : '') +
				((sel && (p.from === sel || p.to === sel)) ? ' hot' : ''), 'd': p.d, 'data-a': p.from, 'data-b': p.to }));
		});
		model.order.forEach(function(id) {
			const n = nodes[id], g = lay.pos[id];
			if (!g) return;
			const isMatch = !match || (n.key && match.has(n.key)) || (n.members || []).some(function(k) { return match.has(k); }) ||
				n.chips.some(function(c) { return c.key && match.has(c.key); });
			const cls = 'nd pm-o-' + (n.ghost ? 'null' : n.origin) + (n.ghost ? ' ghost' : '') + (n.bar ? ' bar' : '') + (id === sel ? ' sel' : '') + (isMatch ? '' : ' dim');
			const grp = svgEl('g', { 'class': cls, 'tabindex': '0', 'role': 'button', 'data-id': id, 'data-key': n.key || '', 'aria-label': nodeLabel(n) });
			grp.appendChild(svgEl('title', {}, [ nodeLabel(n) ]));
			if (n.bar) {
				grp.appendChild(svgEl('rect', { 'class': 'box', 'x': g.x, 'y': g.y, 'width': g.w, 'height': g.h, 'rx': 7 }));
				const label = fit(n.title, lay.vertical ? g.w - 20 : g.h - 16, 12, true);
				const tx_ = lay.vertical ? g.x + 10 : g.x + g.w / 2 + 4, ty_ = lay.vertical ? g.y + 15 : g.y + g.h / 2;
				grp.appendChild(svgEl('text', lay.vertical ? { 'x': tx_, 'y': ty_ } : { 'x': tx_, 'y': ty_, 'text-anchor': 'middle',
					'transform': 'rotate(-90 %s %s)'.format(tx_.toFixed(1), ty_.toFixed(1)) }, [ label ]));
			} else {
				const bh = NODE_H;
				grp.appendChild(svgEl('rect', { 'class': 'halo', 'x': g.x - 2, 'y': g.y - 2, 'width': g.w + 4, 'height': g.h + 4, 'rx': 11 }));
				grp.appendChild(svgEl('rect', { 'class': 'box', 'x': g.x, 'y': g.y, 'width': g.w, 'height': g.h, 'rx': 9 }));
				if (!n.ghost) {
					grp.appendChild(svgEl('rect', { 'class': 'tint', 'x': g.x, 'y': g.y, 'width': g.w, 'height': g.h, 'rx': 9 }));
					grp.appendChild(svgEl('rect', { 'class': 'stripe', 'x': g.x, 'y': g.y + 6, 'width': 4, 'height': bh - 12, 'rx': 2 }));
				}
				const inner = g.w - 22;
				const nb = (n.refused ? 1 : 0) + (n.hidden ? 1 : 0) + (n.changed ? 1 : 0);
				// the instance id (what the OLT's logs name) at the right of the title line; badges at the right of the second line
				grp.appendChild(svgEl('text', { 'class': 't', 'x': g.x + 12, 'y': g.y + 19 }, [ fit(n.title, inner, MIB_FONT + 1, true) ]));
				grp.appendChild(svgEl('text', { 'class': 's', 'x': g.x + 12, 'y': g.y + 36 }, [ fit(n.sub || '', inner - nb * 15, MIB_SMALL) ]));
				let bx = g.x + g.w - 11;
				[ [ 'r', n.refused ], [ 'h', n.hidden ], [ 'c', n.changed ] ].forEach(function(b) {
					if (!b[1]) return;
					grp.appendChild(svgEl('g', { 'class': 'bdg ' + b[0], 'transform': 'translate(%s,%s)'.format(bx.toFixed(1), (g.y + 32).toFixed(1)) }, [
						svgEl('circle', { 'r': 6.5 }), svgEl('path', { 'd': BADGE_GLYPH[b[0]] }) ]));
					bx -= 15;
				});
				let cy = g.y + bh;
				n.chips.forEach(function(c) {
					const cg = svgEl('g', { 'class': 'chip pm-o-' + (c.ghost ? 'null' : c.origin) + (c.ghost ? ' gchip' : '') + (c.key && c.key === sel ? ' sel' : ''),
						'tabindex': c.key ? '0' : '-1', 'role': c.key ? 'button' : 'note', 'data-key': c.key || '', 'data-host': id,
						'aria-label': c.title + (c.sub ? ', ' + c.sub : '') });
					cg.appendChild(svgEl('title', {}, [ c.title + (c.sub ? '\n' + c.sub : '') ]));
					cg.appendChild(svgEl('rect', { 'class': 'c', 'x': g.x + 6, 'y': cy, 'width': g.w - 12, 'height': 19, 'rx': 6 }));
					cg.appendChild(svgEl('text', { 'x': g.x + 12, 'y': cy + 13.5 }, [ fit(c.title + (c.sub ? ' · ' + c.sub : ''), g.w - 24, 11.5) ]));
					grp.appendChild(cg);
					cy += 22;
				});
			}
			nds.appendChild(grp);
		});
		const old = wrap.querySelector('svg');
		if (old) wrap.replaceChild(svg, old); else wrap.insertBefore(svg, tools);
		apply();
		bind();
	};
	let drag = null;
	const bind = function() {
		svg.addEventListener('click', function(ev) {
			const c = ev.target.closest('.chip');
			if (c && c.getAttribute('data-key')) { select(c.getAttribute('data-key'), true); ev.stopPropagation(); return; }
			const g = ev.target.closest('.nd');
			if (g) select(g.getAttribute('data-id'), true);
		});
		svg.addEventListener('keydown', function(ev) {
			const g = ev.target.closest('.chip[data-key]:not([data-key=""])') || ev.target.closest('.nd');
			if (!g) return;
			const id = g.getAttribute('data-id') || g.getAttribute('data-host');
			if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); select(g.classList.contains('chip') ? g.getAttribute('data-key') : id, true); return; }
			const d = { ArrowRight: [ 1, 0 ], ArrowLeft: [ -1, 0 ], ArrowDown: [ 0, 1 ], ArrowUp: [ 0, -1 ] }[ev.key];
			if (d) {
				ev.preventDefault();
				const nb = neighbour(id, d[0], d[1]);
				if (nb) { const t = svg.querySelector('.nd[data-id="' + nb.replace(/"/g, '') + '"]'); if (t) t.focus(); }
				return;
			}
			if (ev.key === '+' || ev.key === '=') zoomBy(1.25); else if (ev.key === '-') zoomBy(0.8); else if (ev.key === '0') { zoom = 1; tx = ty = 0; apply(); }
		});
		svg.addEventListener('mousemove', function(ev) { const g = ev.target.closest('.nd'); if (g && !drag) showTip(model.nodes[g.getAttribute('data-id')], ev); else hideTip(); });
		svg.addEventListener('mouseleave', hideTip);
		svg.addEventListener('wheel', function(ev) {
			if (!ev.ctrlKey && !ev.metaKey) return;          // a plain wheel scrolls the page; ctrl + wheel (and a pinch) zooms
			ev.preventDefault();
			const r = svg.getBoundingClientRect();
			zoomBy(ev.deltaY < 0 ? 1.12 : 0.89, (ev.clientX - r.left) * lay.width / r.width, (ev.clientY - r.top) * lay.height / r.height);
		}, { passive: false });
		svg.addEventListener('pointerdown', function(ev) {
			if (ev.button !== 0) return;
			drag = { x: ev.clientX, y: ev.clientY, tx: tx, ty: ty, moved: false };
		});
		svg.addEventListener('pointermove', function(ev) {
			if (!drag) return;
			const dx = ev.clientX - drag.x, dy = ev.clientY - drag.y;
			if (!drag.moved && Math.abs(dx) + Math.abs(dy) < 4) return;
			drag.moved = true;
			svg.classList.add('pm-drag');
			hideTip();
			tx = drag.tx + dx; ty = drag.ty + dy;
			apply();
		});
		const end = function() { if (drag && drag.moved) svg.addEventListener('click', function stop(e) { e.stopPropagation(); svg.removeEventListener('click', stop, true); }, true);
			drag = null; svg.classList.remove('pm-drag'); };
		svg.addEventListener('pointerup', end);
		svg.addEventListener('pointercancel', end);
		svg.addEventListener('dblclick', function(ev) { if (!ev.target.closest('.nd')) { zoom = 1; tx = ty = 0; apply(); } });
	};
	const ro = (typeof ResizeObserver !== 'undefined') ? new ResizeObserver(function() {
		if (model && Math.abs((wrap.clientWidth || 0) - lastW) > 8) draw();
	}) : null;
	if (ro) ro.observe(wrap);
	return {
		node: wrap,
		update: function(x) {
			x = x || {};
			if (x.idx) idx = x.idx;
			if (x.match !== undefined) match = x.match;
			model = graphModel(idx, { changed: x.changed || {} });
			draw();
		},
		select: function(key, focus) { const id = nodeFor(key); select(id || key, false, focus); return id; },
		model: function() { return model; },
		layout: function() { return lay; },
		destroy: function() { if (ro) ro.disconnect(); }
	};
}

function originChip(o, count) {
	return E('span', { 'class': 'pm-chip pm-o-' + (o || 'unknown') }, [ count != null ? '%s %d'.format(originWord(o), count) : originWord(o) ]);
}

/* the ME list: grouped by class, filters by origin / hidden / refused / changed / search; calls o.onSelect(key) */
function listView(idx, o) {
	injectStyle();
	o = o || {};
	const node = E('div', { 'class': 'pm-list' });
	const open = {};
	let filt = {}, match = null, changed = {}, sel = null;
	const flags = function(me) {
		const k = meKey(me['class'], me.inst), out = [];
		if ((idx.refused[k] || []).length) out.push(E('span', { 'class': 'pm-chip pm-flag', 'title': _('The operator\'s request was refused') }, [ _('refused') ]));
		if (me.upload === false) out.push(E('span', { 'class': 'pm-chip pm-flag pm-hid' }, [ _('hidden') ]));
		if (changed[k]) out.push(E('span', { 'class': 'pm-chip pm-flag pm-chg' }, [ _('changed') ]));
		if (me.error) out.push(E('span', { 'class': 'pm-chip pm-flag' }, [ _('unreadable') ]));
		return out;
	};
	const keep = function(me) {
		const k = meKey(me['class'], me.inst);
		if (match && !match.has(k)) return false;
		if (filt.origin && me.origin !== filt.origin) return false;
		if (filt.hidden && me.upload !== false) return false;
		if (filt.refused && !(idx.refused[k] || []).length) return false;
		if (filt.changed && !changed[k]) return false;
		return true;
	};
	const filterBar = function() {
		const c = idx.s.counts || {};
		const btn = function(key, val, label, cls) {
			const on = filt[key] === val;
			return E('button', { 'class': 'pm-chip ' + cls, 'aria-pressed': on ? 'true' : 'false', 'click': function() {
				filt = on ? {} : { [key]: val };
				draw();
			} }, [ label ]);
		};
		const kids = [];
		[ 'olt', 'ours', 'onu', 'template', 'unknown' ].forEach(function(x) { if (c[x]) kids.push(btn('origin', x, '%s %d'.format(originWord(x), c[x]), 'pm-o-' + x)); });
		const k = counts(idx);
		if (k.hidden) kids.push(btn('hidden', true, _('Hidden %d').format(k.hidden), 'pm-flag pm-hid'));
		if (Object.keys(idx.refused).filter(function(x) { return idx.byKey[x]; }).length) kids.push(btn('refused', true, _('Refused %d').format(Object.keys(idx.refused).filter(function(x) { return idx.byKey[x]; }).length), 'pm-flag'));
		if (Object.keys(changed).length) kids.push(btn('changed', true, _('Changed %d').format(Object.keys(changed).length), 'pm-flag pm-chg'));
		return E('div', { 'class': 'pm-filters', 'role': 'group', 'aria-label': _('Filter the list') }, kids);
	};
	const draw = function() {
		const groups = {}, ord = [];
		(idx.s.mes || []).forEach(function(me) {
			if (!keep(me)) return;
			const c = me['class'];
			if (!groups[c]) { groups[c] = []; ord.push(c); }
			groups[c].push(me);
		});
		ord.sort(function(a, b) { return a - b; });
		const kids = [], box = E('div', { 'class': 'pm-scroll' });
		if (!ord.length) kids.push(E('div', { 'class': 'pm-empty' }, [ _('No managed entity matches.') ]));
		ord.forEach(function(c) {
			const m = classMeta(idx, c), list = groups[c];
			const many = list.length > 12 && !match && !filt.origin && !filt.refused && !filt.changed && !filt.hidden;
			const d = E('details', { 'class': 'pm-grp' }, [
				E('summary', {}, [ E('span', { 'class': 'n' }, [ String(c) ]), E('span', {}, [ shortLabel(c) || m.g988 || m.name || _('ME %d').format(c) ]),
					E('small', {}, [ m.g988 || m.name || '' ]), E('span', { 'class': 'n' }, [ '×%d'.format(list.length) ]) ])
			].concat(list.map(function(me) {
				const k = meKey(me['class'], me.inst);
				return E('button', { 'class': 'pm-row pm-o-' + me.origin, 'role': 'option', 'aria-selected': k === sel ? 'true' : 'false', 'data-key': k,
					'title': originWord(me.origin) + (me.origin_why ? ' — ' + me.origin_why : ''),
					'click': function() { if (o.onSelect) o.onSelect(k); } }, [
					E('span', { 'class': 'i' }, [ hex4(me.inst) ]), E('span', { 'class': 'sm' }, [ meSummary(idx, me) || '' ]), E('span', { 'class': 'fl' }, flags(me)) ]);
			})));
			if (open[c] != null ? open[c] : (!many || list.some(function(me) { return meKey(me['class'], me.inst) === sel; }))) d.open = true;
			d.addEventListener('toggle', function() { open[c] = d.open; });
			kids.push(d);
		});
		ppt.content(box, kids);
		ppt.content(node, [ filterBar(), box ]);
	};
	draw();
	return {
		node: node,
		update: function(x) {
			x = x || {};
			if (x.idx) idx = x.idx;
			if (x.match !== undefined) match = x.match;
			if (x.changed) changed = x.changed;
			if (x.sel !== undefined) sel = x.sel;
			if (x.filter !== undefined) filt = x.filter || {};
			draw();
		},
		select: function(key) {
			sel = key;
			if (key) { const c = key.split('/')[0]; open[c] = true; }
			draw();
			const r = node.querySelector('.pm-row[data-key="' + key + '"]');
			if (r && r.scrollIntoView) ppt.reveal(r, { block: 'nearest' });
		}
	};
}

function propsChips(p) {
	const NAMES = { R: _('readable'), W: _('writable'), S: _('set by create'), A: _('sends attribute value changes'), O: _('optional'),
		U: _('not in the MIB upload'), T: _('table'), P: _('no byte swap'), N: _('not supported'), E: _('excluded from the MIB upload'), Y: _('partly supported') };
	return E('span', { 'class': 'pr' }, String(p || '').split('').filter(function(ch) { return ch !== '-'; }).map(function(ch) {
		return E('span', { 'title': NAMES[ch] || ch }, [ ch ]);
	}));
}

/* the detail panel of one ME (or a ghost / a folded group: o.group = graph node); o.onSelect(key) follows a link,
 * o.changedAttrs = [n] to highlight, o.showTemplate = list the template's differing values */
function detailView(idx, key, o) {
	injectStyle();
	o = o || {};
	if (o.group && o.group.members) {
		const g = o.group;
		return E('div', { 'class': 'pm-detail', 'role': 'region', 'aria-label': _('Details') }, [
			E('h3', {}, [ g.title ]), E('div', { 'class': 'g' }, [ g.sub || '' ]),
			(g.refusedGroup || []).length ? gpon.notice('err', E('p', {}, [ _('The OLT addressed entities absent from this MIB. All those requests were refused.') ]), { icon: 'cross' }) : '',
			E('ul', {}, g.members.map(function(k) { const f = k.split('/'), ex = !!idx.byKey[k];
				return E('li', {}, [ E('button', { 'class': 'pm-link' + (ex ? '' : ' miss'), 'click': function() { if (o.onSelect) o.onSelect(k); } }, [ meName(idx, +f[0], +f[1]) ]),
					ex ? ' · ' + meSummary(idx, idx.byKey[k]) : ' · ' + _('not in the MIB') ]); }))
		]);
	}
	const me = idx.byKey[key];
	if (!me) {
		const c = key ? +key.split('/')[0] : null, i = key ? +key.split('/')[1] : null;
		const ref = (idx.refused[key] || []);
		const ptr = (idx.to[key] || []);
		const kids = [ E('h3', {}, [ key ? meName(idx, c, i) : _('Nothing selected') ]) ];
		if (key) {
			const st = ((idx.doc && idx.doc.mib && idx.doc.mib.stored) || []).filter(function(s) { return s && meKey(s['class'], s.inst) === key; })[0];
			kids.push(E('p', { 'class': 'g' }, [ st ? _('Kept as the OLT set it. It is not in the MIB the module uploads.')
				: _('This managed entity is not in the MIB.') ]));
			ref.forEach(function(r) { kids.push(gpon.notice('err', E('p', {}, [ _('The OLT sent %s on it: refused, %s (%d).').format(r.type, r.result_name || '?', r.result) +
				(r.count > 1 ? ' ' + N_(r.count, '(%d time)', '(%d times)').format(r.count) : '') ]), { icon: 'cross' })); });
			(o.chips || []).forEach(function(ch) {
				const r = ch.refusal;
				if (r) kids.push(gpon.notice('err', E('p', {}, [ _('The OLT request for %s (%s) was refused with %s (%d). G.988 requires a bridge port with the same ID as that ME. No such port exists.')
					.format(meName(idx, r['class'], r.inst), r.type, r.result_name || '?', r.result) ]), { icon: 'cross' }));
				else if (ch.key) kids.push(E('p', {}, [ _('It carries:') + ' ', E('button', { 'class': 'pm-link', 'click': function() { if (o.onSelect) o.onSelect(ch.key); } }, [ ch.title ]) ]));
			});
			if (ptr.length) {
				kids.push(E('h4', {}, [ _('Referenced by') ]));
				kids.push(E('ul', {}, ptr.map(function(l) { const f = l.from.split('/'); return E('li', {}, [ E('button', { 'class': 'pm-link', 'click': function() { if (o.onSelect) o.onSelect(l.from); } },
					[ meName(idx, +f[0], +f[1]) ]), ' ', l.attr ? _('(attribute %d)').format(l.attr) : _('(its own ID)') ]); })));
			}
		} else kids.push(E('p', { 'class': 'g' }, [ _('Select a box in the drawing or a row of the list.') ]));
		return E('div', { 'class': 'pm-detail', 'role': 'region', 'aria-label': _('Details') }, kids);
	}
	const c = +me['class'], m = classMeta(idx, c), chg = {};
	(o.changedAttrs || []).forEach(function(n) { chg[n] = true; });
	const lk = function(k, label) {
		const ex = !!idx.byKey[k];
		return E('button', { 'class': 'pm-link' + (ex ? '' : ' miss'), 'click': function() { if (o.onSelect) o.onSelect(k); } }, [ label ]);
	};
	const rows = meAttrs(idx, me).map(function(a) {
		let val;
		if (a.error) val = [ E('span', { 'class': 'pm-lock' }, [ _('unreadable: %s').format(a.error) ]) ];
		else if (!a.present) val = [ E('span', {}, [ _('not printed by omcid at this OMCC version') ]) ];
		else if (a.masked) val = [ E('span', {}, [ _('masked') ]) ];
		else if (a.kind === 'table') {
			val = [ E('span', {}, [ a.text ]) ];
			if (a.rows.length) val.push(E('ol', { 'class': 'rows' }, a.rows.map(function(r, k) {
				return E('li', {}, [ a.rowsText ? E('span', {}, [ a.rowsText[k] ]) : '', E('code', {}, [ r ]) ]); })));
		} else if (a.kind === 'ptr') val = [ lk(a.link.key, a.text), E('code', {}, [ a.raw ]) ];
		else val = [ a.text != null ? E('span', {}, [ a.text ]) : '', a.raw != null ? E('code', {}, [ a.raw ]) : '' ];
		return E('tr', { 'class': (a.present ? '' : 'np') + (chg[a.n] ? ' chg' : '') }, [
			E('td', { 'class': 'n' }, [ String(a.n) ]),
			E('td', { 'class': 'nm' }, [ a.name || '', E('small', {}, [ (a.size != null ? '%d B · '.format(a.size) : '') + (a.fmt || ''), ' ', propsChips(a.props),
				a.secret ? E('span', { 'class': 'pm-lock' }, [ ' ', _('credential') ]) : (a.cls === 'personal' ? E('span', { 'class': 'pm-lock' }, [ ' ', _('personal') ]) : '') ]) ]),
			E('td', {}, val)
		]);
	});
	const meta = [ originChip(me.origin) ];
	if (me.upload === false) meta.push(E('span', { 'class': 'pm-chip pm-flag pm-hid' }, [ _('hidden from the MIB upload') ]));
	(idx.refused[key] || []).forEach(function(r) { meta.push(E('span', { 'class': 'pm-chip pm-flag' }, [ _('%s refused: %s').format(r.type, r.result_name || r.result) ])); });
	if (me.alarms && /[1-9a-f]/.test(me.alarms)) meta.push(E('span', { 'class': 'pm-chip pm-flag' }, [ _('alarm bits set') ]));
	const kids = [
		E('h3', {}, [ shortLabel(c) || m.g988 || m.name || _('ME %d').format(c), E('code', {}, [ '%s · %d'.format(hex4(me.inst), me.inst) ]) ]),
		E('div', { 'class': 'g' }, [ _('ME %d · %s').format(c, m.g988 || m.name || '?') ]),
		E('div', { 'class': 'pm-meta' }, meta),
		me.origin_why ? E('p', { 'class': 'pm-note' }, [ _('Origin: %s').format(me.origin_why) ]) : '',
		me.error ? gpon.notice('err', E('p', {}, [ me.error ])) : '',
		E('table', { 'class': 'pm-at' }, [ E('thead', {}, [ E('tr', {}, [ E('th', { 'style': 'width:2.8em; white-space:nowrap' }, [ '#' ]), E('th', { 'style': 'width:38%' }, [ _('Attribute') ]),
			E('th', {}, [ _('Value') ]) ]) ]), E('tbody', {}, rows) ])
	];
	const refs = (idx.to[key] || []);
	if (refs.length) {
		kids.push(E('h4', {}, [ _('Referenced by') ]));
		kids.push(E('ul', {}, refs.map(function(l) { const f = l.from.split('/');
			return E('li', {}, [ lk(l.from, meName(idx, +f[0], +f[1])), ' ', l.attr ? _('attribute %d').format(l.attr) : _('(the same ID)') ]); })));
	}
	const t = me.template;
	if (t && t.diff && Object.keys(t.diff).length && o.showTemplate) {
		kids.push(E('h4', {}, [ _('Differs from the MIB template') ]));
		kids.push(E('ul', {}, Object.keys(t.diff).map(function(n) { const x = t.diff[n], a = attrMeta(idx, c, n, me.attrs[n]);
			return E('li', {}, [ '%s: '.format(a.name), x.unconverted ? _('(not compared)') : E('code', {}, [ x.raw == null ? _('masked') : x.raw ]), ' → ',
				E('code', {}, [ (me.attrs[n] || {}).raw || '' ]) ]); })));
	}
	kids.push(E('h4', {}, [ _('OMCI messages for this entity') ]));
	if (!me.history || !me.history.length)
		kids.push(E('p', { 'class': 'pm-note' }, [ (idx.s.recording && idx.s.recording.available) ? _('The OMCI recording holds no message about it.') : _('No OMCI recording is available.') ]));
	else {
		kids.push(E('ul', { 'class': 'pm-hist' }, me.history.map(function(h) {
			const who = { olt: _('operator'), ours: _('this firmware\'s tools'), onu: _('the module'), unpaired: _('answer') }[h.from] || h.from;
			const alines = (h.attrs || []).concat(h.reply || []).map(function(x) { return E('code', {}, [ 'attr %s %s'.format(x.n != null ? x.n : '?', x.text) + (x.secret ? '  🔒' : '') ]); });
			return E('li', {}, [
				E('div', { 'class': 'w' }, [ E('b', {}, [ h.type ]), E('span', {}, [ who ]), E('span', { 'class': 'pm-note', 'style': 'margin:0' }, [ '#%d · %s'.format(h.seq, h.t != null ? _('%d s after boot').format(h.t) : '?') ]),
					h.mask != null ? E('code', { 'style': 'display:inline' }, [ 'mask 0x%04x'.format(h.mask) ]) : '',
					h.result != null ? E('span', { 'class': h.result ? 'bad' : 'ok' }, [ h.result ? _('refused: %s (%d)').format(h.result_name || '?', h.result) : _('done') ]) : '' ]),
				alines.length ? E('div', { 'class': 'pm-hist-a' }, alines) : ''
			]);
		})));
		if (me.history_total > me.history.length)
			kids.push(E('p', { 'class': 'pm-note' }, [ _('%d older messages are in the recording.').format(me.history_total - me.history.length) ]));
	}
	return E('div', { 'class': 'pm-detail', 'role': 'region', 'aria-label': _('Details') }, kids);
}

return baseclass.extend({
	injectStyle: injectStyle,
	meIndex: meIndex, graphModel: graphModel, searchKeys: searchKeys, parseMeHash: parseMeHash, meHash: meHash, snapshotOf: snapshotOf,
	snapshotDiff: snapshotDiff, templateChanges: templateChanges, meName: meName, originChip: originChip,
	graphView: graphView, listView: listView, detailView: detailView
});
