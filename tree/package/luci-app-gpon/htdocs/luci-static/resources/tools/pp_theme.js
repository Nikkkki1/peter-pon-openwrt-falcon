// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';


const SERIES_LIGHT = [ '#2563eb', '#db2777', '#0d9488', '#b45309', '#7c3aed', '#16a34a', '#0e7490', '#dc2626' ];
const SERIES_DARK = [ '#60a5fa', '#f472b6', '#2dd4bf', '#fbbf24', '#a78bfa', '#4ade80', '#22d3ee', '#f87171' ];
const SEM_LIGHT = { ok: '#2e7d32', warn: '#ef6c00', err: '#c62828', primary: '#1976d2' };
const SEM_DARK = { ok: '#81c995', warn: '#fdd663', err: '#f28b82', primary: '#8ab4f8' };
/* the bootstrap tokens our CSS reads (grep var(--…) over luci-app-gpon's htdocs) */
const TOKENS = [ 'background-color-high', 'background-color-medium', 'text-color-highest', 'text-color-high', 'text-color-medium',
	'text-color-low', 'border-color-low', 'border-color-medium', 'primary-color-high', 'success-color-high', 'warn-color-high',
	'error-color-high', 'on-primary-color', 'on-success-color', 'on-warn-color', 'on-error-color' ];
/* WCAG AA is 4.5:1; the margins absorb the 8-bit rounding and the light tints (7-12 %) our cards and panels lay under text */
const TEXT_RATIO = 5.0, MUTED_RATIO = 5.4;

let styleEl = null, adapted = null, watching = false, fieldMemo = null;
const LANES = {
	'0': 'color-mix(in oklch, var(--primary-color-high, #1976d2) 45%, var(--success-color-high, #2e7d32))',
	'1': 'color-mix(in oklch, var(--warn-color-high, #ef6c00) 55%, var(--error-color-high, #c62828))',
	'2': 'var(--text-color-medium, #777)',
	'tv': 'color-mix(in oklch, var(--primary-color-high, #1976d2) 50%, var(--error-color-high, #c62828))'
};

const rgbaCache = {};
const D50_D65 = [ [ 0.9554734527, -0.0230985368, 0.0632593086 ], [ -0.0283697069, 1.0099954580, 0.0210413989 ],
	[ 0.0123140016, -0.0205076964, 1.3303659366 ] ];
const XYZ_SRGB = [ [ 3.2409699419, -1.5373831776, -0.4986107603 ], [ -0.9692436363, 1.8759675015, 0.0415550574 ],
	[ 0.0556300797, -0.2039769589, 1.0569715142 ] ];
const P3_XYZ = [ [ 0.4865709486, 0.2656676932, 0.1982172852 ], [ 0.2289745641, 0.6917385218, 0.0792869141 ],
	[ 0, 0.0451133819, 1.0439443689 ] ];
const R2020_XYZ = [ [ 0.6369580484, 0.1446169036, 0.1688809752 ], [ 0.2627002120, 0.6779980715, 0.0593017165 ],
	[ 0, 0.0280726930, 1.0609850577 ] ];

function mul(M, v) { return M.map(function(r) { return r[0] * v[0] + r[1] * v[1] + r[2] * v[2]; }); }
function srgbDecode(v) { const s = v < 0 ? -1 : 1, a = Math.abs(v); return s * (a <= 0.04045 ? a / 12.92 : Math.pow((a + 0.055) / 1.055, 2.4)); }
function srgbEncode(v) { const s = v < 0 ? -1 : 1, a = Math.abs(v); return s * (a <= 0.0031308 ? 12.92 * a : 1.055 * Math.pow(a, 1 / 2.4) - 0.055); }
function r2020Decode(v) { const A = 1.09929682680944, B = 0.018053968510807; return v < B * 4.5 ? v / 4.5 : Math.pow((v + A - 1) / A, 1 / 0.45); }
function fromLinear(l) { return l.map(function(x) { return srgbEncode(x) * 255; }); }
function fromXyz65(x) { return fromLinear(mul(XYZ_SRGB, x)); }
function fromOklab(L, a, b) {
	const l = Math.pow(L + 0.3963377774 * a + 0.2158037573 * b, 3), m = Math.pow(L - 0.1055613458 * a - 0.0638541728 * b, 3),
		s = Math.pow(L - 0.0894841775 * a - 1.2914855480 * b, 3);
	return fromLinear([ 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s, -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
		-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s ]);
}
function fromLab(L, a, b) {
	const e = 216 / 24389, k = 24389 / 27, fy = (L + 16) / 116, fx = fy + a / 500, fz = fy - b / 200;
	const x = Math.pow(fx, 3) > e ? Math.pow(fx, 3) : (116 * fx - 16) / k, y = L > k * e ? Math.pow(fy, 3) : L / k,
		z = Math.pow(fz, 3) > e ? Math.pow(fz, 3) : (116 * fz - 16) / k;
	return fromXyz65(mul(D50_D65, [ x * 0.3457 / 0.3585, y, z * (1 - 0.3457 - 0.3585) / 0.3585 ]));
}
function hue(s) {
	const m = String(s).match(/^(-?[\d.]+(?:e-?\d+)?)(deg|grad|rad|turn)?$/);
	if (!m) return s === 'none' ? 0 : NaN;
	const v = +m[1];
	return m[2] === 'rad' ? v * 180 / Math.PI : m[2] === 'grad' ? v * 0.9 : m[2] === 'turn' ? v * 360 : v;
}
function hslRgb(h, s, l) {
	h = ((h % 360) + 360) % 360;
	const f = function(n) { const k = (n + h / 30) % 12, a = s * Math.min(l, 1 - l); return l - a * Math.max(-1, Math.min(k - 3, 9 - k, 1)); };
	return [ f(0) * 255, f(8) * 255, f(4) * 255 ];
}

