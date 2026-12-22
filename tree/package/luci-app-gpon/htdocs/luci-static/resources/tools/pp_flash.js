// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require rpc';
'require ui';
'require tools.gpon as gpon';
'require tools.pp_theme as ppt';
'require tools.pp_flash_words as ppfw';


const callSvStart = rpc.declare({ object: 'luci.gpon', method: 'slot_verify_start', params: [ 'slot', 'compare' ] });
const callSvResult = rpc.declare({ object: 'luci.gpon', method: 'slot_verify_result', params: [ 'slot' ] });
const callFtPlan = rpc.declare({ object: 'luci.gpon', method: 'flash_test_plan', params: [ 'slot', 'patterns' ] });
const callFtStart = rpc.declare({ object: 'luci.gpon', method: 'flash_test_start', params: [ 'slot', 'patterns', 'confirm' ], nobatch: true });
const callFtStatus = rpc.declare({ object: 'luci.gpon', method: 'flash_test_status' });
const callCalDownload = rpc.declare({ object: 'luci.gpon', method: 'unit_env_calgate_download', nobatch: true });
const callCalVerify = rpc.declare({ object: 'luci.gpon', method: 'unit_env_calgate_verify', params: [ 'data' ], nobatch: true });
const callEnvPlan = rpc.declare({ object: 'luci.gpon', method: 'unit_env_envtest_plan', params: [ 'full', 'rebuild' ] });
const callEnvGo = rpc.declare({ object: 'luci.gpon', method: 'unit_env_envtest', params: [ 'confirm', 'full' ], nobatch: true });
const callFsRemove = rpc.declare({ object: 'file', method: 'remove', params: [ 'path' ] });
const callHealth = rpc.declare({ object: 'luci.gpon', method: 'flash_health', params: [ 'scan' ] });
const callUbootInspect = rpc.declare({ object: 'luci.gpon', method: 'uboot_inspect' });

const COMPARE_PATH = '/tmp/pp_compare.bin';
const POLL_MS = 2000;

