// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';


/* UBOOT-PURE BEGIN */
const UB = {
	KNOWN_GOOD_LEN: 301,          /* co_uboot.h CU_KNOWN_GOOD_LEN: the longest bootargs this U-Boot is known to have built */
	VPE1_BASE: 0x83F00000,
	LINE_MAX: 2048,
	MAXTOK: 48,
	FLASH_PFX: 'setenv bootargs',
	MISC_PFX: 'setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype}',
	MISC_SFX: ' ${mtdparts}',
	BAUDS: [ '9600', '19200', '38400', '57600', '115200' ],
	MANAGED: [ 'rootfstype=squashfs,jffs2', 'maxvpes=1', 'maxtcs=1', 'ignore_loglevel', 'vpe1_load_addr=0x83f00000', 'vpe1_mem=1M',
		'mem=63M', 'init_debug=2', 'no_gpei' ],
	KERNEL_KEYS: [ 'maxvpes', 'maxtcs', 'rootfstype' ],
	TRIO: [ 'vpe1_load_addr=0x83f00000', 'vpe1_mem=1M', 'mem=63M' ],
	SCRIPTS: [ 'flashargs', 'addmisc', 'boot_image0', 'boot_image1' ]
};

/* The largest max_kernel_size that is not "slow" for a kernel of k bytes: (k + k/4) rounded up to 64 KiB — the same bound as
 * platform.sh check 6 and config_onu co_uboot.c. */
function slowBound(k) {
	return Math.ceil((k + Math.floor(k / 4)) / 0x10000) * 0x10000;
}

function tokenOk(t) {
	return typeof t === 'string' && /^[A-Za-z0-9_.,:=\/+-]+$/.test(t);
}

function keyOf(t) {
	const i = t.indexOf('=');
	return i < 0 ? t : t.slice(0, i);
}

function consoleTok(t) {
	return (/^console=ttyLTQ0,[0-9]+$/).test(t);
}

function isManaged(t) {
	return consoleTok(t) || UB.MANAGED.indexOf(t) >= 0;
}

function utf8len(s) {
	let n = 0;
	for (let i = 0; i < s.length; i++) {
		const c = s.charCodeAt(i);
		if (c < 0x80) n += 1;
		else if (c < 0x800) n += 2;
		else if (c >= 0xd800 && c <= 0xdbff) { n += 4; i++; }
		else n += 3;
	}
	return n;
}

function present(v) {
	return v != null && v !== '';
}

/* " TOKEN" repeated over exactly s -> tokens, or null */
function splitTokens(s) {
	const out = [];
	let i = 0;
	while (i < s.length) {
		if (s[i] !== ' ')
			return null;
		const b = ++i;
		while (i < s.length && s[i] !== ' ')
			i++;
		const t = s.slice(b, i);
		if (!tokenOk(t) || out.length === UB.MAXTOK)
			return null;
		out.push(t);
	}
	return out;
}

function parseFlash(v) {
	if (typeof v !== 'string' || v.slice(0, UB.FLASH_PFX.length) !== UB.FLASH_PFX)
		return { ok: false, tokens: [] };
	const t = splitTokens(v.slice(UB.FLASH_PFX.length));
	return t ? { ok: true, tokens: t } : { ok: false, tokens: [] };
}

function parseMisc(v) {
	const pl = UB.MISC_PFX.length, sl = UB.MISC_SFX.length;
	if (typeof v !== 'string' || v.length < pl + sl || v.slice(0, pl) !== UB.MISC_PFX || v.slice(v.length - sl) !== UB.MISC_SFX)
		return { ok: false, tokens: [] };
	const t = splitTokens(v.slice(pl, v.length - sl));
	return t ? { ok: true, tokens: t } : { ok: false, tokens: [] };
}

function bootTemplate(slot, addip, retry) {
	const tail = ' flashargs' + (addip ? ' addip' : '') + ' addmtdparts' + slot + ' addmisc && bootm ${ram_addr}';
	return 'run kernel' + slot + '_from_sf' + tail + (retry ? ';run kernel' + slot + '_from_sf_std' + tail : '');
}

