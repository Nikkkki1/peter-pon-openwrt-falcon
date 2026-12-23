// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require fs';
'require rpc';
'require uci';
'require ui';
'require poll';
'require tools.pp_theme as ppt';


const callStatus   = rpc.declare({ object: 'luci.gpon', method: 'status' });
const callInfo     = rpc.declare({ object: 'luci.gpon', method: 'info' });
const callBoard    = rpc.declare({ object: 'system', method: 'board' });
const callStickId  = rpc.declare({ object: 'luci.gpon', method: 'stick_id' });
const callFlashPart = rpc.declare({ object: 'luci.gpon', method: 'flash_part' });   /* flashPart() below */
const callClockInfo = rpc.declare({ object: 'luci.gpon', method: 'clock_info' });
const callGoi      = rpc.declare({ object: 'luci.gpon', method: 'goi' });
const callGoiStore = rpc.declare({ object: 'luci.gpon', method: 'goi_store' });
const callSlot     = rpc.declare({ object: 'luci.gpon', method: 'slot' });
const callSlotSwitch = rpc.declare({ object: 'luci.gpon', method: 'slot_switch', params: [ 'confirm' ], nobatch: true });   /* confirm 'switch' */
const callLoggerStatus = rpc.declare({ object: 'luci.gpon', method: 'logger_status' });
const callServices = rpc.declare({ object: 'luci.gpon', method: 'services' });
const callMibTemplates = rpc.declare({ object: 'luci.gpon', method: 'mib_templates' });
const callLoggerControl = rpc.declare({ object: 'luci.gpon', method: 'logger_control', params: [ 'action' ] });
const callLoggerPack = rpc.declare({ object: 'luci.gpon', method: 'logger_pack' });
const callApplyCaps = rpc.declare({ object: 'luci.gpon', method: 'apply_caps' });
const callKeyForms = rpc.declare({ object: 'luci.gpon', method: 'key_forms' });
const callOmcidState = rpc.declare({ object: 'luci.gpon', method: 'omcid_state' });
const callProfileGet = rpc.declare({ object: 'luci.gpon', method: 'profile_get', params: [ 'known_key' ] });

function profileGet(held) {
	const k = (held && typeof held.key === 'string' && held.key !== '') ? held.key : undefined;
	return L.resolveDefault(callProfileGet(k), null).then(function(r) {
		if (!r || typeof r !== 'object' || r.error)
			return null;
		if (r.unchanged === true && k != null && r.key === k)
			return held;
		return { running: !!r.running, persona: (r.persona && typeof r.persona === 'object') ? r.persona : null,
			key: (typeof r.key === 'string') ? r.key : null };
	});
}
const callProfileLibrary = rpc.declare({ object: 'luci.gpon', method: 'profile_library' });
const callProfileExport = rpc.declare({ object: 'luci.gpon', method: 'profile_export', params: [ 'operator', 'country' ] });
const callProfileImportPlan = rpc.declare({ object: 'luci.gpon', method: 'profile_import_plan', params: [ 'text' ] });
const callProfileImportTry = rpc.declare({ object: 'luci.gpon', method: 'profile_import_try', params: [ 'text' ], nobatch: true });
const callProfileRemove = rpc.declare({ object: 'luci.gpon', method: 'profile_remove', params: [ 'name' ], nobatch: true });
/* the agent API's page answer (omci-utils-ng's rpcd omci.agent; ACL luci-app-gpon read) — ONU Configuration reads its
 * `open` experiment: an imported profile on trial says so. Both arguments left undefined (rpcd's defaults) */
const callAgentPage = rpc.declare({ object: 'omci.agent', method: 'page', params: [ 'address', 'last' ] });
const callOmcidRestart = rpc.declare({ object: 'luci.gpon', method: 'omcid_restart', params: [ 'confirm' ] });
const callReboot = rpc.declare({ object: 'luci.gpon', method: 'reboot', params: [ 'confirm', 'reason' ] });
const callUiModeSet = rpc.declare({ object: 'luci.gpon', method: 'ui_mode_set', params: [ 'expert' ], nobatch: true });

function injectStyle() {
	/* the theme adapter (tools/pp_theme.js): the tokens and --pp-* text colours this CSS reads */
	if (!ppt.css('gpon', [
		'.gpon-tip-badge { display:inline-block; margin-inline-start:.35em; padding:0 .3em; font-size:85%; ' +
			'line-height:1.3; border-radius:.7em; cursor:help; font-weight:normal; color:var(--pp-muted-fg, #666); ' +
			'border:1px solid currentColor; vertical-align:middle; user-select:none }',
		'.gpon-tip-badge:hover, .gpon-tip-badge:focus { color:inherit; outline:none }',
		'.cbi-tooltip.gpon-tip { white-space:pre-line; max-width:min(32em, calc(100vw - 2em)); ' +
			'line-height:1.4; padding:.5em .7em; font-weight:normal; text-align:start }',
		'html[dir=rtl] .cbi-tooltip.gpon-tip[style] { right:auto }',
		'.gpon-kv { width:100% } .gpon-kv .td:first-child { width:33%; font-weight:bold }',
		'.gpon-badge { display:inline-block; padding:.1em .6em; border-radius:1em; font-size:90%; ' +
			'color:#fff; background:#6e6e6e }',
		'.gpon-badge.ok { background:#2e7d32 } .gpon-badge.warn { background:#b45309 } ' +
			'.gpon-badge.err { background:#c62828 }',
		'.gpon-secret { white-space:pre-wrap; word-break:break-all }'
	], ppt.adapt))
		return;

	/* keep a gpon tooltip inside the viewport (ui.js positions it at the badge's left edge) */
	document.addEventListener('tooltip-open', function(ev) {
		const tip = ev.target;
		if (!tip || !tip.classList || !tip.classList.contains('gpon-tip'))
			return;
		const r = tip.getBoundingClientRect();
		if (r.right > window.innerWidth - 8)
			tip.style.left = Math.max(8, window.innerWidth - r.width - 8) + window.pageXOffset + 'px';
	}, true);
}

/* Attach a hover/focus tooltip to a form option (any widget type). Returns the option. */
/* A translated tooltip keeps its paragraph breaks as a literal "\n" (po2lmo stores msgstr escapes verbatim, and the
 * lookup key is whitespace-collapsed by cbi.js trimws()), so turn it back into a real line break here. */
function untab(text) {
	return String(text).replace(/\\n/g, '\n');
}

function tip(opt, text) {
	if (!text)
		return opt;
	text = untab(text);

	injectStyle();

	const render = opt.render;
	opt.render = function(/* ... */) {
		return Promise.resolve(render.apply(this, arguments)).then(function(el) {
			const label = el && el.querySelector ? el.querySelector('.cbi-value-title') : null;
			const badge = E('span', {
				'class': 'gpon-tip-badge',
				'tabindex': '0',
				'role': 'note',
				'aria-label': text,
				'data-tooltip': text,
				'data-tooltip-style': 'gpon-tip',
				'click': function(ev) { ev.preventDefault(); ev.stopPropagation(); ev.currentTarget.focus(); }
			}, [ 'i' ]);

			if (label)
				label.appendChild(badge);
			else if (el && el.appendChild)            /* buttons/tables without a title label */
				el.appendChild(badge);

			return el;
		});
	};

	return opt;
}

/* A tooltip badge for hand-built tables (the info/status pages). */
function tipBadge(text) {
	text = untab(text);
	injectStyle();
	return E('span', {
		'class': 'gpon-tip-badge', 'tabindex': '0', 'role': 'note', 'aria-label': text,
		'data-tooltip': text, 'data-tooltip-style': 'gpon-tip'
	}, [ 'i' ]);
}

const SAFE = /^[A-Za-z0-9._@:+=%,\/^-]*$/;

function vSafe(maxlen) {
	return function(section_id, value) {
		if (value == null || value === '')
			return true;
		if (!SAFE.test(value))
			return _('Only letters, digits and . _ @ : + = % , / ^ - are allowed (no spaces, quotes or shell characters).');
		if (maxlen && value.length > maxlen)
			return _('At most %d characters.').format(maxlen);
		return true;
	};
}

/* PLOAM-PURE BEGIN */
const PLOAM_LEN = 10;

/* (fmt, value) -> { bytes: [10 numbers] } | { empty: true } | { error: 'fmt' | 'text_char' | 'text_long' | 'hex_char' | 'hex_len' } */
function ploamBytes(fmt, value) {
	const v = (value == null) ? '' : String(value);
	const out = [];
	if (fmt == null || fmt === '' || fmt === 'text') {
		for (let i = 0; i < v.length; i++) {
			const c = v.charCodeAt(i);
			if (c < 0x20 || c > 0x7e)
				return { error: 'text_char' };
		}
		if (v.length > PLOAM_LEN)
			return { error: 'text_long' };
		if (!v.length)
			return { empty: true };
		for (let i = 0; i < PLOAM_LEN; i++)
			out.push(i < v.length ? v.charCodeAt(i) : 0);
		return { bytes: out };
	}
	if (fmt !== 'hex')
		return { error: 'fmt' };
	const sep = function(c) { return c === ' ' || c === '\t' || c === ':' || c === '-'; };
	const hx = function(c) { return /^[0-9a-fA-F]$/.test(c) ? parseInt(c, 16) : -1; };
	/* Nokia's short SLID — the whole value ONE group "0x" + 1-19 hex digits (separators only around it):
	   each digit pair a byte from the left, an odd last digit the HIGH nibble, the rest 0x00 (CIG GponSLID / WebMgr) */
	let a = 0;
	while (a < v.length && sep(v[a]))
		a++;
	if (v[a] === '0' && (v[a + 1] === 'x' || v[a + 1] === 'X')) {
		let g = 0;
		while (a + 2 + g < v.length && hx(v[a + 2 + g]) >= 0)
			g++;
		let e = a + 2 + g;
		while (e < v.length && sep(v[e]))
			e++;
		if (g >= 1 && g < 2 * PLOAM_LEN && e === v.length) {
			for (let k = 0; k < PLOAM_LEN; k++)
				out.push(0);
			for (let k = 0; k < g; k++)
				out[k >> 1] |= hx(v[a + 2 + k]) << ((k % 2) ? 0 : 4);
			return { bytes: out };
		}
	}
	let i = 0;
	while (i < v.length) {
		if (sep(v[i])) {
			i++;
			continue;
		}
		const pfx = v[i] === '0' && (v[i + 1] === 'x' || v[i + 1] === 'X');
		if (pfx)
			i += 2;
		let g = 0;
		while (i + g < v.length && !sep(v[i + g])) {
			if (hx(v[i + g]) < 0)
				return { error: 'hex_char' };
			g++;
		}
		if (pfx && !g)
			return { error: 'hex_char' };
		if (pfx && g === 1) {                       /* "0x0": one byte */
			if (out.length === PLOAM_LEN)
				return { error: 'hex_len' };
			out.push(hx(v[i]));
		}
		else {
			if (g % 2)
				return { error: 'hex_len' };
			for (let k = 0; k < g; k += 2) {
				if (out.length === PLOAM_LEN)
					return { error: 'hex_len' };
				out.push(hx(v[i + k]) * 16 + hx(v[i + k + 1]));
			}
		}
		i += g;
	}
	if (!out.length)
		return { empty: true };
	return (out.length === PLOAM_LEN) ? { bytes: out } : { error: 'hex_len' };
}

/* bytes as lower-case hex pairs joined by sep (default ' ': "31 32 33 00 …", the line under the field; '' = the hex value) */
function ploamHex(bytes, sep) {
	return bytes.map(function(b) { return ('0' + b.toString(16)).slice(-2); }).join(sep == null ? ' ' : sep);
}

/* 10 bytes -> { fmt: 'text' | 'hex', value } — config_onu `load`'s choice: printable ASCII followed only by 0x00 = text */
function ploamNotation(bytes) {
	let n = 0;
	while (n < PLOAM_LEN && bytes[n] >= 0x20 && bytes[n] <= 0x7e)
		n++;
	let z = n;
	while (z < PLOAM_LEN && bytes[z] === 0)
		z++;
	if (z === PLOAM_LEN)
		return { fmt: 'text', value: String.fromCharCode.apply(null, bytes.slice(0, n)) };
	return { fmt: 'hex', value: ploamHex(bytes, '') };
}
/* PLOAM-PURE END */

/* The OLT's rate limits in kbit/s — THE conversion of this app. The Service Map (`services`) carries each GEM port's rate_up /
 * rate_down as the OLT sent them (cir, pir: no unit of their own), pir_kbps as omcid programmed it, and the map's one td_unit:
 * the unit the OLT's numbers are read in (null while omcid has decided none: then bytes per second, G.988's unit, which omcid
 * also uses then). tdKbit(v, kbit) is omcid's own rule (a number in kbit/s is one; in bytes per second × 8 / 1000, rounded down);
 * rateKbit(map, r) -> { cir, pir } in kbit/s (pir = omcid's pir_kbps; a member absent = null), or null without a rate */
function tdKbit(v, kbit) {
	return kbit ? v : Math.floor(v * 8 / 1000);
}

function rateKbit(map, r) {
	if (!r || typeof r !== 'object')
		return null;
	const kbit = !!(map && map.td_unit && map.td_unit.unit === 'kbit');
	const k = function(v) { return (typeof v === 'number' && v >= 0) ? tdKbit(v, kbit) : null; };
	return { cir: k(r.cir), pir: (typeof r.pir_kbps === 'number') ? r.pir_kbps : k(r.pir) };
}

/* IDENT-GRAMMAR BEGIN */
function identNext(s, i) {
	if (s.charAt(i) === '\\' && s.charAt(i + 1) === '0')
		return [ 0, i + 2 ];
	if (s.charAt(i) === '\\' && s.charAt(i + 1) === 'x' && /^[0-9A-Fa-f]{2}$/.test(s.substr(i + 2, 2)))
		return [ parseInt(s.substr(i + 2, 2), 16), i + 4 ];
	return [ s.charCodeAt(i) & 0xff, i + 1 ];
}

/* text -> { bytes: the len-byte field, n: bytes the whole text decodes to, fits: nothing but 0x00 past len,
 *           tailZero: no non-zero byte after a 0x00 inside the field } */
function identDecode(text, len) {
	const s = String(text == null ? '' : text), bytes = [];
	let i = 0, n = 0, fits = true;
	for (let k = 0; k < len; k++)
		bytes.push(0);
	while (i < s.length) {
		const r = identNext(s, i);
		if (n < len)
			bytes[n] = r[0];
		else if (r[0])
			fits = false;
		n++;
		i = r[1];
	}
	let z = bytes.indexOf(0);
	const tailZero = (z < 0) || bytes.slice(z).every(function(b) { return b === 0; });
	return { bytes: bytes, n: n, fits: fits, tailZero: tailZero };
}

let boardP = null;
function board() {
	if (!boardP)
		boardP = L.resolveDefault(callBoard(), {});
	return boardP;
}
/* THE LuCI-side reader of the release files: releaseOf(text) parses one — KEY=value lines, a value bare or in
 * ' or " quotes — into an object (null for no text); release() is the running image's /etc/peterpon_release through it, read once
 * per document (null when unreadable). Lenient on purpose: another slot's release file may have been written by another build
 * of this firmware, with bare values; omci-utils-ng's omng_release (strict os-release(5)) reads the running image's on the unit side. */
function releaseOf(text) {
	if (typeof text !== 'string' || !text)
		return null;
	const out = {};
	text.split('\n').forEach(function(l) {
		const m = l.match(/^\s*([A-Za-z_][A-Za-z0-9_]*)=(?:'([^']*)'|"([^"]*)"|(\S*))\s*$/);
		if (m)
			out[m[1]] = m[2] != null ? m[2] : (m[3] != null ? m[3] : m[4]);
	});
	return Object.keys(out).length ? out : null;
}
let releaseP = null;
function release() {
	if (!releaseP)
		releaseP = L.resolveDefault(fs.read('/etc/peterpon_release'), null).then(releaseOf);
	return releaseP;
}
/* the flash part as the kernel probed it (luci.gpon flash_part: spi-nor's sysfs) — the two sticks of this project carry
 * different parts (Spansion S25FL128S, Winbond W25Q128), so no page may name one from memory. One request per document. */
let flashP = null;
function flashPart() {
	if (!flashP)
		flashP = L.resolveDefault(callFlashPart(), {});
	return flashP;
}
/* the boot loader's build as the module's own identification knows it (stick_id: the board table's U-Boot fingerprints, the one
 * list): the name of the board whose boot loader this is (true when the table names none) · false = read, and no build the
 * table knows · null = no reading (no stick_id answer, or it could not read the partition). r = stickId()'s answer. */
function ubootBuild(r) {
	const b = r && r.stick_id && r.stick_id.board, u = b && b.uboot;
	if (!u || !u.read)
		return null;
	if (!u.match)
		return false;
	return (b.id === u.match && b.name) ? String(b.name) : true;
}
let clockP = null;
function clockInfo() {
	if (!clockP)
		clockP = L.resolveDefault(callClockInfo(), {});
	return clockP;
}
function stickName(b) {
	return String((b && b.model) || '').replace(/^SFP\s*-\s*/, '').trim();
}

let stickIdP = null;
function stickId() {
	if (!stickIdP)
		stickIdP = L.resolveDefault(callStickId(), null);
	return stickIdP;
}
function stickTitle(r, b) {
	const d = r && r.stick_id;
	if (!d)
		return stickName(b);
	return String((d.board && (d.board.model || d.board.name)) || '');
}
/* the EEPROM verdict of a stickId() answer ('chip' · 'emulated' · 'undecided' · 'not_measured'), null without a document */
function stickEeprom(r) {
	const e = r && r.stick_id && r.stick_id.eeprom;
	return (e && typeof e.verdict === 'string') ? e.verdict : null;
}

function identCheck(value, maxbytes) {
	const v = String(value);
	if (/[^\x20-\x7e]/.test(v))
		return 'ident_print';
	if (/^ | $/.test(v))
		return 'ident_space';
	if (v.indexOf('\'') >= 0)
		return 'ident_quote';
	if (/\\(?!0|x[0-9A-Fa-f]{2})/.test(v))
		return 'ident_backslash';
	const d = identDecode(v, maxbytes);
	if (!d.fits)
		return 'ident_fit';
	if (!d.tailZero)
		return 'ident_zero';
	return null;
}
/* IDENT-GRAMMAR END */

/* KEYS-PURE BEGIN */
function keyForm(spec) {
	const p = String(spec == null ? '' : spec).split(':');
	return { kind: p[0], a: p.slice(1) };
}

function kBytes(v) {        /* the UTF-8 bytes of v, as a string of single-byte characters (what a C string holds) */
	return unescape(encodeURIComponent(v));
}

function kPrintable(v) {
	for (let i = 0; i < v.length; i++) {
		const c = v.charCodeAt(i);
		if (c < 0x20 || c > 0x7e)
			return false;
	}
	return true;
}

function kHex(c) {
	return /^[0-9A-Fa-f]$/.test(c) ? parseInt(c, 16) : -1;
}

/* gpon_keys.c dec_in: decimal digits only (no sign, no blank), at most 2^32 - 1, within lo..hi */
function kDec(v, lo, hi) {
	if (!/^[0-9]+$/.test(v))
		return false;
	const x = +v;
	return x <= 4294967295 && x >= lo && x <= hi;
}

function kNumHex(v, lo, hi) {
	let x;
	if (/^0[xX][0-9A-Fa-f]+$/.test(v))
		x = parseInt(v.slice(2), 16);
	else if (/^[0-9]+$/.test(v))
		x = +v;
	else
		return false;
	return x <= 4294967295 && x >= lo && x <= hi;
}

/* gpon_keys.c ipv4: four decimal parts 0-255, no leading zero, prefixOk: an optional /0-32 */
function kIPv4(s, prefixOk) {
	let part = 0, n = 0, digits = 0;
	for (let i = 0; ; i++) {
		const c = s.charAt(i);
		if (c !== '' && c >= '0' && c <= '9') {
			if (digits && part === 0)
				return false;
			part = part * 10 + (c.charCodeAt(0) - 48);
			if (part > 255 || ++digits > 3)
				return false;
			continue;
		}
		if (!digits)
			return false;
		n++;
		if (c === '.' && n < 4) {
			part = digits = 0;
			continue;
		}
		if (n !== 4)
			return false;
		if (c === '')
			return true;
		const rest = s.slice(i + 1);
		return c === '/' && prefixOk && kDec(rest, 0, 32) && rest.length <= 2;
	}
}

/* co_pure.c co_sn_config: the serial as the boot hands it to the driver (b = the value's bytes) */
function kPair16(p) {       /* co_pure.c strtol_pair16 over one pair */
	let i = 0, neg = false, v = 0;
	while (i < p.length && ' \t\n\v\f\r'.indexOf(p.charAt(i)) >= 0)
		i++;
	if (i < p.length && (p.charAt(i) === '+' || p.charAt(i) === '-'))
		neg = p.charAt(i++) === '-';
	if (i + 1 < p.length && p.charAt(i) === '0' && (p.charAt(i + 1) === 'x' || p.charAt(i + 1) === 'X'))
		i += 2;
	for (; i < p.length && kHex(p.charAt(i)) >= 0; i++)
		v = v * 16 + kHex(p.charAt(i));
	return neg ? -v : v;
}

function kSerial(b) {
	if (b.length >= 32)
		return false;
	let sn = b;
	if (b.length === 16) {                  /* co_sn_normalise: 8 hex digits of the vendor id + 8 serial characters */
		let a = '';
		for (let i = 0; i < 8; i += 2) {
			const c = kPair16(b.substr(i, 2)) & 0xff;
			if (!c)
				break;
			a += String.fromCharCode(c);
		}
		sn = a + b.slice(8);
	}
	if (sn.length !== 12)                   /* co_sn_boot_wire */
		return false;
	for (let i = 0; i < 4; i++) {
		const c = sn.charCodeAt(i);
		if (c < 0x21 || c > 0x7e || '=*?['.indexOf(sn.charAt(i)) >= 0)
			return false;
	}
	if (sn.indexOf('-h') >= 0 || sn.indexOf('/h') >= 0 || sn.indexOf('-?') >= 0)
		return false;
	for (let i = 4; i < 12; i++)
		if (kHex(sn.charAt(i)) < 0)
			return false;
	return true;
}

/* omng_intent.c: trim (space, tab, CR, LF), num (digits only, 0..max), vid_pcp */
function kTrim(s) {
	return s.replace(/^[ \t\r\n]+/, '').replace(/[ \t\r\n]+$/, '');
}

function kNum(s, max) {
	if (!/^[0-9]+$/.test(s))
		return null;
	let x = 0;
	for (let i = 0; i < s.length; i++) {
		x = x * 10 + (s.charCodeAt(i) - 48);
		if (x > max)
			return null;
	}
	return x;
}

function kVidPcp(t, uOk, vmax, pmax) {
	const at = t.indexOf('@');
	if (at >= 0) {
		if (kNum(kTrim(t.slice(at + 1)), pmax) === null)
			return false;
		t = t.slice(0, at);
	}
	t = kTrim(t);
	if (uOk && t === 'u')
		return true;
	return kNum(t, vmax) !== null;
}