function parse(c) {
	c = String(c == null ? '' : c).trim().toLowerCase();
	if (c === 'transparent') return [ 0, 0, 0, 0 ];
	if (c === 'black') return [ 0, 0, 0, 1 ];
	if (c === 'white') return [ 255, 255, 255, 1 ];
	let m = c.match(/^#([0-9a-f]{3,8})$/);
	if (m) {
		let h = m[1];
		if (h.length === 3 || h.length === 4) h = h.split('').map(function(x) { return x + x; }).join('');
		if (h.length !== 6 && h.length !== 8) return null;
		return [ parseInt(h.substr(0, 2), 16), parseInt(h.substr(2, 2), 16), parseInt(h.substr(4, 2), 16), h.length === 8 ? parseInt(h.substr(6, 2), 16) / 255 : 1 ];
	}
	m = c.match(/^([a-z0-9-]+)\(\s*([^()]*)\)$/);
	if (!m) return null;
	const fn = m[1], body = m[2].split('/');
	if (body.length > 2) return null;
	let comps = body[0].trim().split(/\s*,\s*|\s+/).filter(function(x) { return x !== ''; });
	let al = body.length === 2 ? body[1].trim() : null;
	let space = null;
	if (fn === 'color') {
		space = comps.shift();
		if (/^(srgb|srgb-linear|display-p3|rec2020|xyz|xyz-d50|xyz-d65)$/.test(space || '') === false) return null;
	}
	if (al === null && comps.length === 4 && /^(rgba?|hsla?)$/.test(fn))
		al = comps.pop();
	if (comps.length !== 3) return null;
	/* a component: 'none' = 0, a percentage scaled by pct (the 100 % value), else the number */
	const num = function(s, pct) {
		if (s === 'none') return 0;
		const p = /%$/.test(s), v = parseFloat(s);
		if (!/^-?[\d.]+(?:e-?\d+)?%?$/.test(s) || !isFinite(v)) return NaN;
		return p ? v / 100 * pct : v;
	};
	const a = al === null ? 1 : num(al, 1);
	let rgb;
	switch (fn) {
	case 'rgb': case 'rgba':
		rgb = comps.map(function(x) { return num(x, 255); });
		break;
	case 'hsl': case 'hsla':
		rgb = hslRgb(hue(comps[0]), num(comps[1], 100) / 100, num(comps[2], 100) / 100);
		break;
	case 'hwb': {
		let w = num(comps[1], 100) / 100, b = num(comps[2], 100) / 100;
		if (w + b >= 1) { const g = w / (w + b) * 255; rgb = [ g, g, g ]; break; }
		rgb = hslRgb(hue(comps[0]), 1, 0.5).map(function(x) { return (x / 255 * (1 - w - b) + w) * 255; });
		break;
	}
	case 'color': {
		const v = comps.map(function(x) { return num(x, 1); });
		if (space === 'srgb') rgb = v.map(function(x) { return x * 255; });
		else if (space === 'srgb-linear') rgb = fromLinear(v);
		else if (space === 'display-p3') rgb = fromXyz65(mul(P3_XYZ, v.map(srgbDecode)));
		else if (space === 'rec2020') rgb = fromXyz65(mul(R2020_XYZ, v.map(r2020Decode)));
		else if (space === 'xyz-d50') rgb = fromXyz65(mul(D50_D65, v));
		else rgb = fromXyz65(v);
		break;
	}
	case 'lab':
		rgb = fromLab(num(comps[0], 100), num(comps[1], 125), num(comps[2], 125));
		break;
	case 'lch': {
		const h = hue(comps[2]) * Math.PI / 180, C = num(comps[1], 150);
		rgb = fromLab(num(comps[0], 100), C * Math.cos(h), C * Math.sin(h));
		break;
	}
	case 'oklab':
		rgb = fromOklab(num(comps[0], 1), num(comps[1], 0.4), num(comps[2], 0.4));
		break;
	case 'oklch': {
		const h = hue(comps[2]) * Math.PI / 180, C = num(comps[1], 0.4);
		rgb = fromOklab(num(comps[0], 1), C * Math.cos(h), C * Math.sin(h));
		break;
	}
	default:
		return null;
	}
	if (rgb.concat([ a ]).some(function(x) { return typeof x !== 'number' || !isFinite(x); }))
		return null;
	return rgb.map(function(x) { return Math.max(0, Math.min(255, x)); }).concat([ Math.max(0, Math.min(1, a)) ]);
}

function rgba(c) {
	const k = String(c == null ? '' : c);
	if (!(k in rgbaCache))
		rgbaCache[k] = parse(k);
	return rgbaCache[k];
}

/* [r, g, b, a] -> the string getComputedStyle() gives for a legacy colour ('rgb(1, 2, 3)' / 'rgba(1, 2, 3, 0.5)') */
function str(v) {
	return (v[3] === undefined || v[3] >= 1) ? 'rgb(' + Math.round(v[0]) + ', ' + Math.round(v[1]) + ', ' + Math.round(v[2]) + ')' :
		'rgba(' + Math.round(v[0]) + ', ' + Math.round(v[1]) + ', ' + Math.round(v[2]) + ', ' + (+v[3].toFixed(3)) + ')';
}

/* a over b (b taken opaque); an unparseable a is no layer, an unparseable b is white */
function over(a, b) {
	const x = rgba(a), y = rgba(b) || [ 255, 255, 255, 1 ];
	if (!x)
		return str(y.slice(0, 3));
	return str([ 0, 1, 2 ].map(function(i) { return x[i] * x[3] + y[i] * (1 - x[3]); }));
}

function mix(a, b, t) {                /* t of b into a */
	const x = rgba(a) || rgba(b), y = rgba(b) || x;
	return str([ 0, 1, 2 ].map(function(i) { return x[i] * (1 - t) + y[i] * t; }));
}

function lum(c) {
	const v = (rgba(c) || [ 255, 255, 255 ]).slice(0, 3).map(function(x) {
		x = x / 255;
		return x <= 0.03928 ? x / 12.92 : Math.pow((x + 0.055) / 1.055, 2.4);
	});
	return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2];
}