/* -> { a: -1 (not the template) | 0 without addip | 1 with addip, r: the retry half is there } */
function parseBootR(v, slot) {
	for (let r = 0; r < 2; r++)
		for (let a = 0; a < 2; a++)
			if (v === bootTemplate(slot, !!a, !!r)) return { a: a, r: !!r };
	return { a: -1, r: false };
}

function parseBoot(v, slot) {
	return parseBootR(v, slot).a;
}

/* kernelN_from_sf: "sf probe 0" [" " HZ] ";sf read ${ram_addr} ${kernelN_offs} ${max_kernel_size}", HZ = 1-9
 * decimal digits without a leading 0 -> { t: -1 (not the template) | 0 (bare) | 1 (with HZ), arg } */
function sfTemplate(slot, arg) {
	return 'sf probe 0' + (arg ? ' ' + arg : '') + ';sf read ${ram_addr} ${kernel' + slot + '_offs} ${max_kernel_size}';
}

function parseSf(v, slot) {
	if (typeof v !== 'string') return { t: -1, arg: 0 };
	if (v === sfTemplate(slot, 0)) return { t: 0, arg: 0 };
	const m = /^sf probe 0 ([1-9][0-9]{0,8})(;.*)$/.exec(v);
	if (m && m[2] === sfTemplate(slot, 0).slice('sf probe 0'.length)) return { t: 1, arg: parseInt(m[1], 10) };
	return { t: -1, arg: 0 };
}

/* kernelN_from_sf_std: absent, or exactly the stock kernelN_from_sf (co_uboot.c sf_std_ok) */
function sfStdOk(v, slot) {
	return v == null || v === sfTemplate(slot, 0);
}

function parse(env) {
	return { flash: parseFlash(env.flashargs), misc: parseMisc(env.addmisc), addip: [ parseBoot(env.boot_image0, 0), parseBoot(env.boot_image1, 1) ] };
}

function parseRetry(env) {
	return [ parseBootR(env.boot_image0, 0).r, parseBootR(env.boot_image1, 1).r ];
}

function compose(env, d) {
	const p = parse(env), out = {};
	d = d || {};
	if (Array.isArray(d.flashargs) && p.flash.ok) {
		const v = UB.FLASH_PFX + d.flashargs.map(function(t) { return ' ' + t; }).join('');
		if (v !== env.flashargs) out.flashargs = v;
	}
	if (Array.isArray(d.addmisc) && p.misc.ok) {
		const v = UB.MISC_PFX + d.addmisc.map(function(t) { return ' ' + t; }).join('') + UB.MISC_SFX;
		if (v !== env.addmisc) out.addmisc = v;
	}
	[ 0, 1 ].forEach(function(s) {
		const a = d['addip' + s];
		if (a == null || p.addip[s] < 0 || (a ? 1 : 0) === p.addip[s]) return;
		out['boot_image' + s] = bootTemplate(s, a, parseRetry(env)[s]);   /* the addip switch keeps the retry half as it is */
	});
	Object.keys(d.set || {}).forEach(function(k) {
		if (d.set[k] !== env[k]) out[k] = d.set[k];
	});
	(d['delete'] || []).forEach(function(k) {
		if (present(env[k])) out[k] = null;
	});
	return out;
}

function applyDiff(env, diff) {
	const n = Object.assign({}, env);
	Object.keys(diff || {}).forEach(function(k) {
		if (diff[k] == null || diff[k] === '') delete n[k];
		else n[k] = diff[k];
	});
	return n;
}

