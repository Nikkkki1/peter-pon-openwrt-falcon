// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require rpc';
'require ui';
'require tools.pp_theme as ppt';
'require tools.gpon as gpon';
'require tools.pp_flash_words as ppfw';


const callUpgradePlan = rpc.declare({ object: 'luci.gpon', method: 'flash_upgrade_plan', params: [ 'settings', 'replace_other' ] });
const callUpgradeStart = rpc.declare({ object: 'luci.gpon', method: 'flash_upgrade_start', params: [ 'confirm', 'settings', 'replace_other' ], nobatch: true });
const callStartPlan = rpc.declare({ object: 'luci.gpon', method: 'flash_start_plan', params: [ 'settings' ] });
const callStart = rpc.declare({ object: 'luci.gpon', method: 'flash_start', params: [ 'confirm', 'settings' ], nobatch: true });
const callJob = rpc.declare({ object: 'luci.gpon', method: 'flash_job_status' });
const callMap = rpc.declare({ object: 'luci.gpon', method: 'flash_map' });
const callReboot = rpc.declare({ object: 'luci.gpon', method: 'reboot', params: [ 'confirm', 'reason' ] });

function P(t, cls) { return E('p', cls ? { 'class': cls } : {}, [ t ]); }

function refusalText(r) {
	return ppfw.text(r && r.code, r && r.text);
}

/* a firmware in few words: ours by its release, another by what its image header says */
function fwName(x, fallback) {
	return (x && x.revision) ? 'Peter-Pon ' + x.revision : (x && x.name) || fallback;
}

function jobOf(r) {
	return (r && r.flash_map && r.flash_map.job) || null;
}

/* why a job did not start or did not finish, in words */
function jobError(r) {
	const job = jobOf(r) || (r && r.verb ? r : null);
	if (!job)
		return _('The module did not answer.');
	if (Array.isArray(job.refused) && job.refused.length)
		return refusalText(job.refused[0]);
	return job.error || _('unknown error');
}

function phaseText(phase) {
	switch (phase) {
	case 'settings_check': return _('checking the settings');
	case 'invalidate': return _('marking the slot not valid');
	case 'erase': return _('erasing');
	case 'copy': return _('writing the firmware');
	case 'settings': return _('adding the settings');
	case 'settings_write': return _('writing the settings');
	case 'verify': return _('checking what was written');
	case 'validate': return _('marking the slot valid');
	case 'marker': return _('saving the settings');
	case 'layout': return _('writing the new sizes');
	case 'restart': return _('restarting');
	case 'done': return _('done');
	}
	return phase || '';
}

function percent(job) {
	if (job && job.percent != null)
		return Math.max(0, Math.min(100, +job.percent));
	const pr = (job && job.progress) || {};
	return (pr.total > 0) ? Math.round(100 * pr.done / pr.total) : null;
}

let styled = false;
function injectStyle() {
	if (styled)
		return;
	styled = true;
	document.head.appendChild(E('style', {}, [ [
		'.gsj-bar { height:10px; border-radius:5px; background:var(--background-color-low, rgba(127,127,127,.18)); overflow:hidden; margin:.5em 0 }',
		'.gsj-bar > span { display:block; height:100%; background:var(--primary-color-high, #1976d2) }',
		'.gsj-way { display:flex; gap:.7em; align-items:flex-start; padding:.7em .8em; margin:.5em 0; border:1px solid var(--border-color-medium, rgba(127,127,127,.4)); border-radius:8px; cursor:pointer }',
		'.gsj-way > input { flex:none; margin:.25em 0 0 }',
		'.gsj-way > span { flex:1 1 auto }',
		'.gsj-way.gsj-off { cursor:default }',
		'.gsj-more { margin:.2em 0 .6em 2em }',
		'.gsj-more label { display:flex; gap:.6em; align-items:flex-start }',
		'.gsj-sub { opacity:.85 }'
	].join('\n') ]));
}

function bar(job) {
	injectStyle();
	const pct = percent(job);
	if (pct == null)
		return '';
	const left = (job.seconds > 0) ? Math.ceil(job.seconds * (100 - pct) / 100) : 0;
	return E('div', {}, [
		E('div', { 'class': 'gsj-bar', 'role': 'progressbar', 'aria-valuenow': String(pct), 'aria-valuemin': '0', 'aria-valuemax': '100' },
			[ E('span', { 'style': 'width:' + pct + '%' }) ]),
		E('div', { 'class': 'gsj-sub' }, [ left ? _('%d %%, about %d s left').format(pct, left) : _('%d %%').format(pct) ])
	]);
}