function injectStyle() {
	ppt.css('pp_flash', [
		'.ppf { min-width:0 } .ppf p { line-height:1.5; margin:.35em 0 }',
		'.ppf-bar { display:flex; flex-wrap:wrap; align-items:center; gap:.45em .7em; margin:.5em 0 }',
		'.ppf-bar .btn { margin:0 }',
		'.ppf-st { font-size:12.5px; color:var(--pp-muted-fg, #5f6b7a); font-variant-numeric:tabular-nums }',
		'.ppf-spin { display:inline-block; width:12px; height:12px; margin-right:.35em; vertical-align:-1px; border-radius:50%; ' +
			'border:2px solid var(--border-color-medium, rgba(127,127,127,.35)); border-top-color:var(--primary-color-high, #1976d2); animation:ppf-rot .9s linear infinite }',
		'@keyframes ppf-rot { to { transform:rotate(360deg) } }',
		'@media (prefers-reduced-motion: reduce) { .ppf-spin { animation:none } }',
		'.ppf-i { margin:.6em 0 0; padding:.6em 0 0; border-top:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		'.ppf-ok { color:var(--pp-ok-fg, #2e7d32); font-weight:600 } .ppf-bad { color:var(--pp-err-fg, #c62828); font-weight:600 }',
		'.ppf-warn { color:var(--pp-warn-fg, #b45309); font-weight:600 }',
		'.ppf-list { margin:.3em 0 .2em; padding-left:1.2em; font-size:13px } .ppf-list li { margin:.15em 0; line-height:1.45 }',
		'.ppf-list code { font-size:12px }',
		'.ppf-choice { display:flex; flex-wrap:wrap; gap:.4em 1.2em; margin:.4em 0 } .ppf-choice label { display:inline-flex; align-items:center; gap:.4em }',
		'.ppf-meter { height:8px; border-radius:999px; overflow:hidden; background:var(--border-color-low, rgba(127,127,127,.2)); margin:.4em 0; max-width:28em }',
		'.ppf-meter > i { display:block; height:100%; background:var(--primary-color-high, #1976d2); transition:width .4s }',
		'.ppf-steps { list-style:none; counter-reset:ppf; margin:.4em 0; padding:0 }',
		'.ppf-steps > li { counter-increment:ppf; position:relative; padding:.6em 0 .7em 2.3em; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)) }',
		'.ppf-steps > li:last-child { border-bottom:0 }',
		'.ppf-steps > li::before { content:counter(ppf); position:absolute; left:0; top:.6em; width:1.6em; height:1.6em; line-height:1.6em; text-align:center; ' +
			'border-radius:50%; font-weight:700; font-size:13px; border:1.5px solid var(--border-color-medium, rgba(127,127,127,.45)) }',
		'.ppf-steps > li.done::before { content:"✓"; color:var(--pp-ok-fg, #2e7d32); border-color:currentColor }',
		'.ppf-steps > li.locked::before { opacity:.6 }',	/* only the number: a dimmed step's TEXT failed WCAG contrast in every theme */
		'.ppf-steps h5 { margin:0 0 .2em; font-size:1em; font-weight:650 }',
		'.ppf-blocks { display:grid; grid-template-columns:repeat(auto-fill, minmax(4.6em, 1fr)); gap:4px; margin:.5em 0; max-width:40em }',
		'.ppf-blocks span { font-size:12px; text-align:center; padding:.25em 0; border-radius:6px; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); ' +
			'font-variant-numeric:tabular-nums }',
		'.ppf-blocks span.ok { border-color:var(--pp-ok-fg, #2e7d32); color:var(--pp-ok-fg, #2e7d32) }',
		'.ppf-blocks span.failed { border-color:var(--pp-err-fg, #c62828); color:var(--pp-err-fg, #c62828); font-weight:700 }',
		'.ppf-blocks span.running { border-color:var(--primary-color-high, #1976d2); color:var(--primary-color-high, #1976d2); font-weight:700 }',
		'.ppf-file { display:flex; align-items:center; gap:.5em; flex-wrap:wrap; max-width:100% } ' +
			'.ppf-file input[type=file] { flex:0 1 auto; max-width:100%; min-width:0; box-sizing:border-box }'
	]);
}

function btn(label, fn, cls, o) {
	/* a label may be a node list ([ icon, ' ', text ]): passed as is — wrapped once more, LuCI's E() printed it as "[object SVGSVGElement], ,Download" */
	return E('button', Object.assign({ 'type': 'button', 'class': 'btn cbi-button ' + (cls || 'cbi-button-neutral'), 'click': fn }, o || {}),
		Array.isArray(label) ? label : [ label ]);
}

function spinner(text) {
	return E('span', { 'class': 'ppf-st', 'role': 'status' }, [ E('i', { 'class': 'ppf-spin', 'aria-hidden': 'true' }), text ]);
}

function imageName(s) {
	return _('Image %d').format(s);
}

function poller(node, fn) {
	let t = null, stopped = false, parked = false;
	const step = function() {
		t = null;
		if (stopped)
			return;
		if (!node.isConnected) {
			parked = true;
			return;
		}
		Promise.resolve(fn()).then(function(again) {
			if (again && !stopped) {
				if (node.isConnected)
					t = window.setTimeout(step, POLL_MS);
				else
					parked = true;
			}
		});
	};
	return {
		start: function() { stopped = false; parked = false; if (!t) t = window.setTimeout(step, POLL_MS); },
		resume: function() { if (parked && !stopped && !t) { parked = false; t = window.setTimeout(step, POLL_MS); } },
		now: function() { stopped = false; if (t) { window.clearTimeout(t); t = null; } step(); },
		stop: function() { stopped = true; if (t) { window.clearTimeout(t); t = null; } }
	};
}

function rpcError(r) {
	const e = (r && r.error) || 'failed';
	switch (e) {
	case 'busy': return _('A check of this image is already running.');
	case 'timeout': return _('The module did not answer in time.');
	case 'unsupported': return _('This firmware\'s tools do not have this function.');
	case 'bad_args': return _('The page sent a request the module does not accept.');
	case 'too_big': return _('The file is too big.');
	}
	return _('The module could not do it (%s).').format(e);
}

const SV_ERR = {
	slot_erased: _('the image is empty'),
	uimage_none: _('no kernel at the start of the image'),
	uimage_bad_hcrc: _('the kernel header is damaged'),
	uimage_bad_dcrc: _('the kernel is damaged (its checksum is wrong)'),
	uimage_beyond_slot: _('the kernel is longer than the image'),
	rootfs_none: _('no root filesystem after the kernel'),
	timeout: _('the check took too long'),
	open_failed: _('the image could not be opened'),
	device_size: _('the image has an unexpected size')
};

function proofWord(p) {
	switch (p) {
	case 'kernel_crc': return _('the kernel matches its checksum');
	case 'rootfs_superblock': return _('the root filesystem\'s header matches its checksum');
	case 'rootfs_readable': return _('every file of the root filesystem reads to its end');
	case 'ecc_clean': return _('the flash corrected no bit while reading');
	case 'identical_to_file': return _('the kernel and the root filesystem are identical to the firmware file');
	}
	return p;
}

function limitWord(p) {
	switch (p) {
	case 'rootfs_content': return _('that each file holds the right bytes (the root filesystem keeps no checksum of its files): compare with the firmware file for that');
	case 'overlay_content': return _('the settings stored after the firmware');
	case 'weak_cells': return _('bits that are starting to weaken: this flash chip has no error correction, so it cannot report them');
	case 'multi_bit_errors': return _('two or more wrong bits in the same 16-byte block: the chip repairs and reports only one per block');
	case 'units_programmed_twice': return _('parts of the flash written twice, which the flash cannot check');
	}
	return p;
}

function svVerdict(d) {
	const rf = d.rootfs || {}, ecc = d.ecc || {}, cmp = d.compare || null;
	const files = (typeof rf.files === 'number') ? rf.files : null;
	let corrected = 0;
	(ecc.regions || []).forEach(function(r) { corrected += (r.eeccd || 0) + (r.eecc || 0); });
	switch (d.verdict) {
	case 'intact':
		return [ 'ok', (cmp && cmp.equal === true) ? _('Intact and identical to the firmware file.')
			: (files != null ? _('Intact. The kernel checksum matches and all %d files were readable.').format(files) : _('Intact.')) ];
	case 'intact_corrected':
		return [ 'warn', N_(corrected, 'Readable: the flash corrected %d bit error while reading. The data is correct, but a bit may be weakening.', 'Readable: the flash corrected %d bit errors while reading. The data is correct, but some bits may be weakening.').format(corrected) ];
	case 'damaged': {
		const why = [];
		if (d.kernel && d.kernel.data_crc_ok === false) why.push(_('the kernel checksum is wrong'));
		if (d.kernel && d.kernel.header_crc_ok === false) why.push(_('the kernel header is damaged'));
		if (rf.superblock_crc_ok === false) why.push(_('the root filesystem\'s header is damaged'));
		if (rf.unreadable) why.push(N_(rf.unreadable, '%d file cannot be read', '%d files cannot be read').format(rf.unreadable));
		if (cmp && cmp.equal === false) why.push(_('it differs from the firmware file'));
		return [ 'err', why.length ? _('Damaged: %s.').format(why.join('; ')) : _('Damaged.') ];
	}
	case 'empty': return [ 'info', _('This image is empty (erased).') ];
	case 'unknown': return [ 'info', _('No firmware found in this image.') ];
	case 'incomplete': return [ 'warn', (cmp && cmp.file_unusable) ? _('The check did not finish: the firmware file could not be used.')
		: _('The check did not finish; what it read is below.') ];
	}
	return [ 'info', String(d.verdict || '?') ];
}

function svReport(d) {
	const v = svVerdict(d);
	const kids = [ E('p', { 'class': v[0] === 'ok' ? 'ppf-ok' : (v[0] === 'err' ? 'ppf-bad' : (v[0] === 'warn' ? 'ppf-warn' : '')) }, [ v[1] ]) ];
	if (d.retired)
		kids.push(E('p', { 'class': 'ppf-bad' }, [ _('A flash test found bad blocks in this image: it is no longer used.') ]));
	const said = (d.verdict === 'damaged') ? [ 'uimage_bad_dcrc', 'uimage_bad_hcrc' ] : [];
	const errs = (d.errors || []).filter(function(e) { return e !== 'slot_erased' && said.indexOf(e) < 0; });
	if (errs.length)
		kids.push(E('ul', { 'class': 'ppf-list' }, errs.map(function(e) { return E('li', {}, SV_ERR[e] ? [ SV_ERR[e] ] : [ E('code', {}, [ e ]) ]); })));
	if (d.rootfs && d.rootfs.unreadable_paths && d.rootfs.unreadable_paths.length)
		kids.push(E('ul', { 'class': 'ppf-list' }, d.rootfs.unreadable_paths.map(function(p) { return E('li', {}, [ E('code', {}, [ p ]) ]); })));
	const pr = d.proves || [], cp = d.cannot_prove || [];
	if (pr.length || cp.length)
		kids.push(gpon.details(_('What this check proves'), [
			pr.length ? E('ul', { 'class': 'ppf-list' }, pr.map(function(p) { return E('li', {}, [ '✓ ', proofWord(p) ]); })) : '',
			cp.length ? E('p', {}, [ _('What it cannot see (limits of the check, not problems found):') ]) : '',
			cp.length ? E('ul', { 'class': 'ppf-list' }, cp.map(function(p) { return E('li', {}, [ limitWord(p) ]); })) : '',
			(typeof d.cost_ms === 'number') ? E('p', { 'class': 'ppf-st' }, [ _('Read %s MB in %s s.').format(((d.read_bytes || 0) / 1048576).toFixed(1), (d.cost_ms / 1000).toFixed(1)) ]) : ''
		]));
	return kids;
}

function ftWhy(w) {
	switch (w) {
	case 'erase_failed': return _('erase failed');
	case 'not_blank': return _('not blank after the erase');
	case 'program_failed': return _('write failed');
	case 'read_back_differs': return _('read back different from what was written');
	case 'ecc_corrected': return _('the flash had to correct bits');
	case 'read_failed': return _('could not be read');
	case 'error_latch': return _('the flash reported an error');
	case 'slow_erase': return _('slow erase');
	case 'slow_program': return _('slow write');
	}
	return w;
}

function phaseWord(p) {
	switch (p) {
	case 'invalidate': return _('marking the image not bootable');
	case 'erase': return _('erasing');
	case 'blank_check': return _('checking the erase');
	case 'program': return _('writing the pattern');
	case 'verify': return _('reading it back');
	case 'retire': return _('retiring bad blocks');
	case 'end': return _('erasing a last time');
	}
	return p || '';
}

function duration(s) {
	s = Math.max(0, Math.round(s || 0));
	return s < 90 ? _('about %d s').format(s) : _('about %d min').format(Math.round(s / 60));
}

function calRefusal(c) {
	switch (c) {
	case 'not_downloaded': return _('Download the backup first. After a restart of the module, download it again.');
	case 'upload_mismatch': return _('This file is not this module\'s calibration, or it was changed.');
	case 'upload_empty': return _('The file is empty.');
	case 'upload_too_big': return _('The file is too big to be a calibration backup.');
	case 'upload_unreadable': return _('The file could not be read.');
	case 'calibration_changed': return _('The calibration changed after the download: download it again.');
	case 'calibration_missing': return _('This module has no calibration stored. Do not test its boot settings area.');
	case 'calibration_invalid': return _('The stored calibration is damaged. Do not test the boot settings area.');
	case 'calibration_not_verified': return _('The calibration backup has not been checked yet.');
	}
	return _('Not checked (%s).').format(c);
}

function envRefusal(c) {
	switch (c) {
	case 'single_copy': return _('This module keeps one copy of its boot settings; the test needs two.');
	case 'copies_disagree': return _('U-Boot and the firmware would start from different copies of the boot settings: nothing is written.');
	case 'busy': return _('A test is already running.');
	case 'env_unreadable': return _('The boot settings could not be read.');
	case 'device_unreadable': return _('The boot settings area could not be read.');
	case 'empty': return _('The boot settings are empty.');
	case 'too_big': return _('The boot settings do not fit in their area.');
	case 'calibration_not_verified':
	case 'calibration_changed':
	case 'calibration_missing':
		return calRefusal(c);
	}
	return _('Not possible on this module (%s).').format(c);
}

function blockWhy(w) {
	switch (w) {
	case 'erase_failed': return _('erase failed');
	case 'erase_incomplete': return _('not blank after the erase');
	case 'program_failed': return _('write failed');
	case 'pattern_mismatch': return _('read back different from what was written');
	case 'other_block_changed': return _('a write changed another block');
	case 'read_failed': return _('could not be read');
	case 'rule': return _('not written: the other copy was not the one both readers start from');
	case 'write_failed': return _('the settings could not be written');
	case 'readback': return _('the settings read back different');
	}
	return w;
}

function roleWord(r) {
	switch (r) {
	case 'copy0': return _('first copy');
	case 'copy1': return _('second copy');
	}
	return _('unused');
}

function tools(o) {
	injectStyle();
	o = o || {};
	const running = (o.running === 0 || o.running === 1) ? o.running : null;
	const free = (running == null) ? null : 1 - running;

	/* -------- per-slot check */
	const SV = [ 0, 1 ].map(function() { return { node: null, busy: false, doc: null, error: null, file: null, t0: 0 }; });

	function svPaint(s) {
		const st = SV[s], node = st.node;
		if (!node)
			return;
		const bar = [];
		if (st.busy)
			bar.push(spinner(st.file ? _('Comparing with the firmware file… %s s').format(((Date.now() - st.t0) / 1000).toFixed(0))
				: _('Checking… %s s').format(((Date.now() - st.t0) / 1000).toFixed(0))));
		else {
			bar.push(btn(st.doc ? _('Check again') : _('Check (read only)'), function() { svStart(s, null); }, st.doc ? 'cbi-button-neutral' : 'cbi-button-action'));
			bar.push(btn(_('Compare with a firmware file…'), function() { svUpload(s); }));
			if (!st.doc && !st.error)
				bar.push(E('span', { 'class': 'ppf-st' }, [ _('Reads the whole image and checks it, about 25 s. Nothing is written.') ]));
		}
		const kids = [ E('div', { 'class': 'ppf-bar' }, bar) ];
		if (st.error)
			kids.push(E('p', { 'class': 'ppf-bad' }, [ st.error ]));
		if (st.doc && !st.busy)
			kids.push.apply(kids, svReport(st.doc));
		ppt.content(node, kids);
	}

	function svPoll(s) {
		const st = SV[s];
		return L.resolveDefault(callSvResult(String(s)), { error: 'rpc' }).then(function(r) {
			if (r && r.state === 'running') {
				svPaint(s);
				return true;
			}
			st.busy = false;
			if (r && r.state === 'done' && r.doc && r.doc.slot_verify)
				st.doc = r.doc.slot_verify;
			else if (r && r.state === 'none')
				st.error = _('The check left no result.');
			else
				st.error = rpcError(r);
			st.file = null;
			svPaint(s);
			return false;
		});
	}

	function svStart(s, compare) {
		const st = SV[s];
		if (st.busy)
			return Promise.resolve();
		st.busy = true;
		st.error = null;
		st.t0 = Date.now();
		svPaint(s);
		return L.resolveDefault(callSvStart(String(s), compare || undefined), { error: 'rpc' }).then(function(r) {
			if (!r || r.started !== true) {
				st.busy = false;
				st.error = rpcError(r);
				if (st.file) {                   /* no check took the upload: it is the page's to remove */
					L.resolveDefault(callFsRemove(COMPARE_PATH), null);
					st.file = null;
				}
				svPaint(s);
				return;
			}
			st.poll = st.poll || poller(st.node, function() { return svPoll(s); });
			st.poll.start();
		});
	}

	function svUpload(s) {
		return ui.uploadFile(COMPARE_PATH).then(function() {
			SV[s].file = true;
			return svStart(s, COMPARE_PATH);
		}, function() { /* cancelled */ });
	}

	function check(s) {
		const st = SV[s];
		if (!st.node) {
			st.node = E('div', { 'class': 'ppf ppf-i' });
			/* a check started before this page was opened (or by another tab) is picked up */
			L.resolveDefault(callSvResult(String(s)), null).then(function(r) {
				if (r && r.state === 'running') {
					st.busy = true;
					st.t0 = Date.now();
					st.poll = st.poll || poller(st.node, function() { return svPoll(s); });
					st.poll.start();
				}
				else if (r && r.state === 'done' && r.doc && r.doc.slot_verify)
					st.doc = r.doc.slot_verify;
				svPaint(s);
			});
			svPaint(s);
		}
		else if (st.poll)
			st.poll.resume();
		return st.node;
	}

	/* -------- the free image's erase + test */
	const FT = { node: null, plan: null, status: null, patterns: 'quick', error: null, poll: null, est: {}, partLabel: null };

	function ftPaint() {
		const node = FT.node;
		if (!node)
			return;
		const kids = [];
		if (free == null) {
			ppt.content(node, [ E('p', {}, [ _('The running image could not be determined, so no image can be tested.') ]) ]);
			return;
		}
		kids.push(E('p', {}, [ _('The test erases %s, writes test patterns to every block, reads them back and erases the image again. The module continues running from %s. Test only an image you no longer need, for example before flashing new firmware.')
			.format(imageName(free), imageName(running)) ]));
		const doc = FT.status && FT.status.doc && FT.status.doc.flash_test;
		const runningNow = FT.status && FT.status.state === 'running';
		if (runningNow && doc) {
			const pg = doc.progress || {}, blocks = doc.blocks || 128, passes = (doc.patterns || []).length + 1;
			const done = ((pg.pass || 0) * blocks + (pg.block || 0)) / Math.max(1, passes * blocks);
			kids.push(E('p', {}, [ spinner(_('Pass %d of %d · block %d of %d · %s').format((pg.pass || 0) + 1, passes, (pg.block || 0) + 1, blocks, phaseWord(pg.phase))) ]));
			kids.push(E('div', { 'class': 'ppf-meter', 'role': 'progressbar', 'aria-valuemin': '0', 'aria-valuemax': '100', 'aria-valuenow': String(Math.round(done * 100)) },
				[ E('i', { 'style': 'width:' + Math.round(done * 100) + '%' }) ]));
			kids.push(gpon.notice('warn', E('p', {}, [ _('Do not power off the module. If the power fails, it still starts from %s.').format(imageName(running)) ])));
			ppt.content(node, kids);
			return;
		}
		if (doc && FT.status.state !== 'none')
			kids.push(ftResult(doc, FT.status.state));
		const plan = FT.plan && FT.plan.flash_test;
		if (FT.error)
			kids.push(E('p', { 'class': 'ppf-bad' }, [ FT.error ]));
		else if (!plan)
			kids.push(spinner(_('Reading…')));
		else {
			const part = plan.part || {};
			const partName = FT.partLabel || part.name;   /* the kernel's probe as About shows it ("Spansion S25FL128S"), else the door's id */
			kids.push(E('p', { 'class': 'ppf-st' }, [ partName ? (part.ecc ? _('Flash chip: %s. It reports bits it had to correct.').format(partName)
				: _('Flash chip %s cannot report weak or corrected bits. The test compares the data read back with the data written.').format(partName))
				: _('Flash chip unidentified. The test compares the data read back with the data written.') ]));
			const refused = (plan.refused || []).filter(function(c) { return c !== 'busy' || !runningNow; });
			if (refused.length) {
				kids.push(E('p', {}, [ _('%s cannot be tested now:').format(imageName(free)) ]));
				kids.push(E('ul', { 'class': 'ppf-list' }, refused.map(function(c) { return E('li', {}, [ ppfw.text(c) ]); })));
			}
			else {
				const choice = E('div', { 'class': 'ppf-choice', 'role': 'radiogroup', 'aria-label': _('Test') }, [ 'quick', 'full' ].map(function(p) {
					const id = 'ppf-pat-' + p;
					return E('label', { 'for': id }, [ E('input', { 'type': 'radio', 'name': 'ppf-pat', 'id': id, 'checked': FT.patterns === p ? 'checked' : null,
						'change': function() { FT.patterns = p; ftPlan(); } }),
						p === 'quick' ? _('Quick: one pattern (%s)').format(FT.est.quick != null ? duration(FT.est.quick) : '…')
							: _('Full: four patterns (%s)').format(FT.est.full != null ? duration(FT.est.full) : '…') ]);
				}));
				kids.push(choice);
				kids.push(E('div', { 'class': 'ppf-bar' }, [ btn(_('Erase and test %s…').format(imageName(free)), ftConfirm, 'cbi-button-negative') ]));
			}
		}
		ppt.content(node, kids);
	}

	function ftResult(d, state) {
		const r = d.result || {}, kids = [];
		const failed = r.failed || [];
		if (state === 'died')
			kids.push(gpon.notice('warn', E('p', {}, [ _('A restart or power cut interrupted the last test. %s remains marked as unbootable.').format(imageName(d.slot)) ])));
		else if (d.verdict === 'passed')
			kids.push(gpon.notice('ok', E('p', {}, [ _('All %d blocks of %s passed. The image is empty now: flash a firmware into it to use it again.').format(r.blocks_ok || d.blocks || 0, imageName(d.slot)) ]), { title: _('Last test') }));
		else if (d.verdict === 'failed')
			kids.push(gpon.notice('err', [ E('p', {}, [ N_(r.blocks_failed || failed.length, '%d block of %s failed. This image will not be used again.', '%d blocks of %s failed. This image will not be used again.').format(r.blocks_failed || failed.length, imageName(d.slot)) ]),
				E('ul', { 'class': 'ppf-list' }, failed.map(function(f) {
					return E('li', {}, [ _('block %d (%s): %s').format(f.block, '0x' + (f.addr >>> 0).toString(16), (f.why || []).map(ftWhy).join(', ')) ]);
				})) ], { title: _('Last test') }));
		else if (d.verdict === 'incomplete')
			kids.push(gpon.notice('warn', E('p', {}, [ N_((r.blocks_ok || 0) + (r.blocks_failed || 0), 'The last test was interrupted after %d block; what it found is kept.', 'The last test was interrupted after %d blocks; what it found is kept.').format((r.blocks_ok || 0) + (r.blocks_failed || 0)) ]), { title: _('Last test') }));
		else if (d.state === 'failed')
			kids.push(gpon.notice('err', E('p', {}, [ _('The image could not be marked as unbootable. The test did not start and nothing was erased.') ]), { title: _('Last test') }));
		if ((d.verdict === 'passed' || d.verdict === 'failed') && (r.ecc_corrected_units || r.slow_blocks))
			kids.push(E('p', { 'class': 'ppf-st' }, [ _('Corrected bits: %d · slow blocks: %d').format(r.ecc_corrected_units || 0, r.slow_blocks || 0) ]));
		return E('div', {}, kids);
	}

	function ftPlan() {
		const pat = FT.patterns;
		return L.resolveDefault(callFtPlan('free', pat), { error: 'rpc' }).then(function(p) {
			if (!p || p.error || !p.flash_test) {
				FT.error = rpcError(p);
				FT.plan = null;
			}
			else {
				FT.error = null;
				FT.plan = p;
				FT.est[pat] = p.flash_test.estimate_s;
			}
			ftPaint();
		});
	}

	function ftStatus() {
		return L.resolveDefault(callFtStatus(), null).then(function(r) {
			FT.status = (r && !r.error) ? r : null;
			const again = !!(FT.status && FT.status.state === 'running');
			if (!again && FT.wasRunning) {
				FT.wasRunning = false;
				ftPlan();
				if (o.onDone) o.onDone();
			}
			if (again)
				FT.wasRunning = true;
			ftPaint();
			return again;
		});
	}

	function ftConfirm() {
		const plan = FT.plan && FT.plan.flash_test;
		if (!plan)
			return;
		const what = o.slotText ? o.slotText(free) : null;
		gpon.dialog({ title: _('Erase and test %s?').format(imageName(free)),
			body: [ E('p', {}, [ what ? _('Everything in %s is erased: %s.').format(imageName(free), what) : _('Everything in %s is erased.').format(imageName(free)) ]),
				E('p', {}, [ _('It is marked not bootable first and stays empty after the test. The module keeps running from %s. The test takes %s.')
					.format(imageName(running), duration(plan.estimate_s)) ]) ],
			actions: [ { label: _('Cancel'), cancel: true, cls: 'cbi-button' },
				{ label: _('Erase and test'), cls: 'cbi-button cbi-button-negative important', fn: function(dlg) {
					dlg.close();
					L.resolveDefault(callFtStart('free', FT.patterns, 'erase'), { error: 'rpc' }).then(function(r) {
						const d = r && r.flash_test;
						if (!d || (d.refused || []).length || d.state === 'refused' || d.state === 'failed') {
							FT.error = d ? ((d.refused || []).map(function(c) { return ppfw.text(c); }).join(' ') || _('The test did not start.')) : rpcError(r);
							ftPaint();
							return;
						}
						FT.error = null;
						FT.wasRunning = true;
						FT.status = { state: 'running', doc: r };
						ftPaint();
						FT.poll.now();
					});
				} } ] });
	}

	function freeSlot() {
		if (!FT.node) {
			FT.node = E('div', { 'class': 'ppf' });
			FT.poll = poller(FT.node, ftStatus);
			gpon.flashPart().then(function(f) { if (f && f.label) { FT.partLabel = f.label; ftPaint(); } });
			ftPaint();
			Promise.all([ ftStatus(), ftPlan() ]).then(function() {
				if (FT.status && FT.status.state === 'running')
					FT.poll.start();
				/* the other estimate, for the choice's label (a read-only plan) */
				const other = FT.patterns === 'quick' ? 'full' : 'quick';
				return L.resolveDefault(callFtPlan('free', other), null).then(function(p) {
					if (p && p.flash_test)
						FT.est[other] = p.flash_test.estimate_s;
					ftPaint();
				});
			});
		}
		else
			FT.poll.resume();
		return FT.node;
	}

	/* -------- the boot settings area */
	const EV = { node: null, plan: null, last: null, gate: null, calMsg: null, calKind: null, error: null, mode: 'envtest', chosen: false, poll: null, downloaded: false };

	function evPaint() {
		const node = EV.node;
		if (!node)
			return;
		const plan = EV.plan && EV.plan.unit_env_envtest, last = EV.last && EV.last.unit_env_envtest;
		const gate = plan ? (plan.gate || {}) : {};
		const verified = gate.state === 'verified' && gate.ok;
		const runningNow = last && (last.result === 'running' || last.result === 'started');
		const steps = [];

		/* 1. download */
		steps.push(E('li', { 'class': (EV.downloaded || gate.state === 'downloaded' || gate.state === 'verified') ? 'done' : '' }, [
			E('h5', {}, [ _('Download the calibration backup') ]),
			E('p', {}, [ _('Keep this file safe. It is the only copy of the laser calibration outside the module. The laser cannot start without this module\'s calibration.') ]),
			E('div', { 'class': 'ppf-bar' }, [ btn([ gpon.icon('download', 16), ' ', _('Download') ], evDownload, 'cbi-button-action') ])
		]));

		/* 2. upload it back */
		const inp = E('input', { 'type': 'file', 'aria-label': _('The calibration backup file'), 'change': function(ev) { evVerify(ev.target.files && ev.target.files[0]); } });
		steps.push(E('li', { 'class': verified ? 'done' : '' }, [
			E('h5', {}, [ _('Check the downloaded file') ]),
			E('p', {}, [ _('Choose the file you just saved. The module compares it with its calibration byte for byte, so the backup is verified before anything is written.') ]),
			E('div', { 'class': 'ppf-file' }, [ inp ]),
			EV.calMsg ? E('p', { 'class': EV.calKind === 'ok' ? 'ppf-ok' : 'ppf-bad', 'role': 'status' }, [ EV.calMsg ]) : ''
		]));

		/* 3. test / rewrite */
		const s3 = [ E('h5', {}, [ _('Test or repair the boot settings area') ]),
			E('p', {}, [ _('The area holds two copies of the boot settings. Test checks one half at a time by writing patterns, reading them back and restoring the copy. Repair erases and rewrites each copy in turn using the settings the module boots from. This clears remnants of deleted settings. The module remains bootable throughout.') ]) ];
		if (EV.error)
			s3.push(E('p', { 'class': 'ppf-bad' }, [ EV.error ]));
		if (runningNow)
			s3.push(evProgress(last));
		else {
			if (last && last.result !== 'planned')
				s3.push(evResult(last));
			if (plan) {
				const dev = plan.device || {}, rb = plan.rebuild || {};
				s3.push(E('p', { 'class': 'ppf-st' }, [ _('%d blocks of 64 KiB · copies valid: %s · the module starts from the %s').format(dev.blocks || 0,
					(dev.copies || []).map(function(c) { return c.valid ? '✓' : '✗'; }).join(' '), dev.booted != null ? roleWord('copy' + dev.booted) : '?'),
					rb.residue ? ' · ' + _('%d bytes left behind by deleted settings').format(rb.residue) : '' ]));
				const bad = (dev.copies || []).filter(function(c) { return !c.valid; });
				if (bad.length && bad.length < (dev.copies || []).length) {
					s3.push(gpon.notice('warn', E('p', {}, [ _('Copy %d of the boot settings is damaged. Repair rewrites it from the good copy.').format(bad[0].copy) ])));
					if (!EV.chosen)
						EV.mode = 'rebuild';
				}
				const refused = plan.refused && plan.refused !== 'calibration_not_verified' && plan.refused !== 'calibration_changed' ? plan.refused : null;
				if (refused)
					s3.push(E('p', { 'class': 'ppf-bad' }, [ envRefusal(refused) ]));
				else if (!verified)
					s3.push(E('p', { 'class': 'ppf-st' }, [ _('Test and Repair are available after step 2.') ]));
				else {
					s3.push(E('div', { 'class': 'ppf-choice', 'role': 'radiogroup', 'aria-label': _('Test the boot settings area') }, [
						[ 'envtest', _('Test (quick)') ], [ 'full', _('Test (five patterns)') ], [ 'rebuild', _('Repair (rewrite both copies)') ] ].map(function(m) {
						const id = 'ppf-env-' + m[0];
						return E('label', { 'for': id }, [ E('input', { 'type': 'radio', 'name': 'ppf-env', 'id': id, 'checked': EV.mode === m[0] ? 'checked' : null,
							'change': function() { EV.mode = m[0]; EV.chosen = true; } }), m[1] ]);
					})));
					s3.push(E('div', { 'class': 'ppf-bar' }, [ btn(_('Start…'), evConfirm, 'cbi-button-negative') ]));
				}
			}
			else if (!EV.error)
				s3.push(spinner(_('Reading…')));
		}
		steps.push(E('li', { 'class': verified ? '' : 'locked' }, s3));

		ppt.content(node, [
			E('ol', { 'class': 'ppf-steps' }, steps),
			E('p', { 'class': 'ppf-st' }, [ _('The whole area cannot be erased here. With both copies empty, starting the module requires a serial cable. Repair erases and rewrites one copy at a time so a valid copy remains.') ])
		]);
	}

	function evProgress(d) {
		const bl = d.blocks || [];
		return E('div', {}, [
			E('p', {}, [ spinner(d.mode === 'rebuild' ? _('Repairing the boot settings…') : _('Testing the boot settings area…')) ]),
			E('div', { 'class': 'ppf-blocks' }, bl.map(function(b) {
				return E('span', { 'class': b.result, 'title': roleWord(b.role) }, [ String(b.block) ]);
			})),
			gpon.notice('warn', E('p', {}, [ _('Do not power off the module until the test has finished.') ]))
		]);
	}

	function evResult(d) {
		const bl = (d.blocks || []).filter(function(b) { return b.result === 'failed'; });
		if (d.result === 'done')
			return gpon.notice('ok', E('p', {}, [ d.mode === 'rebuild' ? _('Both copies of the boot settings were rewritten and read back.')
				: _('Every block passed and both copies of the boot settings were rewritten and read back.') ]), { title: _('Last run') });
		if (d.result === 'failed')
			return gpon.notice('err', [ E('p', {}, [ _('The run stopped. The copy the module starts from is intact.') ]),
				bl.length ? E('ul', { 'class': 'ppf-list' }, bl.map(function(b) { return E('li', {}, [ _('block %d (%s): %s').format(b.block, roleWord(b.role), blockWhy(b.why)) ]); })) : '',
				(d.env_write && d.env_write.why) ? gpon.details(_('Technical details'), [ E('p', { 'class': 'ppf-st' }, [ d.env_write.why ]) ]) : '' ],
				{ title: _('Last run') });
		if (d.result === 'refused')
			return gpon.notice('warn', E('p', {}, [ envRefusal(d.refused) ]), { title: _('Last run') });
		return '';
	}

	function evLoad() {
		return L.resolveDefault(callEnvPlan(EV.mode === 'full', EV.mode === 'rebuild'), { error: 'rpc' }).then(function(r) {
			if (!r || r.error || !r.plan) {
				EV.error = rpcError(r);
				EV.plan = null;
				EV.last = null;
			}
			else {
				EV.error = null;
				EV.plan = r.plan;
				EV.last = r.last;
			}
			evPaint();
			const l = EV.last && EV.last.unit_env_envtest;
			const p = EV.plan && EV.plan.unit_env_envtest, g = p ? (p.gate || {}).state : null;
			const damaged = p && ((p.device || {}).copies || []).some(function(c) { return !c.valid; });
			if (!EV.told && o.onAttention && (damaged || g === 'downloaded' || g === 'verified' || (l && l.result && l.result !== 'planned'))) {
				EV.told = true;
				o.onAttention('env');
			}
			return !!(l && (l.result === 'running' || l.result === 'started'));
		});
	}

	function evDownload() {
		return L.resolveDefault(callCalDownload(), { error: 'rpc' }).then(function(r) {
			if (!r || r.error || typeof r.data !== 'string') {
				gpon.notify(false, rpcError(r));
				return;
			}
			gpon.saveFile('calibration-backup.txt', r.data + '\n', 'text/plain');
			EV.downloaded = true;
			EV.calMsg = null;
			return evLoad();
		});
	}

	function evVerify(file) {
		if (!file)
			return;
		if (file.size > 65536) {
			EV.calMsg = calRefusal('upload_too_big');
			EV.calKind = 'err';
			evPaint();
			return;
		}
		const rd = new FileReader();
		rd.onload = function() {
			let text = String(rd.result || '');
			L.resolveDefault(callCalVerify(text), { error: 'rpc' }).then(function(r) {
				const d = r && r.unit_env_calgate;
				if (!d) {
					EV.calMsg = rpcError(r);
					EV.calKind = 'err';
				}
				else if (d.result === 'verified') {
					EV.calMsg = _('The file matches this module\'s calibration.');
					EV.calKind = 'ok';
				}
				else {
					EV.calMsg = calRefusal(d.refused || 'upload_mismatch');
					EV.calKind = 'err';
				}
				return evLoad();
			});
		};
		rd.onerror = function() {
			EV.calMsg = calRefusal('upload_unreadable');
			EV.calKind = 'err';
			evPaint();
		};
		rd.readAsText(file);
	}

	function evConfirm() {
		const rebuild = EV.mode === 'rebuild', full = EV.mode === 'full';
		gpon.dialog({ title: rebuild ? _('Repair the boot settings?') : _('Test the boot settings area?'),
			body: [ E('p', {}, [ rebuild ? _('Each copy of the boot settings is erased and rewritten in turn, with the settings the module starts from.')
					: _('Every block of the area is tested, one half at a time; then both copies of the boot settings are rewritten with the same settings.') ]),
				E('p', {}, [ _('The module stays startable throughout. Do not power it off until the run has finished.') ]) ],
			actions: [ { label: _('Cancel'), cancel: true, cls: 'cbi-button' },
				{ label: rebuild ? _('Repair') : _('Start the test'), cls: 'cbi-button cbi-button-negative important', fn: function(dlg) {
					dlg.close();
					L.resolveDefault(callEnvGo(rebuild ? 'rebuild' : 'envtest', full), { error: 'rpc' }).then(function(r) {
						const d = r && r.unit_env_envtest;
						if (!d || d.result === 'refused') {
							EV.error = d ? envRefusal(d.refused) : rpcError(r);
							evPaint();
							return;
						}
						EV.error = null;
						return evLoad().then(function() { EV.poll.now(); });
					});
				} } ] });
	}

	function envArea() {
		if (!EV.node) {
			EV.node = E('div', { 'class': 'ppf ppf-env' });
			EV.poll = poller(EV.node, evLoad);
			evPaint();
			evLoad().then(function(again) { if (again) EV.poll.start(); });
		}
		else
			EV.poll.resume();
		return EV.node;
	}

	/* -------- the flash chip's own health */
	const HL = { node: null, doc: null, busy: null, error: null, label: null };

	function hlNum(v) { return (typeof v === 'number' && isFinite(v)) ? v : 0; }

	function hlReason(d) {
		switch (d.reason) {
		case 'debugfs_not_mounted': return _('The chip\'s health cannot be read now: the kernel\'s debug file system is not mounted.');
		case 'no_door': return _('This firmware\'s kernel cannot read the chip\'s health.');
		case 'no_permission': return _('The chip\'s health can only be read with administrator rights.');
		}
		return _('The chip\'s health cannot be read now.');
	}

	function hlScan(sc) {
		const kids = [];
		const fixed = hlNum(sc.eeccd) + hlNum(sc.eecc), units = hlNum(sc.units);
		/* the scanned range as a LABEL in front of whole sentences: a phrase inserted into a sentence would need another grammatical case
		   per sentence in Russian */
		const lbl = function(cls, text) {
			return E('p', cls ? { 'class': cls } : {}, [ E('strong', {}, [ (sc.mode === 'all' ? _('Whole chip') : _('Running image')) + ': ' ]), text ]);
		};
		if (sc.done === false)
			kids.push(lbl('ppf-warn', _('The scan did not finish; what it read is below.')));
		if (fixed === 0)
			kids.push(lbl('ppf-ok', _('No bit errors: %d areas of 16 bytes read, none needed a correction.').format(units)));
		else
			kids.push(lbl('ppf-warn', N_(fixed, 'The chip corrected %d bit error. The data is correct, but a bit may be weakening.',
				'The chip corrected %d bit errors. The data is correct, but some bits may be weakening.').format(fixed)));
		const notes = [];
		if (hlNum(sc.eccdi))
			notes.push(N_(hlNum(sc.eccdi), '%d area was written more than once, so the chip keeps no error code for it (normal for the settings stored in flash).',
				'%d areas were written more than once, so the chip keeps no error code for them (normal for the settings stored in flash).').format(hlNum(sc.eccdi)));
		if (hlNum(sc.unreadable))
			notes.push(N_(hlNum(sc.unreadable), '%d area could not be read.', '%d areas could not be read.').format(hlNum(sc.unreadable)));
		if (notes.length)
			kids.push(E('ul', { 'class': 'ppf-list' }, notes.map(function(n) { return E('li', {}, [ n ]); })));
		return kids;
	}

	function hlPaint() {
		const node = HL.node, d = HL.doc;
		if (!node)
			return;
		const kids = [];
		if (HL.error)
			kids.push(E('p', { 'class': 'ppf-bad' }, [ HL.error ]));
		if (d && d.available === false)
			kids.push(E('p', {}, [ hlReason(d) ]));
		else if (d) {
			/* a part the kernel's health reader does not know: its door says "unknown" and reads none of its registers; spi-nor
			   names it (sysfs_part) */
			const unread = (d.errors || []).indexOf('part_unknown') >= 0;
			const name = HL.label || (unread ? d.sysfs_part : d.part) || _('unknown');
			const el = d.err_latch || {};
			/* the chip's memory of a write or an erase that failed: not every part that has one also has error correction */
			const latch = function() {
				if (el.p_err === true || el.e_err === true)
					kids.push(E('p', { 'class': 'ppf-warn' }, [ (el.p_err === true && el.e_err === true) ? _('A failed write and a failed erase are latched in the chip.')
						: (el.p_err === true ? _('A failed write is latched in the chip.') : _('A failed erase is latched in the chip.')),
						' ', d.supported ? _('The system clears this after its own failures, so this one came from elsewhere (for example the boot loader).') : '' ]));
				else if (el.p_err === false && el.e_err === false)
					kids.push(E('p', { 'class': 'ppf-ok' }, [ _('No failed write or erase is latched in the chip.') ]));
			};
			if (d.supported) {
				kids.push(E('p', {}, [ _('Chip: %s, with its own error correction.').format(name) ]));
				latch();
				if (d.scan)
					kids.push.apply(kids, hlScan(d.scan));
			}
			else if (el.supported === true) {
				kids.push(E('p', {}, [ _('Chip: %s, without error correction of its own.').format(name) ]));
				latch();
			}
			else if (unread)
				kids.push(E('p', {}, [ _('Chip: %s. Its status registers were not read: the kernel\'s health reader does not know this chip.').format(name) ]));
			else
				kids.push(E('p', {}, [ _('Chip: %s. It has no error correction or error latch of its own to read; its status registers are below.').format(name) ]));
		}
		const bar = [];
		if (HL.busy)
			bar.push(spinner(HL.busy === 'all' ? _('Scanning the whole chip… (about 5 s)') : (HL.busy === 'linux' ? _('Scanning the running image… (about 1 s)') : _('Reading…'))));
		else if (d && d.supported) {
			bar.push(btn(_('Scan the running image'), function() { hlLoad('linux'); }, 'cbi-button-action'));
			bar.push(btn(_('Scan the whole chip'), function() { hlLoad('all'); }));
			bar.push(E('span', { 'class': 'ppf-st' }, [ _('Reads only; nothing is written.') ]));
		}
		else if (!d)
			bar.push(btn(_('Read the chip\'s health'), function() { hlLoad('none'); }, 'cbi-button-action'));
		if (bar.length)
			kids.push(E('div', { 'class': 'ppf-bar' }, bar));
		if (d && d.available !== false) {
			const rg = d.registers || {}, regs = [ 'sr1', 'sr2', 'sr3', 'cr1' ].filter(function(k) { return typeof rg[k] === 'number'; });
			const errs = (d.errors || []);
			kids.push(gpon.details(_('Technical details'), [ E('ul', { 'class': 'ppf-list' }, [
				d.jedec ? E('li', {}, [ _('JEDEC ID:'), ' ', E('code', {}, [ String(d.jedec) ]) ]) : '',
				regs.length ? E('li', {}, [ _('Status registers:'), ' ', E('code', {}, [ regs.map(function(k) { return k.toUpperCase() + ' 0x' + ('0' + rg[k].toString(16)).slice(-2); }).join(' · ') ]) ]) : '',
				d.unique_id ? E('li', {}, [ _('Factory unique ID:'), ' ', E('code', {}, [ String(d.unique_id) ]) ]) : '',
				errs.length ? E('li', {}, [ _('Reported:'), ' ', E('code', {}, [ errs.join(', ') ]) ]) : '',
				(typeof d.cost_ms === 'number') ? E('li', { 'class': 'ppf-st' }, [ _('Read in %s s.').format((d.cost_ms / 1000).toFixed(1)) ]) : ''
			]) ]));
		}
		ppt.content(node, kids);
	}

	function hlLoad(scan) {
		HL.busy = scan;
		HL.error = null;
		hlPaint();
		return L.resolveDefault(callHealth(scan), null).then(function(d) {
			HL.busy = null;
			if (!d || d.error)
				HL.error = (d && d.error === 'timeout') ? _('The chip did not answer in time; nothing was changed.') : _('The chip\'s health could not be read.');
			else {
				const keep = HL.doc && HL.doc.scan;
				HL.doc = d;
				if (!d.scan && keep)
					d.scan = keep;	/* a plain re-read keeps the last scan on screen */
			}
			hlPaint();
		});
	}

	function health() {
		if (!HL.node) {
			HL.node = E('div', { 'class': 'ppf ppf-health' });
			gpon.flashPart().then(function(f) { if (f && f.label) { HL.label = f.label; hlPaint(); } });
			hlLoad('none');
		}
		return HL.node;
	}

	/* -------- the boot loader area (read only) */
	const BL = { node: null, busy: false, doc: null, sid: null, error: null };

	function blPaint() {
		const node = BL.node;
		if (!node)
			return;
		const kids = [ E('p', {}, [ _('The first 256 KiB of flash contain U-Boot, which starts the module. Recovery over the serial cable depends on U-Boot, so this firmware never writes it or runs a write test. The check compares it with known boot loaders.') ]) ];
		const u = BL.doc && BL.doc.doc && BL.doc.doc.uboot_inspect;
		if (BL.error)
			kids.push(E('p', { 'class': 'ppf-bad' }, [ BL.error ]));
		else if (u) {
			const used = u.digest && u.digest.used, known = gpon.ubootBuild(BL.sid), b = (u.banners || [])[0] || {};
			kids.push(known ? gpon.notice('ok', E('p', {}, [ known === true ? _('Intact: it matches a known boot loader.') : _('Intact: it matches a known boot loader (%s).').format(known) ]))
				: known === false ? gpon.notice('warn', E('p', {}, [ _('Unrecognised boot loader: its bytes match no known build. It may be another maker\'s build, or damaged; the module starts as long as the boot loader runs.') ]))
				: E('p', {}, [ _('Could not check against known builds: module identification returned no boot loader reading.') ]));
			kids.push(E('ul', { 'class': 'ppf-list' }, [
				E('li', {}, [ _('Version:'), ' ', u.version || b.release || _('unknown') ]),
				typeof u.used_bytes === 'number' ? E('li', {}, [ _('Bytes in use:'), ' ', String(u.used_bytes), ' / ', String(u.dev_bytes || 262144) ]) : '',
				used ? E('li', {}, [ 'MD5:', ' ', E('code', {}, [ String(used.md5).replace(/^md5:/, '') ]) ]) : ''
			]));
		}
		const bar = [];
		if (BL.busy)
			bar.push(spinner(_('Reading the boot loader…')));
		else
			bar.push(btn(u ? _('Check again') : _('Check (read only)'), blLoad, 'cbi-button-action'), E('span', { 'class': 'ppf-st' }, [ _('Reads only; nothing is written.') ]));
		kids.push(E('div', { 'class': 'ppf-bar' }, bar));
		ppt.content(node, kids);
	}

	function blLoad() {
		BL.busy = true;
		BL.error = null;
		blPaint();
		return Promise.all([ L.resolveDefault(callUbootInspect(), null), gpon.stickId() ]).then(function(r) {
			const d = r[0];
			BL.busy = false;
			BL.sid = r[1];
			if (!d || d.error || !(d.doc && d.doc.uboot_inspect))
				BL.error = _('The boot loader could not be read (%s).').format((d && d.error) || _('no answer'));
			else
				BL.doc = d;
			blPaint();
		});
	}

	function bootLoader() {
		if (!BL.node) {
			BL.node = E('div', { 'class': 'ppf ppf-bootloader' });
			blPaint();
		}
		return BL.node;
	}

	return { check: check, freeSlot: freeSlot, bootLoader: bootLoader, envArea: envArea, health: health };
}

return baseclass.extend({
	tools: tools
});
