// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require rpc';
'require tools.gpon as gpon';
'require tools.gpon_uboot as ub';
'require tools.pp_theme as ppt';


const callState = rpc.declare({ object: 'luci.gpon', method: 'uboot_state' });
const callValue = rpc.declare({ object: 'luci.gpon', method: 'uboot_value', params: [ 'name' ] });
const callApply = rpc.declare({ object: 'luci.gpon', method: 'uboot_apply', params: [ 'changes', 'base', 'confirm' ], nobatch: true });
const callUndo = rpc.declare({ object: 'luci.gpon', method: 'uboot_undo', params: [ 'confirm' ], nobatch: true });

const CONFIRM_WORD = 'UBOOT';
const LEVEL_ORDER = { error: 0, danger: 1, caution: 2, info: 3 };

function mib(n) {
	return (n / 1048576).toFixed(2) + ' MiB';
}

function hex(n) {
	return '0x' + (+n).toString(16).toUpperCase();
}

function levelWord(l) {
	switch (l) {
	case 'error': return _('Error');
	case 'danger': return _('Danger');
	case 'caution': return _('Caution');
	}
	return _('Information');
}

/* a risk chip in the house style (gpon.riskBadge's look; its texts are about the provider, these are about booting) */
function riskChip(level) {
	const st = (level === 'danger' || level === 'error') ? 'err' : (level === 'caution' ? 'warn' : (level === 'info' ? 'info' : 'ok'));
	const ic = (st === 'ok') ? 'shield' : (st === 'info' ? 'info' : 'alert');
	const text = (level === 'safe') ? _('Safe') : levelWord(level);
	return gpon.chip(st, ic, text);
}

function slotName(s) {
	return _('Image %d').format(s);
}

/* the finding's title and meaning, from its code (tools/gpon_uboot.js validate) */
/* the one text for a U-Boot variable this firmware no longer reads (finding unused_variable, the firmware rows) */
function UNUSED_TEXT() {
	return _('No longer used by this firmware: set the option on the ONU Configuration page, then remove it here.');
}

function findingText(f, ctx) {
	const a = f.arg, s = (a !== '' && !isNaN(+a)) ? +a : null;
	switch (f.code) {
	case 'valid_format': return [ _('Image %d: "valid" must be 0 or 1').format(s), _('U-Boot\'s image selection does not accept this value.') ];
	case 'valid_none': return [ _('No image is marked valid'), _('U-Boot then starts its web recovery instead of the firmware.') ];
	case 'valid_bad': return [ _('Image %d does not hold a bootable firmware').format(s), _('Marking it valid lets U-Boot try to boot it: %s.').format(ctx.reason(s)) ];
	case 'valid_bad_now': return [ _('Image %d is marked valid but is not bootable').format(s), _('U-Boot boots it only when it is chosen to boot next or the other image is not valid: %s.').format(ctx.reason(s)) ];
	case 'slot_unknown': return [ _('Image %d could not be checked').format(s), _('Its partition was not found, so this page cannot tell whether it boots.') ];
	case 'committed_format': return [ _('"Boots next" must be image 0 or image 1'), _('U-Boot\'s image selection does not accept this value.') ];
	case 'committed_invalid': return [ _('The image chosen to boot next is not marked valid'), _('U-Boot would boot the other image instead, without saying so.') ];
	case 'committed_bad': return [ _('Image %d, chosen to boot next, is not bootable').format(s), _('The module would not start its firmware: %s.').format(ctx.reason(s)) ];
	case 'committed_stock': return [ _('The stock firmware boots next'), _('The settings of this firmware, this web interface included, are not there.') ];
	case 'mks_format': return [ _('The kernel read size is not a hex number'), _('Write 1 to 8 hex digits, with or without a lowercase 0x, for example 300000.') ];
	case 'mks_small': return [ _('The kernel read size truncates the kernel of image %d').format(s), _('U-Boot reads %s but that kernel is %s: the image would not boot.').format(ctx.mksText(), ctx.kernelText(s)) ];
	case 'mks_big': return [ _('The kernel read size is larger than image %d').format(s), _('U-Boot would read past the end of the partition.') ];
	case 'mks_vpe1': return [ _('The kernel read runs into the EEPROM firmware\'s memory'), _('ram_addr plus the read size must stay below 0x83F00000.') ];
	case 'mks_slow': return [ _('The kernel read size is much larger than the kernel'), _('U-Boot reads all of it at every boot, which costs time.') ];
	case 'bootdelay_format': return [ _('The autoboot delay is not a whole number'), _('Use a number of seconds from 1 to 10.') ];
	case 'bootdelay_negative': return [ _('A negative autoboot delay stops automatic starting'), _('The module would wait at the U-Boot prompt forever.') ];
	case 'bootdelay_zero': return [ _('No time to stop autoboot'), _('With 0 the serial console cannot interrupt U-Boot, the only recovery path.') ];
	case 'bootdelay_long': return [ _('Every boot waits %s seconds').format(ctx.bootdelay()), _('U-Boot waits this long for a key before it starts the firmware.') ];
	case 'baud_value': return [ _('This serial speed is not one U-Boot offers'), _('Choose 9600, 19200, 38400, 57600 or 115200.') ];
	case 'baud_change': return [ _('The serial console speed changes'), _('The serial adapter must use the new speed from the next boot.') ];
	case 'console_baud': return [ _('The kernel console speed differs from U-Boot\'s'), _('console= must use the same speed as the U-Boot serial speed.') ];
	case 'script_template': return [ _('%s is not in a format this page writes').format(a), _('U-Boot executes these variables, so this page accepts only predefined formats.') ];
	case 'custom_script': return [ _('%s was changed by hand').format(a), _('It is shown read-only and never rewritten here.') ];
	case 'stock_script': return [ _('%s is the board\'s own setting').format(a), _('It is shown read-only and never rewritten here.') ];
	case 'sf_fallback': return [ _('Image %d\'s stock-speed retry would fail').format(s), _('If the fast kernel read fails, the boot script retries at stock speed. However, kernel%d_from_sf_std differs from the stock read command.').format(s) ];
	case 'sf_fallback_now': return [ _('Image %d\'s stock-speed retry is broken').format(s), _('kernel%d_from_sf_std is missing or has changed. If the fast kernel read fails, the module will stop in U-Boot without retrying.').format(s) ];
	case 'token_dup': return [ _('"%s" appears twice on the kernel command line').format(a), _('One of them would be ignored or would contradict the other.') ];
	case 'mem_value': return [ _('The memory size is not the one the EEPROM firmware needs'), _('mem=63M initially reserves the top megabyte for the SFP EEPROM engine.') ];
	case 'vpe1_removed': return [ _('The SFP EEPROM firmware memory is not reserved'), _('Without it the EEPROM emulation cannot run: the host cannot read the module.') ];
	case 'no_gpei': return [ _('The bench diagnostic no_gpei is on'), _('The GPON datapath is not started: no internet through this module.') ];
	case 'line_long': return [ _('The boot line of image %d is longer than any known to work').format(s), _('%d bytes; the longest this U-Boot is known to have built is %d.').format(ctx.lineLen(s), ub.UB.KNOWN_GOOD_LEN) ];
	case 'console_off': return [ _('The serial console is on, but the kernel does not use it'), _('The serial console is enabled in ONU Configuration. Enable the console option here to see kernel messages.') ];
	case 'console_unused': return [ _('The kernel writes to a serial console that is off'), _('The serial console pins are disabled in ONU Configuration. Kernel messages cannot appear on those pins.') ];
	case 'no_recovery': return [ _('No way to recover from serial'), _('No autoboot delay and no kernel console: a mistake could then only be fixed by re-flashing.') ];
	case 'unused_variable': return [ _('%s is no longer used by this firmware').format(a), UNUSED_TEXT() ];
	case 'emergency_stop': return [ _('The PLOAM emergency-stop variable is set'), _('With the value 1 and no stop recorded on the module, the next boot keeps the ONU in state O7, off the PON. Remove it unless it was set on purpose.') ];
	case 'copies_differ': return [ _('The two environment copies differ'), _('Normal after a change: the older copy keeps the previous values.') ];
	}
	return [ f.code + (a ? ':' + a : ''), '' ];
}