/* omng_intent.c omcid_svc_intent_parse for ONE option (s = its bytes, cut to the parser's 256-byte buffer) */
function kIntent(kind, a, s) {
	s = s.slice(0, 255);
	if (kind === 'uvlan') {
		s = kTrim(s);
		if (a[2] === 'x' && s === 'x')       /* mc_vlan's word x (omcid_svc_intent_parse_mc): the TV not delivered */
			return null;
		return (s === '' || s === 'u' || kNum(s, +a[1]) !== null) ? null : { code: 'uvlan' };
	}
	if (kind === 'mgmt') {
		s = kTrim(s);
		const v = s === '' ? 0 : kNum(s, +a[1]);
		return (s === '' || (v !== null && v >= +a[0])) ? null : { code: 'mgmt' };
	}
	const vmax = +a[1], pmax = +a[2], most = +a[3];
	const groups = s.split(',').filter(function(g) { return g !== ''; });   /* strtok_r: no empty group */
	const off = [], dlv = {}, plain = {}, stk = [], nst = [], rplain = {}, wrp = [];
	let n = 0;
	for (let i = 0; i < groups.length; i++) {
		const g = groups[i], c = g.indexOf(':');
		if (c < 0) {
			if (kTrim(g) !== '')
				return { code: 'tvlan_pair', text: g };
			continue;
		}
		if (kTrim(g.slice(0, c)) === 'x') {   /* "x:V": operator VLAN V not delivered (no priority) */
			const v = kNum(kTrim(g.slice(c + 1)), vmax);
			if (v === null)
				return { code: 'tvlan_pair', text: g };
			off.push({ v: v, text: g });
		} else if (g.slice(0, c).indexOf('.') >= 0) {
			const d = g.slice(0, c).split('.');
			const so = d.length === 2 ? kNum(kTrim(d[0]), vmax) : null, vi = d.length === 2 ? kNum(kTrim(d[1]), vmax) : null,
			      vo = kNum(kTrim(g.slice(c + 1)), vmax);
			if (so === null || so < 1 || vi === null || vo === null || vi !== vo)
				return { code: 'tvlan_pair', text: g };
			stk.push({ v: vo, text: g });
			dlv[vo] = true;
		} else if (kTrim(g.slice(0, c)) === 'u' && g.slice(c + 1).indexOf('.') >= 0) {   /* "u:V.R": the router's untagged frames as [V, R] */
			const d = g.slice(c + 1).split('.');
			const vo = d.length === 2 ? kNum(kTrim(d[0]), vmax) : null, ri = d.length === 2 ? kNum(kTrim(d[1]), vmax) : null;
			if (vo === null || vo < 1 || ri === null || ri < 1)
				return { code: 'tvlan_pair', text: g };
			wrp.push({ v: vo, text: g });
			dlv[vo] = true;
		} else if (g.slice(c + 1).indexOf('.') >= 0) {   /* "R:S.R": the router's VLAN R carried inside operator VLAN S */
			const d = g.slice(c + 1).split('.');
			const ri = kNum(kTrim(g.slice(0, c)), vmax), so = d.length === 2 ? kNum(kTrim(d[0]), vmax) : null,
			      ro = d.length === 2 ? kNum(kTrim(d[1]), vmax) : null;
			if (ri === null || ri < 1 || so === null || so < 1 || ro === null || ri !== ro || so === ri)
				return { code: 'tvlan_pair', text: g };
			nst.push({ r: ri, v: so, text: g });
			dlv[so] = true;
		} else if (!kVidPcp(g.slice(0, c), false, vmax, pmax) || !kVidPcp(g.slice(c + 1), true, vmax, pmax)) {
			return { code: 'tvlan_pair', text: g };
		} else {
			const b = kTrim(g.slice(c + 1).split('@')[0]);
			if (b !== 'u')
				dlv[+b] = plain[+b] = true;
			rplain[+kTrim(g.slice(0, c).split('@')[0])] = true;
		}
		if (n >= most)
			return { code: 'tvlan_many', n: groups.length };
		n++;
	}
	/* one untagged arrangement, one form per VLAN (omng_intent.c wrap_conflicts): a u:V.R whose V a plain pair, an S.V:V or an R:V.R
	 * delivers, or after an earlier u:V'.R', is refused */
	for (let i = 0; i < wrp.length; i++)
		if (i > 0 || plain[wrp[i].v] || stk.some(function(o) { return o.v === wrp[i].v; }) || nst.some(function(o) { return o.v === wrp[i].v; }))
			return { code: 'tvlan_pair', text: wrp[i].text };
	/* one form per VLAN (omng_intent.c nest_conflicts): an R:S.R whose S a plain pair or an S'.S:S delivers, whose R is the router
	 * VLAN of a plain pair, or whose S or R an earlier R':S'.R' names, is refused */
	for (let i = 0; i < nst.length; i++)
		if (plain[nst[i].v] || rplain[nst[i].r] || stk.some(function(o) { return o.v === nst[i].v; }) ||
		    nst.slice(0, i).some(function(o) { return o.v === nst[i].v || o.r === nst[i].r; }))
			return { code: 'tvlan_pair', text: nst[i].text };
	/* one form per operator VLAN (omng_intent.c stack_conflicts): an S.V:V whose V a pair of another form delivers, or an earlier
	 * S.V:V names, is refused */
	for (let i = 0; i < stk.length; i++)
		if (plain[stk[i].v] || stk.slice(0, i).some(function(o) { return o.v === stk[i].v; }))
			return { code: 'tvlan_pair', text: stk[i].text };
	/* one meaning per operator VLAN (omng_intent.c off_conflicts): an x:V whose V a pair delivers, or a repeated x:V, is refused */
	for (let i = 0; i < off.length; i++)
		if (dlv[off[i].v] || off.slice(0, i).some(function(o) { return o.v === off[i].v; }))
			return { code: 'tvlan_pair', text: off[i].text };
	return null;
}

/* sfp_img.c sfp_a0v_parse: sub 'text' | 'oui' | 'date', len = the field's bytes */
function kA0(sub, len, v) {
	const bad = { code: 'a0_' + sub };
	if (!kPrintable(v))
		return bad;
	let n = v.length;
	while (n && v.charAt(n - 1) === ' ')
		n--;                                /* trailing spaces = the padding */
	if (!n)
		return v.length ? bad : null;       /* "   " is not "leave it alone" */
	if (v.charAt(0) === ' ')
		return bad;
	if (sub === 'oui') {
		if (n !== 8 || v.charAt(2) !== ':' || v.charAt(5) !== ':')
			return bad;
		for (let k = 0; k < 3; k++)
			if (kHex(v.charAt(3 * k)) < 0 || kHex(v.charAt(3 * k + 1)) < 0)
				return bad;
		return null;
	}
	if (n > len)
		return bad;
	if (sub === 'date') {
		if (n < 6 || !/^[0-9]{6}/.test(v))
			return bad;
		const mm = +v.substr(2, 2), dd = +v.substr(4, 2);
		if (mm < 1 || mm > 12 || dd < 1 || dd > 31)
			return bad;
	}
	return null;
}

/* THE row grammar of the owner's identity changes, omci-utils-ng src/common/omng_prof_rows.c
 * omng_prow_parse, step for step. The action words and the switches' KINDs and LAYERs come from the option's form (gk_form_spec:
 * prow:KIND:MAX:WORDS[:LAYERS], '|' separated — the C tables themselves); the access words are the grammar's own, as in the C. The
 * kinds are the custom profile's row lists (gpon.@profile.KIND; `fact` = the C's OMNG_PROW_SWITCH); its policy items are
 * NAME=VALUE of their own forms (ppolicy, kIdList), not rows of this grammar. */
const K_ACCESS = [ 'r', 'rw', 'absent', 'present' ];
const K_ROW_KINDS = [ 'class', 'attr', 'answer', 'fact' ];
/* the actions an answer row may key on an attribute MASK (omng_prof_rows.c omng_prow_action_masked) */
const K_MASKED = [ 'set', 'get', 'get_next', 'get_current_data', 'set_table' ];

/* omng_prof_rows.c number(): 1..maxdig decimal digits at s[i], no further digit, at most max -> { v, i (past them) } or null */
function kRowNum(s, i, maxdig, max) {
	let v = 0, n = 0;
	while (i < s.length && s.charAt(i) >= '0' && s.charAt(i) <= '9' && n < maxdig) {
		v = v * 10 + (s.charCodeAt(i) - 48);
		i++;
		n++;
	}
	if (!n || (i < s.length && s.charAt(i) >= '0' && s.charAt(i) <= '9') || v > max)
		return null;
	return { v: v, i: i };
}

function rowParse(kind, text, words, layers) {
	const s = String(text == null ? '' : text);
	const w = Array.isArray(words) ? words : rowWords(kind);
	switch (kind) {
	case 'answer': {                        /* CLASS.ACTION[.INSTANCE][/MASK]=RESULT */
		let n = kRowNum(s, 0, 5, 65535);
		if (!n || s.charAt(n.i) !== '.')
			return null;
		const cls = n.v;
		let i = n.i + 1, e = i, inst = null, mask = 0;
		while (e < s.length && /[a-z_]/.test(s.charAt(e)))
			e++;
		const act = s.slice(i, e);
		if (w.indexOf(act) < 0)
			return null;
		i = e;
		if (s.charAt(i) === '.') {
			n = kRowNum(s, i + 1, 5, 65535);
			if (!n)
				return null;
			inst = n.v;
			i = n.i;
		}
		if (s.charAt(i) === '/') {          /* 0x + 1-4 hex digits, 0x0001-0xffff (hex_mask), for an action whose
							 * request carries an attribute mask (omng_prow_action_masked) */
			const m = /^0x([0-9a-fA-F]+)/.exec(s.slice(i + 1));
			if (!m || m[1].length > 4 || !parseInt(m[1], 16) || K_MASKED.indexOf(act) < 0)
				return null;
			mask = parseInt(m[1], 16);
			i += 1 + m[0].length;
		}
		if (!(s.charAt(i) === '=' && /^[0-79]$/.test(s.charAt(i + 1)) && i + 2 === s.length))
			return null;
		return { kind: kind, cls: cls, action: act, inst: inst, mask: mask, result: +s.charAt(i + 1) };
	}
	case 'attr': {                          /* CLASS.N=r | rw | absent | present */
		const n = kRowNum(s, 0, 5, 65535);
		if (!n || s.charAt(n.i) !== '.')
			return null;
		const m = kRowNum(s, n.i + 1, 2, 16);
		if (!m || !m.v || s.charAt(m.i) !== '=' || K_ACCESS.indexOf(s.slice(m.i + 1)) < 0)
			return null;
		return { kind: kind, cls: n.v, attr: m.v, access: s.slice(m.i + 1) };
	}
	case 'class': {                         /* CLASS=absent | present */
		const n = kRowNum(s, 0, 5, 65535);
		if (!n || s.charAt(n.i) !== '=' || K_ACCESS.indexOf(s.slice(n.i + 1)) < 2)
			return null;
		return { kind: kind, cls: n.v, access: s.slice(n.i + 1) };
	}
	case 'fact': {                          /* +LAYER.KIND | -LAYER.KIND */
		const dot = s.indexOf('.'), sc = Array.isArray(layers) ? layers : rowWords('layer');
		if ((s.charAt(0) !== '+' && s.charAt(0) !== '-') || dot < 0 || sc.indexOf(s.slice(1, dot)) < 0 ||
		    w.indexOf(s.slice(dot + 1)) < 0)
			return null;
		return { kind: kind, on: s.charAt(0) === '+', scope: s.slice(1, dot), word: s.slice(dot + 1) };
	}
	}
	return null;
}

/* omng_prow_format: the parts -> the canonical text ('' = parts the C would not write) */
function rowFormat(p) {
	const num = function(v, max) { return typeof v === 'number' && isFinite(v) && v >= 0 && v <= max && Math.floor(v) === v; };
	if (!p || typeof p !== 'object')
		return '';
	switch (p.kind) {
	case 'answer': {
		if (!num(p.cls, 65535) || typeof p.action !== 'string' || p.action === '' || !num(p.result, 9) || p.result === 8)
			return '';
		const inst = (p.inst == null) ? '' : num(p.inst, 65535) ? '.' + p.inst : null;
		const mask = !p.mask ? '' : num(p.mask, 65535) ? '/0x' + ('000' + p.mask.toString(16)).slice(-4) : null;
		return (inst == null || mask == null) ? '' : p.cls + '.' + p.action + inst + mask + '=' + p.result;
	}
	case 'attr':
		return (num(p.cls, 65535) && num(p.attr, 16) && p.attr > 0 && K_ACCESS.indexOf(p.access) >= 0) ? p.cls + '.' + p.attr + '=' + p.access : '';
	case 'class':
		return (num(p.cls, 65535) && K_ACCESS.indexOf(p.access) >= 2) ? p.cls + '=' + p.access : '';
	case 'fact':
		return (rowWords('layer').indexOf(p.scope) >= 0 && typeof p.word === 'string' && p.word !== '') ? (p.on ? '+' : '-') + p.scope + '.' + p.word : '';
	}
	return '';
}

function kRows(a, v) {
	const kind = a[0], max = +a[1];
	const words = String(a[2] || '').split('|').filter(function(w) { return w !== ''; });
	const layers = (a.length > 3) ? String(a[3]).split('|').filter(function(w) { return w !== ''; }) : null;
	if (K_ROW_KINDS.indexOf(kind) < 0)
		return { code: 'kind' };
	if (!kPrintable(v) || v.charAt(0) === ' ' || v.charAt(v.length - 1) === ' ')
		return { code: 'prow_space' };
	const items = v.split(' '), seen = {};
	for (let i = 0; i < items.length; i++) {
		if (items[i] === '')
			return { code: 'prow_space' };
		const p = (items[i].length >= 96) ? null : rowParse(kind, items[i], words, layers);
		if (p === null)
			return { code: 'prow_row', text: items[i] };
		if (layers && i < 32) {
			const id = p.scope + '.' + p.word;
			if (seen[id])
				return { code: 'list_twice', text: id };
			seen[id] = true;
		}
	}
	return items.length > max ? { code: 'prow_many', n: items.length } : null;
}

/* a custom profile's cells and policy items — gpon_keys.c GKF_PCELL / GKF_PPOLICY: a = [ MAX, ID=FORM;ID=FORM… ] of the
 * form (pcell:MAX:… / ppolicy:MAX:…), every ID it may name with the form of its value; items separated by ONE space, each
 * ID=VALUE with a value of that form (keyCheck), never empty, each ID at most once, an item at most `most` bytes (a cell's 127:
 * GK_PCELL_ITEM_MAX; a policy item is a row of the row grammar, 95), at most MAX items. code: the refusal's code of a bad item */
function kIdList(a, v, code, most) {
	const max = +a[0], forms = {};
	String(a.slice(1).join(':')).split(';').forEach(function(e) {
		const q = e.indexOf('=');
		if (q > 0)
			forms[e.slice(0, q)] = e.slice(q + 1);
	});
	if (!kPrintable(v) || v.charAt(0) === ' ' || v.charAt(v.length - 1) === ' ')
		return { code: 'prow_space' };
	const items = v.split(' '), seen = {};
	for (let i = 0; i < items.length; i++) {
		const it = items[i], q = it.indexOf('=');
		if (it === '')
			return { code: 'prow_space' };
		const id = (q > 0) ? it.slice(0, q) : null, val = (q > 0) ? it.slice(q + 1) : '';
		if (kBytes(it).length > most || id === null || !Object.prototype.hasOwnProperty.call(forms, id) || val === '' ||
		    keyCheck(forms[id], val, null) !== null)
			return { code: code, text: it };
		if (i < 32) {
			if (seen[id])
				return { code: 'list_twice', text: id };
			seen[id] = true;
		}
	}
	return items.length > max ? { code: 'list_many', n: items.length, max: max } : null;
}

function keyCheck(spec, value, rel) {
	if (value == null || value === '')
		return null;
	const f = keyForm(spec), a = f.a, v = String(value), b = kBytes(v);
	const no = function(code) { return { code: code }; };
	switch (f.kind) {
	case 'uint':
		return kDec(v, +a[0], +a[1]) ? null : no('uint');
	case 'num':                             /* (its refusal reads as uint's: "a number from LO to HI") */
		return kNumHex(v, +a[0], +a[1]) ? null : no('uint');
	case 'enum':
		return (a.join(':').split('|').indexOf(v) >= 0) ? null : no('enum');
	case 'enumi': {                         /* the word in any case (gpon_keys.c enum_find: ASCII A-Z only) */
		const low = function(t) { return t.replace(/[A-Z]/g, function(c) { return c.toLowerCase(); }); };
		return a.join(':').split('|').some(function(w) { return low(w) === low(v); }) ? null : no('enum');
	}
	case 'word':
		return (kPrintable(v) && v.indexOf(' ') < 0) ? null : no('word');
	case 'text':
		return (kPrintable(v) && v.length <= +a[0]) ? null : no('text');
	case 'safe':
		if (!/^[A-Za-z0-9._@:+=%,\/^-]*$/.test(v))
			return no('safe_char');
		return v.length <= +a[0] ? null : no('safe_long');
	case 'file':                            /* a blank inside a name taken, never at either end; never a path */
		return (kPrintable(v) && v.indexOf('/') < 0 && v.charAt(0) !== ' ' && v.charAt(v.length - 1) !== ' ' && v !== '.' &&
			v !== '..' && v.length <= +a[0]) ? null : no('file');
	case 'ident': {
		const c = identCheck(v, +a[0]);
		if (c)
			return no(c);
		if (a.length > 2 || (a.length > 1 && a[1] !== '1'))
			return { code: 'kind' };           /* (an ident form of another flag: gk_form_check's UNKNOWN) */
		return (a[1] === '1' && identDecode(v, +a[0]).bytes[0] === 0) ? no('ident_empty') : null;
	}
	case 'serial':
		return kSerial(b) ? null : no('serial');
	case 'ploam': {
		const r = ploamBytes((rel && rel['gpon.onu.ploam_password_fmt']) || '', v);
		return r.error ? no('ploam_' + r.error) : null;
	}
	case 'omcc':
		return (kDec(v, 0, 255) && a.join(':').split(',').indexOf(String(+v)) >= 0) ? null : no('omcc');
	case 'uvlan':
	case 'tvlan':
	case 'mgmt':
		return kIntent(f.kind, a, b);
	case 'ipv4':
		return kIPv4(v, a[0] === 'prefix') ? null : no('ipv4');
	case 'mac':                             /* gpon_keys.c GKF_MAC (omng_mac_check): a netdev's unicast MAC — not all zeros, no group bit */
		return (/^[0-9A-Fa-f]{2}(:[0-9A-Fa-f]{2}){5}$/.test(v) && !(parseInt(v.substr(0, 2), 16) & 1) &&
			!/^(00:){5}00$/.test(v)) ? null : no('mac');
	case 'a0':
		return kA0(a[0], +a[1], v);
	case 'br': {
		if (v === 'factory')
			return null;
		return (/^[0-9]{1,3}$/.test(v) && +v >= +a[0] && +v <= +a[1]) ? null : no('br');
	}
	case 'a0byte': {                        /* an A0h byte the module derives (sfp_img.h sfp_eo_parse): factory, decimal or 0x hex */
		if (v === 'factory')
			return null;
		const n = /^[0-9]{1,3}$/.test(v) ? +v : /^0x[0-9A-Fa-f]{1,2}$/.test(v) ? parseInt(v.substr(2), 16) : -1;
		return (n >= +a[0] && n <= +a[1]) ? null : no('a0byte');
	}
	case 'prow':                            /* the custom profile's rows (gpon.@profile.class / attr / answer / fact) */
		return kRows(a, v);
	case 'pcell':                           /* a custom profile's cells, COORD=VALUE (GK_PCELL_ITEM_MAX 127) */
		return kIdList(a, v, 'pcell_row', 127);
	case 'ppolicy':                         /* a custom profile's answer policy, NAME=WORD (a row: 95) */
		return kIdList(a, v, 'ppolicy_row', 95);
	case 'hex':                             /* exactly N bytes as 2N hex digits (an image hash, 7.I.6) */
		return new RegExp('^[0-9A-Fa-f]{' + (2 * +a[0]) + '}$').test(v) ? null : no('hex');
	}
	return no('kind');                      /* a kind this page does not know: refused, never waved through */
}

/* each row kind's notation (omng_prof_rows.h), shown in a refusal as written — not words to translate */
const ROW_SHAPE = { answer: 'CLASS.ACTION=RESULT / CLASS.ACTION.INSTANCE=RESULT / CLASS.ACTION[.INSTANCE]/MASK=RESULT',
	attr: 'CLASS.N=r / rw / absent / present', class: 'CLASS=absent / present', fact: '+LAYER.KIND / -LAYER.KIND' };

/* the page's words for a refusal (the codes keyCheck returns; numbers from the option's form) */
function keyRefusal(spec, r) {
	const a = keyForm(spec).a;
	switch (r.code) {
	case 'uint': return _('Enter a number from %d to %d.').format(+a[0], +a[1]);
	case 'safe_char': return _('Only letters, digits and . _ @ : + = % , / ^ - are allowed (no spaces, quotes or shell characters).');
	case 'safe_long': return _('At most %d characters.').format(+a[0]);
	case 'ident_print': return _('Only printable ASCII characters; write any other byte as "\\xHH".');
	case 'ident_space': return _('No space at the start or at the end.');
	case 'ident_quote': return _('No single quote; write it as "\\x27".');
	case 'ident_backslash': return _('A backslash must start "\\0" or "\\xHH"; write a backslash itself as "\\x5c".');
	case 'ident_fit': return _('At most %d bytes (trailing "\\0" padding does not count).').format(+a[0]);
	case 'ident_zero': return _('"\\0" is allowed only as padding at the end.');
	case 'serial': return _('Expected 4 characters followed by 8 hex digits (e.g. HWTC1234ABCD), or 16 hex digits.');
	case 'ploam_text_char': return _('Text: only printable ASCII characters (letters, digits, space and symbols). Use Hex for other bytes.');
	case 'ploam_text_long': return _('Text: at most 10 characters.');
	case 'ploam_hex_char': return _('Hex: only the digits 0-9 and a-f, in pairs that may be separated by spaces or colons.');
	case 'ploam_hex_len': return _('Hex: 20 hex digits (10 bytes), or 0x followed by fewer, padded with zeros.');
	/* what the stock firmware sent for any other code — the refusal's second sentence (gpon_keys.c's too) */
	case 'omcc': return _('Enter a known OMCC version: 128-134, 150, 160-164 or 176-180.');
	case 'uvlan': return a[2] === 'x' ? _('Enter a VLAN ID from 0 to 4094, "u", or "x".') : _('Enter a VLAN ID from 0 to 4094, or "u".');
	case 'tvlan_many': return _('At most 16 pairs (%d given).').format(r.n);
	case 'tvlan_pair': return _('Invalid entry "%s". Use pairs such as 2:41,3:43,4:u,5:44@5,x:46 (VLAN 0-4094, "u" = untagged, "@0-8" = priority, "x:V" = do not deliver VLAN V, once and not also in another pair).').format(r.text);
	case 'mgmt': return _('Enter a VLAN ID from 1 to 4094.');
	case 'ipv4': return _('Enter an IPv4 address such as 192.168.1.1 (no leading zeros, no prefix length).');
	case 'a0_text': return _('1 to %d printable characters, not starting with a space.').format(+a[1]);
	case 'a0_oui': return _('Three hex bytes, e.g. 00:E0:4C.');
	case 'a0_date': return _('YYMMDD, optionally followed by a 1-2 character lot code.');
	case 'br': return _('Empty, "factory", or a number from 1 to 255 (units of 100 Mbit/s).');
	case 'a0byte': return _('Empty, "factory", or a number from 0 to 255 (or 0x00 to 0xff).');
	/* gpon.onu.persona — a device this module's persona library does not have */
	case 'enum': return _('Choose one of the values in the list.');
	/* a list of the owner's identity rows (the shapes are the grammar's notation, omng_prof_rows.h) */
	case 'prow_space': return _('Separate the rows with one space.');
	case 'prow_row': return _('"%s" is not a row of this list. Rows are written %s.').format(r.text,
		ROW_SHAPE[a[0]] || a[0]);
	case 'prow_many': return _('At most %d rows (%d given).').format(+a[1], r.n);
	/* a custom profile's cells and policy items, and the at-most-once rule of its lists */
	case 'ident_empty': return _('All-zero bytes are not a valid value: switch this off to use the model\'s value.');
	case 'pcell_row': return _('"%s" is invalid for this profile. Enter each value as CELL=VALUE (for example 257.3=340). Use the cell\'s format and write spaces in text as "\\x20". Set "What the OLT sees" values on the unit itself.').format(r.text);
	case 'ppolicy_row': return _('"%s" is not a policy item. Each is written NAME=WORD, with one of that row\'s words.').format(r.text);
	case 'list_twice': return _('"%s" appears twice. List each item only once.').format(r.text);
	case 'list_many': return _('At most %d items (%d given).').format(r.max, r.n);
	case 'hex': return _('Exactly %d bytes, written as %d hex digits.').format(+a[0], 2 * +a[0]);
	}
	return _('Expecting: %s').format(String(spec));
}

let keyForms = null;

function rowWords(kind) {
	if (kind === 'attr' || kind === 'access')
		return K_ACCESS.slice();
	if (kind === 'class')
		return K_ACCESS.slice(2);
	/* 'layer' — the switches' LAYERs, the fact form's last field (prow:fact:MAX:KINDS:LAYERS) */
	const spec = keyForms ? keyForms['gpon.@profile.' + (kind === 'layer' ? 'fact' : kind)] : null;
	const a = spec ? keyForm(spec).a : [];
	if (kind === 'layer')
		return (a[0] === 'fact' && a.length > 3) ? String(a[3]).split('|').filter(function(w) { return w !== ''; }) : [];
	return (a[0] === kind) ? String(a[2] || '').split('|').filter(function(w) { return w !== ''; }) : [];
}

function vKey(key, rel) {
	return function(section_id, value) {
		if (!keyForms)
			return (value == null || value === '') ? true :
				_('The module\'s rules for this field could not be read. Reload the page before saving.');
		const spec = keyForms[typeKey(key)];
		if (!spec)
			return true;
		const r = keyCheck(spec, value, rel ? rel(section_id) : null);
		return r ? keyRefusal(spec, r) : true;
	};
}

/* a custom profile's option (gpon.u_NAME.OPTION, NAME 1-22 of a-z0-9_) is a row of the registry under its TYPE key
 * gpon.@profile.OPTION; any other key is its own */
function typeKey(key) {
	const m = /^gpon\.u_[a-z0-9_]{1,22}\.([A-Za-z0-9_]+)$/.exec(String(key));
	return m ? 'gpon.@profile.' + m[1] : String(key);
}