function contrast(a, b) {
	const x = lum(a), y = lum(b);
	return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05);
}

/* c as TEXT on bg: unchanged when it already reads (>= ratio), else moved toward black (light bg) / white (dark bg) in 4 % steps */
function safeText(c, bg, ratio) {
	ratio = ratio || TEXT_RATIO;
	c = over(c, bg);
	if (contrast(c, bg) >= ratio)
		return c;
	const to = lum(bg) > 0.18 ? 'rgb(0,0,0)' : 'rgb(255,255,255)';
	for (let t = 0.04; t < 1; t += 0.04) {
		const m = mix(c, to, t);
		if (contrast(m, bg) >= ratio)
			return m;
	}
	return to;
}

/* how much of the text colour muted text keeps (percent): fg faded toward bg as far as MUTED_RATIO allows, at most 45 % */
function mutedKeep(fg, bg) {
	let keep = 100;
	for (let t = 0.05; t <= 0.451; t += 0.05) {
		if (contrast(mix(fg, bg, t), bg) < MUTED_RATIO)
			break;
		keep = Math.round((1 - t) * 100);
	}
	return keep;
}

/* muted TEXT in CSS: the theme's own text colour (--text-color-high: the theme's variable on bootstrap / footstrap, the derived
 * one on a theme without it, currentColor when nothing could be read), partly transparent over whatever it is drawn on — no
 * colour READ picks the colour, a read only picks how much of it to keep (>= 55 %), so muted text can never come out in the
 * background's own colour. An absolute base, not currentColor: muted text inside muted text is not faded twice. */
function mutedCss(keep) {
	return 'color-mix(in srgb, var(--text-color-high, currentColor) ' + keep + '%, transparent)';
}

function alpha(c, a) {
	const v = rgba(c);
	if (!v)
		return c;
	return 'rgba(' + Math.round(v[0]) + ',' + Math.round(v[1]) + ',' + Math.round(v[2]) + ',' + a + ')';
}

function viewRoot() {
	return (typeof document !== 'undefined') ? (document.getElementById('view') || document.body) : null;
}

/* the effective opaque background under el: translucent layers composited over the first opaque ancestor; null when no layer
 * could be read (every background unparseable) */
function pageBg(el) {
	const layers = [];
	let base = null, read = 0;
	for (let n = (el && el.isConnected) ? el : document.body; n && n.nodeType === 1; n = n.parentNode) {
		const c = rgba(getComputedStyle(n).backgroundColor);
		if (!c)
			continue;
		read++;
		if (c[3] >= 0.999) {
			base = str(c);
			break;
		}
		if (c[3] > 0)
			layers.push(str(c));
	}
	if (!read)
		return null;
	base = base || 'rgb(255, 255, 255)';
	for (let i = layers.length - 1; i >= 0; i--)
		base = over(layers[i], base);
	return base;
}

/* the page's light/dark state WITHOUT a colour read: the theme's own attribute on <html> (bootstrap and footstrap:
 * data-darkmode; data-bs-theme / data-theme), else the browser's prefers-color-scheme */
function darkHint() {
	const h = document.documentElement;
	const dm = h.getAttribute('data-darkmode');
	if (dm === 'true' || dm === 'false')
		return dm === 'true';
	const th = h.getAttribute('data-bs-theme') || h.getAttribute('data-theme');
	if (th === 'dark' || th === 'light')
		return th === 'dark';
	return !!(window.matchMedia && window.matchMedia('(prefers-color-scheme: dark)').matches);
}

const PROBE_CSS = 'position:absolute;width:0;height:0;overflow:hidden;visibility:hidden;pointer-events:none';

function hostOf(el) {
	return (el && el.isConnected) ? el : (viewRoot() || document.body);
}

function readColor(host, expr) {
	const p = document.createElement('span');
	p.setAttribute('aria-hidden', 'true');
	p.style.cssText = PROBE_CSS;
	p.style.color = expr;
	if (!p.style.color)
		return null;
	host.appendChild(p);
	const v = rgba(getComputedStyle(p).color);
	p.remove();
	return v ? str(v) : null;
}

/* does a read return what was written? Two known colours on ONE element, read back exactly — a probe whose colour is
 * overridden (an !important rule, a stale copy, a lying getComputedStyle) fails; then no probe read is trusted this pass */
function probeHonest(host) {
	const p = document.createElement('span');
	p.setAttribute('aria-hidden', 'true');
	p.style.cssText = PROBE_CSS;
	host.appendChild(p);
	let ok = true;
	[ [ 1, 2, 3 ], [ 4, 5, 6 ] ].forEach(function(want) {
		p.style.color = 'rgb(' + want.join(', ') + ')';
		const got = rgba(getComputedStyle(p).color);
		if (!got || got[3] !== 1 || want.some(function(x, i) { return Math.abs(got[i] - x) > 0.5; }))
			ok = false;
	});
	p.remove();
	return ok;
}

/* the theme's own value of a token, read OUTSIDE our rule (on #view's parent), '' when the theme does not define it */
function themeToken(name) {
	const root = viewRoot();
	const host = (root && root.parentElement) || document.documentElement;
	return getComputedStyle(host).getPropertyValue('--' + name).trim();
}

function ink(c, bg) {
	const x = over(c, bg || 'rgb(255, 255, 255)');
	return contrast(x, 'rgb(255, 255, 255)') >= contrast(x, 'rgb(24, 26, 30)') ? 'rgb(255, 255, 255)' : 'rgb(24, 26, 30)';
}