function changeInfo(k) {
	switch (k) {
	case 'bootdelay': return [ 'caution', _('How long U-Boot waits for a key before it starts the firmware.') ];
	case 'baudrate': return [ 'caution', _('The serial speed of U-Boot, and of the kernel console that follows it.') ];
	case 'committed_image': return [ 'caution', _('Which image starts at the next boot.') ];
	case 'image0_is_valid':
	case 'image1_is_valid': return [ 'caution', _('Whether U-Boot may boot this image.') ];
	case 'max_kernel_size': return [ 'caution', _('How much of the flash U-Boot reads for the kernel.') ];
	case 'flashargs':
	case 'addmisc': return [ 'caution', _('What the kernel is told when it starts.') ];
	case 'boot_image0':
	case 'boot_image1': return [ 'safe', _('Whether the kernel gets the LCT address.') ];
	case 'mib_file':
	case 'omci_iop_mask': return [ 'safe', _('Nothing reads it: removing it changes nothing.') ];
	case 'ploam_emergency_stop_state': return [ 'caution', _('The ONU may join the PON again.') ];
	}
	return [ 'caution', '' ];
}

/* LCS of two token lists: [ { t, o, st: keep|new|gone } ] (the boot line's slide-in / strike-out) */
function lineDiff(prev, cur) {
	const k = function(x) { return x.o + '\u0001' + x.t; };
	const n = prev.length, m = cur.length, L = [];
	for (let i = 0; i <= n; i++) { L.push(new Array(m + 1).fill(0)); }
	for (let i = n - 1; i >= 0; i--)
		for (let j = m - 1; j >= 0; j--)
			L[i][j] = (k(prev[i]) === k(cur[j])) ? L[i + 1][j + 1] + 1 : Math.max(L[i + 1][j], L[i][j + 1]);
	const out = [];
	let i = 0, j = 0;
	while (i < n || j < m) {
		if (i < n && j < m && k(prev[i]) === k(cur[j])) { out.push(Object.assign({ st: 'keep' }, cur[j])); i++; j++; }
		else if (j < m && (i >= n || L[i][j + 1] >= L[i + 1][j])) { out.push(Object.assign({ st: 'new' }, cur[j])); j++; }
		else { out.push(Object.assign({ st: 'gone' }, prev[i])); i++; }
	}
	return out;
}

function originClass(o) {
	if (o === 'kernel') return 'k';
	if (o === 'flashargs') return 'f';
	if (o === 'addip') return 'i';
	if (/^addmtdparts/.test(o)) return 'm';
	if (o === 'addmisc') return 'x';
	return 'e';
}

/* preboot "gpio input 105;gpio set 3;gpio clear 423" -> [ [ pin, action ] ] ; null when it is something else */
function decodePreboot(v) {
	if (typeof v !== 'string' || v === '') return [];
	const rows = [];
	const parts = v.split(';');
	for (let i = 0; i < parts.length; i++) {
		const m = /^\s*gpio (input|set|clear) ([0-9]+)\s*$/.exec(parts[i]);
		if (!m) return null;
		rows.push([ m[2], m[1] ]);
	}
	return rows;
}

/* a details box that remembers whether the user opened it across re-renders */
function details(summary, content, self, key) {
	return gpon.details(summary, content, { open: !!(self.open && self.open[key]), key: key, onToggle: function(k, o) { self.open[k] = o; } });
}