/* a validator of a VALUE by its form string alone (a row of persona.cells[] / key_forms profile tables carries `form`, the very
 * string an option of that form has) -> (value) -> true | the refusal */
function vForm(spec) {
	return function(value) {
		if (spec == null || spec === '')
			return true;
		const r = keyCheck(spec, value, null);
		return r ? keyRefusal(spec, r) : true;
	};
}
/* KEYS-PURE END */

let keyTexts = null, keyDefs = null, keyProfile = null;

/* option `key`'s help text: part i (a text the page splits around its own lines), or every part, one per line */
function keyText(key, i) {
	const t = keyTexts ? keyTexts[key] : null;
	if (typeof t !== 'string' || t === '')
		return '';
	const parts = t.split('\f');
	if (i != null)
		return (parts[i] != null) ? _(parts[i]) : '';
	return parts.map(function(p) { return _(p); }).join('\n');
}

function profileTables() {
	const p = keyProfile;
	if (!p)
		return null;
	const tr = function(t) { return (typeof t === 'string' && t !== '') ? _(t) : ''; };
	const place = function(c) {
		if (c.store === 'unit')
			return /^[a-z_]+\.[A-Za-z0-9_@]+\.[A-Za-z0-9_]+$/.test(String(c.home || '')) ? { store: 'unit', uci: String(c.home) } : null;
		if (c.store !== 'profile')
			return null;
		return (c.kind === 'policy') ? { store: 'profile', list: 'policy', key: String(c.id) }
			: c.cell ? { store: 'profile', list: 'cell', key: String(c.cell) } : null;
	};
	return {
		groups: (Array.isArray(p.groups) ? p.groups : []).map(function(g) { return Object.assign({}, g, { title: tr(g.title), lead: tr(g.lead) }); }),
		cells: (Array.isArray(p.cells) ? p.cells : []).filter(function(c) { return c && c.id; }).map(function(c) {
			const at = place(c);
			return Object.assign({}, c, { name: tr(c.name), help: tr(c.help), place: at, overridable: !!at,
				words: (Array.isArray(c.words) ? c.words : []).map(function(w) { return { word: String(w.word), label: tr(w.label) || String(w.word) }; }),
				bits: (Array.isArray(c.bits) ? c.bits : []).map(function(b) { return { bit: +b.bit, known: !!b.known, label: tr(b.label), helps: tr(b.helps) }; }) });
		}),
		facts: (Array.isArray(p.facts) ? p.facts : []).map(function(f) { return Object.assign({}, f, { name: tr(f.name), help: tr(f.help) }); })
	};
}

/* every row of the identity — the static half (profileTables, in the tables' order) joined BY
 * ID with the resolved half omcid gives (persona.cells[]: { id, class, model, owner, in_force, same, runs }; the status, or
 * profile_resolve's persona for a draft). A row omcid does not give (omcid down) has model / owner / in_force null. [] without the
 * tables */
function identityRows(persona) {
	const t = profileTables();
	if (!t)
		return [];
	const by = {};
	((persona && Array.isArray(persona.cells)) ? persona.cells : []).forEach(function(r) { if (r && r.id != null) by[String(r.id)] = r; });
	return t.cells.map(function(c) {
		const r = by[String(c.id)] || {};
		return Object.assign({}, c, { 'class': r['class'] || null, model: r.model || null, owner: r.owner || null,
			in_force: r.in_force || null, same: r.same === true, runs: (r.runs != null) ? r.runs : null });
	});
}

/* the name of the identity's row `id` (profileTables, translated), or '' — where a document names a row by its id alone (the
 * Connection assistant's identity evidence) */
function cellName(id) {
	const row = ((profileTables() || {}).cells || []).filter(function(c) { return String(c.id) === String(id); })[0];
	return (row && row.name) ? row.name : '';
}

/* the tables' group `id` ({ id, title, lead }, translated), or {} without the tables — a page's words for a group (the custom
 * profiles' "Custom profiles") are its title */
function profileGroup(id) {
	return ((profileTables() || {}).groups || []).filter(function(g) { return g && g.id === id; })[0] || {};
}

/* the row of the identity whose home is option `uci` (a unit row), or null */
function identityRowOf(persona, uci) {
	return identityRows(persona).filter(function(c) { return c.place && c.place.store === 'unit' && c.place.uci === uci; })[0] || null;
}

/* THE rows ONU Configuration › What the OLT sees draws (its six common rows and the shape question, gpon.onu.uni_type): their one
 * home; the ONT Profile page shows them read-only with a link there */
function onuDraws(c) {
	const h = (c && c.place) || {};
	return !!(c && (c.common || (h.store === 'unit' && h.uci === 'gpon.onu.uni_type')));
}

function keyDef(key) {
	const d = keyDefs ? keyDefs[key] : null;
	return Array.isArray(d) ? d : [ null ];
}

function loadKeyForms() {
	return L.resolveDefault(callKeyForms(), {}).then(function(r) {
		keyForms = (r && r.forms && typeof r.forms === 'object') ? r.forms : null;
		keyTexts = (keyForms && r.texts && typeof r.texts === 'object') ? r.texts : null;
		keyDefs = (keyForms && r.defs && typeof r.defs === 'object') ? r.defs : null;
		keyProfile = (keyForms && r.profile && typeof r.profile === 'object') ? r.profile : null;
		return keyForms;
	});
}

function ponState(n) {
	if (n == null || n === '')        /* no reading: +null is 0, which used to print "O0, Power-up state" */
		return _('N/A');
	switch (+n) {
	case 0: return _('O0, Power-up state');
	case 1: return _('O1, Initial state');
	case 2: return _('O2, Standby state');
	case 3: return _('O3, Serial Number state');
	case 4: return _('O4, Ranging state');
	case 5: return _('O5, Operation state');
	case 6: return _('O6, Intermittent LOS state');
	case 7: return _('O7, Emergency Stop state');
	}
	return _('N/A');
}

function ponBadge(n) {
	const cls = (+n === 5) ? 'ok' : ((+n === 6 || +n === 7) ? 'err' : 'warn');
	return E('span', { 'class': 'gpon-badge ' + ((n == null) ? '' : cls) }, [ ponState(n) ]);
}

function slotReasonText(r) {
	switch (r) {
	case 'unreadable': return _('the partition cannot be read');
	case 'empty': return _('the partition is empty (erased)');
	case 'no_uimage': return _('no firmware header');
	case 'header_crc': return _('the firmware header checksum is wrong');
	case 'not_mips_kernel': return _('not a kernel for this module');
	case 'kernel_too_big': return _('the kernel does not fit the partition');
	case 'kernel_truncated': return _('the kernel is truncated');
	case 'no_rootfs': return _('no root filesystem after the kernel');
	case 'rootfs_too_big': return _('the root filesystem does not fit the partition');
	case 'rootfs_truncated': return _('the root filesystem is truncated');
	case 'retired': return _('a flash test found bad blocks: this image is no longer used');
	}
	return r || _('unknown');
}

function slotKindText(k) {
	switch (k) {
	case 'ours': return _('this firmware family (OpenWrt)');
	case 'stock': return _('the stock firmware');
	case 'empty': return _('empty');
	case 'bad': return _('not bootable');
	}
	return _('not found');
}

function secret(value) {
	if (value == null || value === '')
		return E('em', {}, [ _('not set') ]);
	return E('code', { 'class': 'gpon-secret' }, [ String(value) ]);
}

/* key/value table in the theme's own table classes */
function kvTable(rows) {
	injectStyle();	/* the Overview include builds a table without any tooltip, so the badge CSS must come from here too */
	return E('table', { 'class': 'table gpon-kv' }, rows.map(function(r) {
		return E('tr', { 'class': 'tr' }, [
			E('td', { 'class': 'td left' }, [ r[0], r[2] ? tipBadge(r[2]) : '' ]),
			E('td', { 'class': 'td left' }, [ (r[1] == null || r[1] === '') ? '?' : r[1] ])
		]);
	}));
}

/* what the module says about its boot loader settings' copies, from their state and how many the board keeps (`luci.gpon status`
 * boot_settings; the assistant's finding fw.boot_settings has the same two as facts): { level, title, text }, or null = nothing to
 * say. A board that keeps ONE copy must not be restarted once a write failed */
function bootSettings(b) {
	switch (b && b.state) {
	case 'copy_bad':
		return { level: 'warn', title: _('Only one good copy of the boot settings is left'),
			text: _('The second copy is damaged and could not be written again. Nothing is lost: the module uses the good one. Make a backup now (System > Backup / Flash Firmware), keep it on a PC, and do not switch or resize the boot slots.') };
	case 'write_failed':
		return (b.copies === 1) ? { level: 'err', title: _('A change could not be stored in the boot settings'),
			text: _('This module keeps its boot settings only once, and the flash did not take the last write. Do not restart or unplug it. Make a backup now (System > Backup / Flash Firmware), keep it on a PC, then send us a PON Logger report.') }
			: { level: 'warn', title: _('A change could not be stored in the boot settings'),
				text: _('The flash did not take the last write; the module keeps running on the copy it has. Make a backup now (System > Backup / Flash Firmware) and keep it on a PC. Then restart the module once. If this message comes back, do not switch or resize the boot slots, and send us a PON Logger report.') };
	case 'unreadable':
		return { level: 'err', title: _('The boot settings cannot be read'),
			text: _('Do not restart or unplug the module: it may not start again. Make a backup now (System > Backup / Flash Firmware), then send us a PON Logger report.') };
	}
	return null;
}

function rebootText(st) {
	return _('%d by "Reboot When Not Registered"').format(+st.reboot_nono5 || 0);
}

function oltText(info) {
	if (!info.olt_code)
		return _('not detected yet');
	if (info.olt_vendor && info.olt_vendor_name)
		return info.olt_vendor + ' (' + info.olt_vendor_name + (info.olt_vendor_aka ? '/' + info.olt_vendor_aka : '') + ')';
	return _('Other (%s)').format(info.olt_code);
}

/* the same message again — Copy pressed three times — raises ONE banner that counts ("Copied ×3"), not a stack of
 * them; a banner the user dismissed is gone, so the next one starts again at 1 */
const notes = {};
function notify(ok, text, code) {
	const key = (ok ? 'i:' : 'd:') + text, n = notes[key];
	if (n && document.body.contains(n.node)) {
		n.count++;
		n.badge.textContent = '×' + n.count;
		return n.node;
	}
	const badge = E('span', { 'class': 'gpa-note-count', 'style': 'margin-left:.5em; opacity:.75; font-weight:600' }, []);
	const node = ui.addNotification(null, E('p', {}, [ text, badge ]), ok ? 'info' : 'danger');
	if (code && node)
		node.setAttribute('data-code', code);
	notes[key] = { node: node, badge: badge, count: 1 };
	return node;
}


/* APPLY-PURE BEGIN */
/* the one sentence every re-registering option carries (say it before the user saves) */
function omcidRestartText() {
	return _('Save & Apply makes the ONU re-register with the OLT. The connection is interrupted until the OLT completes the set-up, typically within a minute.');
}

/* the declared effect of changing <config.section.option>: 'reregister' | 'live' | 'next_boot' | another name the backend
 * declares | null (not declared) */
function applyEffect(caps, key, trigger) {
	const rules = (caps && Array.isArray(caps.rules)) ? caps.rules : [];
	for (let i = 0; i < rules.length; i++)
		if (rules[i].key === key && (trigger == null || rules[i].trigger === trigger))
			return rules[i].effect;
	return null;
}

const ID_FIELDS = { 'gpon.onu.vendor_id': 4, 'gpon.onu.equipment_id': 20, 'gpon.onu.ont_version': 14 };

function uciText(v) {
	return (v == null) ? '' : (Array.isArray(v) ? v.join(' ') : String(v));
}

/* keys omcid re-registers for by EFFECT, as the value it acts on (omci-utils-ng src/omcid/omcid_reload.c
 * omcid_rl_plan: the template / VEIP transform / swdl_mode compared, not the text; omcid_config.c: uni_type 'veip' (any case)
 * picks the VEIP template and anything else the PPTP one, veip_layout [Pp][Rr][Xx]126 the PRX126 numbering, olt_fw_download
 * 'refuse' refuses and anything else pretends). The form writes an absent option as its default on a Save, so without this an
 * UNTOUCHED page announced a re-registration that omcid does not do (the shipped /etc/config/gpon has none of the three). */
const EFFECT_OF = {
	'gpon.onu.uni_type': function(v) { return v.toLowerCase() === 'veip' ? 'veip' : 'pptp'; },
	'gpon.onu.veip_layout': function(v) { return /^prx126$/i.test(v) ? 'prx126' : 'stock'; },
	'gpon.onu.olt_fw_download': function(v) { return v === 'refuse' ? 'refuse' : 'pretend'; },
	/* the IP hosts omcid adds (omcid_config.c: decimal 1..10, blanks around it and a '+' accepted; 1, empty and anything
	 * else add none) */
	'gpon.onu.ip_hosts': function(v) {
		const m = /^[ \t]*\+?([0-9]+)[ \t\r\n]*$/.exec(v), n = m ? parseInt(m[1], 10) : 1;
		return (n >= 2 && n <= 10) ? String(n) : 'none';
	}
};

/* does a rule fire for a stored value going from `was` to `now`? The identity fields compare decoded bytes, as
 * config_onu does ("CC4.A" and "CC4.A\0" are one value); the EFFECT_OF keys compare what omcid does with the value. */
function ruleFires(rule, was, now) {
	was = uciText(was);
	now = uciText(now);
	if (rule.trigger === 'off')
		return was === '1' && now !== '1';
	if (rule.trigger !== 'change')
		return false;
	const len = ID_FIELDS[rule.key];
	if (len) {
		const a = identDecode(was, len).bytes, b = identDecode(now, len).bytes;
		return !a.every(function(x, i) { return x === b[i]; });
	}
	const eff = EFFECT_OF[rule.key];
	return eff ? eff(was) !== eff(now) : was !== now;
}

function applyText(caps, key, trigger) {
	const e = applyEffect(caps, key, trigger);
	if (e === 'reregister')
		return omcidRestartText();
	return (e == null) ? _('Reboot to apply.') : '';
}

/* a gpon.onu option of what the OLT sees, as the pages name it — the ONE table (ONU Configuration's "Set on
 * this module" list and apply notice, the ONT Profile page's words): the option as a whole (a row list in the plural). -> the
 * name, or null for an option it does not hold */
function optionName(opt) {
	const n = {
		vendor_id: _('Vendor ID'), equipment_id: _('Equipment ID'), ont_version: _('ONT Version'), omcid_version: _('Software Version'),
		omcid_version2: _('Software Version (Image 1)'), omcc_version: _('OMCC Version'), tm_option: _('Traffic Management Option'),
		ident_pad: _('Identity Padding'), cp_hw_ver_sync: _('Card Identity'), uni_type: _('UNI Type'), veip_layout: _('VEIP Layout'),
		pon_slot: _('Ethernet Port Slot'), ip_hosts: _('IP Hosts'), mib_file: _('MIB Template'), persona: _('Model'),
		persona_accept: _('Answer Rule'), persona_quirk: _('Quirks'), persona_answer: _('Answer Rows'), persona_attr: _('Attribute Rows'),
		persona_class: _('Class Rows'), persona_fact: _('Fact Rows'), persona_dying_gasp: _('Dying Gasp'),
		omci_iop_mask: _('Compatibility switches')
	}[opt];
	return n || null;
}

/* the titles of the options whose PARSED (not yet saved) values will make Save & Apply re-register the ONU; [] when omcid
 * is not running (it takes the saved settings when it starts) or nothing re-registering changed. A changed option with no field
 * on the page (an option of the ONT Profile page, saved there and not applied) is named by optionName, else by its raw key */
function restartReasons(map, caps) {
	const out = [], raw = [];
	if (!caps || !caps.omcid || !caps.omcid.running || !Array.isArray(caps.rules))
		return out;
	caps.rules.forEach(function(r) {
		if (r.effect !== 'reregister')
			return;
		const p = String(r.key).split('.');
		if (p.length !== 3 || !ruleFires(r, (caps.committed || {})[r.key], uci.get(p[0], p[1], p[2])))
			return;
		const o = map.lookupOption(p[2], p[1], p[0]);
		const t = (o && o[0] && o[0].title) ? o[0].title : ((p[0] === 'gpon' && p[1] === 'onu' && optionName(p[2])) || r.key);
		if (out.indexOf(t) < 0)
			out.push(t);
	});
	return out;                                        /* never silent: a key no table names is listed as it is */
}

function rebootAfter(caps) {
	const keys = (caps && Array.isArray(caps.reboot_keys)) ? caps.reboot_keys : [];
	const was = (caps && caps.committed) || {};
	const now = function(k) { const p = String(k).split('.'); return uciText(uci.get(p[0], p[1], p[2])); };
	const changed = keys.some(function(k) { return uciText(was[k]) !== now(k); });
	const d = now('gpon.onu.rebootdirect'), w = now('gpon.onu.rebootwait');
	return (changed && keys.indexOf('gpon.onu.rebootdirect') >= 0 && d === '1' && /^[0-9]+$/.test(w)) ? w : null;
}

/* APPLY-PURE END */

/* APPLY-NOTICE BEGIN */
function applyNoticeContent(reasons, reboot) {
	if (!reasons.length && reboot == null)
		return null;
	const body = [];
	if (reasons.length)
		body.push(E('ul', {}, reasons.map(function(t) { return E('li', {}, [ t ]); })),
			E('p', {}, [ omcidRestartText() ]));
	if (reboot != null)
		body.push(E('p', {}, [ _('"Reboot Once" is set: the module reboots in %d s.').format(+reboot) ]),
			E('p', {}, [ _('The ONU leaves the OLT and the LAN link goes down until the module has started again.') ]));
	const title = !reasons.length ? _('Save & Apply reboots the module')
		: (reboot == null ? _('Save & Apply re-registers the ONU') : _('Save & Apply re-registers the ONU and reboots the module'));
	return { title: title, body: body };
}

/* what Save & Apply would do with the form AS IT STANDS, without staging anything: map.parse() writes into LuCI's in-browser
 * uci state exactly as Save would, the decision reads that state, and the state is put back — form.js Map.reset re-renders FROM
 * it, so a parse left behind would make Reset show the edits. Every write of a form option is synchronous, so the parse and the
 * restore finish within one task: no click can land between them. Two dry runs never overlap (they queue): a second one started
 * while the first one's parse is in the state would snapshot that parse and put IT back. -> Promise<{ reasons, reboot }>, or
 * null while a field is invalid (Save itself says why) */
let effectsQueue = Promise.resolve();

function pendingEffects(map, caps) {
	const run = function() {
		const saved = (uci.state != null) ? JSON.stringify(uci.state) : null;
		const restore = function() {
			if (saved != null)
				uci.state = JSON.parse(saved);
		};
		let p;
		try {
			p = Promise.resolve(map.parse());
		}
		catch (e) {
			restore();
			return null;
		}
		return p.then(function() {
			const r = { reasons: restartReasons(map, caps), reboot: rebootAfter(caps) };
			restore();
			return r;
		}, function() {
			restore();
			return null;
		});
	};
	const p = effectsQueue.then(run, run);
	effectsQueue = p.then(function() {}, function() {});
	return p;
}

/* keep `box` (a node above the form) showing what Save & Apply of `map` will do: drawn now, and again 300 ms after the last
 * change of any field under `root` (the map's own element, which LuCI keeps across the re-render after Save). Returns the
 * draw function, for the page to call after a re-render. */
function applyNoticeWatch(map, caps, root, box) {
	let timer = null;
	const draw = function() {
		timer = null;
		return pendingEffects(map, caps).then(function(r) {
			const c = r ? applyNoticeContent(r.reasons, r.reboot) : null;
			ppt.content(box, c ? notice('warn', c.body, { title: c.title }) : null);
		});
	};
	const later = function() {
		if (timer)
			window.clearTimeout(timer);
		timer = window.setTimeout(draw, 300);
	};
	[ 'widget-change', 'input', 'change' ].forEach(function(ev) { root.addEventListener(ev, later); });
	draw();
	return draw;
}
/* APPLY-NOTICE END */

function omcidRestartNow(why) {
	return new Promise(function(resolve) {
		dialog({ title: _('Re-register with the OLT'),
			body: E('p', {}, [ _('The ONU re-registers with the OLT. The connection is interrupted until the OLT completes the set-up, typically within a minute.') ]),
			onClose: function() { resolve(false); },
			actions: [ { label: _('Cancel'), cancel: true },
				{ label: _('Re-register'), cls: 'cbi-button-apply important', fn: function(d) { resolve(true); d.close(); } } ] });
	}).then(function(go) {
		return go ? restartAndWait() : null;
	});
}

/* is the re-registration `r` (luci.gpon omcid_restart's reply) complete in omcid_state's answer `st`? (APPLY-PURE's twin, kept
 * outside it: it decides a wait, not a text) */
function reregDone(r, st) {
	if (!st || !st.running || st.ploam_state !== 5)
		return false;
	const rr = st.reregistrations || {};
	return st.pid === r.pid && (rr.count || 0) > (r.count_before || 0) && !rr.active;
}

function restartAndWait() {
	return callOmcidRestart('restart').then(function(r) {
		if (!r || !r.ok) {
			notify(false, _('The ONU did not re-register: %s').format((r && r.error) || _('unknown error')));
			return false;
		}
		const wait = dialog({ title: _('Re-register with the OLT'), body: E('p', { 'class': 'spinning' }, [ _('Waiting for the OLT to set the ONU up again…') ]) });
		const t0 = Date.now();
		const poll = function() {
			return new Promise(function(res) { window.setTimeout(res, 2000); }).then(function() {
				return L.resolveDefault(callOmcidState(), {});
			}).then(function(st) {
				if (reregDone(r, st)) {
					wait.close();
					notify(true, _('The ONU registered again and the OLT set it up.'));
					return true;
				}
				if (Date.now() - t0 > 120000) {
					wait.close();
					notify(false, _('The ONU is not back in operation after 2 minutes: see Status → System Log.'));
					return false;
				}
				return poll();
			});
		};
		return poll();
	});
}

/* "Reboot now" for a boot-time change (partition switch, calibration). Asks first; a RAM-booted image is lost at a
 * reboot (the module then starts the firmware in flash), so the dialog says so. */
function rebootDialog(title, text, reason) {
	return L.resolveDefault(callSlot(), {}).then(function(slot) {
		return new Promise(function(resolve) {
			dialog({ title: title, onClose: function() { resolve(false); },
				body: [ E('p', {}, [ text ]),
					(slot && slot.current === 'ram')
						? E('p', { 'class': 'alert-message warning' }, [ _('This firmware runs from RAM: after a reboot the module starts the firmware in flash, which may answer at another address.') ])
						: '' ],
				actions: [ { label: _('Later'), cancel: true },
					{ label: _('Reboot now'), cls: 'cbi-button-negative important', fn: function(d) { resolve(true); d.close(); } } ] });
		});
	}).then(function(go) {
		if (!go)
			return false;
		return callReboot('reboot', reason).then(function(r) {
			if (!r || !r.ok) {
				notify(false, _('The module was not rebooted: %s').format((r && r.error) || _('unknown error')));
				return false;
			}
			dialog({ title: _('Rebooting…'), body: E('p', { 'class': 'spinning' }, [ _('The module is restarting; this page reloads when it answers again.') ]) });
			ui.awaitReconnect();
			return true;
		});
	});
}