/* the adapted values: { set: { token: value } for the tokens the theme lacks, pp: { --pp-*: value }, dark, reliable } */
function derive() {
	const root = viewRoot();
	const has = {};
	TOKENS.forEach(function(k) { has[k] = themeToken(k) !== ''; });
	const outside = (root && root.parentElement) || document.body;
	const honest = probeHonest(outside);
	/* a token as a colour: its substituted text when that parses (a plain hex / rgb chain), else the probe (color-mix(),
	 * relative colours) — only when the probe is honest */
	const tok = function(k) {
		const v = rgba(themeToken(k));
		if (v)
			return str(v);
		return honest ? readColor(outside, 'var(--' + k + ')') : null;
	};
	let bg = has['background-color-high'] ? tok('background-color-high') : null;
	if (!bg || rgba(bg)[3] < 0.5)
		bg = pageBg(root);
	let fg = has['text-color-high'] ? tok('text-color-high') : null;
	if (!fg) {
		const c = rgba(getComputedStyle(root).color);
		fg = c && bg ? over(str(c), bg) : null;
	}
	/* RELIABLE: both read, and the theme's text reads on the theme's background (a theme's own text below 3:1 on its own
	 * surface is a broken read, not a design) */
	const reliable = !!(bg && fg && contrast(over(fg, bg), bg) >= 3);
	const dark = reliable ? lum(bg) < 0.2 : darkHint();
	const S = dark ? SEM_DARK : SEM_LIGHT;
	if (!reliable)
		return unreliable(has, S, dark);
	fg = over(fg, bg);
	let link = null;
	if (!has['primary-color-high']) {
		const a = document.createElement('a');
		a.href = '#';
		a.style.cssText = 'position:absolute;visibility:hidden;pointer-events:none';
		root.appendChild(a);
		link = rgba(getComputedStyle(a).color) ? over(getComputedStyle(a).color, bg) : null;
		a.remove();
		/* a link colour too close to the text colour (an unstyled link) or too weak to be seen as a line: the set's own */
		if (!link || contrast(link, bg) < 3 || contrast(link, fg) < 1.3)
			link = S.primary;
	}
	const set = {};
	const val = {
		'background-color-high': bg,
		'background-color-medium': mix(bg, fg, 0.04),
		'text-color-highest': fg,
		'text-color-high': fg,
		'text-color-medium': mix(fg, bg, 1 - mutedKeep(fg, bg) / 100),
		'text-color-low': mix(fg, bg, 0.55),
		'border-color-low': alpha(fg, 0.2),
		'border-color-medium': alpha(fg, 0.35),
		'primary-color-high': link || S.primary,
		'success-color-high': S.ok,
		'warn-color-high': S.warn,
		'error-color-high': S.err
	};
	val['on-primary-color'] = ink(val['primary-color-high'], bg);
	val['on-success-color'] = ink(val['success-color-high'], bg);
	val['on-warn-color'] = ink(val['warn-color-high'], bg);
	val['on-error-color'] = ink(val['error-color-high'], bg);
	TOKENS.forEach(function(k) {
		if (!has[k])
			set[k] = val[k];
	});
	/* the text-safe colours, from the EFFECTIVE tokens (the theme's where it has them and they can be read) */
	const eff = function(k) { return (has[k] && tok(k)) || val[k]; };
	const pp = {
		'pp-bg': bg,
		'pp-fg': 'var(--text-color-high, currentColor)',
		'pp-dark': dark ? '1' : '0',
		'pp-pole': dark ? 'rgb(255,255,255)' : 'rgb(0,0,0)',
		'pp-ok-fg': safeText(eff('success-color-high'), bg),
		'pp-warn-fg': safeText(eff('warn-color-high'), bg),
		'pp-err-fg': safeText(eff('error-color-high'), bg),
		'pp-info-fg': safeText(eff('primary-color-high'), bg),
		'pp-muted-fg': mutedCss(mutedKeep(fg, bg))
	};
	return { set: set, pp: pp, dark: dark, bg: bg, fg: fg, reliable: true };
}

/* nothing could be read with confidence: CSS that needs no read — text in the colour it inherits (currentColor) or a mix of a
 * semantic colour INTO it, so every text colour stays on the readable side of the theme's own text */
function unreliable(has, S, dark) {
	const cur = function(p) { return p >= 100 ? 'currentColor' : 'color-mix(in srgb, currentColor ' + p + '%, transparent)'; };
	const sem = function(k, d) { return 'color-mix(in srgb, var(--' + k + ', ' + d + ') 60%, currentColor)'; };
	const val = {
		'background-color-high': 'transparent',
		'background-color-medium': cur(4),
		'text-color-highest': 'currentColor',
		'text-color-high': 'currentColor',
		'text-color-medium': cur(78),
		'text-color-low': cur(45),
		'border-color-low': cur(20),
		'border-color-medium': cur(35),
		'primary-color-high': S.primary,
		'success-color-high': S.ok,
		'warn-color-high': S.warn,
		'error-color-high': S.err,
		'on-primary-color': ink(S.primary, dark ? 'rgb(24,26,30)' : 'rgb(255,255,255)'),
		'on-success-color': ink(S.ok, dark ? 'rgb(24,26,30)' : 'rgb(255,255,255)'),
		'on-warn-color': ink(S.warn, dark ? 'rgb(24,26,30)' : 'rgb(255,255,255)'),
		'on-error-color': ink(S.err, dark ? 'rgb(24,26,30)' : 'rgb(255,255,255)')
	};
	const set = {};
	TOKENS.forEach(function(k) {
		if (!has[k])
			set[k] = val[k];
	});
	const pp = {
		'pp-bg': has['background-color-high'] ? 'var(--background-color-high)' : (dark ? 'rgb(24,26,30)' : 'rgb(255,255,255)'),
		'pp-fg': 'var(--text-color-high, currentColor)',
		'pp-dark': dark ? '1' : '0',
		'pp-pole': dark ? 'rgb(255,255,255)' : 'rgb(0,0,0)',
		'pp-ok-fg': sem('success-color-high', S.ok),
		'pp-warn-fg': sem('warn-color-high', S.warn),
		'pp-err-fg': sem('error-color-high', S.err),
		'pp-info-fg': sem('primary-color-high', S.primary),
		'pp-muted-fg': mutedCss(78)
	};
	return { set: set, pp: pp, dark: dark, bg: null, fg: null, reliable: false };
}