/* one answer missing is a busy module, not the job's end: six in a row (9 s) are */
function watch(paint, left) {
	let silent = 0, last = { state: 'none', job: null };
	const step = function() {
		if (left && left())
			return last;
		return L.resolveDefault(callJob(), null).then(function(r) {
			if (!r) {
				if (++silent >= 6)
					return last;
			}
			else {
				silent = 0;
				last = { state: r.state, job: jobOf(r.doc) || (r.doc && r.doc.job) || null };
				paint(last.state, last.job || {});
				if (r.state !== 'running')
					return last;
			}
			return new Promise(function(res) { window.setTimeout(res, 1500); }).then(step);
		});
	};
	return step();
}

/* ways: [ { id, title, text, off } ]; pick(id) at a choice; a way that cannot be taken shows why */
function chooser(name, ways, pick) {
	injectStyle();
	return E('div', { 'role': 'radiogroup' }, ways.map(function(w) {
		const i = E('input', { 'type': 'radio', 'name': name, 'value': w.id, 'disabled': w.off ? '' : null, 'checked': w.on ? '' : null,
			'change': function() { pick(w.id); } });
		return E('div', { 'data-way': w.id }, [
			E('label', { 'class': 'gsj-way' + (w.off ? ' gsj-off' : '') }, [ i, E('span', {}, [ E('strong', {}, [ w.title ]), E('br') ].concat(w.off || w.text)) ]),
			w.more || ''
		]);
	}));
}

/* ---------------------------------------------------------------- the restart into the other slot */
function restarting() {
	gpon.dialog({ title: _('Restarting…'), body: E('p', { 'class': 'spinning' }, [ _('The module is restarting; this page reloads when it answers again.') ]) });
	ui.awaitReconnect();
	return true;
}

function startNow(how, name) {
	const failed = function(why) {
		gpon.dialog({ title: _('The other firmware was not started'), body: [ P(why), P(_('The module keeps running this firmware.')) ],
			actions: [ { label: _('Close'), cancel: true } ] });
		return false;
	};
	gpon.dialog({ title: _('Starting %s').format(name), body: E('p', { 'class': 'spinning' }, [ how === 'today' ? _('Saving the settings into the other slot…') : _('Setting the slot to start…') ]) });
	return L.resolveDefault(callStart('start', how === 'own' ? 'own' : 'today'), null).then(function(r) {
		const job = jobOf(r);
		if (!job || (job.refused && job.refused.length))
			return failed(jobError(r));
		if (how === 'own') {
			if (job.state !== 'restart_needed')
				return failed(jobError(r));
			return callReboot('reboot', 'partition').then(function(b) { return (b && b.ok) ? restarting() : failed((b && b.error) || _('unknown error')); });
		}
		return watch(function() {}).then(function(e) {
			/* the module can be gone before it says so: a job that was running and answers no more is the restart */
			if ((e.job && e.job.state === 'restarting') || e.state === 'running')
				return restarting();
			return failed(jobError(e.job));
		});
	});
}

/* the label of a model of this firmware's library, for a name the other firmware does not know */
function modelLabel(name) {
	return L.resolveDefault(gpon.callProfileLibrary(), null).then(function(a) {
		let d = null;
		try { d = JSON.parse((a || {}).doc); } catch (e) { }
		const x = (((d || {}).devices) || []).filter(function(m) { return m && m.name === name; })[0];
		return (x && x.label) || name;
	});
}