const ICONS = {
	check: '<path d="M5 12.5l4.5 4.5L19 7.5"/>',
	cross: '<path d="M6.5 6.5l11 11M17.5 6.5l-11 11"/>',
	alert: '<path d="M12 3.5L2.5 20h19z"/><path d="M12 10v4.5M12 17.4v.1"/>',
	info: '<circle cx="12" cy="12" r="9"/><path d="M12 11v6M12 7.4v.1"/>',
	clock: '<circle cx="12" cy="12" r="9"/><path d="M12 7v5l3.5 2"/>',
	question: '<circle cx="12" cy="12" r="9"/><path d="M9.5 9.3a2.6 2.6 0 1 1 3.6 2.4c-.7.3-1.1.9-1.1 1.6v.5M12 16.9v.1"/>',
	light: '<circle cx="12" cy="12" r="3.8"/><path d="M12 2.5v2.2M12 19.3v2.2M2.5 12h2.2M19.3 12h2.2M5.3 5.3l1.6 1.6M17.1 17.1l1.6 1.6M5.3 18.7l1.6-1.6M17.1 6.9l1.6-1.6"/>',
	key: '<circle cx="8" cy="15.5" r="4"/><path d="M10.9 12.6L20 3.5M16.5 7l2.5 2.5M14 9.5l2 2"/>',
	talk: '<path d="M4 4.5h12a2 2 0 0 1 2 2v6.5a2 2 0 0 1-2 2H9.5L5 18.5V15H4a2 2 0 0 1-2-2V6.5a2 2 0 0 1 2-2z"/><path d="M20.5 9.5a1.5 1.5 0 0 1 1.5 1.5v5.5a1.5 1.5 0 0 1-1.5 1.5H20v2.5L16.8 18"/>',
	sliders: '<path d="M4 6.5h9M18 6.5h2M4 12h3M11 12h9M4 17.5h11M19 17.5h1"/><circle cx="15.5" cy="6.5" r="2.3"/><circle cx="8.8" cy="12" r="2.3"/><circle cx="17" cy="17.5" r="2.3"/>',
	traffic: '<path d="M8 20V5M4 9l4-4 4 4M16 4v15M12 15l4 4 4-4"/>',
	shield: '<path d="M12 3l8 3v6c0 4.6-3.4 8.3-8 9.3-4.6-1-8-4.7-8-9.3V6z"/><path d="M8.5 12.2l2.4 2.4 4.6-4.8"/>',
	shieldoff: '<path d="M12 3l8 3v6c0 4.6-3.4 8.3-8 9.3-4.6-1-8-4.7-8-9.3V6z"/><path d="M9 9l6 6M15 9l-6 6"/>',
	building: '<path d="M4 21V6.5L12 3l8 3.5V21M2 21h20M9.5 21v-4h5v4M8 8.5h2M14 8.5h2M8 12.5h2M14 12.5h2"/>',
	stick: '<rect x="2" y="8" width="15" height="8" rx="1.5"/><path d="M17 10h4.5v4H17M5 12h6"/>',
	router: '<rect x="3" y="12.5" width="18" height="7" rx="2"/><path d="M7 16h.1M10.5 16h.1M8 12.5L6 6.5M16 12.5l2-6"/>',
	globe: '<circle cx="12" cy="12" r="9"/><path d="M3 12h18M12 3c3 3.6 3 14.4 0 18M12 3c-3 3.6-3 14.4 0 18"/>',
	tv: '<rect x="3" y="5" width="18" height="12" rx="2"/><path d="M8.5 21h7M12 17v4"/>',
	phone: '<path d="M5.5 3.5h3.3l1.7 4.3-2.2 1.4a11 11 0 0 0 6.5 6.5l1.4-2.2 4.3 1.7v3.3a2 2 0 0 1-2.2 2A16.5 16.5 0 0 1 3.5 5.7a2 2 0 0 1 2-2.2z"/>',
	download: '<path d="M12 4v11M7 10.5l5 5 5-5M5 20h14"/>',
	undo: '<path d="M9 14L4 9l5-5"/><path d="M4 9h10.5a5.5 5.5 0 0 1 0 11H11"/>',
	code: '<path d="M8.5 7l-5 5 5 5M15.5 7l5 5-5 5"/>',
	link: '<path d="M14 4h6v6M20 4l-9 9M18 14v5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1h5"/>',
	flask: '<path d="M9 3h6M10 3v6.2L4.8 18a2 2 0 0 0 1.7 3h11a2 2 0 0 0 1.7-3L14 9.2V3M7.5 14.5h9"/>',
	wrench: '<path d="M14.5 6.5a4 4 0 0 0 5 5l-9 9a2.1 2.1 0 0 1-3-3l9-9a4 4 0 0 1-2-2z"/><path d="M14.5 6.5L17 4"/>',
	refresh: '<path d="M20 11a8 8 0 0 0-14.3-4.3L4 8.5M4 4v4.5h4.5M4 13a8 8 0 0 0 14.3 4.3l1.7-1.8M20 20v-4.5h-4.5"/>',
	search: '<circle cx="10.5" cy="10.5" r="6.5"/><path d="M15.4 15.4L20.5 20.5"/>',
	graph: '<rect x="2.5" y="4" width="6" height="5" rx="1.2"/><rect x="15.5" y="4" width="6" height="5" rx="1.2"/><rect x="9" y="15" width="6" height="5" rx="1.2"/><path d="M8.5 6.5h7M5.5 9v3.5h13V9M12 12.5V15"/>',
	copy: '<rect x="8.5" y="8.5" width="11.5" height="11.5" rx="2"/><path d="M15.5 8.5V5.5a1.5 1.5 0 0 0-1.5-1.5H5.5A1.5 1.5 0 0 0 4 5.5V14a1.5 1.5 0 0 0 1.5 1.5h3"/>',
	play: '<path d="M8 5.5l10.5 6.5L8 18.5z"/>',
	stop: '<rect x="6.5" y="6.5" width="11" height="11" rx="1.5"/>',
	agent: '<rect x="4" y="7.5" width="16" height="12" rx="3"/><path d="M12 3.5v4M9 12.8v.2M15 12.8v.2M9.5 16.3h5M2 12.5v3M22 12.5v3"/>',
	person: '<circle cx="12" cy="8" r="4"/><path d="M4 21c.8-4 4-6 8-6s7.2 2 8 6"/>',
	chevron: '<path d="M6 9.5l6 6 6-6"/>',
	/* Add · a model's locked facts · Upload */
	plus: '<path d="M12 5v14M5 12h14"/>',
	lock: '<rect x="5" y="10.5" width="14" height="10" rx="2"/><path d="M8.5 10.5V7.5a3.5 3.5 0 0 1 7 0v3"/>',
	upload: '<path d="M12 16V5M7 9.5l5-5 5 5M5 20h14"/>',
	plate: '<rect x="2.5" y="6" width="19" height="12" rx="2"/><path d="M6.5 10.3h11M6.5 13.8h6.5"/>'
};

const STATE_ICON = { ok: 'check', warn: 'alert', err: 'cross', wait: 'clock', unknown: 'question', info: 'info' };

function icon(name, px) {
	const body = ICONS[name] || ICONS.info;
	const s = px || 24;
	return E('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" width="' + s + '" height="' + s + '" fill="none" ' +
		'stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true" focusable="false" ' +
		'class="gpa-icon">' + body + '</svg>');
}

function stateWord(state) {
	switch (state) {
	case 'ok': return _('Working');
	case 'warn': return _('Needs attention');
	case 'err': return _('Not working');
	case 'wait': return _('Not reached yet');
	case 'info': return _('Information');
	}
	return _('Unknown');
}

let astyled = false;