/* the interpreter (co_uboot.c cu_expand, the same limits) */
function expand(env, slot) {
	const loc = {}, used = [];
	let fail = false;
	const getToks = function(name) {
		if (Object.prototype.hasOwnProperty.call(loc, name)) return loc[name];
		const v = present(env[name]) ? String(env[name]) : '';
		return v.split(/[ \t\n]+/).filter(function(x) { return x; }).map(function(t) { return { t: t, o: 'env:' + name }; });
	};
	const getText = function(name) {
		if (Object.prototype.hasOwnProperty.call(loc, name)) return loc[name].map(function(x) { return x.t; }).join(' ');
		return present(env[name]) ? String(env[name]) : '';
	};
	const run = function(script, depth, origin) {
		if (fail) return;
		if (depth > 8 || utf8len(script) >= UB.LINE_MAX) { fail = true; return; }
		script.split(/;|&&/).forEach(function(cmd) {
			if (fail) return;
			const w = cmd.split(/[ \t]+/).filter(function(x) { return x; }).slice(0, 64);
			if (!w.length) return;
			if (w[0] === 'run') {
				w.slice(1).forEach(function(n) { if (n.length < 64 && !fail) run(getText(n), depth + 1, n); });
				return;
			}
			if (w[0] !== 'setenv' || w.length < 2 || w[1].length >= 32) return;
			const toks = [];
			w.slice(2).forEach(function(word) {
				const m = /^\$\{([^}]*)\}$/.exec(word);
				if (m && m[1].length < 64) {
					getToks(m[1]).forEach(function(x) { toks.push(x); });
					return;
				}
				const s = word.replace(/\$\{([^}]*)\}/g, function(_m, n) { return n.length < 64 ? getText(n) : ''; });
				if (utf8len(s) >= UB.LINE_MAX) { fail = true; return; }
				s.split(/[ \t\n]+/).filter(function(x) { return x; }).forEach(function(t) { toks.push({ t: t, o: origin }); });
			});
			const text = toks.map(function(x) { return x.t; }).join(' ');
			if (utf8len(text) >= UB.LINE_MAX) { fail = true; return; }
			if (!Object.prototype.hasOwnProperty.call(loc, w[1])) {
				used.push(w[1]);
				if (used.length > 8) { fail = true; return; }
			}
			loc[w[1]] = toks;
		});
	};
	run(getText('boot_image' + slot), 0, 'boot_image' + slot);
	const tokens = fail ? [] : getToks('bootargs');
	/* never set by the chain: the stored value as it is (co_uboot.c returns it verbatim) */
	const text = fail ? '' : getText('bootargs');
	if (fail || utf8len(text) >= UB.LINE_MAX)
		return { ok: false, text: '', tokens: [] };
	return { ok: true, text: text, tokens: tokens };
}

/* a hex argument as U-Boot 2011.12 reads it (`sf read`'s size/address: simple_strtoul(arg, &end, 16) over the whole
 * word, co_uboot.h cu_uboot_hex): an optional "0x" — lowercase x, only before a hex digit — then hex digits of either case;
 * "0X…", "0x", any other byte = U-Boot refuses; above 0xFFFFFFFF its 32-bit result wraps (another number) = null too */
function parseHex(s) {
	if (typeof s !== 'string') return null;
	const m = /^(?:0x(?=[0-9A-Fa-f]))?([0-9A-Fa-f]+)$/.exec(s);
	if (!m) return null;
	const d = m[1].replace(/^0+(?=.)/, '');
	return d.length <= 8 ? parseInt(d, 16) : null;
}

function slotFact(f, s) {
	return ((f && f.slots) || [])[s] || { present: false, ok: false, size: 0, kernel: 0, kind: null };
}

/* the slot a bootcmd starts by itself — U-Boot then reads neither committed_image nor the valid flags —, null when select_image
 * chooses (co_uboot.c omng_boot_direct) */
function bootDirect(env) {
	const m = /^run boot_image([01])$/.exec(env.bootcmd || '');
	return m ? +m[1] : null;
}

/* the slots U-Boot may start as `env` stands: marked valid, or started directly */
function startable(env, s) {
	return env['image' + s + '_is_valid'] === '1' || bootDirect(env) === s;
}