/* o.fresh: the image just written with the current settings (true) or without them ('bare'): nothing to choose */
function startDialog(o) {
	const map = o.map || {}, other = map.other || {}, rf = map.refused || {};
	const no = function(a) { return (rf[a] && rf[a].length) ? refusalText(rf[a][0]) : null; };
	const name = fwName(other, other.slot != null ? 'image' + other.slot : _('the other firmware'));
	/* our settings mean nothing to a firmware that is not ours */
	const foreign = other.holds === 'other';
	const today = no('start_today') || (foreign ? _('That firmware is not ours: it cannot use these settings.') : null), own = no('start_own');
	let how = (o.fresh === 'bare' || foreign) ? 'own' : !today ? 'today' : 'own';
	if (how === 'own' && own)
		how = null;
	return (foreign || o.fresh === 'bare' ? Promise.resolve(null) : L.resolveDefault(callStartPlan('today'), null)).then(function(r) {
		const miss = (((jobOf(r) || {}).models || {}).missing || [])[0];
		return miss ? modelLabel(miss) : null;
	}).then(function(miss) {
		const lacks = miss ? E('p', { 'class': 'alert-message warning' }, [ _('That firmware does not have the ONT model set here (%s). The line may not come up with it.').format(miss) ]) : null;
		const picked = function() { if (lacks) lacks.hidden = (how !== 'today'); };
		const body = [];
		if (o.fresh)
			body.push(P(_('%s is written into the other slot and checked.').format(name)));
		body.push(P(_('The module restarts into it now and starts it from then on. The line is down during the restart. The running firmware stays in its slot.')));
		if (!o.fresh)
			body.push(chooser('gsj-start', [
				{ id: 'today', title: _('With the current settings'), text: _('They replace the settings stored with that firmware.'), off: today, on: how === 'today' },
				{ id: 'own', title: _('With its own settings'), text: _('The settings stored with that firmware. Later changes are not in them.'), off: own, on: how === 'own' }
			], function(id) { how = id; picked(); }));
		if (lacks)
			body.push(lacks);
		picked();
		return new Promise(function(resolve) {
			let gone = false;
			gpon.dialog({ title: _('Start %s?').format(name), body: body, onClose: function() { if (!gone) resolve(false); },
				actions: [ { label: o.fresh ? _('Later') : _('Cancel'), cancel: true },
					{ label: _('Restart into it'), cls: 'cbi-button-action important', disabled: !how, fn: function() { gone = true; resolve(startNow(how, name)); } } ] });
		});
	});
}

/* ---------------------------------------------------------------- where an uploaded image goes */
/* left(): the window was closed while the job runs: the page's notice takes over */
function writing(name, keep, left) {
	const box = E('div', {});
	const show = function(state, job) {
		ppt.content(box, [ P(state === 'running' && job.phase ? _('Now: %s').format(phaseText(job.phase)) : _('Starting…'), 'gsj-sub'), bar(job) ]);
	};
	let open = true;
	show('none', {});
	gpon.dialog({ title: _('Writing %s into the other slot').format(name), onClose: function() { if (open) { open = false; left(); } },
		body: [ P(_('The module keeps working. The writing goes on when you close this window; this page shows it.')), box ],
		actions: [ { label: _('Close'), cancel: true } ] });
	return watch(show, function() { return !open; }).then(function(e) {
		const done = e.job && e.job.state === 'done';
		if (!open)
			return done;
		open = false;
		if (!done) {
			gpon.dialog({ title: _('The firmware was not written'), body: [ P(jobError(e.job)), P(_('The module keeps running this firmware.')) ],
				actions: [ { label: _('Close'), cancel: true } ] });
			return false;
		}
		return L.resolveDefault(callMap(), null).then(function(m) {
			return startDialog({ map: (m && m.flash_map && m.flash_map.map) || {}, fresh: keep ? true : 'bare' });
		});
	});
}

/* false: this module has nothing to choose (one slot, a RAM boot, an image LuCI's own dialog has to judge) */
const NO_CHOICE = [ 'one_slot', 'single_slot', 'ram_boot', 'no_mtd', 'no_uboot_mtdparts', 'running_unknown', 'layout_unsupported', 'image' ];