function injectAssistStyle() {
	if (astyled)
		return;
	astyled = true;
	ppt.adapt();
	document.querySelector('head').appendChild(E('style', { 'type': 'text/css' }, [
		/* the state colour of a block: --gpa-c (fill / line) and --gpa-on (what is drawn on it) */
		'.gpa-s-ok { --gpa-c:var(--success-color-high, #2e7d32); --gpa-on:var(--on-success-color, #fff) }',
		'.gpa-s-warn { --gpa-c:var(--warn-color-high, #ef6c00); --gpa-on:var(--on-warn-color, #000) }',
		'.gpa-s-err { --gpa-c:var(--error-color-high, #c62828); --gpa-on:var(--on-error-color, #fff) }',
		'.gpa-s-info, .gpa-s-shield { --gpa-c:var(--primary-color-high, #1976d2); --gpa-on:var(--on-primary-color, #fff) }',
		'.gpa-s-wait, .gpa-s-unknown { --gpa-c:var(--text-color-medium, #888); --gpa-on:var(--background-color-high, #fff) }',
		/* a card a button pointed at says so — two rings in its own colour (one steady ring when motion is reduced) */
		'@keyframes gpa-flash { 0% { box-shadow:0 0 0 0 var(--gpa-c) } 70% { box-shadow:0 0 0 9px transparent } 100% { box-shadow:0 0 0 0 transparent } }',
		'.gpa-flash { animation:gpa-flash .85s ease-out 2; outline:2px solid var(--gpa-c); outline-offset:2px }',
		'@media (prefers-reduced-motion: reduce) { .gpa-flash { animation:none } }',
		'.gpa-icon { display:block; flex:none }',
		/* hero */
		'.gpa-hero { display:flex; gap:1.1em; align-items:flex-start; padding:1.25em 1.4em; margin:0 0 1.4em; border-radius:14px; ' +
			'border:1px solid var(--gpa-c); border-color:color-mix(in srgb, var(--gpa-c) 45%, transparent); ' +
			'background:transparent; background:color-mix(in srgb, var(--gpa-c) 10%, transparent) }',
		'.gpa-hero-icon { flex:none; width:60px; height:60px; border-radius:50%; background:var(--gpa-c); color:var(--gpa-on); ' +
			'display:flex; align-items:center; justify-content:center; box-shadow:0 0 0 6px color-mix(in srgb, var(--gpa-c) 18%, transparent) }',
		'.gpa-hero-body { min-width:0; flex:1 }',
		'.gpa-hero-title { font-size:1.55em; font-weight:600; line-height:1.25; margin:.1em 0 .35em }',
		'.gpa-hero-text { font-size:1.05em; line-height:1.5; margin:0 }',
		'.gpa-hero-actions { display:flex; flex-wrap:wrap; gap:.6em; margin-top:.9em; align-items:center }',
		'.gpa-btn { white-space:normal !important; word-break:normal !important; overflow-wrap:break-word; text-align:center; line-height:1.3; display:inline-flex !important; ' +
			'align-items:center; gap:.45em; min-height:2.3em; height:auto !important; padding-top:.35em; padding-bottom:.35em }',
		'.gpa-btn .gpa-icon { width:1.15em; height:1.15em }',
		'.gpa-muted { color:var(--pp-muted-fg, #666) }',
		'.gpa-small { font-size:90% }',
		/* the stepper: a grid; stations in row 1 (wide) and the open panel spanning row 2; one column on a phone */
		'.gpa-steps { display:grid; grid-template-columns:repeat(var(--gpa-n, 5), minmax(0, 1fr)); column-gap:0; row-gap:0; margin:.4em 0 1.4em }',
		'.gpa-st { position:relative; display:flex; flex-direction:column; align-items:center; gap:.2em; background:none !important; ' +
			'border:0 !important; box-shadow:none !important; color:inherit !important; font:inherit; cursor:pointer; padding:.2em .3em .7em; ' +
			'text-align:center; min-width:0; grid-row:1; margin:0; border-radius:10px }',
		'.gpa-st:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'.gpa-st::before, .gpa-st::after { content:""; position:absolute; top:calc(.2em + 23px); height:4px; margin-top:-2px; ' +
			'background:var(--text-color-low, #ccc); opacity:.55; z-index:0 }',
		'.gpa-st::before { left:0; right:50% } .gpa-st::after { left:50%; right:0 }',
		'.gpa-st.gpa-first::before, .gpa-st.gpa-last::after { display:none }',
		'.gpa-st.gpa-in::before { background:var(--success-color-high, #2e7d32); opacity:1 }',
		'.gpa-st.gpa-out::after { background:var(--success-color-high, #2e7d32); opacity:1 }',
		'.gpa-dot { position:relative; z-index:1; width:46px; height:46px; border-radius:50%; display:flex; align-items:center; ' +
			'justify-content:center; background:var(--gpa-c); color:var(--gpa-on); transition:box-shadow .15s }',
		'.gpa-s-wait .gpa-dot, .gpa-s-unknown .gpa-dot { background:var(--background-color-high, #fff); color:var(--gpa-c); ' +
			'border:2px dashed var(--gpa-c) }',
		'.gpa-st[aria-expanded="true"] .gpa-dot { box-shadow:0 0 0 5px var(--background-color-high, #fff), 0 0 0 8px var(--gpa-c) }',
		'.gpa-st:hover .gpa-dot { box-shadow:0 0 0 5px color-mix(in srgb, var(--gpa-c) 25%, transparent) }',
		'.gpa-st[aria-expanded="true"]:hover .gpa-dot { box-shadow:0 0 0 5px var(--background-color-high, #fff), 0 0 0 8px var(--gpa-c) }',
		'.gpa-glyph { position:absolute; right:-5px; bottom:-5px; width:19px; height:19px; border-radius:50%; background:var(--gpa-c); ' +
			'color:var(--gpa-on); display:flex; align-items:center; justify-content:center; ' +
			'box-shadow:0 0 0 2px var(--background-color-high, #fff) }',
		'.gpa-glyph .gpa-icon { width:13px; height:13px; stroke-width:3 }',
		'.gpa-st-label { font-weight:600; line-height:1.25; margin-top:.35em; hyphens:auto; -webkit-hyphens:auto; overflow-wrap:break-word }',
		'.gpa-st[aria-expanded="true"] .gpa-st-label { text-decoration:underline; text-decoration-thickness:2px; text-underline-offset:4px; ' +
			'text-decoration-color:var(--gpa-c) }',
		'.gpa-st-cap { font-size:88%; line-height:1.3; color:var(--pp-muted-fg, #666); hyphens:auto; -webkit-hyphens:auto; overflow-wrap:break-word }',
		'.gpa-st-panel { grid-row:2; grid-column:1 / -1; border-radius:12px; padding:1em 1.2em; margin-top:.3em; ' +
			'border:1px solid var(--gpa-c); border-color:color-mix(in srgb, var(--gpa-c) 40%, transparent); ' +
			'background:transparent; background:color-mix(in srgb, var(--gpa-c) 7%, transparent) }',
		'.gpa-st-panel[hidden] { display:none }',
		'.gpa-st-panel h4 { margin:0 0 .45em; font-size:1.1em; line-height:1.35; display:flex; align-items:flex-start; gap:.5em }',
		'.gpa-st-panel h4 .gpa-icon { margin-top:.1em }',
		'.gpa-st-panel h4 .gpa-icon { color:var(--gpa-c) }',
		'.gpa-st-panel p { margin:.3em 0; line-height:1.5 }',
		'@media (max-width: 640px) {' +
			' .gpa-steps { grid-template-columns:minmax(0, 1fr) }' +
			' .gpa-st { grid-row:auto !important; grid-column:1 !important; flex-direction:row; flex-wrap:wrap; align-items:center; text-align:left; ' +
			'   padding:.55em .3em .55em 64px; min-height:62px; column-gap:.6em }' +
			' .gpa-st .gpa-dot { position:absolute; left:6px; top:50%; margin-top:-23px }' +
			' .gpa-st-label { margin:0 }' +
			' .gpa-st-cap { flex-basis:100% }' +
			' .gpa-st::before, .gpa-st::after { left:27px !important; right:auto !important; width:4px; height:auto; margin:0 }' +
			' .gpa-st::before { top:0; bottom:50% } .gpa-st::after { top:50%; bottom:0 }' +
			' .gpa-st-panel { grid-row:auto; margin:0 0 0 27px; border-radius:0 12px 12px 0; border-width:0 0 0 4px; ' +
			'   border-left-color:var(--gpa-c); padding:.75em .9em .85em 1.4em }' +
			' .gpa-hero { padding:1em; gap:.8em } .gpa-hero-icon { width:46px; height:46px } .gpa-hero-icon .gpa-icon { width:26px; height:26px }' +
			' .gpa-hero-title { font-size:1.22em }' +
		' }',
		/* finding cards */
		'.gpa-cards { display:flex; flex-direction:column; gap:.9em }',
		'.gpa-card { position:relative; border-radius:12px; padding:1em 1.2em 1em 1.5em; overflow:hidden; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); background:var(--background-color-high, transparent) }',
		'.gpa-card::before { content:""; position:absolute; left:0; top:0; bottom:0; width:6px; background:var(--gpa-c) }',
		'.gpa-card-head { display:flex; align-items:flex-start; gap:.65em; flex-wrap:wrap }',
		'.gpa-card-head > .gpa-icon { color:var(--gpa-c); margin-top:.1em }',
		'.gpa-card-title { font-size:1.12em; font-weight:600; margin:0; flex:1 1 14em; line-height:1.35 }',
		'.gpa-card p { margin:.45em 0; line-height:1.5 }',
		'.gpa-card-actions { display:flex; flex-wrap:wrap; gap:.6em; align-items:center; margin-top:.75em }',
		'.gpa-done { display:inline-flex; align-items:center; gap:.35em; font-weight:600; color:var(--pp-ok-fg, #2e7d32) }',
		'.gpa-testing { display:inline-flex; align-items:center; gap:.35em; font-weight:600; color:var(--pp-info-fg, #1976d2) }',
		/* risk chips */
		'.gpa-risk { display:inline-flex; align-items:center; gap:.35em; font-size:85%; line-height:1.3; padding:.2em .7em .2em .5em; ' +
			'border-radius:1em; border:1px solid var(--gpa-c); color:inherit; ' +
			'background:transparent; background:color-mix(in srgb, var(--gpa-c) 12%, transparent) }',
		'.gpa-risk .gpa-icon { width:1.1em; height:1.1em; color:var(--gpa-c) }',
		/* notices */
		'.gpa-notice { display:flex; gap:.9em; align-items:flex-start; border-radius:12px; padding:1em 1.2em; margin:0 0 1em; ' +
			'border:1px solid var(--gpa-c); border-color:color-mix(in srgb, var(--gpa-c) 45%, transparent); ' +
			'background:transparent; background:color-mix(in srgb, var(--gpa-c) 8%, transparent) }',
		'.gpa-notice-icon { flex:none; width:42px; height:42px; border-radius:50%; display:flex; align-items:center; justify-content:center; ' +
			'background:var(--gpa-c); color:var(--gpa-on) }',
		'.gpa-notice-body { min-width:0; flex:1 } .gpa-notice-title { font-weight:600; font-size:1.08em; margin:.15em 0 .3em }',
		'.gpa-notice-body p { margin:.3em 0; line-height:1.5 }',
		'.gpa-notice-body a { color:inherit; text-decoration:underline; text-underline-offset:2px; font-weight:600 }',
		'.gpa-notice-body ul { margin:.3em 0 .3em 1.2em; padding:0 } .gpa-notice-body li { color:inherit; display:list-item }',
		/* details */
		'details.gpa-details { margin:.5em 0 }',
		'details.gpa-details > summary { cursor:pointer; list-style:none; display:inline-flex; align-items:center; gap:.4em; ' +
			'font-weight:600; padding:.2em 0; border-radius:4px }',
		'details.gpa-details > summary::-webkit-details-marker { display:none }',
		'details.gpa-details > summary::before { content:""; width:.5em; height:.5em; border-right:2px solid currentColor; ' +
			'border-bottom:2px solid currentColor; transform:rotate(-45deg); transition:transform .15s; margin:0 .25em 0 .1em }',
		'details.gpa-details[open] > summary::before { transform:rotate(45deg) }',
		'details.gpa-details > summary:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'details.gpa-details > .gpa-details-body { padding:.4em 0 .2em 1.3em }',
		/* switch */
		'.gpa-switch { display:inline-flex; align-items:center; gap:.6em; cursor:pointer; font-weight:600 }',
		'.gpa-switch input { appearance:none; -webkit-appearance:none; width:44px; height:24px; border-radius:12px; margin:0; ' +
			'position:relative; cursor:pointer; background:var(--text-color-low, #bbb); transition:background .15s; flex:none; border:0 }',
		'.gpa-switch input::after { content:""; position:absolute; left:3px; top:3px; width:18px; height:18px; border-radius:50%; ' +
			'background:#fff; transition:left .15s; box-shadow:0 1px 2px rgba(0,0,0,.3) }',
		'.gpa-switch input:checked { background:var(--success-color-high, #2e7d32) } .gpa-switch input:checked::after { left:23px }',
		'.gpa-switch input:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'.gpa-switch input:disabled { opacity:.5; cursor:default }',
		/* footstrap draws EVERY checkbox — a::before square, and on
:checked a check-mark MASK over::after, which is this switch's knob — and gives it a 24px hit box with negative margins.
		   The switch draws itself, so the theme's drawing is switched off here */
		'.gpa-switch input::before { content:none !important; display:none !important }',
		/* (and footstrap's own switch, a LuCI form checkbox, moves ITS knob by a transform: the Logger page's switches are such
		   checkboxes, so this knob takes no transform of the theme's) */
		'.gpa-switch input::after, .gpa-switch input:checked::after { -webkit-mask:none !important; mask:none !important; inset:auto !important; ' +
			'right:auto; bottom:auto; margin:0 !important; width:18px !important; height:18px !important; background:#fff !important; ' +
			'transform:none !important }',
		'.gpa-switch input::after { left:3px !important; top:3px !important } .gpa-switch input:checked::after { left:23px !important }',
		'.gpa-switch input { margin:0 !important; width:44px !important; height:24px !important }',
		'.gpa-mode { margin:.5em 0 1em } .gpa-mode > p { margin:.35em 0 0 }'
	]));
}

function hero(o) {
	injectAssistStyle();
	const st = o.state || 'info';
	return E('section', { 'class': 'gpa-hero gpa-s-' + st, 'role': 'status', 'aria-live': 'polite' }, [
		E('div', { 'class': 'gpa-hero-icon' }, [ icon(o.icon || STATE_ICON[st] || 'info', 34) ]),
		E('div', { 'class': 'gpa-hero-body' }, [
			E('h2', { 'class': 'gpa-hero-title' }, [ o.title ]),
			o.text ? E('p', { 'class': 'gpa-hero-text' }, [ o.text ]) : '',
			(o.actions && o.actions.length) ? E('div', { 'class': 'gpa-hero-actions' }, o.actions) : ''
		])
	]);
}

let stepUid = 0;

/* the journey: stations joined by a line (green up to the last station that works), one open panel */
function stepper(stations, o) {
	injectAssistStyle();
	o = o || {};
	const uid = 'gpa-steps' + (++stepUid);
	const n = stations.length;
	const root = E('div', { 'class': 'gpa-steps', 'style': '--gpa-n:' + n, 'role': 'group', 'aria-label': o.label || '' });
	const btns = [], panels = [];
	let current = null;

	const select = function(id, focus) {
		current = id;
		stations.forEach(function(s, i) {
			const on = s.id === id;
			btns[i].setAttribute('aria-expanded', on ? 'true' : 'false');
			if (on) panels[i].removeAttribute('hidden'); else panels[i].setAttribute('hidden', 'hidden');
			if (on && focus) btns[i].focus();
		});
		if (o.onSelect)
			o.onSelect(id);
	};

	stations.forEach(function(s, i) {
		const st = s.state || 'unknown';
		const pid = uid + '-p' + i;
		const b = E('button', {
			'type': 'button', 'class': 'gpa-st gpa-s-' + st + ' gpa-c' + (i + 1) + (i === 0 ? ' gpa-first' : '') + (i === n - 1 ? ' gpa-last' : '') +
				((i > 0 && stations[i - 1].state === 'ok') ? ' gpa-in' : '') + ((st === 'ok' && i < n - 1) ? ' gpa-out' : ''),
			'style': 'grid-column:' + (i + 1),   /* the phone query overrides it (!important) */
			'data-st': s.id,                     /* the station's id, for the render probes */
			'aria-controls': pid, 'aria-expanded': 'false',
			'aria-label': _('Step %d of %d: %s — %s').format(i + 1, n, s.label, stateWord(st)) + (s.caption ? ' (' + s.caption + ')' : ''),
			'click': function() { select(s.id, false); },
			'keydown': function(ev) {
				const k = ev.key;
				let j = -1;
				if (k === 'ArrowRight' || k === 'ArrowDown') j = (i + 1) % n;
				else if (k === 'ArrowLeft' || k === 'ArrowUp') j = (i - 1 + n) % n;
				else if (k === 'Home') j = 0;
				else if (k === 'End') j = n - 1;
				if (j >= 0) { ev.preventDefault(); select(stations[j].id, true); }
			}
		}, [
			E('span', { 'class': 'gpa-dot' }, [ icon(s.icon || 'info', 24),
				E('span', { 'class': 'gpa-glyph' }, [ icon(STATE_ICON[st] || 'question', 13) ]) ]),
			E('span', { 'class': 'gpa-st-label' }, [ s.label ]),
			E('span', { 'class': 'gpa-st-cap' }, [ s.caption || stateWord(st) ])
		]);
		const p = E('div', { 'class': 'gpa-st-panel gpa-s-' + st, 'id': pid, 'role': 'region', 'aria-label': s.label, 'hidden': 'hidden' },
			(typeof s.panel === 'function') ? s.panel() : (s.panel || ''));
		btns.push(b);
		panels.push(p);
		root.appendChild(b);
		root.appendChild(p);
	});
	const first = stations.filter(function(s) { return s.id === o.selected; })[0] || stations[0];
	if (first) {
		current = first.id;
		stations.forEach(function(s, i) {
			btns[i].setAttribute('aria-expanded', s.id === current ? 'true' : 'false');
			if (s.id === current) panels[i].removeAttribute('hidden');
		});
	}
	return { node: root, select: function(id) { select(id, true); }, current: function() { return current; } };
}

function riskBadge(tier, kind) {
	injectAssistStyle();
	let st, ic, text;
	if (+tier === 0) { st = 'ok'; ic = 'shield'; text = _('Safe — only changes this module'); }
	else if (+tier === 1) { st = 'warn'; ic = 'flask'; text = _('The operator can notice — the module tests it first'); }
	else if (kind === 'ask') { st = 'info'; ic = 'person'; text = _('Needs information from the operator\'s ONT'); }
	else { st = 'warn'; ic = 'refresh'; text = _('The module re-registers with the OLT'); }
	return chip(st, ic, text);
}

function notice(kind, content, o) {
	injectAssistStyle();
	o = o || {};
	const st = kind || 'info';
	return E('div', { 'class': 'gpa-notice gpa-s-' + st, 'role': (st === 'err' || st === 'warn') ? 'alert' : 'note', 'data-code': o.code || null }, [
		E('div', { 'class': 'gpa-notice-icon' }, [ icon(o.icon || (st === 'shield' ? 'shield' : STATE_ICON[st]) || 'info', 24) ]),
		E('div', { 'class': 'gpa-notice-body' }, [
			o.title ? E('div', { 'class': 'gpa-notice-title' }, [ o.title ]) : ''
		].concat(Array.isArray(content) ? content : [ content ]))
	]);
}

/* /etc/config/gpon that cannot be used (a mistake in a hand edit, missing, empty). At a start the module then holds the PON line down and
 * runs on default settings: luci.gpon status `settings_held` { state: 'unread' | 'restart', line, why }, null = not held. */
function loadSettings() {      /* -> true: the file loaded and holds the module's section */
	return L.resolveDefault(uci.load('gpon').then(function() { return !!uci.get('gpon', 'onu'); }), false);
}

function heldText(h) {         /* what is wrong, in one line */
	if (h.state === 'restart')
		return /^gpon\./.test(h.why) ? _('Restart the module: %s takes effect at a start only.').format(h.why) : _('Restart the module to apply the corrected settings.');
	return (h.line ? _('/etc/config/gpon, line %d: %s').format(h.line, h.why) : '/etc/config/gpon: ' + h.why);
}

/* a settings page without settings: this box in place of the form, no save buttons */
function settingsNotice(page) {
	page.handleSave = page.handleSaveApply = page.handleReset = null;
	return L.resolveDefault(callStatus(), {}).then(function(st) {
		const h = (st && st.settings_held) || null, gone = !!(h && !h.line && h.state !== 'restart');
		return E('div', {}, [ notice('err', [
			E('p', {}, [ h ? heldText(h) : _('/etc/config/gpon cannot be read.') ]),
			E('p', {}, [ h ? _('The module runs on default settings and keeps the PON line down: nothing goes out to the operator.')
				: _('The module keeps running on the settings it read before.') ]),
			gone ? E('p', {}, [ _('Over SSH, put the shipped file back and restart the module:'), ' ', E('code', {}, [ 'cp /rom/etc/config/gpon /etc/config/gpon && reboot' ]) ])
				: h ? E('p', {}, [ _('Correct the file over SSH and save it: its settings then apply without a restart.') ])
				: E('p', {}, [ _('Over SSH, this names the line:'), ' ', E('code', {}, [ 'uci show gpon' ]), '. ', _('Correct it, then run:'), ' ', E('code', {}, [ 'reload_config' ]) ])
		], { title: _('The settings file cannot be used') }) ]);
	});
}

function details(summary, content, o) {
	injectAssistStyle();
	o = o || {};
	const d = E('details', { 'class': 'gpa-details' + (o['class'] ? ' ' + o['class'] : '') }, [
		E('summary', {}, Array.isArray(summary) ? summary : [ summary ]),
		E('div', { 'class': 'gpa-details-body' }, Array.isArray(content) ? content : [ content ])
	]);
	if (o.open)
		d.open = true;
	if (o.onToggle)
		d.addEventListener('toggle', function() { o.onToggle(o.key, d.open); });
	return d;
}

/* scroll a card into view and make it visibly answer (flash its ring, open its "Why we think so") — a button that pointed at
 * a card already on screen looked dead. The ring goes after 2.5 s. */
const callLightLimits = rpc.declare({ object: 'luci.gpon', method: 'light_limits' });
let limitsP = null;

function nwDbm(nw) {
	const v = +nw;
	return (v > 0 && isFinite(v)) ? 10 * Math.log10(v / 1e6) : null;
}
function dbmLabel(d) {
	return ppt.signed(d.toFixed(1)) + ' dBm';
}

function routerRx(doc) {
	const th = doc && doc.sfp_i2c && doc.sfp_i2c.thresholds;
	const t = th && th.rx_power;
	if (!t || typeof t !== 'object')
		return null;
	const keys = [ 'low_alarm', 'low_warning', 'high_warning', 'high_alarm' ];
	if (keys.every(function(k) { return !t[k] || !t[k].raw; }))
		return null;
	const d = function(k) { const v = t[k]; return (v && v.dbm != null && isFinite(+v.dbm)) ? +v.dbm : null; };
	return { low_alarm: d('low_alarm'), low_warn: d('low_warning'), high_warn: d('high_warning'), high_alarm: d('high_alarm') };
}

/* the levels, fetched once per page: { stick: { los_set, los_clear, overload, power_low, power_high } | null, router: … | null } (dBm) */
function lightLimits() {
	if (!limitsP)
		limitsP = Promise.all([
			L.resolveDefault(callLightLimits(), null),
			L.resolveDefault(fs.read('/var/run/omci-ng/sfp_i2c.json'), null)
		]).then(function(r) {
			const s = r[0], out = { stick: null, router: null };
			const g = function(k) { return (s && s[k]) ? nwDbm(s[k].nw) : null; };
			if (s && !s.error)
				out.stick = { los_set: g('los_set'), los_clear: g('los_clear'), overload: g('overload'),
					power_low: g('power_low'), power_high: g('power_high') };
			let doc = null;
			try { doc = r[1] ? JSON.parse(r[1]) : null; } catch (e) { doc = null; }
			out.router = routerRx(doc);
			return out;
		});
	return limitsP;
}

/* the marks, low to high: { dbm, who: 'stick'|'router', sev: 'err'|'warn', what, text } */
function lightMarkList(lim) {
	const out = [], st = (lim && lim.stick) || {}, rt = (lim && lim.router) || {};
	const add = function(d, who, sev, what) {
		if (d != null && isFinite(d))
			out.push({ dbm: d, who: who, sev: sev, what: what,
				text: (who === 'stick' ? _('The module') : _('The router')) + ': ' + what + ' — ' + dbmLabel(d) });
	};
	add(st.los_set, 'stick', 'err', _('no light (loss of signal) below this'));
	add(st.los_clear, 'stick', 'warn', _('signal restored above this level'));
	add(st.power_low, 'stick', 'warn', _('low-light alarm below this'));
	add(st.overload, 'stick', 'err', _('receiver overloaded above this'));
	add(st.power_high, 'stick', 'warn', _('high-light alarm above this'));
	add(rt.low_alarm, 'router', 'err', _('low-light alarm below this'));
	add(rt.low_warn, 'router', 'warn', _('low-light warning below this'));
	add(rt.high_warn, 'router', 'warn', _('high-light warning above this'));
	add(rt.high_alarm, 'router', 'err', _('high-light alarm above this'));
	return out.sort(function(a, b) { return a.dbm - b.dbm; });
}

let lightStyled = false;
function injectLightStyle() {
	if (lightStyled)
		return;
	lightStyled = true;
	document.querySelector('head').appendChild(E('style', { 'type': 'text/css' }, [
		'.gpl-m { position:absolute; width:12px; height:8px; margin-left:-6px; cursor:help; z-index:1 }',
		'.gpl-m::before { content:""; position:absolute; left:1px; border-left:5px solid transparent; border-right:5px solid transparent }',
		'.gpl-m.st::before { bottom:0; border-top:7px solid var(--gpl-c, currentColor) }',
		'.gpl-m.rt::before { top:0; border-bottom:7px solid var(--gpl-c, currentColor) }',
		'.gpl-m.err { --gpl-c:var(--pp-err-fg, #c0392b) } .gpl-m.warn { --gpl-c:var(--pp-warn-fg, #a86a00) }',
		'.gpl-m:focus-visible { outline:2px solid currentColor; outline-offset:1px; border-radius:2px }',
		'.gpl-leg { font-size:12px; color:var(--pp-muted-fg, inherit); margin:.2em 0 0; line-height:1.5 }',
		'.gpl-leg b { font-weight:600 } .gpl-leg .gpl-k { display:inline-block; width:0; height:0; margin:0 .3em 0 .1em; vertical-align:middle; ' +
			'border-left:5px solid transparent; border-right:5px solid transparent }',
		'.gpl-leg .gpl-k.st { border-top:7px solid currentColor } .gpl-leg .gpl-k.rt { border-bottom:7px solid currentColor }',
		'.gpl-bar { position:relative; height:40px; margin:.4em 0 .2em; max-width:34em }',
		'.gpl-trk { position:absolute; left:0; right:0; top:9px; height:8px; border-radius:4px; overflow:hidden; background:color-mix(in srgb, currentColor 9%, transparent) }',
		'.gpl-z { position:absolute; top:0; bottom:0 }',
		'.gpl-z.ok { background:color-mix(in srgb, var(--pp-ok-fg, #2e7d32) 30%, transparent) }',
		'.gpl-z.warn { background:color-mix(in srgb, var(--pp-warn-fg, #a86a00) 30%, transparent) }',
		'.gpl-z.err { background:color-mix(in srgb, var(--pp-err-fg, #c0392b) 26%, transparent) }',
		'.gpl-mk { position:absolute; top:5px; width:5px; height:16px; margin-left:-2.5px; border-radius:3px; background:currentColor }',
		'.gpl-tk { position:absolute; top:26px; font-size:11px; color:var(--pp-muted-fg, inherit); transform:translateX(-50%); white-space:nowrap; font-variant-numeric:tabular-nums }',
		'.gpl-tab td, .gpl-tab th { padding:.15em .8em .15em 0; text-align:left; vertical-align:top } .gpl-tab td:last-child { white-space:nowrap; font-variant-numeric:tabular-nums }'
	]));
}

/* draw the marks into a bar: geo = { lo, hi (the bar's dBm domain), top (px of the track's top edge), h (the track's height) };
 * a level outside the domain is left out (the Under the hood table lists every one) */
function lightMarks(bar, list, pos, geo) {
	injectLightStyle();
	bar.querySelectorAll(':scope > .gpl-m').forEach(function(e) { e.remove(); });
	(list || []).forEach(function(k) {
		if (k.dbm < geo.lo || k.dbm > geo.hi)
			return;
		const top = (k.who === 'stick') ? geo.top - 9 : geo.top + geo.h + 1;
		bar.appendChild(E('span', { 'class': 'gpl-m ' + (k.who === 'stick' ? 'st ' : 'rt ') + k.sev, 'tabindex': '0', 'role': 'img',
			'aria-label': k.text, 'data-tooltip': k.text, 'style': 'left:' + pos(k.dbm) + ';top:' + top + 'px' }));
	});
}

/* the legend under a bar: "▼ the stick's own levels · ▲ your router's" (only the halves that are present) */
function lightLegend(list) {
	injectLightStyle();
	const st = (list || []).some(function(k) { return k.who === 'stick'; }), rt = (list || []).some(function(k) { return k.who === 'router'; });
	if (!st && !rt)
		return E('p', { 'class': 'gpl-leg' }, [ _('The coloured zones are the normal range for this receiver: −28 to −8 dBm (ITU-T class B+).') ]);
	const kids = [ _('Coloured zones: the normal receive range (ITU-T class B+).') + ' ' ];
	if (st) kids.push(E('span', { 'class': 'gpl-k st', 'aria-hidden': 'true' }), _('the module\'s own levels') + (rt ? ' · ' : ''));
	if (rt) kids.push(E('span', { 'class': 'gpl-k rt', 'aria-hidden': 'true' }), _('the router\'s levels'));
	kids.push(' ' + _('(point at a mark, or Tab to it, for its name)'));
	return E('p', { 'class': 'gpl-leg' }, kids);
}

/* a static bar (no live data): the ITU window, the reading, the unit's levels — for a page that has one reading (Connection) */
function lightBar(o) {
	injectLightStyle();
	const lo = -36, hi = -4;
	const pos = function(d) { return ((Math.max(lo, Math.min(hi, d)) - lo) / (hi - lo) * 100).toFixed(2) + '%'; };
	const zones = [ [ lo, -28, 'err' ], [ -28, -24, 'warn' ], [ -24, -8, 'ok' ], [ -8, hi, 'err' ] ];
	const bar = E('div', { 'class': 'gpl-bar', 'title': _('Normal range for this receiver: −28 to −8 dBm (ITU-T class B+). Outside it the connection may fail.') }, [
		E('div', { 'class': 'gpl-trk' }, zones.map(function(z) {
			return E('span', { 'class': 'gpl-z ' + z[2], 'style': 'left:' + pos(z[0]) + ';right:calc(100% - ' + pos(z[1]) + ')' });
		})),
		E('span', { 'class': 'gpl-tk', 'style': 'left:' + pos(-28) }, [ '−28' ]),
		E('span', { 'class': 'gpl-tk', 'style': 'left:' + pos(-8) }, [ ppt.minus() + '8 dBm' ])
	]);
	if (o && o.dbm != null && isFinite(+o.dbm))
		bar.appendChild(E('span', { 'class': 'gpl-mk', 'style': 'left:' + pos(+o.dbm), 'title': dbmLabel(+o.dbm) }));
	const leg = E('div', {}), tab = E('div', {});
	const node = E('div', {}, [ bar, leg, tab ]);
	lightLimits().then(function(lim) {
		const list = lightMarkList(lim);
		lightMarks(bar, list, pos, { lo: lo, hi: hi, top: 9, h: 8 });
		leg.replaceChildren(lightLegend(list));
		/* hover and focus are the marks' only labels; on a phone the table is how they are read */
		if (list.length)
			tab.replaceChildren(details(_('Every level'), lightTable(lim)));
	});
	return node;
}

/* Under the hood: every level as a table row (who, what, level), including the ones outside a bar's domain */
function lightTable(lim) {
	injectLightStyle();
	const list = lightMarkList(lim);
	if (!list.length)
		return E('p', { 'class': 'gpl-leg' }, [ _('The module\'s own levels could not be read.') ]);
	return E('table', { 'class': 'gpl-tab' }, [
		E('tr', {}, [ E('th', {}, [ _('Who uses it') ]), E('th', {}, [ _('What it means') ]), E('th', {}, [ _('Light level') ]) ]) ].concat(list.map(function(k) {
			return E('tr', {}, [ E('td', {}, [ k.who === 'stick' ? _('The module') : _('The router') ]), E('td', {}, [ k.what ]),
				E('td', {}, [ dbmLabel(k.dbm) ]) ]);
		})));
}

function ringOnce(el) {
	el.classList.remove('gpa-flash');
	void el.offsetWidth;                       /* restart the animation on a second ring */
	el.classList.add('gpa-flash');
	window.clearTimeout(el._gpaFlash);
	el._gpaFlash = window.setTimeout(function() { el.classList.remove('gpa-flash'); }, 2500);
}

function revealCard(el, o) {
	if (!el)
		return;
	o = o || {};
	const reduce = window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches;
	ppt.reveal(el, { behavior: reduce ? 'auto' : 'smooth', block: 'center' });
	el.focus({ preventScroll: true });
	if (o.open !== false)
		el.querySelectorAll(':scope > details').forEach(function(d) { d.open = true; });
	ringOnce(el);
}

function findingCard(f) {
	injectAssistStyle();
	const sev = (f.severity === 'err') ? 'err' : ((f.severity === 'info') ? 'info' : 'warn');
	const tid = 'gpa-f-' + String(f.id || Math.random()).replace(/[^A-Za-z0-9_-]/g, '_');
	const acts = [];
	if (f.status === 'applied')
		acts.push(E('span', { 'class': 'gpa-done' }, [ icon('check', 18), f.statusText || _('Applied') ]));
	else if (f.status === 'observe')
		acts.push(E('span', { 'class': 'gpa-testing' }, [ icon('flask', 18), f.statusText || _('Testing') ]));
	if (f.action)
		acts.push(E('button', { 'class': 'btn cbi-button-action important gpa-btn', 'click': f.action.run }, [
			f.action.icon ? icon(f.action.icon, 18) : '', f.action.label ]));
	if (f.undo)
		acts.push(E('button', { 'class': 'btn cbi-button-neutral gpa-btn', 'click': f.undo.run }, [ icon('undo', 18), f.undo.label || _('Undo') ]));
	return E('article', { 'class': 'gpa-card gpa-s-' + sev, 'id': tid, 'aria-labelledby': tid + '-t', 'tabindex': '-1',
		'data-code': f.code || null, 'data-status': f.status || null }, [
		E('div', { 'class': 'gpa-card-head' }, [
			icon(sev === 'err' ? 'cross' : (sev === 'info' ? 'info' : 'alert'), 22),
			E('h4', { 'class': 'gpa-card-title', 'id': tid + '-t' }, [ f.title ]),
			f.risk || ''
		]),
		f.meaning ? E('p', {}, [ f.meaning ]) : '',
		(f.why && f.why.length) ? details(_('Evidence'), [
			E('ul', {}, f.why.map(function(w) { return E('li', {}, [ w ]); })),
			f.tech ? E('div', { 'class': 'gpa-muted gpa-small', 'style': 'font-family:monospace; overflow-wrap:anywhere' }, [ f.tech ]) : ''
		]) : '',
		(f.extra && f.extra.length) ? E('div', {}, f.extra) : '',
		acts.length ? E('div', { 'class': 'gpa-card-actions' }, acts) : ''
	]);
}

let switchUid = 0;

function switchCtl(checked, label, onChange, o) {
	injectAssistStyle();
	const id = 'gpa-sw' + (++switchUid);
	const inp = E('input', { 'type': 'checkbox', 'role': 'switch', 'id': id, 'aria-checked': checked ? 'true' : 'false' });
	inp.checked = !!checked;
	if (o && o.disabled)
		inp.disabled = true;
	inp.addEventListener('change', function() {
		inp.setAttribute('aria-checked', inp.checked ? 'true' : 'false');
		onChange(inp.checked, inp);
	});
	return E('label', { 'class': 'gpa-switch', 'for': id }, [ inp, label ]);
}

function isExpert() {
	return uci.get('gpon', 'ui', 'expert') === '1';
}

function loadMode() {
	return L.resolveDefault(uci.load('gpon'), null).then(function() { return isExpert(); }, function() { return false; });
}

function modeSwitch(expert, isDirty) {
	injectAssistStyle();
	const msg = E('div');
	const sw = switchCtl(expert, _('Expert mode — show every setting and the expert pages'), function(on, inp) {
		const back = function() {
			inp.checked = !on;
			inp.setAttribute('aria-checked', inp.checked ? 'true' : 'false');
		};
		const go = function() {
			inp.disabled = true;
			return L.resolveDefault(callUiModeSet(on), { error: 'rpc' }).then(function(r) {
				if (!r || !r.ok || r.expert !== on) {
					inp.disabled = false;
					back();
					ppt.content(msg, notice('err', E('p', {}, [ _('The mode could not be changed: %s').format((r && r.error) || _('no answer')) ])));
					return;
				}
				try { ui.menu.flushCache(); } catch (e) {}
				if (document.dispatchEvent(new CustomEvent('gpon-mode-changed', { cancelable: true, detail: { expert: on } })))
					window.location.reload();
			});
		};
		if (!(isDirty && isDirty()))
			return go();
		let going = false;
		dialog({ title: _('Switch the mode now?'),
			body: E('p', {}, [ _('The page reloads, and changes on it that you have not saved are lost.') ]),
			onClose: function() { if (!going) back(); },
			actions: [ { label: _('Cancel'), cancel: true },
				{ label: _('Switch mode'), cls: 'cbi-button-action important', fn: function(d) { going = true; d.close(); go(); } } ] });
	});
	sw.setAttribute('data-sw', 'expert');
	return E('div', { 'class': 'gpa-mode', 'id': 'gpon-mode' }, [
		sw,
		E('p', { 'class': 'gpa-small gpa-muted' }, [ expert
			? _('Every setting is shown, and the menu has the ONT Profile, MIB, Optical Calibration and Boot loader pages.')
			: _('Simple mode: only what is needed to get online. A setting that differs from its default is always shown, under "Set on this unit".') ]),
		msg
	]);
}

function expertNote() {
	return notice('info', E('p', {}, [ _('Expert page — switch expert mode on to see it in the menu.'), ' ',
		E('a', { 'href': L.url('admin/gpon/config_onu') }, [ _('Open the mode switch ›') ]) ]), { icon: 'wrench' });
}

/* a link that opens GPON → MIB with one managed entity selected: #me=<class>.<inst> (view/gpon/mib.js); label = its text */
function mibLink(cls, inst, label, o) {
	const hx = '0x' + ('000' + ((+inst) >>> 0).toString(16)).slice(-4);
	return E('a', { 'href': L.url('admin/gpon/mib') + '#me=' + cls + '.' + hx, 'class': 'gpa-mib' + ((o && o['class']) ? ' ' + o['class'] : ''),
		'title': _('Show ME %d %s in the MIB viewer').format(cls, hx) }, [ label != null ? label : _('Show in the MIB') ]);
}

const ADVICE_PROTO = { dhcp: 'DHCP', pppoe: 'PPPoE' };
function adviceSentence(a) {
	const x = a || {}, n = function(k) { return (typeof x[k] === 'number' && isFinite(x[k])) ? x[k] : null; };
	switch (x.kind) {
	case 'wan_vlan':
		if (x.tagged === false)
			return _('Use no VLAN tag on the router\'s WAN.');
		return (n('vid') != null) ? _('Use VLAN %d on the router\'s WAN, tagged.').format(n('vid')) : null;
	case 'wan_proto':
		return ADVICE_PROTO[x.proto] ? _('Use %s on the router\'s WAN.').format(ADVICE_PROTO[x.proto])
			: (x.proto === 'static') ? _('Use %s on the router\'s WAN.').format(_('a fixed address')) : null;
	case 'dhcp_vendor_class':
		return (typeof x.text === 'string' && x.text !== '') ? _('DHCP vendor class %s.').format(x.text) : null;
	case 'dhcp_client_id':
		return (x.form === 'mac') ? _('DHCP client ID %s.').format(_('from the MAC address'))
			: (x.form === 'text') ? _('DHCP client ID %s.').format(_('as text')) : null;
	case 'wan_mac_gateway':
		return _('On the host router\'s WAN, use the MAC address of the operator\'s router.');
	case 'igmp_version':
		return (n('v') >= 1 && n('v') <= 3) ? _('For TV, use IGMP version %d.').format(n('v')) : null;
	/* router.tv's rows — what the router needs on a line whose Service Map delivers TV */
	case 'mld_version':
		return (n('v') === 1 || n('v') === 2) ? _('For IPv6 TV, use MLD version %d.').format(n('v')) : null;
	case 'igmp_proxy':
		if (x.internet === true)
			return _('Run an IGMP proxy from the internet connection, which also carries the TV, to the LAN with the TV boxes.');
		if (x.tagged === false)
			return _('Run an IGMP proxy from the module link (no VLAN tag) to the LAN with the TV boxes.');
		if (x.tagged === true && n('vid') != null)
			return _('Run an IGMP proxy from VLAN %d on the module link to the LAN with the TV boxes.').format(n('vid'));
		return _('Run an IGMP proxy from the TV VLANs on the module link to the LAN with the TV boxes.');
	case 'tv_firewall':
		return (x.proto === 'igmp') ? _('Let TV in from the module\'s side in the firewall: IGMP, and UDP to 224.0.0.0/4.')
			: (x.proto === 'mld') ? _('Let IPv6 TV in from the module\'s side in the firewall: MLD, and UDP to ff00::/8.') : null;
	case 'igmp_snooping':
		return _('Turn on IGMP snooping on the LAN switch and Wi-Fi, so TV reaches only the devices that watch it.');
	case 'mtu':
		return (n('bytes') != null) ? _('MTU %d.').format(n('bytes')) : null;
	}
	return null;
}
function adviceItem(a) {
	const t = adviceSentence(a);
	if (!t)
		return null;
	const kids = [ t ];
	if (a.required === false)
		kids.push(' ', E('span', { 'class': 'gpa-muted' }, [ _('(may not be needed)') ]));
	if (a.evidence === 'provisional')
		kids.push(' ', E('span', { 'class': 'gpa-muted' }, [ _('(not yet confirmed)') ]));
	if (Array.isArray(a.replaces) && a.replaces.length)
		kids.push(' ', E('span', { 'class': 'gpa-muted' }, [ _('(the OLT\'s set-up of this line overrides the device\'s own)') ]));
	return E('li', { 'data-advice': String(a.kind), 'style': 'color:inherit' }, kids);
}

function injectCtlStyle() {
	ppt.css('gpa-ctl', [
		/* the dialog's own actions row (was the Connection page's .gpc-modal-actions) and its width */
		'.gpa-dlg-actions { display:flex; flex-wrap:wrap; gap:.5em; justify-content:flex-end; margin-top:1em }',
		'.modal.gpa-dlg-wide { width:min(60em, 96vw) !important; max-width:96vw !important }',
		'.gpa-sl-bar { display:flex; flex-wrap:wrap; gap:.5em; align-items:center }',
		'.gpa-sl-box { position:relative; flex:1 1 16em; min-width:0 }',
		'.gpa-sl-box > .gpa-icon { position:absolute; left:.6em; top:50%; margin-top:-9px; width:18px; height:18px; opacity:.65; pointer-events:none }',
		'.gpa-sl-box > input { width:100% !important; max-width:none !important; box-sizing:border-box; padding-left:2.2em !important }',
		'.gpa-sl-bar > select { flex:0 1 15em; min-width:0; max-width:100% }',
		'.gpa-sl-count { margin:.45em 0 .35em; font-size:90%; color:var(--pp-muted-fg, #666) }',
		'.gpa-sl-list { max-height:min(42vh, 24em); overflow-y:auto; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); ' +
			'border-radius:8px; padding:.2em 0; overscroll-behavior:contain }',
		'.gpa-sl-sec { padding:.6em .85em .2em; font-size:80%; font-weight:700; letter-spacing:.04em; text-transform:uppercase; ' +
			'color:var(--pp-muted-fg, #666) }',
		'.gpa-sl-sec.gpa-sl-lead { font-size:92%; font-weight:600; letter-spacing:normal; text-transform:none; color:inherit; line-height:1.4 }',
		'.gpa-sl-sec-note { padding:0 .85em .3em; font-size:90%; color:var(--pp-muted-fg, #666); line-height:1.4 }',
		'.gpa-sl-opt { padding:.45em .85em .45em calc(.85em - 3px); cursor:pointer; border-left:3px solid transparent; line-height:1.35 }',
		'.gpa-sl-opt.gpa-sl-act { background:transparent; background:color-mix(in srgb, var(--primary-color-high, #1976d2) 9%, transparent); ' +
			'outline:1px dotted var(--pp-muted-fg, #666); outline-offset:-2px }',
		'.gpa-sl-opt[aria-selected="true"] { border-left-color:var(--primary-color-high, #1976d2); ' +
			'background:transparent; background:color-mix(in srgb, var(--primary-color-high, #1976d2) 14%, transparent) }',
		'.gpa-sl-opt[aria-selected="true"] .gpa-muted, .gpa-sl-opt.gpa-sl-act .gpa-muted { color:inherit }',
		'.gpa-sl-empty { padding:.8em .85em; line-height:1.45 }',
		/* the picker: the theme's own select look where it reads (the --pp-field-* of ppt.fieldLook on the node), else plain */
		'.gpa-pick { display:flex; flex-direction:column; gap:.3em; min-width:0; max-width:100% }',
		'.gpa-pick > .gpa-pick-btn { display:flex; align-items:center; gap:.5em; width:100%; max-width:34em; box-sizing:border-box; ' +
			'min-height:var(--pp-field-h, 2.3em); height:auto; margin:0; text-align:left; cursor:pointer; font:inherit; ' +
			'font-size:var(--pp-field-fs, inherit); line-height:1.3; text-transform:none; letter-spacing:normal; box-shadow:none; word-break:normal; ' +
			'padding:var(--pp-field-pad, .35em .6em); color:var(--pp-field-fg, inherit); background:var(--pp-field-bg, transparent); ' +
			'background-image:none; border-width:var(--pp-field-bw, 1px); border-style:var(--pp-field-bs, solid); ' +
			'border-color:var(--pp-field-bc, currentColor); border-radius:var(--pp-field-r, 4px) }',
		'.gpa-pick > .gpa-pick-btn > .gpa-pick-text { flex:1 1 auto; min-width:0; white-space:normal; overflow-wrap:anywhere }',
		'.gpa-pick > .gpa-pick-btn > .gpa-icon { width:16px; height:16px; opacity:.75 }',
		'.gpa-pick > .gpa-pick-btn:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'.gpa-pick-row { display:flex; flex-wrap:wrap; gap:.5em; align-items:center }',
		'.gpa-pick-row > .gpa-pick-text { font-weight:600; overflow-wrap:anywhere }',
		'.gpa-pick-sub { font-size:90%; color:var(--pp-muted-fg, #666) }',
		/* announce()'s region (read, never seen), trialBar()'s rows */
		'.gpa-sr { position:absolute !important; width:1px; height:1px; margin:-1px; padding:0; overflow:hidden; clip:rect(0 0 0 0); ' +
			'clip-path:inset(50%); white-space:nowrap; border:0 }',
		'.gpa-trial-acts { display:flex; flex-wrap:wrap; gap:.6em; margin-top:.6em }',
		'.gpa-trial-list { margin:.3em 0 .3em 1.2em; padding:0; min-width:0 } .gpa-trial-list li { color:inherit; display:list-item; overflow-wrap:anywhere } ' +
			'.gpa-trial-list code { overflow-wrap:anywhere; word-break:break-word; white-space:normal }'
	], injectAssistStyle);
}

function chip(st, ic, text) {
	injectAssistStyle();
	return E('span', { 'class': 'gpa-risk gpa-s-' + (st || 'info') }, [ icon(ic || STATE_ICON[st] || 'info', 16), text ]);
}

function foldText(s) {
	let t = String(s == null ? '' : s);
	try { t = t.normalize('NFD').replace(/[̀-ͯ]/g, ''); } catch (e) { /* (no normalize: the text as it is) */ }
	t = t.toLowerCase();
	return { text: t, tight: t.replace(/[^0-9a-zÀ-￿]+/g, '') };
}

/* --- dialog */
let dlgTop = null, dlgSeq = 0, dlgObs = null;
const TABBABLE = 'a[href], button:not([disabled]), input:not([disabled]):not([type="hidden"]), select:not([disabled]), ' +
	'textarea:not([disabled]), summary, [tabindex]:not([tabindex="-1"])';

function dlgOverlay() { return document.getElementById('modal_overlay'); }
function dlgBox() { const ov = dlgOverlay(); return ov ? ov.querySelector(':scope > .modal') : null; }

function dlgTabbable(box) {
	return Array.prototype.filter.call(box.querySelectorAll(TABBABLE), function(e) {
		return !e.closest('[hidden]') && e.getClientRects().length > 0;
	});
}

function dlgTrap(ev) {
	if (ev.key !== 'Tab' || !dlgTop)
		return;
	const box = dlgBox();
	if (!box)
		return;
	const t = dlgTabbable(box), a = document.activeElement;
	if (!t.length) {
		ev.preventDefault();
		box.focus();
		return;
	}
	if (ev.shiftKey && (a === t[0] || !box.contains(a) || a === box)) {
		ev.preventDefault();
		t[t.length - 1].focus();
	}
	else if (!ev.shiftKey && (a === t[t.length - 1] || !box.contains(a))) {
		ev.preventDefault();
		t[0].focus();
	}
}

function dlgGiveBack(el) {
	if (el && el.isConnected && typeof el.focus === 'function')
		try { el.focus(); } catch (e) { /* (an element that cannot take focus now) */ }
}

/* the watcher of an open dialog of ours: LuCI's overlay hidden from anywhere, or its content replaced by a modal not of ours */
function dlgWatch(on) {
	const ov = dlgOverlay();
	if (!on) {
		if (dlgObs) {
			dlgObs.disconnect();
			dlgObs = null;
		}
		if (ov)
			ov.removeEventListener('keydown', dlgTrap, true);
		return;
	}
	if (dlgObs || !ov)
		return;
	ov.addEventListener('keydown', dlgTrap, true);
	dlgObs = new MutationObserver(function() {
		const top = dlgTop;
		if (!top) {
			dlgWatch(false);
			return;
		}
		if (!document.body.classList.contains('modal-overlay-active'))
			dlgEnd(top, true);
		else if (!top.head || !top.head.isConnected)
			dlgEnd(top, false);
	});
	dlgObs.observe(document.body, { attributes: true, attributeFilter: [ 'class' ] });
	const box = dlgBox();
	if (box)
		dlgObs.observe(box, { childList: true });
}

/* every dialog of the stack ends (an outside hideModal, or LuCI's own modal over ours); focus back to the first opener when ours */
function dlgEnd(top, focus) {
	let r = top, root = top;
	dlgTop = null;
	dlgWatch(false);
	for (; r; r = r.parent) {
		if (!r.closed) {
			r.closed = true;
			if (r.o.onClose)
				r.o.onClose();
		}
		root = r;
	}
	if (focus)
		dlgGiveBack(root.opener);
}

function dlgShow(rec, focusEl) {
	/* (the title in a list: LuCI writes a bare string as HTML) */
	const dlg = ui.showModal([ rec.title ], rec.kids, ...rec.cls);
	rec.node = dlg;
	rec.head = dlg.firstElementChild;
	if (rec.head)
		rec.head.id = rec.id;
	dlg.setAttribute('aria-labelledby', rec.id);
	dlg.setAttribute('tabindex', '-1');
	dlgTop = rec;
	dlgWatch(true);
	const field = rec.kids.length ? dlg.querySelector('input:not([type="hidden"]):not([disabled]), select:not([disabled]), textarea:not([disabled])') : null;
	const cancel = rec.btns.filter(function(b) { return b.cancel; })[0];
	const t = (focusEl && focusEl.isConnected && focusEl) || rec.o.focus || field || (cancel && cancel.node) || (rec.btns[0] && rec.btns[0].node) || dlg;
	dlgGiveBack(t);
	if (document.activeElement !== t)
		dlgGiveBack(dlg);
}

function dlgClose(rec) {
	if (rec.closed)
		return;
	rec.closed = true;
	if (dlgTop === rec) {
		if (rec.parent && !rec.parent.closed) {
			dlgShow(rec.parent, rec.opener);   /* (the opener is in the parent's nodes: connected again once it is drawn) */
		}
		else {
			dlgTop = null;
			dlgWatch(false);
			ui.hideModal();
			dlgGiveBack(rec.opener);
		}
	}
	if (rec.o.onClose)
		rec.o.onClose();
}

function dialog(o) {
	injectCtlStyle();
	o = o || {};
	const prev = (dlgTop && !dlgTop.closed) ? dlgTop : null;
	const act = document.activeElement, ov = dlgOverlay();
	const rec = { o: o, id: 'gpa-dlg' + (++dlgSeq), title: o.title == null ? '' : o.title, closed: false, parent: null, opener: null,
		head: null, node: null, btns: [], cls: o.wide ? [ 'gpa-dlg-wide' ] : [] };
	if (prev && o.stack) {
		rec.parent = prev;
		rec.opener = o.opener || ((act && act !== document.body) ? act : null);
	}
	else if (prev) {
		rec.parent = prev.parent;
		rec.opener = prev.opener;
		prev.closed = true;
	}
	else
		rec.opener = o.opener || ((act && act !== document.body && !(ov && ov.contains(act))) ? act : null);
	const handle = {
		node: null,
		close: function() { dlgClose(rec); },
		busy: function(on) {
			if (rec.node)
				rec.node.setAttribute('aria-busy', on ? 'true' : 'false');
			rec.btns.forEach(function(b) { b.node.disabled = !!on || !!b.a.disabled; });
		}
	};
	const acts = (o.actions || []).filter(function(a) { return a; });
	const sorted = acts.filter(function(a) { return a.cancel; }).concat(acts.filter(function(a) { return !a.cancel; }));
	const row = [];
	sorted.forEach(function(a, i) {
		const b = E('button', { 'type': 'button', 'class': 'btn' + (a.icon ? ' gpa-btn' : '') + (a.cls ? ' ' + a.cls : ''),
			'disabled': a.disabled ? '' : null,
			'click': function(ev) {
				if (a.cancel) {
					dlgClose(rec);
					if (a.fn)
						a.fn(handle, ev);
					return;
				}
				if (a.fn)
					return a.fn(handle, ev);
			} }, a.icon ? [ icon(a.icon, 18), a.label ] : [ a.label ]);
		rec.btns.push({ node: b, a: a, cancel: !!a.cancel });
		if (i)
			row.push(' ');
		row.push(b);
	});
	const body = (o.body == null) ? [] : Array.isArray(o.body) ? o.body.filter(function(x) { return x != null && x !== ''; }) : [ o.body ];
	rec.kids = row.length ? body.concat([ E('div', { 'class': 'right gpa-dlg-actions' }, row) ]) : body;
	dlgShow(rec, null);
	handle.node = rec.node;
	return handle;
}

/* --- search list */
let slSeq = 0;

function searchList(o) {
	injectCtlStyle();
	o = o || {};
	const uid = 'gpa-sl' + (++slSeq), max = o.max || 50;
	const input = E('input', { 'type': 'search', 'class': 'cbi-input-text', 'id': uid + '-q', 'role': 'combobox',
		'aria-autocomplete': 'list', 'aria-expanded': 'true', 'aria-controls': uid + '-lb', 'autocomplete': 'off', 'spellcheck': 'false',
		'placeholder': o.placeholder || '', 'aria-label': o.placeholder || o.label || '' });
	const select = o.filter ? E('select', { 'class': 'cbi-input-select', 'aria-label': o.filter.label || '' },
		(o.filter.options || []).map(function(op) { return E('option', { 'value': op[0] }, [ op[1] ]); })) : null;
	if (select && o.filter.value != null)
		select.value = o.filter.value;
	const count = E('div', { 'class': 'gpa-sl-count', 'aria-live': 'polite', 'id': uid + '-n' });
	const list = E('div', { 'class': 'gpa-sl-list', 'role': 'listbox', 'id': uid + '-lb', 'aria-label': o.label || '' });
	let items = [], act = -1, chosen = null, tCount = null, tRefresh = null;
	const opts = function() { return list.querySelectorAll('[role="option"]'); };
	const setActive = function(i, scroll) {
		const os = opts();
		os.forEach(function(n, k) { n.classList.toggle('gpa-sl-act', k === i); });
		act = (i >= 0 && i < os.length) ? i : -1;
		if (act >= 0) {
			input.setAttribute('aria-activedescendant', os[act].id);
			if (scroll !== false && os[act].scrollIntoView)
				ppt.reveal(os[act], { block: 'nearest' });
			if (o.onActive)
				o.onActive(items[act]);
		}
		else
			input.removeAttribute('aria-activedescendant');
	};
	const choose = function(i) {
		const it = items[i];
		if (!it)
			return;
		const again = chosen === it.id;
		chosen = it.id;
		opts().forEach(function(n, k) { n.setAttribute('aria-selected', k === i ? 'true' : 'false'); });
		setActive(i);
		if (o.onChoose)
			o.onChoose(it, again);
	};
	const sayCount = function(shown, total) {
		count.textContent = o.status ? o.status(shown, total) : '';
	};
	const refresh = function(now) {
		const all = (o.items ? o.items(input.value, select ? select.value : null) : []) || [];
		items = all.slice(0, max);
		const kids = [];
		let sec = null;
		items.forEach(function(it, i) {
			if (it.section && it.section !== sec) {
				sec = it.section;
				kids.push(E('div', { 'class': 'gpa-sl-sec' + (it.lead ? ' gpa-sl-lead' : ''), 'role': 'presentation' }, [ it.section ]));
				if (it.sectionNote)
					kids.push(E('div', { 'class': 'gpa-sl-sec-note', 'role': 'presentation' }, [ it.sectionNote ]));
			}
			const n = E('div', { 'class': 'gpa-sl-opt', 'role': 'option', 'id': uid + '-o' + i, 'aria-selected': it.id === chosen ? 'true' : 'false',
				'aria-label': it.name || null, 'data-id': String(it.id),
				'click': function() { choose(i); },
				'mousedown': function(ev) { ev.preventDefault(); } }, [ it.node ]);
			kids.push(n);
		});
		if (!items.length && o.empty)
			kids.push(E('div', { 'class': 'gpa-sl-empty', 'role': 'presentation' }, [ o.empty(input.value) ]));
		ppt.content(list, kids);
		act = -1;
		input.removeAttribute('aria-activedescendant');
		const ci = items.map(function(it) { return it.id; }).indexOf(chosen);
		if (ci >= 0)
			setActive(ci);
		if (tCount)
			window.clearTimeout(tCount);
		tCount = null;
		if (now)
			sayCount(items.length, all.length);
		else
			tCount = window.setTimeout(function() { tCount = null; sayCount(items.length, all.length); }, 300);
		return all.length;
	};
	input.addEventListener('input', function() {
		if (tRefresh)
			window.clearTimeout(tRefresh);
		tRefresh = window.setTimeout(function() { tRefresh = null; refresh(false); }, 120);
	});
	input.addEventListener('keydown', function(ev) {
		const n = opts().length;
		let j = -2;
		if (ev.key === 'ArrowDown') j = (act < 0) ? 0 : Math.min(n - 1, act + 1);
		else if (ev.key === 'ArrowUp') j = (act <= 0) ? 0 : act - 1;
		else if (ev.key === 'Home' && act >= 0) j = 0;
		else if (ev.key === 'End' && act >= 0) j = n - 1;
		else if (ev.key === 'Enter') {
			ev.preventDefault();
			if (tRefresh) {
				window.clearTimeout(tRefresh);
				tRefresh = null;
				refresh(true);
			}
			if (act >= 0)
				choose(act);
			return;
		}
		if (j >= -1 && n) {
			ev.preventDefault();
			setActive(j);
		}
	});
	if (select)
		select.addEventListener('change', function() { refresh(true); });
	const node = E('div', { 'class': 'gpa-sl' }, [
		E('div', { 'class': 'gpa-sl-bar' }, [ E('div', { 'class': 'gpa-sl-box' }, [ icon('search', 18), input ]), select || '' ]),
		count, list ]);
	return { node: node, input: input, select: select, refresh: function() { return refresh(true); },
		active: function() { return act >= 0 ? items[act] : null; },
		choose: function(id) { const i = items.map(function(it) { return it.id; }).indexOf(id); if (i >= 0) choose(i); } };
}

/* --- picker button */
function pickButton(o) {
	injectCtlStyle();
	o = o || {};
	const look = ppt.fieldLook();
	const text = E('span', { 'class': 'gpa-pick-text' });
	const sub = E('div', { 'class': 'gpa-pick-sub' });
	let button, node;
	if (look.reliable) {
		button = E('button', { 'type': 'button', 'class': 'gpa-pick-btn', 'id': o.id || null, 'aria-haspopup': 'dialog',
			'click': function(ev) { ev.preventDefault(); if (o.onOpen) o.onOpen(button); } }, [ text, icon('chevron', 16) ]);
		node = E('div', { 'class': 'gpa-pick' }, [ button, sub ]);
		Object.keys(look.vars).forEach(function(k) { node.style.setProperty(k, look.vars[k]); });
	}
	else {
		button = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-neutral', 'id': o.id || null, 'aria-haspopup': 'dialog',
			'click': function(ev) { ev.preventDefault(); if (o.onOpen) o.onOpen(button); } }, [ _('Change…') ]);
		node = E('div', { 'class': 'gpa-pick gpa-pick-plain' }, [ E('div', { 'class': 'gpa-pick-row' }, [ text, button ]), sub ]);
	}
	const set = function(t, s) {
		text.textContent = (t == null) ? '' : String(t);
		ppt.content(sub, (s == null || s === '') ? [] : [ s ]);
		sub.style.display = (s == null || s === '') ? 'none' : '';
		button.setAttribute('aria-label', (look.reliable ? '' : _('Change…') + ' ') + (o.label ? o.label + ': ' : '') + text.textContent);
	};
	set(o.text, o.sub);
	return { node: node, button: button, set: set };
}