const cssKeys = {};
function css(key, rules, first) {
	if (cssKeys[key] || typeof document === 'undefined')
		return false;
	cssKeys[key] = true;
	if (first)
		first();
	document.querySelector('head').appendChild(E('style', { 'type': 'text/css' }, rules));
	return true;
}

function adapt() {
	if (typeof document === 'undefined' || !document.head || !viewRoot())
		return null;
	if (!styleEl) {
		styleEl = document.createElement('style');
		styleEl.id = 'pp-theme-adapter';
		styleEl.setAttribute('type', 'text/css');
	}
	/* measure with our rule OUT of the cascade, so a re-adaptation after a theme change never reads its own values */
	if (styleEl.parentNode)
		styleEl.parentNode.removeChild(styleEl);
	const d = derive();
	const decl = [];
	Object.keys(d.set).forEach(function(k) { decl.push('--' + k + ':' + d.set[k]); });
	Object.keys(d.pp).forEach(function(k) { decl.push('--' + k + ':' + d.pp[k]); });
	Object.keys(LANES).forEach(function(k) { decl.push('--pp-lane-' + k + ':' + LANES[k]); });
	styleEl.textContent = '#view, #modal_overlay { ' + decl.join('; ') + ' }';
	styleEl.setAttribute('data-reliable', d.reliable ? '1' : '0');
	document.head.appendChild(styleEl);
	adapted = d;
	fieldMemo = null;   /* (a theme change: fieldLook() reads the select again) */
	if (!watching) {
		watching = true;
		watch(function() { adapt(); }, { global: true });
	}
	return d;
}

let tokMemo = null, tokPerEl = false;
function tokens(el) {
	const root = (el && el.isConnected && el.closest) ? (el.closest('#view, #modal_overlay') || document.body) : null;
	if (root && tokMemo && tokMemo.has(root))
		return tokMemo.get(root);
	tokPerEl = false;
	const t = tokensAt(el);
	if (root && !tokPerEl) {
		if (!tokMemo) {
			tokMemo = new Map();
			window.setTimeout(function() { tokMemo = null; }, 0);
		}
		tokMemo.set(root, t);
	}
	return t;
}

function tokensAt(el) {
	if (!adapted)
		adapt();
	const t = {};
	const host = hostOf(el);
	const cs = getComputedStyle(host);
	let honest = null;
	/* a token's colour inside el: its substituted text when that parses (what the theme and our adapter rule mostly hold: a hex,
	 * an rgb()), else a probe read (color-mix(), relative colours, currentColor) when the probe is honest; null when unknown */
	const val = function(name) {
		const raw = cs.getPropertyValue('--' + name).trim();
		if (!raw)
			return null;
		const v = rgba(raw);
		if (v)
			return str(v);
		if (honest === null)
			honest = probeHonest(host);
		return honest ? readColor(host, 'var(--' + name + ')') : null;
	};
	t.bg = val('background-color-high');
	if (!t.bg || rgba(t.bg)[3] < 0.5) {
		tokPerEl = !(adapted && adapted.reliable);
		t.bg = tokPerEl ? pageBg(el) : adapted.bg;
	}
	const bgKnown = !!t.bg;
	t.dark = bgKnown ? lum(t.bg) < 0.2 : darkHint();
	const F = t.dark ?
		{ fg: '#e8eaed', fg2: '#c4c7cc', muted: '#9aa0a6', faint: '#5f6368', border: '#3c4043', primary: '#8ab4f8', ok: '#81c995', warn: '#fdd663', err: '#f28b82' } :
		{ fg: '#1f2328', fg2: '#3c4043', muted: '#5f6368', faint: '#9aa0a6', border: '#d0d7de', primary: '#1976d2', ok: '#2e7d32', warn: '#ef6c00', err: '#c62828' };
	if (!bgKnown)
		t.bg = t.dark ? 'rgb(24, 26, 30)' : 'rgb(255, 255, 255)';
	const get = function(name, d) { return val(name) || str(rgba(d)); };
	t.bg2 = over(get('background-color-medium', t.bg), t.bg);
	t.fg = get('text-color-highest', F.fg);
	t.fg2 = get('text-color-high', F.fg2);
	t.muted = val('pp-muted-fg') || val('text-color-medium');
	t.muted = t.muted ? over(t.muted, t.bg) : str(rgba(F.muted));
	t.faint = get('text-color-low', F.faint);
	t.border = get('border-color-medium', F.border);
	t.primary = get('primary-color-high', F.primary);
	t.onPrimary = get('on-primary-color', '#fff');
	t.ok = get('success-color-high', F.ok);
	t.warn = get('warn-color-high', F.warn);
	t.err = get('error-color-high', F.err);
	t.info = t.primary;
	t.okFg = val('pp-ok-fg') || safeText(t.ok, t.bg);
	t.warnFg = val('pp-warn-fg') || safeText(t.warn, t.bg);
	t.errFg = val('pp-err-fg') || safeText(t.err, t.bg);
	t.infoFg = val('pp-info-fg') || safeText(t.primary, t.bg);
	/* the last guard: page text that does not read on the page background (contrast < 3), or no background known, is a broken
	 * input, not a design — the theme-independent set takes over for everything drawn as text, line or mark, so a diagram can
	 * never come out in the background's own colour; t.reliable says which it was */
	t.reliable = bgKnown && contrast(over(t.fg, t.bg), t.bg) >= 3 && contrast(t.muted, t.bg) >= 3;
	if (!t.reliable) {
		t.fg = F.fg; t.fg2 = F.fg2; t.muted = F.muted; t.faint = F.faint; t.border = F.border;
		t.primary = t.info = F.primary; t.ok = F.ok; t.warn = F.warn; t.err = F.err;
		t.okFg = safeText(F.ok, t.bg); t.warnFg = safeText(F.warn, t.bg); t.errFg = safeText(F.err, t.bg); t.infoFg = safeText(F.primary, t.bg);
	}
	t.mutedFg = t.muted;
	const def = t.dark ? SERIES_DARK : SERIES_LIGHT;
	t.series = def.map(function(c, i) { return (t.reliable && val('pp-series-' + i)) || str(rgba(c)); });
	/* O-states, as pp_metrics' pon.state bands: O5 ok, O6/O7 error, O1-O4 the way there (a ramp of the primary), O0 faint */
	t.state = { 0: t.faint, 1: alpha(t.primary, 0.30), 2: alpha(t.primary, 0.45), 3: alpha(t.primary, 0.60), 4: alpha(t.primary, 0.78),
		5: t.ok, 6: t.err, 7: t.err };
	t.alpha = alpha;
	/* text on a filled colour c (an rgba over the page background `under`): near-black or near-white, whichever reads better */
	t.ink = function(c, under) {
		const x = over(c, under || t.bg);
		return lum(x) > 0.36 ? 'rgb(24,26,30)' : 'rgb(255,255,255)';
	};
	return t;
}