function validate(O, N, F) {
	const out = [], p = parse(N);
	const add = function(level, code, arg) { out.push({ level: level, code: code, arg: arg == null ? '' : String(arg) }); };
	const same = function(a, b) { return (present(a) ? a : null) === (present(b) ? b : null); };
	F = F || {};

	/* slots: validity, committed */
	const vv = [ N.image0_is_valid, N.image1_is_valid ], vo = [ O.image0_is_valid, O.image1_is_valid ], direct = bootDirect(N);
	[ 0, 1 ].forEach(function(s) {
		if (vv[s] !== '0' && vv[s] !== '1' && (direct === null || present(vv[s]))) add('error', 'valid_format', s);
		if (vv[s] !== '1') return;
		const sf = slotFact(F, s);
		if (!sf.present) add('caution', 'slot_unknown', s);
		else if (!sf.ok) {
			if (vo[s] === '1') add('caution', 'valid_bad_now', s);
			else add('error', 'valid_bad', s);
		}
	});
	if (direct === null && vv[0] === '0' && vv[1] === '0') add('error', 'valid_none');
	const ci = direct === null ? N.committed_image : String(direct);
	if (ci !== '0' && ci !== '1') add('error', 'committed_format');
	else {
		const c = +ci, sf = slotFact(F, c);
		if (!startable(N, c)) add('error', 'committed_invalid');
		else if (sf.present && !sf.ok) add('error', 'committed_bad', c);
		else if (sf.present && sf.kind === 'stock') add('caution', 'committed_stock');
	}

	/* max_kernel_size */
	const mks = parseHex(N.max_kernel_size);
	if (mks == null) add('error', 'mks_format');
	else {
		let maxk = 0;
		[ 0, 1 ].forEach(function(s) {
			const sf = slotFact(F, s);
			if (!startable(N, s) || !sf.present || !sf.ok) return;
			if (mks < sf.kernel) add('error', 'mks_small', s);
			if (mks > sf.size) add('error', 'mks_big', s);
			if (sf.kernel > maxk) maxk = sf.kernel;
		});
		const ram = parseHex(N.ram_addr);
		if (ram != null && ram + mks > UB.VPE1_BASE) add('error', 'mks_vpe1');
		if (maxk && mks > slowBound(maxk)) add('info', 'mks_slow');
	}

	/* bootdelay, baudrate */
	const bd = N.bootdelay;
	let bdv = 1;
	if (present(bd)) {
		const neg = bd[0] === '-';
		if (!/^[0-9]{1,6}$/.test(neg ? bd.slice(1) : bd)) add('error', 'bootdelay_format');
		else {
			bdv = neg ? -parseInt(bd.slice(1), 10) : parseInt(bd, 10);
			if (bdv < 0) add('error', 'bootdelay_negative');
			else if (bdv === 0) add('danger', 'bootdelay_zero');
			else if (bdv > 10) add('caution', 'bootdelay_long');
		}
	}
	const br = present(N.baudrate) ? N.baudrate : null;
	if (br != null) {
		if (UB.BAUDS.indexOf(br) < 0) add('error', 'baud_value');
		else if (!same(br, O.baudrate)) add('caution', 'baud_change');
	}

	/* the four scripts: template shape */
	const shape = [ p.flash.ok, p.misc.ok, p.addip[0] >= 0, p.addip[1] >= 0 ];
	UB.SCRIPTS.forEach(function(name, i) {
		if (shape[i]) return;
		if (!same(N[name], O[name])) add('error', 'script_template', name);
		/* a value the board itself ships with (config_onu's board table, sent as facts.stock_scripts) is not a hand change */
		else if (Array.isArray(F.stock_scripts) && F.stock_scripts.indexOf(name) >= 0) add('info', 'stock_script', name);
		else add('info', 'custom_script', name);
	});
	/* kernelN_from_sf / kernelN_from_sf_std: only a CHANGE is judged; the retry half needs the stock script */
	[ 0, 1 ].forEach(function(s) {
		const nm = 'kernel' + s + '_from_sf', sn = 'kernel' + s + '_from_sf_std', bn = 'boot_image' + s;
		const chk = !same(N[nm], O[nm]), chs = !same(N[sn], O[sn]);
		if (chk && parseSf(N[nm], s).t < 0) add('error', 'script_template', nm);
		if (chs && !sfStdOk(N[sn], s)) add('error', 'script_template', sn);
		if (p.addip[s] >= 0 && parseRetry(N)[s] && (!present(N[sn]) || !sfStdOk(N[sn], s))) {
			if (chs || !same(N[bn], O[bn])) add('error', 'sf_fallback', s);
			else add('danger', 'sf_fallback_now', s);
		}
	});

	/* tokens */
	const T = p.flash.tokens.concat(p.misc.tokens);
	const keys = T.map(keyOf);
	if (p.misc.ok) keys.push('ethaddr', 'machtype', 'mtdparts');
	if (p.addip[0] === 1 || p.addip[1] === 1) keys.push('ip');
	keys.forEach(function(k, i) {
		let c = 0, first = i, kern = false;
		keys.forEach(function(k2, j) {
			if (k2 !== k) return;
			c++;
			if (j < first) first = j;
			if (j < T.length && !isManaged(T[j]) && UB.KERNEL_KEYS.indexOf(k) >= 0) kern = true;
		});
		if ((c < 2 && !kern) || first !== i) return;
		add('error', 'token_dup', k.slice(0, 36));
	});
	let memBad = false, gpei = false, cons = null, trio = 0;
	T.forEach(function(t) {
		if (keyOf(t) === 'mem' && t !== 'mem=63M') memBad = true;
		if (t === 'no_gpei') gpei = true;
		UB.TRIO.forEach(function(x, b) { if (t === x) trio |= 1 << b; });
		if (cons == null && consoleTok(t)) cons = t;
	});
	const both = p.flash.ok && p.misc.ok;
	if (memBad) add('danger', 'mem_value');
	if (both && trio !== 7) add('danger', 'vpe1_removed');
	if (gpei) add('danger', 'no_gpei');
	if (cons != null && br != null && cons.slice('console=ttyLTQ0,'.length) !== br) add('error', 'console_baud');

	/* line length per valid slot */
	[ 0, 1 ].forEach(function(s) {
		if (!startable(N, s)) return;
		const e = expand(N, s);
		if (!e.ok || utf8len(e.text) > UB.KNOWN_GOOD_LEN) add('caution', 'line_long', s);
	});

	/* cross-checks */
	if (both && F.console === true && cons == null) add('caution', 'console_off');
	if (F.console === false && cons != null) add('caution', 'console_unused');
	if (both && present(bd) && bdv === 0 && cons == null) add('danger', 'no_recovery');
	/* this firmware does not read the U-Boot mib_file / omci_iop_mask (gpon.onu.mib_file / omci_iop_mask are their
	 * one home) — one still set is named, never refused; the page offers to remove it (co_uboot.c UNUSED, DEL_NAMES) */
	[ 'mib_file', 'omci_iop_mask' ].forEach(function(n) { if (present(N[n])) add('info', 'unused_variable', n); });
	if (present(N.ploam_emergency_stop_state) && N.ploam_emergency_stop_state !== '0') add('danger', 'emergency_stop');
	if (F.identical === false) add('info', 'copies_differ');   // normal after any write: the other copy keeps the old values
	return out;
}