const callIpHost = rpc.declare({ object: 'luci.gpon', method: 'iphost' });

function injectCellStyle() {
	ppt.css('gpa-cell', [
		'.gpon-cell { display:flex; flex-direction:column; gap:.3em; min-width:0; max-width:100% }',
		'.gpon-cell-head { display:flex; flex-wrap:wrap; align-items:baseline; gap:.2em .6em; font-weight:600 }',
		'.gpon-cell-coord { font-size:80%; font-weight:normal; color:var(--pp-muted-fg, #666); margin-inline-start:.4em }',
		'.gpon-cell-line { display:flex; flex-wrap:wrap; align-items:center; gap:.3em .7em; min-width:0 }',
		'.gpon-cell-line > input[type="text"], .gpon-cell-line > select { flex:0 1 22em; min-width:0; max-width:100%; box-sizing:border-box }',
		'.gpon-cell-line > input.gpon-cell-model { background:transparent !important; background-image:none !important; ' +
			'border-style:dashed !important; box-shadow:none !important; color:var(--pp-muted-fg, #5f6b7a) !important }',
		/* (the words in the theme's text face: footstrap sets its fields' face to its monospace one) */
		'.gpon-cell-src, .gpon-cell .gpa-switch, .gpon-cell-bits label { font-family:var(--fs-font-sans, inherit) }',
		'.gpon-cell-src { font-size:90%; color:var(--pp-muted-fg, #666); overflow-wrap:anywhere }',
		'.gpon-cell-src code, .gpon-cell-in code { overflow-wrap:anywhere; word-break:break-word; white-space:normal }',
		'.gpon-cell-hex { font-size:85%; color:var(--pp-muted-fg, #666); overflow-wrap:anywhere }',
		'.gpon-cell-bits { display:flex; flex-direction:column; gap:.2em }',
		'.gpon-cell-bits label { display:inline-flex; flex-wrap:wrap; align-items:center; gap:.4em; cursor:pointer; font-weight:normal }',
		'.gpon-cell-bits .gpon-cell-helps { flex-basis:100%; padding-inline-start:1.6em }',
	], injectAssistStyle);
}

/* a value the OLT reads is "not printable" when a byte outside 0x20..0x7e is left once its trailing 0x00 padding is cut */
function cellBinary(v) {
	if (!v)
		return false;
	if (typeof v.hex === 'string' && v.hex !== '' && /^([0-9a-fA-F]{2})*$/.test(v.hex)) {
		const b = v.hex.match(/../g) || [];
		while (b.length && b[b.length - 1] === '00')
			b.pop();
		return b.some(function(x) { const n = parseInt(x, 16); return n < 0x20 || n > 0x7e; });
	}
	return /\\(x[0-9a-fA-F]{2}|0)/.test(String(v.value == null ? '' : v.value).replace(/(\\0)+$/, ''));
}

/* a value as words: its choice's label where the row has one */
function cellText(v, choices) {
	const t = (v && v.value != null) ? String(v.value) : '';
	const hit = (choices || []).filter(function(c) { return String(c[0]) === t; })[0];
	return hit ? String(hit[1]) : t;
}

/* a value as the row shows it: its text (empty: "(empty)"), its bytes beside it in Expert mode when it is not printable */
function cellValue(v, expert, choices) {
	const t = cellText(v, choices);
	const out = [ E('code', {}, [ t !== '' ? t : _('(empty)') ]) ];
	if (expert && cellBinary(v))
		out.push(E('span', { 'class': 'gpon-cell-hex' }, [ _('hex %s').format(String(v.hex || '')) ]));
	return out;
}

function layerWords(from, pe) {
	const fam = (pe && pe.family && typeof pe.family === 'object') ? pe.family : null;
	switch (from) {
	case 'unit': return { tag: _('this unit'), note: _('(set on ONU Configuration)') };
	case 'profile': return { tag: _('custom profile'), note: _('(from the custom profile)') };
	case 'model': return { tag: _('model'), note: (pe && pe.name) ? _('(from %s)').format(String(pe.label || pe.name)) : _('(from the model)') };
	case 'family': return { tag: _('family'), note: (fam && (fam.label || fam.name)) ? _('(from the %s family)').format(String(fam.label || fam.name))
		: _('(from the model\'s family)') };
	case 'module': return { tag: _('module'), note: '' };
	case 'line': return { tag: _('chosen by the module'), note: _('(chosen by the module for this line)') };
	}
	return null;
}