/* the theme's own field look: a <select class="cbi-input-select"> in a form row's markup, read once per theme */
function fieldLook() {
	if (fieldMemo)
		return fieldMemo;
	const root = viewRoot();
	if (!root || typeof getComputedStyle !== 'function')
		return { reliable: false, vars: {} };
	const sel = document.createElement('select');
	sel.className = 'cbi-input-select';
	sel.appendChild(document.createElement('option')).textContent = 'x';
	const fld = document.createElement('div');
	fld.className = 'cbi-value-field';
	fld.appendChild(sel);
	const row = document.createElement('div');
	row.className = 'cbi-value';
	row.appendChild(fld);
	const box = document.createElement('div');
	box.className = 'cbi-section';
	box.setAttribute('aria-hidden', 'true');
	box.style.cssText = 'position:absolute;left:-9999px;top:0;width:40em;visibility:hidden;pointer-events:none';
	box.appendChild(row);
	root.appendChild(box);
	const cs = getComputedStyle(sel);
	const side = [ 'Top', 'Right', 'Bottom', 'Left' ];
	const bg = rgba(cs.backgroundColor), fg = rgba(cs.color);
	const bc = side.map(function(k) { return rgba(cs['border' + k + 'Color']); });
	const look = {
		'--pp-field-bw': side.map(function(k) { return cs['border' + k + 'Width']; }).join(' '),
		'--pp-field-bs': side.map(function(k) { return cs['border' + k + 'Style']; }).join(' '),
		'--pp-field-r': cs.borderTopLeftRadius,
		'--pp-field-h': cs.height,
		'--pp-field-pad': [ cs.paddingTop, cs.paddingRight, cs.paddingBottom, cs.paddingLeft ].join(' '),
		'--pp-field-fs': cs.fontSize
	};
	const under = pageBg(fld);
	const honest = probeHonest(root);
	box.remove();
	const ok = honest && !!bg && !!fg && bc.every(function(c) { return !!c; }) && !!under &&
		contrast(over(str(fg), over(str(bg), under)), over(str(bg), under)) >= 4.5;
	if (!ok) {
		fieldMemo = { reliable: false, vars: {} };
		return fieldMemo;
	}
	look['--pp-field-bg'] = str(bg);
	look['--pp-field-fg'] = str(fg);
	look['--pp-field-bc'] = bc.map(str).join(' ');
	fieldMemo = { reliable: true, vars: look };
	return fieldMemo;
}

function reducedMotion() {
	return !!(window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches);
}

/* the page now on screen: footstrap's SPA router keeps this module across navigations and re-points L.env.dispatchpath */
function pageKey() {
	return (typeof L !== 'undefined' && L.env && L.env.dispatchpath || []).join('/');
}

/* opts.global: the watcher lives as long as the document (the adapter's own; the Overview card, built once). Otherwise it is
 * page-owned (own() below: let go once another page is shown, or opts.node has been in the document and left it — a second visit
 * of the same page; see pp_live.js: a dead page's watchers used to pile up on <html> with every SPA visit). The attributes are
 * the ones footstrap writes on <html> when an Appearance choice changes live — its own watcher's list (fs-prefs.js
 * watchThemeColor: style, class, data-darkmode, data-palette, data-wallpaper) — and data-theme (bootstrap's dark mode). */
function watch(fn, opts) {
	opts = opts || {};
	let live = true;
	const run = function() {
		if (!opts.global)
			ownedSweep();
		if (live)
			fn();
	};
	const mo = new MutationObserver(run);
	mo.observe(document.documentElement, { attributes: true,
		attributeFilter: [ 'data-darkmode', 'data-theme', 'data-palette', 'data-wallpaper', 'class', 'style' ] });
	const mq = window.matchMedia ? window.matchMedia('(prefers-color-scheme: dark)') : null;
	if (mq && mq.addEventListener)
		mq.addEventListener('change', run);
	const stop = function() {
		live = false;
		mo.disconnect();
		if (mq && mq.removeEventListener)
			mq.removeEventListener('change', run);
	};
	return opts.global ? stop : own(stop, { node: opts.node });
}