function findingKey(f) {
	return f.level + ' ' + f.code + (f.arg !== '' ? ':' + f.arg : '');
}

function bootSlot(env) {
	if (bootDirect(env) !== null) return bootDirect(env);
	let c = env.committed_image;
	if (c !== '0' && c !== '1') return null;
	if (c === '0' && env.image0_is_valid === '0') c = '1';
	else if (c === '1' && env.image1_is_valid === '0') c = '0';
	if (env.image0_is_valid === '0' && env.image1_is_valid === '0') return null;
	return +c;
}

function fitSize(env, F) {
	let maxk = 0;
	[ 0, 1 ].forEach(function(s) {
		const sf = slotFact(F, s);
		if (startable(env, s) && sf.present && sf.ok && sf.kernel > maxk) maxk = sf.kernel;
	});
	if (!maxk) return null;
	/* the env's own form: the value written keeps 0x when the one it replaces has it — U-Boot reads both */
	return (/^0x/.test(env.max_kernel_size || '') ? '0x' : '') + (Math.ceil(maxk / 0x10000) * 0x10000).toString(16);
}

/* the page's switches: which MANAGED tokens each one owns, and where a new one goes */
const OPTIONS = {
	console: { where: 'flashargs', front: true, match: consoleTok },
	rootfs: { where: 'flashargs', toks: [ 'rootfstype=squashfs,jffs2' ] },
	kdup: { where: 'flashargs', toks: [ 'maxvpes=1', 'maxtcs=1' ] },
	init_debug: { where: 'flashargs', toks: [ 'init_debug=2' ] },
	no_gpei: { where: 'flashargs', toks: [ 'no_gpei' ] },
	loglevel: { where: 'addmisc', front: true, toks: [ 'ignore_loglevel' ] },
	vpe1: { where: 'addmisc', toks: UB.TRIO }
};