function moduleWords(m) {
	const w = String((m && m.words) == null ? '' : m.words).trim();
	return (/^the /.test(w) && !/^the module's own/.test(w)) ? w : '';
}

function cellSource(m) {
	m = m || {};
	if (m.state === 'per unit')
		return _('from this unit (%s)').format(String(m.words || ''));
	if (m.state === 'not known')
		return _('not known for this model');
	if (m.source === 'module')
		return moduleWords(m) ? _('the module\'s own (%s)').format(moduleWords(m)) : _('the module\'s own');
	if (m.source === 'family')
		return m.inferred ? _('from the model\'s family — inferred') : _('from the model\'s family');
	return m.inferred ? _('from the model — inferred') : _('from the model');
}

function cellSourceNode(m) {
	const t = cellSource(m), w = (m && m.inferred) ? ((typeof m.inferred === 'string') ? m.inferred : m.words) : null;
	return E('span', { 'class': 'gpon-cell-src' }, (w != null && w !== '') ? [ t, ' ', tipBadge(String(w)) ] : [ t ]);
}

function cellSourceAdds(c) {
	const m = c.model, inForce = c.in_force || c.model || {}, f = inForce.from;
	if (!m || !(f === 'model' || f === 'family' || f === 'module' || !f))
		return false;
	if (m.state !== 'value' || m.inferred)
		return true;
	if (m.source === 'module')
		return f !== 'module' || moduleWords(m) !== '';
	return m.source === 'family' && f !== 'family';
}

/* where the module RUNS another value than the one the OLT reads (cells[].runs: the OMCC version, the traffic
 * management option — a model's or a family's announced, the module's own run), ONE muted line saying both: a number by its value,
 * a word as "its own"; null when `runs` is null or the value is this unit's */
function cellRuns(c) {
	const f = (c.in_force || {}).from, v = String((c.in_force || {}).value == null ? '' : c.in_force.value);
	if (c.runs == null || c.runs === '' || !(f === 'model' || f === 'family'))
		return null;
	const n = /^[0-9]+$/.test(String(c.runs)) ? String(c.runs) : null;
	return E('div', { 'class': 'gpon-cell-src', 'data-runs': String(c.runs) }, [ n != null
		? _('Announced to the OLT: %s · the module runs %s').format(v, n) : _('Announced to the OLT: %s · the module runs its own').format(v) ]);
}

/* whose the value in force is (on a page that is not the row's home): in_force.from */
function cellWhose(c) {
	const w = layerWords((c.in_force || {}).from, null);
	return w ? w.tag : _('model');
}

function coordNode(cell) {
	return E('small', { 'class': 'gpon-cell-coord' }, [ String(cell.cell) ]);
}

function cellCoord(opt, cell, expert) {
	if (!expert || !cell || !cell.cell)
		return opt;
	injectCellStyle();
	const render = opt.render;
	opt.render = function(/* ... */) {
		return Promise.resolve(render.apply(this, arguments)).then(function(el) {
			const label = (el && el.querySelector) ? el.querySelector('.cbi-value-title') : null;
			if (label)
				label.insertBefore(coordNode(cell), label.querySelector('.gpon-tip-badge'));
			return el;
		});
	};
	return opt;
}

function cellSwitchText(c) {
	return ((c.place || {}).store === 'profile') ? _('Set in the custom profile') : _('Set on this unit');
}

const CellWidget = ui.AbstractElement.extend({
	__init__: function(cell, o) {
		this.cell = cell || {};
		this.o = o || {};
		this.options = { optional: true, validate: L.bind(this.check, this) };
		this.typed = (this.o.value == null) ? '' : String(this.o.value);
		this.choices = Array.isArray(this.o.choices) && (this.o.choices.length || this.o.later) ? this.o.choices
			: (Array.isArray(this.cell.words) && this.cell.words.length) ? this.cell.words.map(function(w) { return [ w.word, w.label ]; })
			: /^enumi?$/.test(keyForm(this.cell.form).kind) ? keyForm(this.cell.form).a.join(':').split('|').map(function(w) { return [ w, w ]; }) : null;
	},

	/* the field's validator: off = nothing to check; on and empty = refused; else the home's own form */
	check: function(value) {
		if (!this.sw || !this.sw.checked)
			return true;
		if (value == null || value === '')
			return _('Type a value, or switch this off to use the model\'s.');
		return this.o.validate ? this.o.validate(value) : vForm(this.cell.form)(value);
	},

	modelLine: function(on) {
		const m = this.cell.model, kids = [];
		if (!m)
			return [ E('span', { 'class': 'gpon-cell-src' }, [ _('The GPON service is not running: the model\'s value is not known now.') ]) ];
		if (!on)
			return [ cellSourceNode(m), cellRuns(this.cell) || '' ];
		kids.push(E('span', { 'class': 'gpon-cell-src' }, (m.state === 'value' && m.source !== 'module')
			? [ _('Model:'), ' ' ].concat(cellValue(m, this.o.expert, this.choices)) : [ _('Model:'), ' ', cellSource(m) ]));
		if (this.cell.same === true && this.getTyped() === String(this.o.value == null ? '' : this.o.value))
			kids.push(chip('info', null, _('same as the model')));
		return kids;
	},

	/* the editor's current value, whatever its kind */
	getTyped: function() {
		if (this.bitBoxes) {
			let n = (this.typed !== '' && /^[0-9]+$/.test(this.typed)) ? (+this.typed & ~this.bitMask) >>> 0 : 0;
			this.bitBoxes.forEach(function(b) { if (b.checked) n = (n | +b.value) >>> 0; });
			return String(n);
		}
		return this.inp.value;
	},

	draw: function() {
		const on = !!(this.sw && this.sw.checked);
		const m = this.cell.model;
		/* (style, not the hidden attribute: the themes' input rules override [hidden]) */
		this.edit.style.display = on ? '' : 'none';
		this.ro.style.display = on ? 'none' : '';
		this.ro.value = (m && m.state !== 'not known' && m.value != null) ? cellText(m, this.choices) : '';
		this.ro.placeholder = (m && m.state === 'value' && m.value === '') ? _('(empty)') : '';
		ppt.content(this.below, this.modelLine(on));
		ppt.content(this.hexBox, (!on && m && m.state === 'value' && this.o.expert && cellBinary(m)) ? [ _('hex %s').format(String(m.hex || '')) ] : []);
	},

	changed: function() {
		this.typed = this.getTyped();
		if (this.bitBoxes)
			this.inp.value = this.typed;             /* the hidden field the validator reads */
		this.draw();
		this.node.setAttribute('data-changed', 'true');
		this.triggerValidation();
		this.node.dispatchEvent(new CustomEvent('widget-change', { bubbles: true }));
	},

	/* a choice list's options: "Choose a value", the choices, and the value held when it is none of them */
	selectOptions: function() {
		const self = this, list = this.choices.slice();
		if (this.typed !== '' && !list.some(function(x) { return String(x[0]) === self.typed; }))
			list.push([ this.typed, this.typed ]);
		return [ E('option', { 'value': '' }, [ _('Choose a value') ]) ].concat(list.map(function(x) {
			return E('option', { 'value': String(x[0]) }, [ String(x[1]) ]); }));
	},

	/* the choices of a list that comes later (o.later): the options replaced in ONE replacement, the value held kept */
	setChoices: function(list) {
		this.choices = Array.isArray(list) ? list : [];
		if (this.inp && this.inp.tagName === 'SELECT') {
			ppt.content(this.inp, this.selectOptions());
			this.inp.value = this.typed;
		}
		this.draw();
	},

	/* the editor by the row's form: a choice list, the switches of a number's bits, else a text field */
	editor: function() {
		const self = this, c = this.cell, o = this.o;
		const label = String(c.name || c.cell || c.id || '');
		if (Array.isArray(o.bits) && o.bits.length) {
			const cur = /^[0-9]+$/.test(this.typed) ? +this.typed : 0;
			this.bitMask = 0;
			this.bitBoxes = o.bits.map(function(b) {
				self.bitMask = (self.bitMask | b.bit) >>> 0;
				const cb = E('input', { 'type': 'checkbox', 'value': String(b.bit), 'data-bit': String(b.bit) });
				cb.checked = (cur & b.bit) !== 0;
				cb.addEventListener('change', function() { self.changed(); });
				return cb;
			});
			/* the hidden field the validator watches carries the number */
			this.inp = E('input', { 'type': 'hidden', 'id': o.id ? 'widget.' + o.id : null, 'value': this.typed });
			return E('div', { 'class': 'gpon-cell-bits', 'role': 'group', 'aria-label': label }, this.bitBoxes.map(function(cb, i) {
				const b = o.bits[i];
				return E('label', {}, [ cb, b.label, ' ', E('code', {}, [ '0x' + ('0' + b.bit.toString(16)).slice(-2) ]),
					b.known ? '' : E('span', { 'class': 'gpon-cell-src' }, [ _('What this switch does is only partly known.') ]),
					b.helps ? E('span', { 'class': 'gpon-cell-src gpon-cell-helps' }, [ b.helps ]) : '' ]);
			}).concat([ this.inp ]));
		}
		if (this.choices) {
			this.inp = E('select', { 'class': 'cbi-input-select', 'id': o.id ? 'widget.' + o.id : null, 'aria-label': label },
				this.selectOptions());
			this.inp.value = this.typed;
			this.inp.addEventListener('change', function() { self.typed = self.inp.value; self.draw(); });
			return this.inp;
		}
		this.inp = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'id': o.id ? 'widget.' + o.id : null, 'value': this.typed,
			'spellcheck': 'false', 'autocomplete': 'off', 'aria-label': label });
		this.inp.addEventListener('input', function() { self.typed = self.inp.value; self.draw(); });
		return this.inp;
	},

	render: function() {
		injectCellStyle();
		const self = this, c = this.cell, o = this.o;
		const head = (o.head === false) ? '' : E('div', { 'class': 'gpon-cell-head' }, [ E('span', {}, [ String(c.name || c.cell || c.id || '') ]),
			(o.expert && c.cell) ? coordNode(c) : '', o.help ? tipBadge(o.help) : '' ]);
		if (!o.home) {
			/* not this row's home: the value in force, whose it is, the link to the home */
			const inForce = c.in_force || c.model || {};
			/* (o.none: no value the OLT reads now — its text instead of a value and a badge) */
			this.node = E('div', { 'class': 'gpon-cell', 'id': o.id || null, 'data-cell': c.cell || c.id || null, 'data-home': 'no' }, [ head,
				E('div', { 'class': 'gpon-cell-line gpon-cell-in' }, (o.none != null) ? [ E('span', { 'class': 'gpon-cell-src', 'data-none': '' }, [ o.none ]) ]
					: cellValue(inForce, o.expert, this.choices).concat([ chip('info', null, cellWhose(c)) ])),
				cellSourceAdds(c) ? E('div', {}, [ cellSourceNode(c.model) ]) : '',
				cellRuns(c) || '',
				o.link ? E('div', { 'class': 'gpon-cell-src' }, [ E('a', { 'href': o.link.href }, [ o.link.text ]) ]) : '' ]);
			L.dom.bindClassInstance(this.node, this);
			return this.node;
		}
		this.edit = this.editor();
		this.ro = E('input', { 'type': 'text', 'class': 'cbi-input-text gpon-cell-model', 'readonly': '', 'tabindex': '-1',
			'aria-label': _('The model\'s value') });
		this.below = E('div', { 'class': 'gpon-cell-line' });
		this.hexBox = E('span', { 'class': 'gpon-cell-hex' });
		this.sw = null;
		const swNode = (c.overridable !== false) ? switchCtl(this.typed !== '', cellSwitchText(c), function(on) {
			self.changed();
			if (on)
				self.inp.focus();
		}) : null;
		if (swNode) {
			this.sw = swNode.querySelector('input');
			swNode.setAttribute('data-sw', 'own');
		}
		this.node = E('div', { 'class': 'gpon-cell', 'id': o.id || null, 'data-cell': c.cell || c.id || null, 'data-home': 'yes' }, [ head,
			swNode || '', E('div', { 'class': 'gpon-cell-line' }, [ this.ro, this.edit, this.hexBox ]), this.below ]);
		this.setUpdateEvents(this.inp, 'keyup', 'blur', 'change');
		this.setChangeEvents(this.inp, 'change');
		L.dom.bindClassInstance(this.node, this);
		this.draw();
		return this.node;
	},

	getValue: function() {
		return (this.sw && this.sw.checked) ? this.getTyped() : '';
	},

	setValue: function(v) {
		const t = (v == null) ? '' : String(v);
		if (!this.inp)
			return;
		this.typed = t;
		if (this.bitBoxes) {
			const n = /^[0-9]+$/.test(t) ? +t : 0;
			this.bitBoxes.forEach(function(b) { b.checked = (n & +b.value) !== 0; });
		}
		this.inp.value = t;
		if (this.sw) {
			this.sw.checked = (t !== '');
			this.sw.setAttribute('aria-checked', this.sw.checked ? 'true' : 'false');
		}
		this.draw();
		this.triggerValidation();
	}
});

function cellRow(cell, o) {
	return new CellWidget(cell, o).render();
}

/* THE rows whose owner's value replaces the model's: persona.cells[] with `same` false, as { id, owner, model } */
function cellsReplacing(pe) {
	return ((pe && Array.isArray(pe.cells)) ? pe.cells : []).filter(function(c) { return c && c.same === false; })
		.map(function(c) { return { id: c.id, owner: c.owner || null, model: c.model || null }; });
}

/* one override in ONE form: its name (the tables' row of its id) and both values — "Vendor ID — set here: HWTC · the model's: ALCL";
 * a model half with no value (the module's own, not known): its source in words */
function overrideText(ov) {
	const t = profileTables();
	const row = ((t && t.cells) || []).filter(function(c) { return String(c.id) === String(ov.id); })[0];
	const m = ov.model || {}, name = String((row && row.name) || ov.id || ''), mine = String(((ov.owner || {}).value) == null ? '' : ov.owner.value);
	return _('%s — set here: %s · the model\'s: %s').format(name, mine,
		(m.state === 'value' && m.value != null && m.value !== '') ? String(m.value) : cellSource(m));
}

function overridesNote(o) {
	o = o || {};
	injectCellStyle();
	if (Array.isArray(o.list)) {
		const items = o.list.filter(function(ov) { return ov && ov.owner; }).map(overrideText);
		return items.length ? E('p', { 'class': 'gpon-cell-src gpon-ov', 'data-ov': 'draft' }, [
			_('These values stay and replace the new model\'s: %s.').format(items.join(', ')) ]) : null;
	}
	const rows = Array.isArray(o.plan) ? o.plan.filter(function(ov) { return ov && ov.owner; }) : cellsReplacing(o.persona);
	const n = rows.length;
	if (!n)
		return null;
	const line = N_(n, 'Values set on this module replace the model\'s in %d place.', 'Values set on this module replace the model\'s in %d places.').format(n);
	if (Array.isArray(o.plan))
		return E('div', { 'class': 'gpon-ov', 'data-ov': 'plan' }, [ E('p', {}, [ line ]),
			E('ul', {}, rows.map(function(ov) { return E('li', { 'data-ov-id': String(ov.id) }, [ overrideText(ov) ]); })) ]);
	return E('p', { 'class': 'gpon-cell-src gpon-ov', 'data-ov': 'saved' }, [ line,
		o.link ? ' ' : '', o.link ? E('a', { 'href': L.url('admin/gpon/profile') }, [ _('ONT Profile ›') ]) : '' ]);
}

function identityHow() {
	return details(_('How identity works'), [
		E('p', {}, [ _('The OLT reads the module\'s identity (its maker, model and versions) and decides from it which services it sets up.') ]),
		E('p', {}, [ _('For each setting, a value on this unit takes precedence over the custom profile. The custom profile takes precedence over the model.') ]),
		E('p', {}, [ _('The built-in models stay unchanged. Values set on this module are stored separately and override only the corresponding model values.') ]),
		E('p', {}, [ _('The serial number, the PLOAM password, the LOID and its password are not part of the identity. They are set on ONU Configuration › Authentication and no model or profile changes them.') ]),
		E('p', {}, [ _('A value "from this unit" is specific to this module. "Not known for this model" means the model has no recorded value. The module sends the value for the model family or its own value.') ]),
		E('p', {}, [ _('To go back, switch a value off: the model\'s value applies again. Deleting the custom profile returns every value it holds to the model\'s.') ])
	], { 'class': 'gpon-how' });
}

const callTrialConfirm = rpc.declare({ object: 'luci.gpon', method: 'trial_confirm', params: [ 'id' ], nobatch: true });
const callTrialRevert = rpc.declare({ object: 'luci.gpon', method: 'trial_revert', params: [ 'id' ], nobatch: true });
const TRIAL_NOTE_PROFILE = 'the ONT profile page';   /* omci-utils-ng src/profile/profile.c cmd_try's --note */

function identityTrial(op) {
	return /^import /.test(String(op.note || '')) || op.note === TRIAL_NOTE_PROFILE ||
		(Array.isArray(op.changes) && op.changes.some(function(c) { return c && c.target === 'uci:gpon.onu.persona'; }));
}

function trialOf(page, match) {
	const op = (page && typeof page === 'object' && !('state' in page)) ? page.open : page;
	if (!op || typeof op !== 'object' || op.state !== 'trial' || !(match || identityTrial)(op))
		return null;
	const n = +op.revert_in_s;
	return { id: String(op.id == null ? '' : op.id), op: op,
		until: (op.revert_in_s != null && op.revert_in_s !== '' && isFinite(n) && n >= 0) ? new Date(Date.now() + n * 1000) : null };
}

function hhmm(d) {
	return d.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' });
}

function trialText(until, held) {
	return until ? (held ? _('On trial until %s: kept then if the line stays up, else undone.') : _('The module undoes the change at %s unless you keep it.')).format(hhmm(until))
		: (held ? _('On trial: kept if the line stays up, else undone.') : _('The module undoes the change unless you keep it.'));
}

/* the journal's refusal while another change is on trial (code experiment-open) in the pages' words: its own reason is the command
 * line's ("… or add to it with --join E7"); on a page that trial is kept or undone on its trial bar. id: the open experiment's id
 * when the reply carries it, else the journal's open one (omci.agent page). -> Promise of the sentence */
function trialBusyText(id) {
	const say = function(x) {
		return x ? _('Another change is on trial (%s): keep or undo it first.').format(String(x)) : _('Another change is on trial: keep or undo it first.');
	};
	if (id)
		return Promise.resolve(say(id));
	return L.resolveDefault(callAgentPage(), null).then(function(p) { return say(p && p.open && p.open.id); });
}

function trialBar(t, o) {
	injectCtlStyle();
	o = o || {};
	const out = E('div', { 'class': 'gpa-trial-out', 'aria-live': 'polite' });
	if (!t)
		return E('div', { 'class': 'gpa-trial' });
	const when = trialText(t.until, o.held);
	let btns = [];
	const act = function(verb) {
		btns.forEach(function(b) { b.disabled = true; });
		return L.resolveDefault(verb === 'confirm' ? callTrialConfirm(t.id) : callTrialRevert(t.id), null).then(function(r) {
			const ok = !!(r && r.rc === 0);
			if (ok)
				ppt.content(out, E('p', {}, [ verb === 'confirm' ? _('Kept.') : _('Undone.') ]));
			else {
				btns.forEach(function(b) { b.disabled = false; });
				notify(false, _('The action on the trial failed: %s').format(String((r && (r.error || r.code)) || _('no answer'))));
			}
			if (o.onDone)
				return o.onDone(verb, r);
		});
	};
	btns = [ E('button', { 'type': 'button', 'class': 'btn gpa-btn cbi-button-positive', 'click': function() { return act('confirm'); } },
			[ icon('check', 18), _('Keep now') ]),
		E('button', { 'type': 'button', 'class': 'btn gpa-btn cbi-button-negative', 'click': function() { return act('revert'); } },
			[ icon('undo', 18), _('Undo now') ]) ];
	return E('div', { 'class': 'gpa-trial', 'data-trial': t.id }, [ notice('warn', [
		E('p', {}, [ E('strong', {}, [ o.title || _('On trial') ]), ' ', when ]),
		(o.list && o.list.length) ? E('ul', { 'class': 'gpa-trial-list' }, o.list) : '',
		E('div', { 'class': 'gpa-trial-acts' }, btns), out ], { icon: 'flask' }) ]);
}

function announce(text) {
	injectCtlStyle();
	let r = document.getElementById('gpa-announce');
	const host = document.getElementById('view') || document.body;
	if (!r || !host.contains(r)) {
		if (r)
			r.remove();
		r = E('div', { 'id': 'gpa-announce', 'class': 'gpa-sr', 'role': 'status', 'aria-live': 'polite' });
		host.appendChild(r);
	}
	r.textContent = '';
	window.setTimeout(function() { r.textContent = String(text == null ? '' : text); }, 30);
}

function latest(fn, ms) {
	const wait = (ms == null) ? 800 : ms, GAP = 1000;
	let timer = null, seq = 0, last = 0;
	return function() {
		const args = arguments, my = ++seq;
		if (timer)
			window.clearTimeout(timer);
		return new Promise(function(resolve, reject) {
			const fire = function() {
				timer = null;
				if (my !== seq)
					return;
				const since = Date.now() - last;
				if (since < GAP) {
					timer = window.setTimeout(fire, GAP - since);
					return;
				}
				last = Date.now();
				Promise.resolve().then(function() { return fn.apply(null, args); }).then(function(r) {
					if (my === seq)
						resolve(r);
				}, function(e) {
					if (my === seq)
						reject(e);
				});
			};
			timer = window.setTimeout(fire, wait);
		});
	};
}