function injectStyle() {
	gpon.injectAssistStyle();
	ppt.css('uboot', [
		'.gub-page { max-width:1240px; margin:0 auto }',
		/* bootstrap greys every <li> (li { color:var(--text-color-medium) }, 3.95:1): our lists are body text. Inside THIS page's
		   root: a rule made of the theme's own names alone is one footstrap fences and re-hosts (see pp_theme.js adapt()) */
		'#view .gub-page :is(ul, ol):not(.cbi-tabmenu):not(.cbi-dropdown *):not(.dropdown-menu) > li { color:inherit }',
		'.gub-sr { position:absolute; width:1px; height:1px; margin:-1px; padding:0; overflow:hidden; clip:rect(0 0 0 0); white-space:nowrap; border:0 }',
		'.gub-grid { display:grid; grid-template-columns:minmax(0, 1fr) minmax(280px, 340px); grid-template-areas:"hero hero" "health health" "line side" "main side"; gap:0 1.6em }',
		'.gub-hero { grid-area:hero } .gub-health { grid-area:health } .gub-linesec { grid-area:line } .gub-main { grid-area:main; min-width:0 }',
		'.gub-side { grid-area:side; align-self:start; position:sticky; top:1em; max-height:calc(100vh - 2em); overflow:auto; padding-bottom:.5em }',
		'@media (max-width: 900px) { .gub-grid { grid-template-columns:minmax(0, 1fr); grid-template-areas:"hero" "health" "line" "side" "main" } .gub-side { position:static; max-height:none } }',
		'.gub-sec { margin:0 0 1.8em } .gub-sec > h3 { margin:0 0 .6em; font-size:1.2em; display:flex; align-items:center; gap:.5em; flex-wrap:wrap }',
		'.gub-sec > h3 .gpa-icon { opacity:.75 }',
		'.gub-note { color:var(--pp-muted-fg, #666); font-size:92%; margin:.3em 0 .6em; line-height:1.45 }',
		'.gub-locked .gub-edit { opacity:.55 }',
		/* the boot line: a terminal bar of chips */
		'.gub-term { background:#11161c; color:#e6edf3; border-radius:12px; padding:.9em 1em .8em; font-family:monospace; font-size:13px; ' +
			'line-height:1.25; border:1px solid #2a323c; box-shadow:inset 0 1px 0 rgba(255,255,255,.04) }',
		'.gub-term-head { display:flex; flex-wrap:wrap; align-items:center; gap:.5em; margin-bottom:.6em; font-family:inherit; color:#9aa7b4 }',
		'.gub-term-head .gub-prompt { color:#7ee787 }',
		'.gub-seg { display:inline-flex; border:1px solid #3a4550; border-radius:8px; overflow:hidden }',
		'.gub-seg button { background:transparent !important; color:#c9d4df !important; border:0 !important; padding:.2em .7em !important; ' +
			'font:inherit; cursor:pointer; min-height:0; height:auto !important; line-height:1.4; box-shadow:none !important }',
		'.gub-seg button[aria-pressed="true"] { background:#1760d0 !important; color:#fff !important }',	/* 5.8:1 (#2f81f7 was 3.75) */
		'.gub-chips { display:flex; flex-wrap:wrap; gap:.35em; align-items:center }',
		'.gub-chip { display:inline-block; padding:.22em .5em; border-radius:6px; border:1px solid transparent; overflow-wrap:anywhere; max-width:100%; ' +
			'transition:background .3s, opacity .3s }',
		'.gub-chip.o-f { background:rgba(47,129,247,.18); border-color:rgba(47,129,247,.55) }',
		'.gub-chip.o-i { background:rgba(63,185,80,.16); border-color:rgba(63,185,80,.55) }',
		'.gub-chip.o-m { background:rgba(163,113,247,.18); border-color:rgba(163,113,247,.55) }',
		'.gub-chip.o-x { background:rgba(219,109,40,.18); border-color:rgba(219,109,40,.6) }',
		'.gub-chip.o-e { background:rgba(139,148,158,.16); border-color:rgba(139,148,158,.5) }',
		'.gub-chip.o-k { background:transparent; border:1px dashed rgba(139,148,158,.7); color:#9aa7b4 }',
		'.gub-div { width:1px; align-self:stretch; background:#3a4550; margin:0 .3em }',
		'.gub-chip.new { animation:gub-in .4s ease-out }',
		'.gub-chip.gone { text-decoration:line-through; opacity:.35; animation:gub-out .4s ease-in forwards }',
		'@keyframes gub-in { from { transform:translateY(-6px); background:rgba(255,214,10,.55) } to { transform:none } }',
		'@keyframes gub-out { from { opacity:1 } to { opacity:0 } }',
		'@media (prefers-reduced-motion: reduce) { .gub-chip.new, .gub-chip.gone { animation:none } .gub-chip { transition:none } }',
		'.gub-legend { display:flex; flex-wrap:wrap; gap:.4em .9em; margin:.7em 0 0; font-size:12px; color:#9aa7b4 }',
		'.gub-legend span { display:inline-flex; align-items:center; gap:.35em } .gub-legend i { display:inline-block; width:.9em; height:.9em; border-radius:3px }',
		'.gub-len { margin-top:.6em; font-size:12px; color:#9aa7b4 } .gub-len.warn { color:#f0b429 }',
		/* rows */
		'.gub-rows { display:flex; flex-direction:column; gap:0 }',
		'.gub-row { display:grid; grid-template-columns:minmax(0, 1fr) auto; gap:.3em 1em; padding:.75em 0; align-items:start; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		'.gub-row:last-child { border-bottom:0 }',
		'.gub-row-main { min-width:0 } .gub-row-desc { margin:.25em 0 0; opacity:.82; font-size:92%; line-height:1.45 }',
		'.gub-row-side { display:flex; align-items:center; gap:.4em; flex-wrap:wrap; justify-content:flex-end }',
		'.gub-code { font-family:monospace; font-size:12px; overflow-wrap:anywhere; opacity:.85 }',
		/* inside a row's description (already.82) the two opacities compound below WCAG — the value shown since optRow stopped
		   printing a node list as "[object HTMLSpanElement]" */
		'.gub-row-desc .gub-code { opacity:1 }',
		'.gub-kv { width:100%; border-collapse:collapse; margin:.3em 0 .8em } .gub-kv td { padding:.35em .6em .35em 0; vertical-align:top; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)); overflow-wrap:anywhere } ' +
			'.gub-kv td:first-child { width:32%; font-weight:600; font-family:monospace; font-size:12px }',
		'.gub-field { display:flex; flex-wrap:wrap; align-items:center; gap:.5em; margin:.4em 0 }',
		'.gub-field input[type=text], .gub-field input[type=number], .gub-field select { max-width:14em }',
		'.gub-prefix { font-family:monospace; color:var(--pp-muted-fg, #666) }',
		'.gub-verdict { list-style:none; padding:0; margin:.5em 0 } .gub-verdict li { display:flex; gap:.45em; align-items:flex-start; margin:.3em 0; line-height:1.4 }',
		'.gub-verdict .ok { color:var(--pp-ok-fg, #2e7d32) } .gub-verdict .err { color:var(--pp-err-fg, #c62828) }',
		'.gub-toks { display:flex; flex-wrap:wrap; gap:.4em; margin:.4em 0 }',
		'.gub-tok { display:inline-flex; align-items:center; gap:.3em; font-family:monospace; font-size:12px; padding:.15em .25em .15em .6em; border-radius:6px; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.4)) }',
		'.gub-tok button { min-height:0 !important; height:auto !important; padding:0 .45em !important; line-height:1.4 }',
		'.gub-err { color:var(--pp-err-fg, #c62828); font-size:90%; margin:.2em 0 }',
		/* the side panel */
		'.gub-side h3 { margin:0 0 .6em; font-size:1.15em; display:flex; align-items:center; gap:.5em }',
		'.gub-side .gpa-card { padding:.8em .9em .8em 1.2em } .gub-side .gpa-card-title { font-size:1em }',
		'.gub-actions { display:flex; flex-wrap:wrap; gap:.5em; margin:1em 0 .5em; align-items:center }',
		'.gub-count { font-size:90%; color:var(--pp-muted-fg, #666) }',
		'.gub-chg { list-style:none; padding:0; margin:.4em 0 1em } .gub-chg li { padding:.5em 0; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		'.gub-chg .gub-code { display:block; margin-top:.2em } .gub-chg .gub-note { margin:.2em 0 0 }',
		'.gub-chg-head { display:flex; flex-wrap:wrap; align-items:center; gap:.5em }',
		'.gub-typed { display:flex; flex-wrap:wrap; gap:.5em; align-items:center; margin:.8em 0 }'
	]);
}