function optMatch(o, t) {
	return o.match ? o.match(t) : o.toks.indexOf(t) >= 0;
}

function optionOn(d, key) {
	const o = OPTIONS[key];
	const all = (d.flashargs || []).concat(d.addmisc || []);
	if (o.match) return all.some(o.match);
	return o.toks.every(function(t) { return all.indexOf(t) >= 0; });
}

/* on: add the option's tokens (console with arg = its speed) where they belong; off: remove them from both lists */
function setOption(d, key, on, arg) {
	const o = OPTIONS[key];
	[ 'flashargs', 'addmisc' ].forEach(function(w) {
		if (Array.isArray(d[w])) d[w] = d[w].filter(function(t) { return !optMatch(o, t); });
	});
	if (!on || !Array.isArray(d[o.where])) return d;
	const add = o.match ? [ 'console=ttyLTQ0,' + (arg || '115200') ] : o.toks.slice();
	d[o.where] = o.front ? add.concat(d[o.where]) : d[o.where].concat(add);
	return d;
}

/* the extra (unmanaged) tokens of a draft, with where they live */
function extras(d) {
	const out = [];
	[ 'flashargs', 'addmisc' ].forEach(function(w) {
		(d[w] || []).forEach(function(t) { if (!isManaged(t)) out.push({ t: t, where: w }); });
	});
	return out;
}

/* why an extra token typed by the user is refused before it reaches the draft (null = accepted); the full rules still run */
function extraError(d, t) {
	if (!tokenOk(t)) return 'charset';
	if (isManaged(t)) return 'managed';
	const k = keyOf(t);
	const all = (d.flashargs || []).concat(d.addmisc || []).map(keyOf);
	if (all.indexOf(k) >= 0 || [ 'ethaddr', 'machtype', 'mtdparts', 'ip' ].indexOf(k) >= 0 || UB.KERNEL_KEYS.indexOf(k) >= 0) return 'duplicate';
	return null;
}
/* UBOOT-PURE END */