/* page-owned listeners (on() above): a view re-instantiated by footstrap's SPA router in the same document left every window /
 * document listener it added behind, each holding its whole view (DOM, charts, documents). Only the page-owned are listed. */
const owned = [];
/* NODE_GRACE_MS: a node that never reached the document within this long after the add is taken as gone (a view inserts its root
 * right after render(); a listener whose node is still waiting stays) */
const NODE_GRACE_MS = 5000;
function ownedStale(e) {
	if (e.key !== pageKey())
		return true;
	if (!e.node)
		return false;
	if (e.node.isConnected) {
		e.seen = true;
		return false;
	}
	return e.seen || Date.now() - e.t0 > NODE_GRACE_MS;
}
function ownedSweep() {
	for (let i = owned.length - 1; i >= 0; i--)
		if (ownedStale(owned[i]))
			owned[i].stop();
	ownedWatch();
}
/* while anything page-owned is held, every change of the document sweeps too — what nothing else would call again (an
 * observer: Under the hood's IntersectionObserver kept its whole left view alive across in-page navigation) is let go when the
 * next page replaces the content */
const ownMo = (typeof MutationObserver !== 'undefined') ? new MutationObserver(function() { ownedSweep(); }) : null;
let ownWatching = false, ownView = null;
function ownedWatch() {
	const want = owned.length > 0, view = want ? document.getElementById('view') : null;
	if (!ownMo || (want === ownWatching && view === ownView))
		return;
	ownMo.disconnect();
	ownWatching = want;
	ownView = view;
	if (!want)
		return;
	if (view && view.parentNode) {
		ownMo.observe(view, { childList: true });
		ownMo.observe(view.parentNode, { childList: true });
	}
	else
		ownMo.observe(document.documentElement, { childList: true, subtree: true });
}
/* a page-owned resource other than a listener (an observer): stop() runs once, when another page is shown or opts.node has been in
 * the document and left it */
function own(stop, opts) {
	opts = opts || {};
	const e = { key: pageKey(), node: opts.node || null, seen: false, t0: Date.now(), stop: null };
	e.stop = function() {
		const i = owned.indexOf(e);
		if (i < 0)
			return;
		owned.splice(i, 1);
		stop();
	};
	ownedSweep();
	owned.push(e);
	ownedWatch();
	return e.stop;
}
function on(target, type, fn, opts) {
	opts = opts || {};
	const lo = { passive: !!opts.passive, capture: !!opts.capture };
	const e = { key: opts.global ? null : pageKey(), node: opts.node || null, seen: false, t0: Date.now(), stop: null };
	const run = function(ev) {
		ownedSweep();
		if (e.key !== null && owned.indexOf(e) < 0)
			return;                                     /* this one was stale: the sweep removed it */
		fn(ev);
	};
	e.stop = function() {
		target.removeEventListener(type, run, lo);
		const i = owned.indexOf(e);
		if (i >= 0)
			owned.splice(i, 1);
	};
	ownedSweep();
	target.addEventListener(type, run, lo);
	if (e.key !== null)
		owned.push(e);
	ownedWatch();
	return e.stop;
}

/* ---------------------------------------------------------------- drawings in a folded section
 * A section card the reader folded (pp_pages.js folds(): the card carries ppg-folded and hides its body) shows none of its
 * drawings, so they are not drawn while it stays folded. shown(node, fn) -> a function that runs fn at once when node is not in a
 * folded card, and otherwise keeps it for that card (one per node: the last asked); unfolded(card), called when the card is shown
 * again, runs what it kept, once, and fn reads the data of that moment. The card holds them weakly: a page left while a card is
 * folded takes its drawings with it. */
const FOLDED_CARD = '.ppg-folded';
const parked = new WeakMap();                  /* a folded card -> Map(node -> fn) */
function shown(node, fn) {
	return function() {
		const card = (node && node.closest) ? node.closest(FOLDED_CARD) : null;
		if (!card) {
			fn();
			return;
		}
		let m = parked.get(card);
		if (!m)
			parked.set(card, m = new Map());
		m.set(node, fn);
	};
}
function unfolded(card) {
	const m = parked.get(card);
	if (!m)
		return;
	parked.delete(card);
	m.forEach(function(fn, node) {
		if (node.isConnected && !node.closest(FOLDED_CARD))
			fn();
	});
}

const keep = { at: null };
const keepMo = (typeof MutationObserver !== 'undefined') ? new MutationObserver(settle) : null;

function liveView() {
	return Array.prototype.find.call(document.querySelectorAll('#view'), function(v) { return !v.closest('.fs-staging'); }) || null;
}
/* the element whose scroll position the reader moves: a scrolling column holding #view, else the window (null) */
function pageScroller(view) {
	for (let n = view.parentElement; n && n !== document.body && n !== document.documentElement; n = n.parentElement) {
		const oy = window.getComputedStyle(n).overflowY;
		if ((oy === 'auto' || oy === 'scroll') && n.scrollHeight > n.clientHeight + 1)
			return n;
	}
	return null;
}
function pinned(el) {
	for (let n = el; n && n.nodeType === 1 && n !== document.body; n = n.parentElement) {
		const p = window.getComputedStyle(n).position;
		if (p === 'sticky' || p === 'fixed')
			return n;
	}
	return null;
}
/* -> the reference: the elements of #view at the reading line and at a quarter, half and three quarters of the window below it
 * (the reader's line itself first: one of them that a replacement takes away is stood in for by the next), each with its top and
 * its path back to #view (each step's tag and index) */