return view.extend({
	load: function() {
		return L.resolveDefault(callState(), { ok: false, error: 'rpc' });
	},

	/* ---------------------------------------------------------------- the model */
	setState: function(st) {
		this.st = st || {};
		const env = Object.assign({}, this.st.env || {});
		/* the credential variables come with their values (only ethaddr reaches the boot line); a same-length placeholder
		   only if an older backend sent the length alone */
		const sec = this.st.secrets || {};
		if (sec.ethaddr && sec.ethaddr.present)
			env.ethaddr = (sec.ethaddr.value != null) ? sec.ethaddr.value
				: (sec.ethaddr.length === 17) ? 'xx:xx:xx:xx:xx:xx' : 'x'.repeat(sec.ethaddr.length);
		this.env = env;
		const h = this.st.health || {};
		this.facts = {
			slots: (h.slots || []).map(function(s) { return { present: !!s.present, ok: !!s.ok, size: s.size || 0, kernel: s.kernel || 0, kind: s.kind || null,
				reason: s.reason || '' }; }),
			identical: (h.readable && h.redundant) ? !!h.identical : null,
			console: (h.console === true || h.console === false) ? h.console : null,   /* the board's console rule (config_onu) */
			stock_scripts: Array.isArray(h.stock_scripts) ? h.stock_scripts : []      /* the board's own script values (config_onu) */
		};
		this.resetDraft();
	},

	resetDraft: function() {
		const p = ub.parse(this.env);
		this.p0 = p;
		this.draft = {
			flashargs: p.flash.ok ? p.flash.tokens.slice() : undefined,
			addmisc: p.misc.ok ? p.misc.tokens.slice() : undefined,
			addip0: p.addip[0] >= 0 ? !!p.addip[0] : undefined,
			addip1: p.addip[1] >= 0 ? !!p.addip[1] : undefined,
			set: {},
			'delete': []
		};
		this.prevLine = null;
	},

	derive: function() {
		this.diff = ub.compose(this.env, this.draft);
		this.nenv = ub.applyDiff(this.env, this.diff);
		this.findings = ub.validate(this.env, this.nenv, this.facts).sort(function(a, b) {
			return (LEVEL_ORDER[a.level] - LEVEL_ORDER[b.level]) || (a.code < b.code ? -1 : 1);
		});
		this.base = ub.validate(this.env, this.env, this.facts).map(ub.findingKey);
		const bs = ub.bootSlot(this.nenv);
		if (this.preview == null || this.previewAuto) {
			this.preview = (bs == null) ? 0 : bs;
			this.previewAuto = true;
		}
	},

	editable: function() {
		return this.unlocked && this.st.ok;
	},

	ctx: function() {
		const self = this;
		return {
			reason: function(s) { return gpon.slotReasonText((self.facts.slots[s] || {}).reason); },
			mksText: function() { const v = ub.parseHex(self.nenv.max_kernel_size); return v == null ? '?' : mib(v); },
			kernelText: function(s) { const f = self.facts.slots[s] || {}; return mib(f.kernel || 0); },
			bootdelay: function() { return String(self.nenv.bootdelay); },
			lineLen: function(s) { return ub.utf8len(ub.expand(self.nenv, s).text); }
		};
	},

	change: function() {
		this.derive();
		this.refresh();
	},

	/* ---------------------------------------------------------------- sections */
	renderHero: function() {
		const self = this;
		const sw = gpon.switchCtl(this.unlocked, _('Unlock editing for this visit'), function(on) {
			self.unlocked = on;
			self.renderAll();
		}, { disabled: !this.st.ok });
		const kids = [ gpon.hero({
			state: 'err', icon: 'shield',
			title: _('Boot loader settings — expert area'),
			text: _('U-Boot starts the firmware when the module powers up. An incorrect value can prevent startup. Recovery would then require the serial console (the U-Boot prompt).'),
			actions: [ sw ]
		}) ];
		if (this.st.ram_boot)
			kids.push(gpon.notice('info', E('p', {}, [ _('This firmware runs from RAM: the changes apply to the next boot from flash.') ])));
		return E('div', { 'class': 'gub-hero' }, kids);
	},

	renderHealth: function() {
		const h = this.st.health || {};
		let kind, text;
		if (!this.st.ok) {
			kind = 'err';
			text = _('The U-Boot environment cannot be read (%s). This page is read-only.').format(h.error != null ? String(h.error) : _('unknown error'));
		}
		else {
			const c = h.copies || [], act = c.findIndex(function(x) { return x.active; });
			const good = c.filter(function(x) { return x.crc_ok; }).length;
			if (!h.redundant) { kind = 'ok'; text = _('The environment has one copy, and it is valid.'); }
			else if (good === 2 && h.identical) { kind = 'ok'; text = _('Both copies of the environment are valid and identical.'); }
			else if (good === 2) { kind = 'info'; text = _('Both copies of the environment are valid; they differ, which is normal after a change. U-Boot uses copy %d.').format(act); }
			else { kind = 'warn'; text = _('Only environment copy %d is valid. Repair the environment on GPON › Flash (select env). Otherwise, the next change rewrites the other copy.').format(act); }
			text += ' ' + _('%d of %d bytes used.').format(h.used || 0, h.total || 0);
		}
		return E('div', { 'class': 'gub-health' }, [ gpon.notice(kind, E('p', {}, [ text ]), { title: _('Environment health') }) ]);
	},

	renderLine: function() {
		const self = this;
		const box = E('div', {});
		const seg = E('div', { 'class': 'gub-seg', 'role': 'group', 'aria-label': _('Preview the image') }, [ 0, 1 ].map(function(s) {
			return E('button', { 'type': 'button', 'aria-pressed': self.preview === s ? 'true' : 'false', 'click': function() {
				self.preview = s;
				self.previewAuto = false;
				self.prevLine = null;
				self.refresh();
			} }, [ 'image' + s ]);
		}));
		const e = ub.expand(this.nenv, this.preview);
		const cur = e.ok ? e.tokens.map(function(x) { return { t: x.t, o: x.o.indexOf('env:') === 0 ? 'env' : x.o }; }) : [];
		const kern = String(this.st.kernel_append || 'rootfstype=erofs mem=63M mem=1008K@0x3f04000').split(' ').filter(function(x) { return x; })
			.map(function(t) { return { t: t, o: 'kernel' }; });
		const seq = this.prevLine ? lineDiff(this.prevLine, cur) : cur.map(function(x) { return Object.assign({ st: 'keep' }, x); });
		this.prevLine = cur;
		const chips = E('div', { 'class': 'gub-chips', 'aria-live': 'polite' });
		seq.forEach(function(x) {
			chips.appendChild(E('span', { 'class': 'gub-chip o-' + originClass(x.o) + (x.st !== 'keep' ? ' ' + x.st : ''),
				'title': x.o === 'env' ? _('from a variable') : x.o, 'aria-hidden': x.st === 'gone' ? 'true' : null }, [ x.t ]));
		});
		chips.appendChild(E('span', { 'class': 'gub-div', 'aria-hidden': 'true' }));
		kern.forEach(function(x) {
			chips.appendChild(E('span', { 'class': 'gub-chip o-k', 'title': _('added by the kernel') }, [ x.t ]));
		});
		window.setTimeout(function() { chips.querySelectorAll('.gub-chip.gone').forEach(function(c) { c.remove(); }); }, 450);
		const len = e.ok ? ub.utf8len(e.text) : 0, over = !e.ok || len > ub.UB.KNOWN_GOOD_LEN;
		const bs = ub.bootSlot(this.nenv);
		box.appendChild(E('div', { 'class': 'gub-term' }, [
			E('div', { 'class': 'gub-term-head' }, [
				E('span', { 'class': 'gub-prompt' }, [ 'FALCON => ' ]), E('span', {}, [ 'bootargs' ]), ' ', seg,
				E('span', {}, [ (bs === this.preview) ? _('this image boots next') : _('preview of the other image') ])
			]),
			e.ok ? chips : E('div', {}, [ _('U-Boot\'s scripts for this image could not be followed.') ]),
			E('div', { 'class': 'gub-legend' }, [
				[ 'f', 'flashargs' ], [ 'i', 'addip' ], [ 'm', 'addmtdparts' ], [ 'x', 'addmisc' ], [ 'k', _('added by the kernel') ]
			].map(function(l) { return E('span', {}, [ E('i', { 'class': 'gub-chip o-' + l[0], 'style': 'padding:0' }), l[1] ]); })),
			E('div', { 'class': 'gub-len' + (over ? ' warn' : '') }, [
				_('%d bytes built by U-Boot; the longest it is known to have built is %d.').format(len, ub.UB.KNOWN_GOOD_LEN)
			])
		]));
		box.appendChild(this.renderSteps());
		return box;
	},

	renderSteps: function() {
		const self = this, s = this.preview, n = this.nenv, ch = this.diff;
		const errs = {};
		this.findings.forEach(function(f) { if (f.level === 'error') errs[f.code] = true; });
		const touched = function(names) { return names.some(function(x) { return Object.prototype.hasOwnProperty.call(ch, x); }); };
		const st = function(names, bad) { return bad ? 'err' : (touched(names) ? 'warn' : 'ok'); };
		const addip = (s === 0 ? this.draft.addip0 : this.draft.addip1);
		const stations = [
			{ id: 'sel', label: 'select_image', icon: 'sliders', state: st([ 'committed_image', 'image0_is_valid', 'image1_is_valid' ], errs.committed_invalid || errs.valid_none),
			  caption: (ub.bootSlot(n) == null) ? _('no valid image') : _('boots image %d').format(ub.bootSlot(n)),
			  panel: [ E('p', {}, [ _('Picks the image: the one chosen to boot next, unless it is marked not valid.') ]) ] },
			{ id: 'boot', label: 'boot_image' + s, icon: 'code', state: st([ 'boot_image' + s ]), caption: _('the boot steps'),
			  panel: [ E('div', { 'class': 'gub-code' }, [ n['boot_image' + s] || '' ]) ] },
			{ id: 'read', label: 'kernel' + s + '_from_sf', icon: 'download', state: st([ 'max_kernel_size' ], errs.mks_small || errs.mks_big || errs.mks_format),
			  caption: _('reads %s').format(this.ctx().mksText()),
			  panel: [ E('p', {}, [ _('Reads max_kernel_size bytes of flash at %s into RAM.').format(n['kernel' + s + '_offs'] || '?') ]), E('div', { 'class': 'gub-code' }, [ n['kernel' + s + '_from_sf'] || '' ]) ] },
			{ id: 'fa', label: 'flashargs', icon: 'code', state: st([ 'flashargs' ]), caption: _('starts the boot line'),
			  panel: [ E('div', { 'class': 'gub-code' }, [ n.flashargs || '' ]) ] }
		];
		if (addip)
			stations.push({ id: 'ip', label: 'addip', icon: 'globe', state: st([ 'boot_image' + s ]), caption: _('the LCT address'),
				panel: [ E('div', { 'class': 'gub-code' }, [ n.addip || '' ]) ] });
		stations.push(
			{ id: 'mtd', label: 'addmtdparts' + s, icon: 'stick', state: 'ok', caption: _('the flash map'),
			  panel: [ E('div', { 'class': 'gub-code' }, [ n['addmtdparts' + s] || '' ]) ] },
			{ id: 'misc', label: 'addmisc', icon: 'code', state: st([ 'addmisc' ]), caption: _('MAC, board, memory'),
			  panel: [ E('div', { 'class': 'gub-code' }, [ n.addmisc || '' ]) ] },
			{ id: 'bootm', label: 'bootm', icon: 'light', state: 'ok', caption: _('starts the kernel'),
			  panel: [ E('p', {}, [ _('Starts the kernel it read, with this line.') ]) ] });
		const sel = stations.some(function(x) { return x.id === self.stepSel; }) ? self.stepSel : null;
		return gpon.details(_('What U-Boot runs'), [ gpon.stepper(stations, { label: _('What U-Boot runs'), selected: sel,
			onSelect: function(id) { self.stepSel = id; } }).node ],
			{ open: !!this.open.steps, key: 'steps', onToggle: function(k, o) { self.open[k] = o; } });
	},

	renderKernel: function() {
		const self = this, ed = this.editable();
		const inp = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'value': this.nenv.max_kernel_size || '', 'spellcheck': 'false',
			'aria-label': 'max_kernel_size', 'disabled': ed ? null : 'disabled', 'input': function(ev) {
				self.draft.set.max_kernel_size = ev.target.value.trim();
				showPfx(self.draft.set.max_kernel_size);
				self.change();
			} });
		this.mksInput = inp;
		const pfx = E('span', { 'class': 'gub-prefix' }, [ '0x' ]);
		const showPfx = function(v) { pfx.style.display = /^0x/.test(v || '') ? 'none' : ''; };
		showPfx(this.nenv.max_kernel_size);
		const fit = E('button', { 'class': 'btn cbi-button-action gub-edit', 'disabled': ed ? null : 'disabled', 'click': function() {
			const v = ub.fitSize(self.nenv, self.facts);
			if (v == null) return;
			self.draft.set.max_kernel_size = v;
			inp.value = v;
			showPfx(v);
			self.change();
		} }, [ _('Fit both slots') ]);
		const rows = [ 'kernel0_offs', 'kernel1_offs', 'image0_addr', 'image1_addr', 'ram_addr' ].map(function(k) {
			return E('tr', {}, [ E('td', {}, [ k ]), E('td', {}, [ self.env[k] != null ? self.env[k] : _('not set') ]) ]);
		});
		return E('div', {}, [
			E('p', { 'class': 'gub-note' }, [ _('max_kernel_size is how much flash U-Boot reads before it starts the kernel (hex, such as 300000 or 0x300000). It must cover the kernel of every image marked valid.') ]),
			E('div', { 'class': 'gub-field gub-edit' }, [ pfx, inp, fit ]),
			this.verdictBox,
			details(_('Fixed by the flash layout'), [ E('p', { 'class': 'gub-note' }, [ _('These must match where the images are in the flash, so they are read-only.') ]),
				E('table', { 'class': 'gub-kv' }, rows) ], this, 'kfixed')
		]);
	},

	renderVerdict: function() {
		const self = this, mks = ub.parseHex(this.nenv.max_kernel_size);
		const items = [ 0, 1 ].map(function(s) {
			const f = self.facts.slots[s] || {};
			const valid = self.nenv['image' + s + '_is_valid'] === '1';
			let ok, text;
			if (!f.present || !f.ok || !f.kernel) { ok = null; text = _('%s: nothing bootable to read.').format(slotName(s)); }
			else if (mks == null) { ok = false; text = _('%s: the read size is not a hex number.').format(slotName(s)); }
			else if (mks < f.kernel) { ok = false; text = _('%s: the kernel is %s; reading %s truncates it — it would not boot.').format(slotName(s), mib(f.kernel), mib(mks)); }
			else { ok = true; text = _('%s: the kernel is %s; reading %s covers it.').format(slotName(s), mib(f.kernel), mib(mks)); }
			if (!valid && ok !== null) text += ' ' + _('(not marked valid)');
			return E('li', {}, [ E('span', { 'class': ok === true ? 'ok' : (ok === false ? 'err' : '') }, [ gpon.icon(ok === true ? 'check' : (ok === false ? 'cross' : 'info'), 18) ]), text ]);
		});
		return E('ul', { 'class': 'gub-verdict' }, items);
	},

	optRow: function(title, desc, risk, ctl, extra) {
		return E('div', { 'class': 'gub-row' }, [
			/* desc may be a node list: passed as is (wrapped once more, LuCI's E() printed "[object HTMLSpanElement], — ,…") */
			E('div', { 'class': 'gub-row-main' }, [ E('strong', {}, [ title ]), E('div', { 'class': 'gub-row-desc' }, Array.isArray(desc) ? desc : [ desc ]) ].concat(extra || [])),
			E('div', { 'class': 'gub-row-side' }, [ riskChip(risk), ctl ])
		]);
	},

	renderOptions: function() {
		const self = this, ed = this.editable(), d = this.draft;
		const flashOk = Array.isArray(d.flashargs), miscOk = Array.isArray(d.addmisc);
		const sw = function(key, label, needs) {
			const c = gpon.switchCtl(ub.optionOn(d, key), E('span', { 'class': 'gub-sr' }, [ label ]), function(on) {
				ub.setOption(d, key, on, self.nenv.baudrate || '115200');
				self.change();
				self.renderOptionsInto();
			}, { disabled: !ed || !needs });
			c.setAttribute('data-key', key);   /* the option's key, for the render probes */
			return c;
		};
		const rows = [];
		const cons = (d.flashargs || []).concat(d.addmisc || []).filter(function(t) { return (/^console=ttyLTQ0,[0-9]+$/).test(t); })[0];
		rows.push(this.optRow(_('Serial console'), cons ? _('The kernel prints its messages on the serial pins (%s).').format(cons) :
			_('The kernel prints its messages on the serial pins, at U-Boot\'s speed.'), 'safe', sw('console', _('Serial console'), flashOk)));
		[ 0, 1 ].forEach(function(s) {
			const has = d['addip' + s] != null;
			rows.push(self.optRow(_('Pass the LCT address to the kernel (image %d)').format(s),
				_('Adds ip=… with the LCT address (ONU Configuration) to the kernel command line of this image.'), 'safe',
				gpon.switchCtl(!!d['addip' + s], E('span', { 'class': 'gub-sr' }, [ _('Pass the LCT address to the kernel (image %d)').format(s) ]),
					function(on) { d['addip' + s] = on; self.change(); }, { disabled: !ed || !has })));
		});
		rows.push(this.optRow(_('Verbose kernel log'), _('ignore_loglevel: every kernel message reaches the console.'), 'safe', sw('loglevel', _('Verbose kernel log'), miscOk)));
		rows.push(this.optRow(_('SFP EEPROM firmware memory'), _('vpe1_load_addr, vpe1_mem and mem=63M reserve the memory where the SFP EEPROM engine runs. Without it the host cannot read the module.'),
			'danger', sw('vpe1', _('SFP EEPROM firmware memory'), miscOk)));
		rows.push(this.optRow(_('Boot timeline'), _('init_debug=2: the start-up scripts log how long each one takes.'), 'safe', sw('init_debug', _('Boot timeline'), flashOk)));
		rows.push(this.optRow(_('Skip the GPON datapath (bench diagnostic)'), _('no_gpei: the datapath is not started, so no internet goes through the module.'), 'danger', sw('no_gpei', _('Skip the GPON datapath (bench diagnostic)'), flashOk)));
		rows.push(this.optRow('rootfstype=squashfs,jffs2', _('Harmless for this firmware (its kernel adds rootfstype=erofs); the stock firmware needs it.'), 'safe', sw('rootfs', 'rootfstype=squashfs,jffs2', flashOk)));
		rows.push(this.optRow('maxvpes=1 maxtcs=1', _('Harmless: this firmware does not use them (both virtual processors run Linux), so they can be removed.'), 'safe', sw('kdup', 'maxvpes=1 maxtcs=1', flashOk)));
		const notes = [];
		const own = function(n) { return self.facts.stock_scripts.indexOf(n) >= 0; };   /* the board's own value, not a hand change */
		if (!flashOk) notes.push(gpon.notice('info', [ E('p', {}, [ own('flashargs') ? _('flashargs is the board\'s own setting, so its options are read-only here:')
			: _('flashargs was changed by hand, so its options are read-only here:') ]), E('div', { 'class': 'gub-code' }, [ this.env.flashargs || '' ]) ]));
		if (!miscOk) notes.push(gpon.notice('info', [ E('p', {}, [ own('addmisc') ? _('addmisc is the board\'s own setting, so its options are read-only here:')
			: _('addmisc was changed by hand, so its options are read-only here:') ]), E('div', { 'class': 'gub-code' }, [ this.env.addmisc || '' ]) ]));
		return E('div', {}, notes.concat([ E('div', { 'class': 'gub-rows' }, rows), this.renderExtras() ]));
	},

	renderOptionsInto: function() {
		if (this.optBox)
			ppt.content(this.optBox, this.renderOptions());
	},

	renderExtras: function() {
		const self = this, ed = this.editable(), d = this.draft;
		const list = ub.extras(d);
		const toks = E('div', { 'class': 'gub-toks' }, list.length ? list.map(function(x) {
			return E('span', { 'class': 'gub-tok' }, [ x.t, E('button', { 'class': 'btn cbi-button-remove', 'title': _('Remove'), 'aria-label': _('Remove %s').format(x.t),
				'disabled': ed ? null : 'disabled', 'click': function() {
					d[x.where] = d[x.where].filter(function(t) { return t !== x.t; });
					self.change();
					self.renderOptionsInto();
				} }, [ '×' ]) ]);
		}) : [ E('span', { 'class': 'gub-note' }, [ _('none') ]) ]);
		const err = E('div', { 'class': 'gub-err', 'role': 'alert' });
		const inp = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'placeholder': 'panic=10', 'spellcheck': 'false', 'aria-label': _('New argument'),
			'disabled': ed && Array.isArray(d.flashargs) ? null : 'disabled' });
		const add = function() {
			const t = inp.value.trim();
			const why = ub.extraError(d, t);
			if (why) {
				err.textContent = (why === 'charset') ? _('Use only letters, digits and _ . , : = / + - (no spaces).') :
					(why === 'managed') ? _('This one has its own switch above.') : _('An argument with this name is already on the line.');
				return;
			}
			d.flashargs = d.flashargs.concat([ t ]);
			self.change();
			self.renderOptionsInto();
		};
		inp.addEventListener('keydown', function(ev) { if (ev.key === 'Enter') { ev.preventDefault(); add(); } });
		return this.optRow(_('Extra kernel arguments'), _('One argument per entry, added to flashargs. Letters, digits and _ . , : = / + - only.'), 'caution',
			E('span', {}, []), [ toks, E('div', { 'class': 'gub-field gub-edit' }, [ inp, E('button', { 'class': 'btn cbi-button-add', 'disabled': inp.disabled ? 'disabled' : null,
				'click': add }, [ _('Add') ]) ]), err ]);
	},

	renderBehaviour: function() {
		const self = this, ed = this.editable();
		const bd = E('input', { 'type': 'number', 'class': 'cbi-input-text', 'min': '0', 'max': '10', 'value': this.nenv.bootdelay != null ? this.nenv.bootdelay : '',
			'aria-label': 'bootdelay', 'disabled': ed ? null : 'disabled', 'input': function(ev) {
				self.draft.set.bootdelay = ev.target.value.trim();
				self.change();
			} });
		const cur = this.nenv.baudrate;
		const opts = ub.UB.BAUDS.slice();
		if (cur && opts.indexOf(cur) < 0) opts.push(cur);
		const br = E('select', { 'class': 'cbi-input-select', 'aria-label': 'baudrate', 'disabled': ed ? null : 'disabled', 'change': function(ev) {
			self.draft.set.baudrate = ev.target.value;
			/* the kernel console follows the U-Boot speed (console_baud) */
			if (ub.optionOn(self.draft, 'console'))
				ub.setOption(self.draft, 'console', true, ev.target.value);
			self.change();
			self.renderOptionsInto();
		} }, opts.map(function(b) { return E('option', { 'value': b, 'selected': b === cur ? 'selected' : null }, [ b ]); }));
		const pre = decodePreboot(this.env.preboot);
		const word = { input: _('read as an input'), set: _('driven high'), clear: _('driven low') };
		return E('div', {}, [
			E('div', { 'class': 'gub-rows' }, [
				this.optRow(_('Autoboot delay (seconds)'), _('How long U-Boot waits for a key on the serial console before it starts the firmware. 0 leaves no way to stop it.'), 'caution', bd),
				this.optRow(_('Serial speed (baud)'), _('U-Boot\'s serial console speed. The kernel console option follows it.'), 'caution', br)
			]),
			details(_('Pins set before booting (preboot)'), [
				E('p', { 'class': 'gub-note' }, [ _('U-Boot sets these GPIO pins at every start. Read-only: a wrong pin can disturb the host.') ]),
				pre == null ? E('div', { 'class': 'gub-code' }, [ this.env.preboot ]) :
					(pre.length ? E('table', { 'class': 'gub-kv' }, pre.map(function(r) { return E('tr', {}, [ E('td', {}, [ 'GPIO ' + r[0] ]), E('td', {}, [ word[r[1]] ]) ]); }))
						: E('p', {}, [ _('none') ]))
			], this, 'preboot')
		]);
	},

	/* nothing is hidden from the unit's owner — the value itself; a long one (calibration, EEPROM images) folded */
	secretText: function(name) {
		const s = (this.st.secrets || {})[name];
		if (!(s && s.present))
			return _('not set');
		if (s.value == null)
			return _('%d characters').format(s.length);
		if (s.value.length <= 64)
			return E('span', { 'class': 'gub-code' }, [ s.value ]);
		return E('details', {}, [ E('summary', {}, [ _('%d characters').format(s.length) ]),
			E('div', { 'class': 'gub-code' }, [ s.value ]) ]);
	},

	renderElsewhere: function() {
		const self = this;
		/* a fresh link per row (one DOM node can sit in one row only) */
		const onu = function() { return E('a', { 'href': L.url('admin/gpon/config_onu') }, [ _('ONU Configuration') ]); };
		const goi = function() { return E('a', { 'href': L.url('admin/gpon/config_goi') }, [ _('Optical Calibration') ]); };
		const rows = [
			[ 'ipaddr', null, onu ], [ 'netmask', null, onu ], [ 'gatewayip', null, onu ], [ 'serverip', null, onu ],
			[ 'asc0', null, onu ], [ 'reboottry', null, onu ], [ 'rebootcause', null, onu ],
			[ 'nSerial', 's', onu ], [ 'nPassword', 's', onu ], [ 'gSerial', 's', onu ], [ 'ethaddr', 's', onu ], [ 'omci_loid', 's', onu ],
			[ 'omci_lpwd', 's', onu ], [ 'goi_config', 's', goi ], [ 'goi_calibrated', 's', goi ], [ 'sfp_a0_low_128', 's', onu ],
			[ 'sfp_a2_info', 's', onu ], [ 'sfp_snapshot', 's', null ], [ 'ssh_username', 's', null ], [ 'ssh_password', 's', null ], [ 'ssh_public_key', 's', null ], [ 'serial#', 's', null ]
		].filter(function(r) { return r[1] !== 's' || ((self.st.secrets || {})[r[0]] || {}).present || [ 'nSerial', 'nPassword', 'ethaddr', 'goi_config' ].indexOf(r[0]) >= 0; });
		return E('div', {}, [
			E('p', { 'class': 'gub-note' }, [ _('Other pages own these: change them there.') ]),
			E('table', { 'class': 'gub-kv' }, rows.map(function(r) {
				return E('tr', {}, [ E('td', {}, [ r[0] ]), E('td', {}, [ r[1] === 's' ? self.secretText(r[0]) : (self.env[r[0]] != null ? self.env[r[0]] : _('not set')) ]),
					E('td', {}, [ r[2] ? r[2]() : _('U-Boot / firmware') ]) ]);
			}))
		]);
	},

	renderFirmware: function() {
		const self = this, ed = this.editable(), cat = ub.CATALOGUE;
		/* mib_file / omci_iop_mask are not read by this firmware any more (gpon.onu.mib_file / omci_iop_mask are
		 * their one home): shown so they can be removed, without a reader */
		const unused = { mib_file: true, omci_iop_mask: true };
		const over = {
			mib_file: UNUSED_TEXT(),
			omci_iop_mask: UNUSED_TEXT(),
			ploam_emergency_stop_state: _('1, with no stop recorded on the module: the next boot keeps the ONU in O7, off the PON.')
		};
		const rem = Object.keys(over).filter(function(k) { return self.env[k] != null; }).map(function(k) {
			const del = self.draft['delete'].indexOf(k) >= 0;
			return self.optRow(k, [ E('span', { 'class': 'gub-code' }, [ self.env[k] ]), ' — ', over[k] ].concat(unused[k] ? [] : [ ' ', _('Read by %s.').format(cat[k].usedBy) ]),
				k === 'ploam_emergency_stop_state' ? 'danger' : 'info',
				E('button', { 'class': 'btn ' + (del ? 'cbi-button-neutral' : 'cbi-button-remove'), 'disabled': ed ? null : 'disabled', 'click': function() {
					const i = self.draft['delete'].indexOf(k);
					if (i >= 0) self.draft['delete'].splice(i, 1); else self.draft['delete'].push(k);
					self.change();
					ppt.content(self.fwBox, self.renderFirmware());
				} }, [ del ? _('Keep') : _('Remove') ]));
		});
		const ro = Object.keys(cat).filter(function(k) { return cat[k].kind === 'firmware' && !over[k] && self.env[k] != null; });
		return E('div', {}, [
			E('p', { 'class': 'gub-note' }, [ _('Not U-Boot\'s own: this firmware\'s start-up programs read these.') ]),
			rem.length ? E('div', { 'class': 'gub-rows' }, rem) : E('p', { 'class': 'gub-note' }, [ _('No override is set.') ]),
			ro.length ? E('table', { 'class': 'gub-kv' }, ro.map(function(k) {
				return E('tr', {}, [ E('td', {}, [ k ]), E('td', {}, [ self.env[k] ]), E('td', { 'class': 'gub-code' }, [ cat[k].usedBy ]) ]);
			})) : ''
		]);
	},

	renderOther: function() {
		const self = this, cat = ub.CATALOGUE;
		const byKind = function(kinds) { return Object.keys(cat).filter(function(k) { return kinds.indexOf(cat[k].kind) >= 0 && cat[k].group !== 'elsewhere' && self.env[k] != null &&
			[ 'firmware', 'behaviour', 'slots', 'kernel', 'line' ].indexOf(cat[k].group) < 0; }); };
		const tbl = function(keys) { return E('table', { 'class': 'gub-kv' }, keys.map(function(k) {
			return E('tr', {}, [ E('td', {}, [ k ]), E('td', { 'class': 'gub-code' }, [ self.env[k] ]) ]);
		})); };
		/* a value is shown on request through uboot_value, in the ACL's write half (a variable this page does not know may be a
		 * credential): a login that may only read sees the length alone */
		const reveal = L.hasViewPermission() === true;
		const unk = (this.st.unknown || []).map(function(u) {
			if (!reveal)
				return E('tr', {}, [ E('td', {}, [ u.name ]), E('td', {}, [ _('%d characters').format(u.length) ]) ]);
			const cell = E('td', {}, [ _('%d characters').format(u.length), ' ', E('button', { 'class': 'btn cbi-button-neutral', 'click': function(ev) {
				ev.target.disabled = true;
				/* a failed request (session expired, rpcd time-out) answers null: the cell then says why, never a dead button */
				L.resolveDefault(callValue(u.name), null).then(function(r) {
					ppt.content(cell, (r && r.ok) ? E('span', { 'class': 'gub-code' }, [ r.value ]) : _('not shown: %s').format((r && r.error) || _('unknown error')));
				});
			} }, [ _('Show') ]) ]);
			return E('tr', {}, [ E('td', {}, [ u.name ]), cell ]);
		});
		return E('div', {}, [
			E('h4', {}, [ _('U-Boot\'s scripts') ]), tbl(byKind([ 'maint', 'script' ])),
			E('h4', {}, [ _('Set by U-Boot') ]), tbl(byKind([ 'info' ])),
			E('h4', {}, [ _('Not known to this page') ]),
			unk.length ? E('table', { 'class': 'gub-kv' }, unk) : E('p', {}, [ _('none') ])
		]);
	},

	/* ---------------------------------------------------------------- findings + actions */
	renderSide: function() {
		const self = this, ctx = this.ctx();
		const nerr = this.findings.filter(function(f) { return f.level === 'error'; }).length;
		const cards = this.findings.map(function(f, i) {
			const t = findingText(f, ctx);
			return gpon.findingCard({ id: 'ub-' + i + '-' + f.code, code: f.code, severity: (f.level === 'error' || f.level === 'danger') ? 'err' : (f.level === 'caution' ? 'warn' : 'info'),
				title: t[0], meaning: t[1], risk: riskChip(f.level) });
		});
		const nch = Object.keys(this.diff).length;
		const kids = [ E('h3', {}, [ gpon.icon('shield', 22), _('Configuration check') ]) ];
		kids.push(cards.length ? E('div', { 'class': 'gpa-cards' }, cards) : gpon.notice('ok', E('p', {}, [ _('No problem found.') ])));
		kids.push(E('div', { 'class': 'gub-actions' }, [
			E('span', { 'class': 'gub-count' }, [ nch ? N_(nch, '%d variable changes; the change applies at the next boot.', '%d variables change; the changes apply at the next boot.').format(nch) : _('No change yet.') ]) ]));
		if (nch)
			kids.push(this.renderReview());
		if (nerr && nch)
			kids.push(E('p', { 'class': 'gub-err' }, [ _('Fix the errors first: this change could stop the module from starting.') ]));
		if (this.result)
			kids.push(this.result);
		const u = this.st.undo || {};
		if (u.present && this.editable())
			kids.push(E('div', { 'class': 'gub-actions' }, [ E('button', { 'class': 'btn cbi-button-neutral', 'click': function() { self.undo(); } }, [ gpon.icon('undo', 16), ' ', _('Undo last change') ]),
				E('span', { 'class': 'gub-count' }, [ _('%s, at %s').format((u.names || []).join(', '), u.when ? new Date(u.when * 1000).toLocaleString() : '?') ]) ]));
		return kids;
	},

	changeRows: function() {
		const self = this, env = this.env, d = this.diff;
		return Object.keys(d).sort().map(function(k) {
			let what;
			if (k === 'flashargs' || k === 'addmisc') {
				const a = (k === 'flashargs' ? ub.parse(env).flash.tokens : ub.parse(env).misc.tokens), b = (k === 'flashargs' ? ub.parse(self.nenv).flash.tokens : ub.parse(self.nenv).misc.tokens);
				const add = b.filter(function(t) { return a.indexOf(t) < 0; }), rm = a.filter(function(t) { return b.indexOf(t) < 0; });
				what = add.map(function(t) { return '+ ' + t; }).concat(rm.map(function(t) { return '− ' + t; })).join('   ') || _('order changed');
			}
			else if (/^boot_image[01]$/.test(k))
				what = _('pass the LCT address: %s').format(/ addip /.test(d[k]) ? _('on') : _('off'));
			else
				what = (env[k] != null ? env[k] : _('not set')) + ' → ' + (d[k] == null ? _('removed') : d[k]);
			const ci = changeInfo(k);
			return E('li', {}, [ E('div', { 'class': 'gub-chg-head' }, [ E('strong', {}, [ k ]), riskChip(ci[0]) ]),
				E('span', { 'class': 'gub-code' }, [ what ]), ci[1] ? E('div', { 'class': 'gub-note' }, [ ci[1] ]) : '' ]);
		});
	},

	/* the findings this draft ADDS (not there before it) and the dangers among them */
	freshFindings: function() {
		const self = this;
		return this.findings.filter(function(f) { return self.base.indexOf(ub.findingKey(f)) < 0; });
	},

	/* what the review dialog showed, beside the boot line while the draft is edited — the variables that change, the boot
	 * line U-Boot will build, and (a new danger) the typed confirmation the footer's Save needs */
	renderReview: function() {
		const self = this;
		const dangers = this.freshFindings().filter(function(f) { return f.level === 'danger'; });
		const bs = ub.bootSlot(this.nenv);
		const line = bs == null ? '' : ub.expand(this.nenv, bs).text + ' ' + (this.st.kernel_append || '');
		const kids = [
			E('p', {}, [ _('These variables change. U-Boot reads them at the next boot; nothing changes before that.') ]),
			E('ul', { 'class': 'gub-chg' }, this.changeRows())
		];
		if (line)
			kids.push(E('p', {}, [ _('The boot line of %s will be:').format(slotName(bs)) ]), E('div', { 'class': 'gub-code' }, [ line ]));
		if (dangers.length) {
			const typed = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'value': this.typed || '',
				'aria-label': _('Type %s to confirm').format(CONFIRM_WORD) });
			typed.addEventListener('input', function() { self.typed = typed.value; });
			kids.push(E('div', { 'class': 'gub-typed' }, [ E('span', {}, [ _('This change is risky. Type %s to confirm:').format(CONFIRM_WORD) ]), typed ]));
		}
		return E('div', { 'class': 'gub-review' }, kids);
	},

	/* the footer's Save (reboot false) and Save & Apply (reboot true) — the draft written when it can be; nothing to save
	 * is a no-op, as on a LuCI form with no change */
	save: function(reboot) {
		if (!this.editable() || !Object.keys(this.diff || {}).length)
			return Promise.resolve();
		if (this.findings.some(function(f) { return f.level === 'error'; })) {
			gpon.notify(false, _('Fix the errors first: this change could stop the module from starting.'));
			return Promise.resolve();
		}
		if (this.freshFindings().some(function(f) { return f.level === 'danger'; }) && String(this.typed || '').trim() !== CONFIRM_WORD) {
			gpon.notify(false, _('This change is risky. Type %s to confirm:').format(CONFIRM_WORD), 'confirm_needed');
			const t = this.sideBox && this.sideBox.querySelector('.gub-typed input');
			if (t)
				t.focus();
			return Promise.resolve();
		}
		return this.apply(reboot);
	},

	changes: function() {
		const set = {}, del = [], d = this.diff;
		Object.keys(d).forEach(function(k) { if (d[k] == null) del.push(k); else set[k] = d[k]; });
		return { set: set, 'delete': del };
	},

	showResult: function(r, what) {
		const errs = (r && r.errors) || [];
		const ok = r && r.ok;
		const text = ok ? _('%s: written and read back. It applies at the next boot.').format(what) :
			(r && r.rc === 1) ? _('%s: nothing to change.').format(what) :
			_('%s was not written: %s').format(what, (r && (r.status || r.error)) || _('unknown error'));
		this.result = gpon.notice(ok ? 'ok' : (r && r.rc === 1 ? 'info' : 'err'), [ E('p', {}, [ text ]) ].concat(errs.length ?
			[ E('ul', {}, errs.map(function(e) { return E('li', { 'class': 'gub-code' }, [ e ]); })) ] : []),
			{ code: ok ? 'written' : (r && r.rc === 1 ? 'unchanged' : 'not_written') });
	},

	apply: function(reboot) {
		const self = this;
		this.typed = '';
		return callApply(this.changes(), (this.st.health || {}).base || '', 'uboot').then(function(r) {
			self.showResult(r, _('The change'));
			if (r && r.state)
				self.setState(r.state);
			self.renderAll();
			if (r && r.ok && reboot)
				return gpon.rebootDialog(_('Reboot now?'), _('The new U-Boot settings are used from the next boot.'), 'uboot');
		});
	},

	undo: function() {
		const self = this;
		return callUndo('uboot').then(function(r) {
			self.showResult(r, _('The undo'));
			if (r && r.state)
				self.setState(r.state);
			self.renderAll();
		});
	},

	/* ---------------------------------------------------------------- assembly */
	sec: function(icon, title, body, cls) {
		return E('section', { 'class': 'gub-sec ' + (cls || '') }, [ E('h3', {}, [ gpon.icon(icon, 22), title ]), body ]);
	},

	refresh: function() {
		if (!this.root)
			return;
		ppt.content(this.lineBox, this.renderLine());
		ppt.content(this.verdictBox, this.renderVerdict());
		ppt.content(this.sideBox, this.renderSide());
	},

	renderAll: function() {
		this.derive();
		this.lineBox = E('div', {});
		this.verdictBox = E('div', {});
		this.sideBox = E('aside', { 'class': 'gub-side', 'aria-label': _('Configuration check') });
		this.optBox = E('div', {});
		this.fwBox = E('div', {});
		const main = E('div', { 'class': 'gub-main' + (this.editable() ? '' : ' gub-locked') }, [
			this.sec('stick', _('Which image boots'), E('p', { 'class': 'gub-note' }, [ _('Chosen on the Flash page, with the images themselves.'), ' ',
				E('a', { 'href': L.url('admin/gpon/flash') }, [ _('Open GPON › Flash') ]) ])),
			this.sec('download', _('Kernel loading'), this.renderKernel()),
			this.sec('sliders', _('Kernel command line options'), this.optBox),
			this.sec('clock', _('Boot behaviour'), this.renderBehaviour()),
			this.sec('link', _('Settings managed elsewhere'), this.renderElsewhere()),
			this.sec('wrench', _('Firmware switches in the environment'), this.fwBox),
			details(_('Everything else'), [ this.renderOther() ], this, 'other')
		]);
		ppt.content(this.optBox, this.renderOptions());
		ppt.content(this.fwBox, this.renderFirmware());
		ppt.content(this.root, E('div', { 'class': 'gub-grid' }, [
			this.renderHero(), this.renderHealth(),
			E('section', { 'class': 'gub-sec gub-linesec' }, [ E('h3', {}, [ gpon.icon('code', 22), _('The boot line') ]), this.lineBox ]),
			this.sideBox, main
		]));
		this.refresh();
	},

	render: function(st) {
		injectStyle();
		this.open = {};
		this.unlocked = false;
		this.setState(st);
		this.root = E('div', { 'class': 'gub-page' });
		/* in simple mode this page is not in the menu (still reachable by URL): one line says so */
		const modeNote = E('div');
		gpon.loadMode().then(function(x) { if (!x) ppt.content(modeNote, gpon.expertNote()); });
		const page = E('div', {}, [
			E('h2', {}, [ _('Boot loader') ]),
			E('div', { 'class': 'cbi-map-descr' }, [ _('The boot loader\'s settings: how the kernel is loaded and what it is told. Changes apply at the next boot.') ]),
			modeNote,
			this.root
		]);
		this.renderAll();
		return page;
	},

	/* LuCI's own footer */
	handleSave: function(ev) {
		return this.save(false);
	},

	handleSaveApply: function(ev, mode) {
		return this.save(true);
	},

	handleReset: function(ev) {
		this.resetDraft();
		this.typed = '';
		this.renderAll();
		return Promise.resolve();
	}
});