function personaShort(pa) {
	if (!pa || typeof pa !== 'object')
		return null;
	if (pa.name && (pa.label || pa.oem))
		return String(pa.label || pa.oem).replace(/\s*\(.*$/, '');
	const mk = (pa.family && pa.family.maker) || null;
	return mk ? _('%s ONT', 'an ONT of that maker').format(String(mk)) : null;
}

/* LINE-STAGES BEGIN */
function lineStages(d) {
	d = d || {};
	const p = (d.ploam == null || d.ploam === '' || isNaN(+d.ploam)) ? null : +d.ploam;
	const pe = d.running ? (d.persona || null) : null;
	const b = d.brief || null;
	const st1 = (p === 5) ? 'ok' : (p === 7) ? 'err' : (p === null) ? 'unknown' : 'wait';
	const cap1 = (p === 5) ? _('accepted') : (p === 7) ? _('refused') : (p === 3 || p === 4) ? _('registering…')
		: (p === null) ? _('not checked') : _('no answer yet');
	const creds = d.creds || {};
	const s1 = { id: 'basic', label: _('Authentication'), state: st1, caption: cap1,
		cap2: d.expert ? [ _('serial number', 'sent to the OLT') ].concat(creds.password ? [ _('password', 'sent to the OLT') ] : [],
			creds.loid ? [ _('LOID', 'sent to the OLT') ] : []).join(' + ') : null };
	const pres = function(id) {
		const r = (pe && Array.isArray(pe.cells)) ? pe.cells.filter(function(x) { return x && x.id === id; })[0] : null;
		const v = r && r.in_force ? r.in_force.value : null;
		return (v != null && v !== '') ? String(v) : null;
	};
	const mismatch = !!(pe && pe.base && pe.base.identity_match === false);
	const st2 = !pe ? 'unknown' : mismatch ? 'warn' : d.trial ? 'info' : (st1 === 'ok') ? 'ok' : 'wait';
	const ids = [ pres('vendor_id'), pres('equipment_id') ].filter(function(x) { return x; }).join(' · ');
	const s2 = { id: 'ident', label: _('What the OLT sees'), state: st2,
		plate: pe ? (personaShort(pe) || _('a generic ONT')) : null,
		caption: !pe ? _('not checked') : (st2 === 'wait') ? _('Not reached yet') : (d.expert && ids) ? ids : null,
		capWide: !!(pe && st2 !== 'wait' && d.expert && ids) };
	let st3, cap3;
	if (st1 !== 'ok' || !pe) { st3 = 'wait'; cap3 = _('Not reached yet'); }
	else if (!b || !b.known) { st3 = 'unknown'; cap3 = _('not checked'); }
	else if (!b.total) { st3 = 'wait'; cap3 = _('nothing yet'); }
	else if (b.err && !b.held) { st3 = 'err'; cap3 = _('not reaching the router'); }
	else if (b.err) { st3 = 'warn'; cap3 = _('partly delivered'); }
	else if (b.unknown) { st3 = 'wait'; cap3 = _('not confirmed yet'); }
	else { st3 = b.held ? 'ok' : 'info'; cap3 = b.text; }
	const s3 = { id: 'vlan', label: _('Delivery'), state: st3, caption: cap3,
		lanes: (b && pe && st1 === 'ok') ? b.lanes : [] };
	let hint = null;
	if (!d.running)
		hint = { code: 'down', text: _('The module\'s GPON service is not running: nothing is sent to the OLT now.'), link: false };
	else if (st1 === 'err')
		hint = { code: 'refused', text: _('The OLT has disabled this module.'), link: true };
	else if (st1 !== 'ok')
		hint = { code: 'auth', text: _('The OLT has not accepted the module yet. The Authentication tab holds what the OLT checks.'), link: true };
	else if (mismatch)
		hint = { code: 'mismatch', text: _('The Vendor ID and Equipment ID are not those of the chosen model: the OLT may refuse the module.'), link: false };
	else if (st3 === 'wait' && b && b.known && !b.total)
		hint = { code: 'nosvc', text: _('The OLT has not set up any services yet. The settings under "What the OLT sees" determine which services it sets up.'), link: true };
	else if (st3 === 'err')
		hint = { code: 'none', text: _('No service reaches the router'), link: true };
	else if (st3 === 'warn')
		hint = { code: 'some', text: N_(b.err, 'One service does not reach the router.', '%d services do not reach the router.').format(b.err), link: true };
	return { stages: [ s1, s2, s3 ], hint: hint,
		follow: st1 === 'wait' || (st1 === 'ok' && !!pe && !!b && b.known && !b.total) };
}
/* LINE-STAGES END */

function injectRouteStyle() {
	/* (no colour literal here: every colour is a theme token the adapter guarantees, tools/pp_theme.js) */
	ppt.css('gpa-route', [
		'.gpa-route { margin:.4em 0 1.1em; padding:.7em .8em .6em; border-radius:12px; border:1px solid var(--border-color-medium) }',
		'.gpa-rt-row { display:grid; grid-template-columns:9fr 20fr 22fr 40fr 9fr; align-items:start }',
		'.gpa-rt-end, .gpa-rt-st { display:flex; flex-direction:column; align-items:center; min-width:0; text-align:center }',
		'.gpa-rt-st { background:none !important; border:0 !important; box-shadow:none !important; color:inherit !important; font:inherit; ' +
			'cursor:pointer; padding:0 .25em .35em; margin:0; border-radius:10px; text-transform:none; letter-spacing:normal; height:auto; ' +
			/* (footstrap gives every button word-break:break-all: "What the OLT s|ees" at 390 px) */
			'word-break:normal; white-space:normal }',
		'.gpa-rt-st:focus-visible { outline:2px solid var(--primary-color-high); outline-offset:2px }',
		/* the track: 44 px, the line at its middle */
		'.gpa-rt-trk { position:relative; width:100%; height:44px; display:flex; align-items:center; justify-content:center }',
		'.gpa-rt-st > .gpa-rt-trk { width:calc(100% + .5em); margin:0 -.25em }',
		'.gpa-rt-ln { position:absolute; top:50%; height:4px; margin-top:-2px; left:0; right:0; border-radius:2px; transform-origin:left center; ' +
			'background:var(--primary-color-high) }',
		'.gpa-rt-ln.gpa-rt-cable { height:2px; margin-top:-1px }',
		'.gpa-rt-ln.gpa-rt-off { background:transparent; background:repeating-linear-gradient(90deg, var(--text-color-low) 0 6px, transparent 6px 11px); opacity:.7 }',
		'.gpa-rt-end .gpa-rt-ln { left:50% } .gpa-rt-rtr .gpa-rt-ln { left:0; right:50% }',
		'.gpa-rt-ic { position:relative; z-index:1; width:34px; height:34px; border-radius:50%; display:flex; align-items:center; justify-content:center; ' +
			'background:var(--background-color-high); border:1.5px solid var(--border-color-medium) }',
		'.gpa-rt-ic .gpa-icon { width:20px; height:20px }',
		'.gpa-rt-mark { position:relative; z-index:1; width:34px; height:34px; border-radius:50%; display:flex; align-items:center; justify-content:center; ' +
			'background:var(--gpa-c); color:var(--gpa-on) }',
		'.gpa-s-wait .gpa-rt-mark, .gpa-s-unknown .gpa-rt-mark { background:var(--background-color-high); color:var(--gpa-c); border:2px dashed var(--gpa-c) }',
		'.gpa-rt-mark .gpa-icon { width:19px; height:19px }',
		'.gpa-rt-mark .gpa-glyph { right:-6px; bottom:-6px }',
		/* the nameplate: the module behind it, offset */
		'.gpa-rt-fig { position:relative; z-index:1; display:inline-block; max-width:calc(100% - 14px) }',
		'.gpa-rt-body { position:absolute; left:7px; top:6px; right:-7px; bottom:-6px; border-radius:6px; ' +
			'border:1.5px solid var(--border-color-medium); background:var(--background-color-medium, transparent) }',
		'.gpa-rt-plate { position:relative; display:block; padding:.2em .7em; border-radius:6px; border:2px solid var(--gpa-c); ' +
			'background:var(--background-color-high); font-weight:700; line-height:1.25; overflow-wrap:break-word; min-width:3.5em; min-height:1.25em }',
		'.gpa-s-unknown .gpa-rt-plate { border-style:dashed }',
		'.gpa-rt-s2 .gpa-rt-ln.gpa-rt-l { right:50% } .gpa-rt-s2 .gpa-rt-ln.gpa-rt-r { left:50% }',
		/* a name that wraps makes the nameplate's track taller (never the plate spilling over the label below it): the plate hangs
		 * from the top, its first line centred on the line, which stays at the height of the other stages' (half their 44 px); the
		 * one-line plate is 1.65em + 4 px high, so its top is 22 px - .825em - 2 px; 6 px below for the module drawn behind it */
		'.gpa-rt-s2 > .gpa-rt-trk { height:auto; min-height:44px; box-sizing:border-box; align-items:flex-start; padding-bottom:6px }',
		'.gpa-rt-s2 .gpa-rt-ln { top:22px } .gpa-rt-s2 .gpa-rt-fig { margin-top:calc(22px - .825em - 2px) }',
		/* the services on the cable: one bar per lane, in the lanes' own colours */
		/* (centred by auto margins, not a transform: the entrance sweep's scaleX would replace a translateY and drop the lanes half
		 * their height onto the stage's label while it runs) */
		'.gpa-rt-lanes { position:absolute; left:0; right:0; top:0; bottom:0; margin:auto 0; height:max-content; display:flex; flex-direction:column; gap:4px; z-index:1 }',
		'.gpa-rt-lane { position:relative; height:4px; border-radius:2px; background:var(--lc); transform-origin:left center }',
		'.gpa-rt-lane.lt-0 { --lc:var(--pp-lane-0) } .gpa-rt-lane.lt-1 { --lc:var(--pp-lane-1) } ' +
			'.gpa-rt-lane.lt-2 { --lc:var(--pp-lane-2) } .gpa-rt-lane.lk-tv { --lc:var(--pp-lane-tv) }',
		'.gpa-rt-lane.gpa-rt-cut { width:45%; background:transparent; background:repeating-linear-gradient(90deg, var(--lc) 0 7px, transparent 7px 11px) }',
		'.gpa-rt-lane.gpa-rt-cut::after { content:""; position:absolute; right:-3px; top:-4px; width:4px; height:12px; border-radius:1px; background:var(--lc) }',
		'.gpa-rt-more { position:absolute; right:0; top:2px; font-size:11px; font-weight:700; color:var(--pp-muted-fg) }',
		/* the words under the track */
		/* (the words take the stage's whole width and wrap at their spaces: centred shrink-to-fit items broke words mid-way at 390 px) */
		'.gpa-rt-lb, .gpa-rt-cap, .gpa-rt-cap2, .gpa-rt-endl { align-self:stretch; text-align:center; overflow-wrap:break-word; min-width:0 }',
		'.gpa-rt-lb { font-weight:600; line-height:1.25; margin-top:.25em }',
		'.gpa-rt-st[aria-current="true"] .gpa-rt-lb { text-decoration:underline; text-decoration-thickness:2px; text-underline-offset:4px; ' +
			'text-decoration-color:var(--gpa-c) }',
		'.gpa-rt-cap { display:block; font-size:88%; line-height:1.3; color:var(--pp-muted-fg) }',
		'.gpa-rt-cap .gpa-icon { display:inline-block; width:14px; height:14px; vertical-align:-2px; margin-right:.3em; color:var(--gpa-c) }',
		'.gpa-s-ok .gpa-rt-cap .gpa-icon { color:var(--pp-ok-fg) } .gpa-s-warn .gpa-rt-cap .gpa-icon { color:var(--pp-warn-fg) } ' +
			'.gpa-s-err .gpa-rt-cap .gpa-icon { color:var(--pp-err-fg) } .gpa-s-info .gpa-rt-cap .gpa-icon { color:var(--pp-info-fg) }',
		'.gpa-rt-narrow { display:none }',
		'.gpa-rt-cap2 { font-size:82%; line-height:1.3; color:var(--pp-muted-fg) }',
		'.gpa-rt-endl { font-size:88%; line-height:1.25; margin-top:.25em; color:var(--pp-muted-fg) }',
		'.gpa-rt-hint { display:flex; gap:.5em; align-items:flex-start; margin:.55em 0 0; line-height:1.45 }',
		'.gpa-rt-hint > .gpa-icon { width:18px; height:18px; flex:none; margin-top:.1em }',
		'.gpa-rt-hint a { color:inherit; text-decoration:underline; text-underline-offset:2px; font-weight:600; white-space:nowrap }',
		'.gpa-rt-foot { margin:.35em 0 0; text-align:right; font-size:90% } .gpa-rt-foot a { color:inherit; text-decoration:underline; text-underline-offset:2px }',
		/* the entrance sweep (once per page view; fill backwards: nothing stays in effect once it has run) */
		'@keyframes gpa-rt-grow { from { transform:scaleX(0) } to { transform:scaleX(1) } }',
		'@keyframes gpa-rt-set { from { opacity:0; transform:scale(.96) } to { opacity:1; transform:scale(1) } }',
		'@keyframes gpa-rt-beat { 0%, 100% { opacity:1 } 50% { opacity:.35 } }',
		'.gpa-rt-enter .gpa-rt-ln.gpa-rt-sw, .gpa-rt-enter .gpa-rt-lanes.gpa-rt-sw { animation:gpa-rt-grow .3s ease-out backwards; animation-delay:var(--gpa-d, 0s) }',
		'.gpa-rt-enter .gpa-rt-fig.gpa-rt-sw, .gpa-rt-enter .gpa-rt-mark.gpa-rt-sw { animation:gpa-rt-set .3s ease-out backwards; animation-delay:var(--gpa-d, 0s) }',
		'.gpa-rt-watch .gpa-rt-first .gpa-rt-cap .gpa-icon { animation:gpa-rt-beat 1.6s ease-in-out infinite }',
		'@media (prefers-reduced-motion: reduce) { .gpa-route *, .gpa-route { animation:none !important } }',
		/* a phone: the ends are icons, the expert-only lines go (they stay in each button's label) */
		'@media (max-width: 640px) { .gpa-rt-row { grid-template-columns:28px minmax(0, 1.25fr) minmax(0, 1fr) minmax(0, 1fr) 28px } ' +
			'.gpa-rt-endl, .gpa-rt-wide { display:none } .gpa-rt-narrow { display:inline } .gpa-route { padding:.5em .35em .45em; margin-bottom:.8em } ' +
			'.gpa-rt-trk { height:36px } .gpa-rt-ic, .gpa-rt-mark { width:28px; height:28px } .gpa-rt-plate { padding:.1em .3em; font-size:80% } ' +
			/* (the plate shrinks before it wraps — 80 %, the module behind it 4 px off — so a two-word name keeps the drawing within
			 * its 130 px on every theme; one line is .8 × 1.45em + 4 px high) */
			'.gpa-rt-fig { max-width:calc(100% - 8px) } .gpa-rt-body { left:4px; top:4px; right:-4px; bottom:-4px } ' +
			'.gpa-rt-s2 > .gpa-rt-trk { height:auto; min-height:36px; padding-bottom:4px } .gpa-rt-s2 .gpa-rt-ln { top:18px } ' +
			'.gpa-rt-s2 .gpa-rt-fig { margin-top:calc(18px - .58em - 2px) } ' +
			'.gpa-rt-lb { font-size:85% } .gpa-rt-cap { font-size:80% } .gpa-rt-hint { font-size:90%; margin-top:.4em } .gpa-rt-foot { font-size:85% } }'
	], injectAssistStyle);
}

function route(o) {
	injectRouteStyle();
	o = o || {};
	const node = E('section', { 'class': 'gpa-route', 'role': 'group', 'aria-label': o.label || _('From the OLT to the router') });
	let last = null, cur = null, drawn = false;
	const btns = {};
	const glyphOf = function(st) { return icon(STATE_ICON[st] || 'question', 14); };
	const line = function(on, cls, i) {
		return E('span', { 'class': 'gpa-rt-ln' + (cls ? ' ' + cls : '') + (on ? ' gpa-rt-sw' : ' gpa-rt-off'), 'style': on ? '--gpa-d:' + (i * 0.22) + 's' : null });
	};
	/* a stage carries the line on while it works or only warns (a warning is never a cut); the beat marks the first that is not working */
	const holds = function(s) { return s.state === 'ok' || s.state === 'info' || s.state === 'warn'; };
	const works = function(s) { return s.state === 'ok' || s.state === 'info'; };
	const draw = function(r, prev) {
		const S = r.stages, n = S.length;
		const h = [ holds(S[0]), holds(S[1]), holds(S[2]) ];
		const first = works(S[0]) ? (works(S[1]) ? (works(S[2]) ? -1 : 2) : 1) : 0;
		const lbl = function(s, i) {
			return _('Step %d of %d: %s — %s').format(i + 1, n, s.label, stateWord(s.state)) + (s.caption ? ' (' + s.caption + ')' : '') +
				(s.cap2 ? ' (' + s.cap2 + ')' : '');
		};
		const words = function(s) {
			return [ E('span', { 'class': 'gpa-rt-lb' }, [ s.label ]),
				E('span', { 'class': 'gpa-rt-cap' }, [ glyphOf(s.state) ].concat(s.capWide
					? [ E('span', { 'class': 'gpa-rt-wide' }, [ s.caption ]), E('span', { 'class': 'gpa-rt-narrow' }, [ stateWord(s.state) ]) ]
					: [ E('span', {}, [ s.caption || stateWord(s.state) ]) ])),
				s.cap2 ? E('span', { 'class': 'gpa-rt-cap2 gpa-rt-wide' }, [ s.cap2 ]) : '' ];
		};
		const stage = function(s, i, fig) {
			const simpleLink = (s.id === 'vlan' && o.simple);
			const attrs = { 'class': 'gpa-rt-st gpa-rt-s' + (i + 1) + ' gpa-s-' + s.state + (i === first ? ' gpa-rt-first' : ''),
				'data-stage': s.id, 'aria-label': lbl(s, i),
				'title': simpleLink ? _('Open the Connection page') : _('Opens the %s tab').format(s.label),
				'aria-current': (cur === s.id) ? 'true' : null };
			let b;
			if (simpleLink) {
				attrs.href = L.url('admin/gpon/connection');
				b = E('a', attrs, [ E('span', { 'class': 'gpa-rt-trk' }, fig) ].concat(words(s)));
				b.style.textDecoration = 'none';
			}
			else {
				attrs.type = 'button';
				attrs.click = function(ev) { if (o.onStage) o.onStage(s.id, ev); };
				b = E('button', attrs, [ E('span', { 'class': 'gpa-rt-trk' }, fig) ].concat(words(s)));
			}
			btns[s.id] = b;
			if (prev && prev.stages[i] && prev.stages[i].state !== s.state)
				ringOnce(b.querySelector('.gpa-rt-cap'));
			return b;
		};
		const s1 = stage(S[0], 0, [ line(h[0], null, 1),
			E('span', { 'class': 'gpa-rt-mark' + (h[0] ? ' gpa-rt-sw' : ''), 'style': '--gpa-d:.3s' }, [ icon('key', 19),
				E('span', { 'class': 'gpa-glyph' }, [ icon(STATE_ICON[S[0].state] || 'question', 13) ]) ]) ]);
		const s2 = stage(S[1], 1, [ line(h[0], 'gpa-rt-l', 2), line(h[0] && h[1], 'gpa-rt-r gpa-rt-cable', 3),
			E('span', { 'class': 'gpa-rt-fig' + (h[0] && h[1] ? ' gpa-rt-sw' : ''), 'style': '--gpa-d:.55s' }, [
				E('span', { 'class': 'gpa-rt-body', 'aria-hidden': 'true' }),
				E('span', { 'class': 'gpa-rt-plate' }, [ S[1].plate || '' ]) ]) ]);
		const lanes = (S[2].lanes || []).slice(0, 4);
		const more = (S[2].lanes || []).length - lanes.length;
		const fig3 = lanes.length ? [ E('span', { 'class': 'gpa-rt-lanes' + (h[1] ? ' gpa-rt-sw' : ''), 'style': '--gpa-d:.8s' },
			lanes.map(function(l) {
				return E('span', { 'class': 'gpa-rt-lane ' + (l.kind === 'tv' ? 'lk-tv' : 'lt-' + (l.tone || 0)) + (l.cut ? ' gpa-rt-cut' : '') });
			})), more > 0 ? E('span', { 'class': 'gpa-rt-more', 'aria-hidden': 'true' }, [ '+' + more ]) : '' ]
			: [ line(false, 'gpa-rt-cable', 4) ];
		const s3 = stage(S[2], 2, fig3);
		const end = function(cls, ic, text, on, i) {
			return E('div', { 'class': 'gpa-rt-end ' + cls, 'aria-hidden': 'true' }, [
				E('span', { 'class': 'gpa-rt-trk' }, [ line(on, cls === 'gpa-rt-rtr' ? 'gpa-rt-cable' : null, i), E('span', { 'class': 'gpa-rt-ic' }, [ icon(ic, 20) ]) ]),
				E('span', { 'class': 'gpa-rt-endl' }, [ text ]) ]);
		};
		const kids = [ E('div', { 'class': 'gpa-rt-row' }, [ end('gpa-rt-olt', 'building', _('The operator'), h[0], 0), s1, s2, s3,
			end('gpa-rt-rtr', 'router', _('The router'), h[0] && h[1] && h[2], 5) ]) ];
		const url = L.url('admin/gpon/connection');
		if (r.hint)
			kids.push(E('p', { 'class': 'gpa-rt-hint', 'role': 'note' }, [ icon('info', 18), E('span', {}, [ r.hint.text ].concat(
				r.hint.link ? [ ' ', E('a', { 'href': url }, [ _('The Connection page says why ›') ]) ] : [])) ]));
		else
			kids.push(E('p', { 'class': 'gpa-rt-foot' }, [ E('a', { 'href': url }, [ _('The Connection page shows this live ›') ]) ]));
		ppt.content(node, kids);
	};
	return {
		node: node,
		update: function(r) {
			if (!drawn && !ppt.reducedMotion())
				node.classList.add('gpa-rt-enter');
			else
				node.classList.remove('gpa-rt-enter');
			draw(r, drawn ? last : null);
			drawn = true;
			last = r;
		},
		current: function(id) {
			cur = id;
			Object.keys(btns).forEach(function(k) {
				if (k === id) btns[k].setAttribute('aria-current', 'true');
				else btns[k].removeAttribute('aria-current');
			});
		},
		watching: function(on) { node.classList.toggle('gpa-rt-watch', !!on && !ppt.reducedMotion()); }
	};
}

function openTab(root, name) {
	const a = root ? root.querySelector('.cbi-tabmenu > li[data-tab="' + name + '"] > a') : null;
	if (!a)
		return false;
	a.click();
	const menu = a.closest('.cbi-tabmenu');
	if (menu && menu.getBoundingClientRect().top < 0 && menu.scrollIntoView)
		ppt.reveal(menu, { block: 'start' });
	return true;
}

function onTab(root, fn) {
	if (!root)
		return null;
	root.addEventListener('cbi-tab-active', function(ev) { fn(ev.detail && ev.detail.tab); }, true);
	const li = root.querySelector('.cbi-tabmenu > li.cbi-tab[data-tab]');
	return li ? li.getAttribute('data-tab') : null;
}

/* a page's poll (LuCI's, every secs s) that asks nothing while the browser tab is hidden — nobody sees the page — and reads once
 * when the tab is shown again. footstrap stops LuCI's poll in a hidden tab and starts it on show with a tick at once; bootstrap
 * does not: either way one read follows the show (a tick within a second of the last read is skipped). fn: the page's read ->
 * Promise; node: the page's element (the show listener leaves with the page). What an action follows (a stop, a pack, a trial's
 * end, a send) reads by itself and is never paused here. -> the tick */
function pollShown(fn, secs, node) {
	let last = 0;
	const tick = function() {
		if (document.hidden || Date.now() - last < 1000)
			return Promise.resolve();
		last = Date.now();
		return fn();
	};
	poll.add(tick, secs);
	ppt.on(document, 'visibilitychange', tick, { node: node });
	return tick;
}

function followUntil(read, done, o) {
	o = o || {};
	const delays = (o.delays || [ 3000, 6000, 12000, 24000, 48000 ]).slice();
	const node = o.node || null;
	let timer = null, stopped = false, seen = false, unwait = null;
	const gone = function() {
		if (!node)
			return false;
		if (node.isConnected) {
			seen = true;
			return false;
		}
		return seen;
	};
	const stop = function() {
		stopped = true;
		if (timer)
			window.clearTimeout(timer);
		timer = null;
		if (unwait)
			unwait();
		unwait = null;
		if (o.onEnd)
			o.onEnd();
	};
	const next = function() {
		if (stopped)
			return;
		if (!delays.length)
			return stop();
		timer = window.setTimeout(fire, delays.shift());
	};
	const fire = function() {
		timer = null;
		if (stopped)
			return;
		if (gone())
			return stop();
		if (document.hidden) {
			unwait = ppt.on(document, 'visibilitychange', function() {
				if (document.hidden)
					return;
				if (unwait)
					unwait();
				unwait = null;
				fire();
			}, { node: node });
			return;
		}
		Promise.resolve(read()).then(function(ans) {
			if (stopped)
				return;
			if (gone() || done(ans))
				return stop();
			next();
		}, function() { next(); });
	};
	gone();
	next();
	return { stop: stop };
}

function saveFile(name, data, mime) {
	const blob = new Blob([ data ], { type: mime || 'application/octet-stream' });
	const url = URL.createObjectURL(blob);
	const a = E('a', { 'href': url, 'download': name, 'style': 'display:none' });
	document.body.appendChild(a);
	a.click();
	window.setTimeout(function() { URL.revokeObjectURL(url); a.remove(); }, 1000);
}

const callProfilePreview = rpc.declare({ object: 'luci.gpon', method: 'profile_preview', params: [ 'set' ] });
const callProfileTry = rpc.declare({ object: 'luci.gpon', method: 'profile_try', params: [ 'set', 'dry', 'i_understand' ], nobatch: true });
const callOltAsked = rpc.declare({ object: 'luci.gpon', method: 'olt_asked' });

return baseclass.extend({
	callProfilePreview: callProfilePreview,
	callProfileTry: callProfileTry,
	callOltAsked: callOltAsked,
	callStatus: callStatus,
	callInfo: callInfo,
	board: board,
	release: release,
	releaseOf: releaseOf,
	stickName: stickName,
	stickId: stickId,
	stickTitle: stickTitle,
	stickEeprom: stickEeprom,
	flashPart: flashPart,
	ubootBuild: ubootBuild,
	clockInfo: clockInfo,
	callGoi: callGoi,
	callGoiStore: callGoiStore,
	callSlotSwitch: callSlotSwitch,
	callLoggerStatus: callLoggerStatus,
	callServices: callServices,
	profileGet: profileGet,
	callOmcidState: callOmcidState,
	callProfileLibrary: callProfileLibrary,
	callProfileExport: callProfileExport,
	callProfileImportPlan: callProfileImportPlan,
	callProfileImportTry: callProfileImportTry,
	callProfileRemove: callProfileRemove,
	callAgentPage: callAgentPage,
	callTrialConfirm: callTrialConfirm,
	callMibTemplates: callMibTemplates,
	callLoggerControl: callLoggerControl,
	callLoggerPack: callLoggerPack,
	callApplyCaps: callApplyCaps,
	omcidRestartText: omcidRestartText,
	applyEffect: applyEffect,
	applyText: applyText,
	optionName: optionName,
	applyNoticeWatch: applyNoticeWatch,
	omcidRestartNow: omcidRestartNow,
	rebootDialog: rebootDialog,
	injectStyle: injectStyle,
	tip: tip,
	tipBadge: tipBadge,
	vSafe: vSafe,
	vKey: vKey,
	loadKeyForms: loadKeyForms,
	keyText: keyText,
	keyDef: keyDef,
	ploamBytes: ploamBytes,
	ploamHex: ploamHex,
	ploamNotation: ploamNotation,
	tdKbit: tdKbit,
	rateKbit: rateKbit,
	ponState: ponState,
	ponBadge: ponBadge,
	slotReasonText: slotReasonText,
	slotKindText: slotKindText,
	secret: secret,
	rebootText: rebootText,
	bootSettings: bootSettings,
	oltText: oltText,
	kvTable: kvTable,
	notify: notify,
	icon: icon,
	stateWord: stateWord,
	injectAssistStyle: injectAssistStyle,
	hero: hero,
	stepper: stepper,
	findingCard: findingCard,
	revealCard: revealCard,
	lightLimits: lightLimits,
	lightMarkList: lightMarkList,
	lightMarks: lightMarks,
	lightLegend: lightLegend,
	lightBar: lightBar,
	lightTable: lightTable,
	riskBadge: riskBadge,
	notice: notice,
	loadSettings: loadSettings,
	heldText: heldText,
	settingsNotice: settingsNotice,
	details: details,
	switchCtl: switchCtl,
	isExpert: isExpert,
	loadMode: loadMode,
	modeSwitch: modeSwitch,
	expertNote: expertNote,
	saveFile: saveFile,
	adviceItem: adviceItem,
	mibLink: mibLink,
	chip: chip,
	foldText: foldText,
	dialog: dialog,
	searchList: searchList,
	pickButton: pickButton,
	cellRow: cellRow,
	cellCoord: cellCoord,
	overridesNote: overridesNote,
	cellsReplacing: cellsReplacing,
	cellSourceText: cellSource,
	identityRows: identityRows,
	identityRowOf: identityRowOf,
	onuDraws: onuDraws,
	cellName: cellName,
	profileGroup: profileGroup,
	layerWords: layerWords,
	identityHow: identityHow,
	profileTables: profileTables,
	callIpHost: callIpHost,
	trialOf: trialOf,
	trialText: trialText,
	trialBusyText: trialBusyText,
	trialBar: trialBar,
	announce: announce,
	latest: latest,
	rowWords: rowWords,
	personaShort: personaShort,
	lineStages: lineStages,
	route: route,
	openTab: openTab,
	onTab: onTab,
	followUntil: followUntil,
	pollShown: pollShown
});