const KEEP_AT = [ 0, 0.25, 0.5, 0.75 ];
function reference(view, sc) {
	const box = sc ? sc.getBoundingClientRect() : null;
	const top = box ? Math.max(0, box.top) : 0, bottom = box ? Math.min(window.innerHeight, box.bottom) : window.innerHeight;
	const vr = view.getBoundingClientRect();
	const x = Math.round(Math.max(vr.left, 0) + Math.min(vr.width, window.innerWidth) / 2);
	let y = top + 1;
	for (let i = 0; i < 4 && y < bottom; i++) {
		const p = pinned(document.elementFromPoint(x, y));
		if (!p)
			break;
		y = Math.max(y + 1, Math.round(p.getBoundingClientRect().bottom) + 1);
	}
	const refs = [];
	KEEP_AT.forEach(function(f) {
		const yy = Math.round(y + (bottom - y) * f);
		const el = (document.elementsFromPoint ? Array.prototype.slice.call(document.elementsFromPoint(x, yy)) : [ document.elementFromPoint(x, yy) ])
			.find(function(c) { return c && c !== view && view.contains(c); });
		if (!el || refs.some(function(r) { return r[0].el === el; }))
			return;
		const chain = [];
		for (let n = el; n && n !== view; n = n.parentElement)
			chain.push({ el: n, top: n.getBoundingClientRect().top, tag: n.tagName,
				at: n.parentElement ? Array.prototype.indexOf.call(n.parentElement.children, n) : -1 });
		refs.push(chain);
	});
	return refs.length ? { sc: sc, y: sc ? sc.scrollTop : window.scrollY, refs: refs } : null;
}
/* -> how far one reference moved in the window (px, + = down): by its node while it is in the document, else down its old path in
 * the new content from its deepest ancestor still there (the same tags); null when neither is there */
function movedBy(c) {
	if (c[0].el.isConnected)
		return c[0].el.getBoundingClientRect().top - c[0].top;
	let i = 1;
	while (i < c.length && !c[i].el.isConnected)
		i++;
	let n = i < c.length ? c[i].el : liveView(), j = i - 1;
	if (!n)
		return null;
	for (; j >= 0; j--) {
		const ch = n.children[c[j].at];
		if (!ch || ch.tagName !== c[j].tag)
			break;
		n = ch;
	}
	return j < 0 ? n.getBoundingClientRect().top - c[0].top : null;
}
/* -> how far what the reader sees moved: the first reference still found; failing all, the nearest ancestor of the reader's line
 * still in the document (its own content went: its box holds its place) */
function moved(k) {
	for (const c of k.refs) {
		const d = movedBy(c);
		if (d !== null)
			return d;
	}
	const a = k.refs[0].find(function(x) { return x.el.isConnected; });
	return a ? a.el.getBoundingClientRect().top - a.top : null;
}
function settle() {
	keepMo.disconnect();
	const k = keep.at;
	keep.at = null;
	if (!k)
		return;
	const d = moved(k);
	if (d === null || Math.abs(d) < 1)
		return;
	const y = k.sc ? k.sc.scrollTop : window.scrollY;
	/* the element moved in the window but not in the page, the page scrolled DOWN: the page's own scroll (a clamp at a shorter
	 * page only ever goes up — and one mid-swap, the old content gone before the new was drawn, is what is put back here) */
	if (Math.abs(d + (y - k.y)) < 1 && y > k.y)
		return;
	if (k.sc)
		k.sc.scrollTop = y + d;
	else
		window.scrollTo({ left: window.scrollX, top: y + d, behavior: 'instant' });
}
function content(node, children) {
	const view = (keepMo && node && node.nodeType === 1 && node.isConnected) ? liveView() : null;
	let fresh = false;
	if (view && view.contains(node) && keep.at === null) {
		keep.at = false;
		fresh = true;
		keepMo.observe(document.documentElement, { childList: true, subtree: true });
		const sc = pageScroller(view);
		if ((sc ? sc.scrollTop : window.scrollY) > 0)
			keep.at = reference(view, sc) || false;
	}
	const had = !!(node && node.firstChild);
	const r = L.dom.content(node, children);
	if (fresh && !had && !(node && node.firstChild))
		settle();                                   /* nothing changed in the document: no observer call will come */
	return r;
}
/* -> the element that scrolls our page (footstrap's side-menu layout: its content column #maincontent), null = the window */
function scroller() {
	const v = liveView();
	return v ? pageScroller(v) : null;
}
/* the page's own scroll: this task's replacements hold nothing (an instant write would also stop a smooth scrollIntoView) */
function reveal(el, opts) {
	if (keep.at !== null)
		keep.at = false;
	else {
		keep.at = false;
		Promise.resolve().then(function() { if (keep.at === false) keep.at = null; });
	}
	if (el && el.scrollIntoView)
		el.scrollIntoView(opts);
}

/* adapt as soon as the library loads (every view requires it through tools.gpon), so no first paint uses the #fff fallbacks */
adapt();

function coords(svg) {
	if (svg && svg.style)
		svg.style.direction = 'ltr';
	return svg;
}

function minus() {
	return (typeof document !== 'undefined' && document.documentElement && document.documentElement.dir === 'rtl') ? '\u200e\u2212' : '\u2212';
}
/* "-19.8" / "−19.8" -> the same with minus(); anything else unchanged */
function signed(s) {
	s = String(s);
	return (s.charAt(0) === '-' || s.charAt(0) === '\u2212') ? minus() + s.substring(1) : s;
}

return baseclass.extend({
	css: css,
	minus: minus,
	signed: signed,
	coords: coords,
	adapt: adapt,
	tokens: tokens,
	watch: watch,
	on: on,
	own: own,
	shown: shown,
	unfolded: unfolded,
	content: content,
	reveal: reveal,
	scroller: scroller,
	reducedMotion: reducedMotion,
	fieldLook: fieldLook
});