const C = function(group, kind, usedBy, editable) { return { group: group, kind: kind, usedBy: usedBy, editable: !!editable }; };
const CATALOGUE = {
	bootdelay: C('behaviour', 'option', 'U-Boot', true),
	baudrate: C('behaviour', 'option', 'U-Boot', true),
	preboot: C('behaviour', 'script', 'U-Boot'),
	committed_image: C('slots', 'option', 'U-Boot select_image', true),
	image0_is_valid: C('slots', 'option', 'U-Boot select_image', true),
	image1_is_valid: C('slots', 'option', 'U-Boot select_image', true),
	max_kernel_size: C('kernel', 'option', 'U-Boot kernel0_from_sf / kernel1_from_sf', true),
	kernel0_from_sf: C('kernel', 'script', 'U-Boot boot_image0'),
	kernel1_from_sf: C('kernel', 'script', 'U-Boot boot_image1'),
	kernel0_from_sf_std: C('kernel', 'script', 'U-Boot boot_image0 (the retry at the stock speed after a failed bootm)'),
	kernel1_from_sf_std: C('kernel', 'script', 'U-Boot boot_image1 (the retry at the stock speed after a failed bootm)'),
	kernel0_offs: C('kernel', 'info', 'U-Boot kernel0_from_sf'),
	kernel1_offs: C('kernel', 'info', 'U-Boot kernel1_from_sf'),
	image0_addr: C('kernel', 'info', 'U-Boot'),
	image1_addr: C('kernel', 'info', 'U-Boot'),
	ram_addr: C('kernel', 'info', 'U-Boot sf read / bootm'),
	flashargs: C('line', 'script', 'U-Boot boot_image0 / boot_image1', true),
	addmisc: C('line', 'script', 'U-Boot boot_image0 / boot_image1', true),
	boot_image0: C('line', 'script', 'U-Boot boot_image', true),
	boot_image1: C('line', 'script', 'U-Boot boot_image', true),
	addip: C('line', 'script', 'U-Boot boot_image0 / boot_image1'),
	addmtdparts0: C('line', 'script', 'U-Boot boot_image0'),
	addmtdparts1: C('line', 'script', 'U-Boot boot_image1'),
	machtype: C('line', 'info', 'U-Boot addmisc'),
	bootcmd: C('chain', 'script', 'U-Boot'),
	flash_flash: C('chain', 'script', 'U-Boot bootcmd'),
	select_image: C('chain', 'script', 'U-Boot flash_flash'),
	boot_image: C('chain', 'script', 'U-Boot flash_flash'),
	boot_image_err: C('maint', 'maint', 'U-Boot boot_image (both slots not valid)'),
	ipaddr: C('elsewhere', 'managed', 'U-Boot addip · config_onu (LCT)'),
	netmask: C('elsewhere', 'managed', 'U-Boot addip · config_onu (LCT)'),
	gatewayip: C('elsewhere', 'managed', 'U-Boot addip · config_onu (LCT)'),
	serverip: C('elsewhere', 'managed', 'U-Boot addip'),
	asc0: C('elsewhere', 'managed', 'config_onu init (into gpon.onu.asc) · config_onu reload (the console switch)'),
	reboottry: C('elsewhere', 'managed', 'monitor · config_onu init (into /tmp/reboottrynum)'),
	rebootcause: C('elsewhere', 'managed', 'monitor · config_onu init (into /tmp/rebootcause, then 0)'),
	mib_file: C('firmware', 'firmware', 'nothing on this image (the option gpon.onu.mib_file instead)'),
	omci_iop_mask: C('firmware', 'firmware', 'nothing on this image (the option gpon.onu.omci_iop_mask instead)'),
	ploam_emergency_stop_state: C('firmware', 'firmware', 'config_onu boot moves it once into /etc/omci-ng/ploam_emergency_stop_state (-> onu gtccs, /etc/init.d/gpon) and removes it; omcid writes the file on O7, never this variable'),
	olt_type: C('firmware', 'firmware', 'config_onu boot -> onu gpei (/etc/init.d/gpon), after /etc/omci-ng/olt_type (omcid writes the file, never this variable)'),
	sgmii_mode: C('firmware', 'firmware', 'nothing on this image (the option gpon.onu.host_link instead)'),
	bertEnable: C('firmware', 'firmware', 'config_onu boot ocal (/etc/init.d/load_ocal.sh)'),
	gDtiaGentEnable: C('firmware', 'firmware', 'nothing on this image (in the vendor firmware: /etc/init.d/load_dti_agent.sh, not shipped)'),
	is1PPS_mode: C('firmware', 'firmware', 'config_onu boot ocal (/etc/init.d/load_ocal.sh)'),
	isTod_init: C('firmware', 'firmware', 'config_onu boot ocal (/etc/init.d/load_ocal.sh)'),
	tx_fault_pin: C('firmware', 'firmware', 'nothing on this image (in the vendor firmware: /etc/init.d/pin_cfg.sh, commented out)'),
	temp_slope: C('firmware', 'firmware', 'sfp_i2c (the EEPROM daemon)'),
	temp_offset: C('firmware', 'firmware', 'sfp_i2c (the EEPROM daemon)'),
	sfp_i2c_addr_eeprom_0: C('firmware', 'firmware', 'nothing on this image (in the vendor firmware: /etc/init.d/sfp_eeprom.sh, commented out)'),
	sfp_i2c_addr_eeprom_1: C('firmware', 'firmware', 'nothing on this image (in the vendor firmware: /etc/init.d/sfp_eeprom.sh, commented out)'),
	nDyingGaspEnable: C('firmware', 'firmware', 'config_onu boot writes 0 at boot (/etc/init.d/gpon) · sfp_i2c (the EEPROM daemon)'),
	nOntVersion: C('firmware', 'firmware', 'config_onu init (into gpon.onu.ont_version while that is not set)'),
	nOmcidVersion: C('firmware', 'firmware', 'config_onu init (into gpon.onu.omcid_version while that is not set)'),
	image0_version: C('firmware', 'firmware', 'omcid'),
	image1_version: C('firmware', 'firmware', 'omcid'),
	image_name: C('maint', 'maint', 'U-Boot load_kernel / update_image0 / update_image1'),
	update_image0: C('maint', 'maint', 'U-Boot (by hand)'),
	update_image1: C('maint', 'maint', 'U-Boot (by hand)'),
	update_openwrt: C('maint', 'maint', 'U-Boot (by hand)'),
	update_uboot: C('maint', 'maint', 'U-Boot (by hand)'),
	load_kernel: C('maint', 'maint', 'U-Boot (by hand)'),
	load_uboot: C('maint', 'maint', 'U-Boot (by hand)'),
	save_uboot: C('maint', 'maint', 'U-Boot (by hand)'),
	reset_uboot_env: C('maint', 'maint', 'U-Boot (by hand)'),
	net_nfs: C('maint', 'maint', 'U-Boot (by hand)'),
	nfsargs: C('maint', 'maint', 'U-Boot net_nfs'),
	nfsoptions: C('maint', 'maint', 'U-Boot nfsargs'),
	ver: C('info', 'info', 'U-Boot'),
	fileaddr: C('info', 'info', 'U-Boot'),
	filesize: C('info', 'info', 'U-Boot'),
	ethact: C('info', 'info', 'U-Boot'),
	ethprime: C('info', 'info', 'U-Boot'),
	stdin: C('info', 'info', 'U-Boot'),
	stdout: C('info', 'info', 'U-Boot'),
	stderr: C('info', 'info', 'U-Boot'),
	env_offs: C('info', 'info', 'U-Boot'),
	env_offs_redund: C('info', 'info', 'U-Boot'),
	magic_addr: C('info', 'info', 'U-Boot select_image'),
	magic_val: C('info', 'info', 'U-Boot select_image'),
	act_img_addr: C('info', 'info', 'U-Boot select_image'),
	gphy0_phyaddr: C('info', 'info', 'U-Boot'),
	gphy1_phyaddr: C('info', 'info', 'U-Boot'),
	nSerial: C('elsewhere', 'secret', 'config_onu boot (/etc/init.d/gpon) / omcid (ONU Configuration)'),
	nPassword: C('elsewhere', 'secret', 'config_onu boot (/etc/init.d/gpon) / omcid (ONU Configuration)'),
	gSerial: C('elsewhere', 'secret', 'nothing on this image (in the vendor firmware: /lib/falcon.sh falcon_vendor_get, never called)'),
	ethaddr: C('elsewhere', 'secret', 'U-Boot addmisc · the host MAC (ONU Configuration)'),
	goi_config: C('elsewhere', 'secret', 'optic calibration (Optical Calibration)'),
	goi_calibrated: C('elsewhere', 'secret', 'optic calibration (Optical Calibration)'),
	sfp_a0_low_128: C('elsewhere', 'secret', 'sfp_i2c (the emulated EEPROM)'),
	sfp_a2_info: C('elsewhere', 'secret', 'sfp_i2c (the emulated EEPROM)'),
	sfp_snapshot: C('elsewhere', 'secret', 'the EEPROM monitor; read by mod_sfp_i2c before the boot\'s load'),
	omci_loid: C('elsewhere', 'secret', 'config_onu / sfp_i2c (ONU Configuration)'),
	omci_lpwd: C('elsewhere', 'secret', 'config_onu / sfp_i2c (ONU Configuration)'),
	'serial#': C('elsewhere', 'secret', 'U-Boot'),
	ssh_username: C('elsewhere', 'secret', 'nothing on this image (in the vendor firmware: /etc/init.d/dbc.sh)'),
	ssh_password: C('elsewhere', 'secret', 'nothing on this image (in the vendor firmware: /etc/init.d/dbc.sh)'),
	ssh_public_key: C('elsewhere', 'secret', 'nothing on this image (in the vendor firmware: /etc/init.d/dbc.sh)')
};

return baseclass.extend({
	CATALOGUE: CATALOGUE,
	UB: UB,
	utf8len: utf8len,
	parse: parse,
	compose: compose,
	applyDiff: applyDiff,
	expand: expand,
	validate: validate,
	findingKey: findingKey,
	bootSlot: bootSlot,
	fitSize: fitSize,
	parseHex: parseHex,
	optionOn: optionOn,
	setOption: setOption,
	extras: extras,
	extraError: extraError
});