function upgradeDialog(o) {
	const plan = o.plan;
	const job = jobOf(plan), map = (plan && plan.flash_map && plan.flash_map.map) || {};
	const refused = (job && job.refused) || [];
	if (!job || !job.image || refused.some(function(r) { return NO_CHOICE.indexOf(r.code) >= 0; }))
		return Promise.resolve(false);
	const other = job.other || map.other || {}, foreign = refused.some(function(r) { return r.code === 'other_firmware'; });
	const hard = refused.filter(function(r) { return r.code !== 'other_firmware'; })[0];
	const name = fwName(job.image, _('this image')), slot = 'image' + (job.target != null ? job.target : other.slot);
	const holds = fwName(other, null);
	let way = null;
	const keep = E('input', { 'type': 'checkbox', 'checked': '' });
	const yes = E('input', { 'type': 'checkbox', 'change': function() { ready(); } });
	const more = E('div', { 'class': 'gsj-more', 'hidden': '' }, [
		E('label', {}, [ keep, E('span', {}, [ _('Keep the settings') ]) ]),
		foreign ? E('label', {}, [ yes, E('span', {}, [ _('Replace the firmware there, which is not ours: %s').format(holds || slot) ]) ]) : ''
	]);
	const secs = (job.seconds > 0) ? _('The module keeps working while it is written (about %d s). Then you restart into it when you want.').format(job.seconds)
		: _('The module keeps working while it is written. Then you restart into it when you want.');
	const go = { label: _('Continue'), cls: 'cbi-button-action important', disabled: true };
	let dlg = null;
	const ready = function() {
		go.disabled = !(way === 'over' || (way === 'other' && (!foreign || yes.checked)));
		if (dlg)
			dlg.busy(false);
	};
	return new Promise(function(resolve) {
		let gone = false;
		go.fn = function() {
			gone = true;
			if (way === 'over')
				return resolve(o.over());
			const k = !!keep.checked;
			dlg.busy(true);
			return resolve(L.resolveDefault(callUpgradeStart('upgrade', k, foreign), null).then(function(r) {
				const j = jobOf(r);
				if (j && j.state === 'running')
					return writing(name, k, o.left).then(function() { return true; });
				gpon.dialog({ title: _('The firmware was not written'), body: P(jobError(r)), actions: [ { label: _('Close'), cancel: true } ] });
				return true;
			}));
		};
		dlg = gpon.dialog({ title: _('Install the firmware %s').format(name), onClose: function() { if (!gone) { o.cancel(); resolve(true); } },
			body: [
				chooser('gsj-way', [
					{ id: 'other', title: _('Into the other slot'), off: hard ? refusalText(hard) : null, more: more,
						text: [ secs, ' ', _('The running firmware stays as the one to go back to.') ].concat(
							holds ? [ E('br'), E('span', { 'class': 'gsj-sub' }, [ _('Replaces %s in %s.').format(holds, slot) ]) ] : []) },
					{ id: 'over', title: _('Over the running version'),
						text: _('The line is down until the image is written and the module has restarted. The other slot stays as it is.') }
				], function(id) {
					way = id;
					more.hidden = (id !== 'other');
					ready();
				}),
				P(_('Languages and packages you added are not in an image: install them again after the restart.'), 'gsj-sub')
			],
			actions: [ { label: _('Cancel'), cancel: true }, go ] });
	});
}

/* ---------------------------------------------------------------- the notice above a page */
function jobNotice(box) {
	return L.resolveDefault(callJob(), null).then(function(r) {
		const first = jobOf(r && r.doc);
		if (!first || first.verb !== 'upgrade')
			return;
		const name = fwName(first.image, _('The new firmware'));
		const paint = function(state, job) {
			if (state === 'running')
				ppt.content(box, gpon.notice('info', [ P(_('%s is being written into the other slot: %s.').format(name, phaseText(job.phase))), bar(job) ]));
		};
		const end = (r.state === 'running') ? watch(paint) : Promise.resolve({ state: r.state, job: first });
		return end.then(function(e) {
			if (!e.job || e.job.state !== 'done') {
				ppt.content(box, (e.job && (e.state === 'died' || [ 'failed', 'interrupted' ].indexOf(e.job.state) >= 0))
					? gpon.notice('err', P(_('%s was not written into the other slot: %s').format(name, e.state === 'died' ? _('the job ended without a word') : jobError(e.job)))) : '');
				return;
			}
			return L.resolveDefault(callMap(), null).then(function(m) {
				const map = (m && m.flash_map && m.flash_map.map) || {}, bare = !((e.job.settings || {}).included);
				const no = ((map.refused || {})[bare ? 'start_own' : 'start_today'] || []).length;
				ppt.content(box, no ? '' : gpon.notice('ok', [ P(_('%s is in the other slot, checked and ready.').format(fwName(map.other, name))),
					E('div', {}, [ E('button', { 'type': 'button', 'class': 'btn cbi-button-action important',
						'click': function() { return startDialog({ map: map, fresh: bare ? 'bare' : true }); } }, [ _('Restart into it…') ]) ]) ]));
			});
		});
	});
}

return baseclass.extend({
	callUpgradePlan: callUpgradePlan,
	refusalText: refusalText,
	jobError: jobError,
	phaseText: phaseText,
	bar: bar,
	watch: watch,
	restarting: restarting,
	startDialog: startDialog,
	upgradeDialog: upgradeDialog,
	jobNotice: jobNotice
});
