// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require tools.pp_theme as ppt';
'require ui';
'require fs';
'require form';
'require tools.gpon as gpon';
'require uci';
'require tools.pp_report as ppr';

'require rpc';


/* the AI agent and Monitoring cards: omci.agent page_keys (the ACL's write half) holds the text to paste with the agent's own
 * login and the monitoring key; a login that may only read asks page, which holds neither (the cards then say who may see
 * them) */
const callAgentPageKeys = rpc.declare({ object: 'omci.agent', method: 'page_keys', params: [ 'address', 'last' ] });
function agentPage() {
	const call = (L.hasViewPermission() === true) ? callAgentPageKeys : gpon.callAgentPage;
	return L.resolveDefault(call(window.location.hostname, 5), null);
}
/* the OMCI recording's downloads (moved from the Connection page: everything that leaves the module is downloaded here) */
const callTrace = rpc.declare({ object: 'luci.gpon', method: 'trace_get', params: [ 'format', 'last', 'mask' ] });
const callPcap = rpc.declare({ object: 'luci.gpon', method: 'trace_pcap' });
const copyButton = ppr.copyButton, fmtKB = ppr.fmtKB;

/* a rendered LuCI form's checkboxes drawn as the page's switches (gpon.switchCtl's look); the input stays LuCI's, so the footer
 * saves it as before */
function asSwitches(node) {
	node.querySelectorAll('.cbi-value-field').forEach(function(f) {
		if (f.querySelector('input[type="checkbox"]'))
			f.classList.add('gpa-switch');
	});
	return node;
}

/* the page's own layout: the two cards side by side on a wide screen, stacked on a phone; theme colours from the gpa- tokens */
let loggerStyled = false;
function injectLoggerStyle() {
	if (loggerStyled)
		return;
	loggerStyled = true;
	document.head.appendChild(E('style', {}, [ [
		'.gpl .gpl-steps { margin:1em 0 }',
		'.gpl .gpl-cards { display:flex; flex-wrap:wrap; gap:1em; margin:1em 0 }',
		'.gpl .gpl-cards > .gpl-card { flex:1 1 19em; min-width:0 }',
		'.gpl .gpl-cards > .gpl-card:has(.gpl-mon) { flex-basis:100%; order:1 }',
		'.gpl .gpl-card .cbi-section, .gpl .gpl-card .cbi-map { margin:0; padding:0; border:0; box-shadow:none; background:none }',
		'.gpl .gpl-dl { display:flex; flex-wrap:wrap; gap:.5em; margin-top:.6em }',
		'.gpl .gpl-card .cbi-value { display:flex; align-items:center; justify-content:flex-start; gap:.6em; padding:.45em 0; margin:0; border:0 }',
		'.gpl .gpl-card .cbi-value > * { flex:0 0 auto }',
		'.gpl .gpl-card .gpa-switch label { display:none !important }',
		/* footstrap (and themes like it) hide the checkbox and draw a box on its label: the switch IS the input here */
		'.gpl .gpl-card .gpa-switch input[type="checkbox"] { position:relative !important; opacity:1 !important; visibility:visible !important; display:inline-block !important; width:44px !important; height:24px !important; flex:0 0 auto }',
		'.gpl .gpl-card .cbi-value-title { width:auto !important; float:none !important; padding:0 !important; margin:0; text-align:left !important; font-weight:600; order:2 }',
		'.gpl .gpl-card .cbi-value-field { width:auto !important; float:none !important; padding:0 !important; margin:0 !important; order:1 }',
		'.gpl .gpl-card .cbi-value-description { display:none }',
		'.gpl .gpl-row { display:flex; flex-wrap:wrap; gap:.6em; align-items:center; margin:.55em 0 }',
		'.gpl .gpl-row-top { justify-content:space-between }',
		'.gpl .gpl-muted { opacity:.75; margin:.4em 0 }',
		'.gpl .gpl-prompt { white-space:pre-wrap; word-break:break-word; font-size:.86em; line-height:1.45; padding:.7em .85em; margin:.4em 0 .8em; border-radius:8px; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); background:var(--background-color-low, rgba(127,127,127,.08)); max-height:24em; overflow:auto }',
		'.gpl .gpl-list { margin:.3em 0 .3em 1.2em; padding:0 } .gpl .gpl-list li { margin:.2em 0 }',
		'.gpl .gpl-privacy { display:flex; align-items:center; gap:.35em; flex-wrap:wrap; margin:.3em 0 .9em }',
		'.gpl .gpa-details { margin:.8em 0 }',
		/* the monitoring card: label over value (a narrow card), the key broken anywhere rather than past the card's edge */
		'.gpl .gpl-kv { margin:.45em 0 } .gpl .gpl-kv-l { font-size:.85em; opacity:.75 }',
		'.gpl .gpl-kv-v { display:flex; flex-wrap:wrap; align-items:center; gap:.5em } .gpl .gpl-kv-v code { word-break:break-all }',
		'.gpl .gpl-prompt.gpl-nowrap { white-space:pre; word-break:normal; overflow-x:auto }'
	].join('\n') ]));
}

function fmtDur(s) {
	if (s == null || isNaN(s) || s < 0)
		return _('unknown');
	s = Math.round(s);
	if (s < 60)
		return _('%d s').format(s);
	if (s < 3600)
		return _('%d min %02d s').format(Math.floor(s / 60), s % 60);
	return _('%d h %02d min').format(Math.floor(s / 3600), Math.floor(s / 60) % 60);
}

function badge(cls, text) {
	return E('span', { 'class': 'gpon-badge ' + cls }, [ text ]);
}

/* the readiness verdict -> [badge class, badge text, sentence] */
function verdictText(st, now) {
	const left = (st.ready_at_up >= 0) ? st.ready_at_up - now : null;
	switch (st.state) {
	case 'starting':
		return [ '', _('Starting'), _('The first snapshot is being taken.') ];
	case 'baseline':
		if (st.dark_since_up < 0)
			return [ 'warn', _('Waiting for a PON reading'),
				_('The ONU is neither dark (O1) nor lit yet, or the driver did not answer. The baseline clock starts at the first O1 reading.') ];
		return [ 'warn', _('Recording the dark baseline'),
			_('%s of the 5-minute fibre-dark baseline recorded. Keep the fibre unplugged until it is complete.').format(fmtDur(now - st.dark_since_up)) ];
	case 'wait_fibre':
		if (st.baseline_kept === 0)
			return [ 'err', _('Baseline lost, waiting for fibre'),
				_('The dark baseline was recorded, then deleted. Stop and start the logger with the fibre unplugged to record it again.') ];
		return [ 'warn', _('Baseline complete, waiting for fibre'),
			_('Dark baseline complete. Connect the fibre now. The capture finishes 20 minutes after first light if the ONU reaches O5, or 5 minutes after first light otherwise.') ];
	case 'ranging':
		return [ 'warn', _('Fibre lit, not yet in O5'),
			_('First light was detected %s ago. If the ONU does not reach O5, recording finishes in %s. If it reaches O5, recording finishes 20 minutes after first light.').format(fmtDur(now - st.light_up), fmtDur(left)) ];
	case 'no_o5':
		return [ 'ok', _('Ready (O5 not reached)'),
			_('The ONU saw light but did not reach O5 within 5 minutes. Waiting longer adds nothing: download the report.') ];
	case 'o5_settling':
		return [ 'warn', _('In service, collecting'),
			_('O5 reached. The capture is ready in %s (20 minutes after first light).').format(fmtDur(left)) ];
	case 'ready':
		return [ 'ok', _('Ready'),
			_('O5 reached and 20 minutes have passed since first light. Download the report.') ];
	}
	return [ '', _('N/A'), '' ];
}

return view.extend({
	load: function() {
		return Promise.all([
			L.resolveDefault(gpon.callLoggerStatus(), {}),
			agentPage(),
			/* the OMCI log card's settings: Expert mode only (gpon.ui.expert; gpon loaded) — their help texts (gpon.keyText) read
			 * only then */
			gpon.loadMode().then(function(expert) { return expert === true ? gpon.loadKeyForms().then(function() { return true; }) : expert; })
		]);
	},

	/* ---------------------------------------------------------------- status rows */
	statusRows: function(r) {
		const st = r.status || null, now = +r.now_up || 0, rows = [];

		rows.push([ _('Logger'),
			E('span', {}, [
				(r.running && this.stopping) ? badge('warn', _('Stopping: packing the report…'))
					: r.running ? badge('ok', _('Running')) : badge('err', _('Stopped')), ' ',
				r.boot_enabled ? _('starts at boot') : _('does not start at boot'),
				(!r.uci_enabled) ? E('em', {}, [ ' — ', _('switched off in its settings') ]) : ''
			]),
			_('Running shows whether the logger is active now. "Starts at boot" shows whether it starts automatically. System → Startup has the same switch.') ]);

		if (!r.installed) {
			rows.push([ _('Capture'), badge('err', _('Not installed')), null ]);
			return rows;
		}
		if (!st) {
			rows.push([ _('Capture'), _('No state yet: the logger has not run since boot.'), null ]);
			return rows;
		}

		const v = verdictText(st, now);
		rows.push([ _('Capture'),
			E('span', {}, [ badge(v[0], v[1]), ' ', v[2], st.stale ? E('em', {}, [ ' ', _('(last state before the logger stopped)') ]) : '' ]),
			_('Whether the log holds enough to diagnose a fibre attempt: 5 minutes of dark baseline, then 20 minutes after first light if the ONU reaches O5 (5 minutes if it does not).') ]);

		const left = (st.ready_at_up >= 0) ? Math.max(0, st.ready_at_up - now) : null;
		rows.push([ _('Time until ready'),
			st.ready ? _('none, it is ready') :
			st.stale ? _('the logger is stopped: start it to continue the capture') :
			(left != null) ? fmtDur(left) :
			(st.baseline_at_up >= 0 && now < st.baseline_at_up) ? _('baseline complete in %s, then it waits for the fibre').format(fmtDur(st.baseline_at_up - now)) :
			_('starts when the fibre is plugged in'),
			_('The countdown starts at first light. Without light, the dark baseline takes 5 minutes. The logger then waits for light.') ]);

		const dk = [];
		/* "recorded" and "still in the log" are two facts — baseline_kept 0 = recorded, then deleted (baseline_lost says why) */
		const lost = st.dark_ok && st.baseline_kept === 0;
		const okBadge = function() { return lost ? badge('err', _('lost')) : badge('ok', _('complete')); };
		if (st.light_up >= 0)
			dk.push(st.dark_ok ? okBadge() : badge('warn', _('missing')), ' ',
				_('%s without light recorded before first light (5 min needed).').format(fmtDur(st.dark_before_s)));
		else if (st.dark_since_up >= 0)
			dk.push(st.dark_ok ? okBadge() : badge('warn', _('recording')), ' ',
				_('%s without light so far.').format(fmtDur(now - st.dark_since_up)));
		else
			dk.push(_('not started'));
		if (lost)
			dk.push(E('br'), E('em', {}, [ st.baseline_lost === 'memory' ? _('The dark baseline was deleted because the module ran out of memory. Download the report now if needed. To record a new one, unplug the fibre and restart the logger.')
				: st.baseline_lost === 'cap' ? _('It was recorded, then deleted to keep the log within its size limit.')
				: _('It was recorded, then deleted from the log by hand.') ]));
		if (st.light_up >= 0 && !st.dark_ok)
			dk.push(E('br'), E('em', {}, [ _('The fibre was already lit when logging started, or was plugged in too soon. For a baseline: unplug the fibre, stop and start the logger, wait 5 minutes, plug it in.') ]));
		rows.push([ _('Dark baseline'), E('span', {}, dk),
			_('Readings with the fibre unplugged (ONU in O1). Without them, every reading taken on fibre has two possible causes and cannot be attributed.') ]);

		rows.push([ _('PON state now'),
			E('span', {}, [ (st.ploam >= 0) ? gpon.ponBadge(st.ploam) : badge('', _('N/A')), ' ', st.lit ? _('light') : ((st.ploam == 1) ? _('dark') : '') ]),
			_('The ONU activation state in the latest snapshot. Light is judged from the PLOAM state and downstream sync, not from the LOS flag.') ]);

		if (st.light_up >= 0) {
			const tl = [ _('first light %s ago').format(fmtDur(now - st.light_up)) ];
			if (st.o5_first_up >= 0)
				tl.push(_('O5 reached %s after light').format(fmtDur(st.o5_first_up - st.light_up)),
					_('%s in O5').format(fmtDur(st.o5_total_s)),
					_('O5 lost: %d').format(st.o5_losses || 0));
			else
				tl.push(_('O5 not reached; highest state O%d').format(st.max_ploam >= 0 ? st.max_ploam : 1));
			if (st.attempts > 1)
				tl.push(_('attempt %d (the fibre was unplugged for 5 minutes or more before this one)').format(st.attempts));
			rows.push([ _('Fibre attempt'), tl.join(' · '),
				_('An attempt begins at first light after the logger starts or after 5 minutes without light. A brief loss of O5 counts as "O5 lost" within the same attempt.') ]);
		}

		/* the full set (the slow tier): every Nth snapshot when slow_every > 0; with it off (slow_every 0), once per dark stretch, 5 minutes
		 * into it (the dark baseline; never while the fibre is lit) */
		const slow = +st.slow_every || 0;
		const ranFor = fmtDur((st.stale ? st.now_up : now) - st.started_up), snaps = (st.tick || 0) + 1;
		rows.push([ st.stale ? _('Ran for') : _('Running for'),
			slow ? _('%s, %d snapshots, one every %d s (full set every %d s)').format(ranFor, snaps, st.interval, st.interval * slow)
				: _('%s, %d snapshots, one every %d s (full set only while the fibre is dark)').format(ranFor, snaps, st.interval),
			slow ? _('Every snapshot records the PLOAM/GTC state, optics, alarms, IRQs and the new kernel and system log lines; once every %d snapshots the full set adds counters, configuration and /proc dumps.').format(slow)
				: _('Each snapshot records PLOAM/GTC state, optics, alarms, IRQs and new kernel and system log lines. The logger adds counters, configuration and /proc dumps once, 5 minutes into each period without light, never while the fibre is lit.') ]);

		const cap = +st.cap_kb || 0, used = +st.tree_kb || 0;
		const run_s = now - st.started_up, grown = used - (+st.tree_kb0 || 0);
		let sz = _('%s of %s').format(fmtKB(used), fmtKB(cap));
		if (!st.evicted && cap > 0 && grown > 0 && run_s > 60)
			sz += ' · ' + _('full in about %s').format(fmtDur((cap - used) / (grown / run_s)));
		rows.push([ _('Log size'), sz,
			_('The snapshots live in RAM (/tmp). At the size cap the oldest are deleted first, so a long run keeps its most recent part.') ]);

		let hist;
		if (!st.evicted)
			hist = _('everything since the logger started');
		else
			hist = _('the last %s continuously').format(fmtDur(st.history_from_up >= 0 ? now - st.history_from_up : null));
		const hn = [ hist ];
		if (st.pins > 0)
			hn.push(' · ', (st.pins_present < st.pins) ? badge('warn', _('pinned: %d of %d kept').format(st.pins_present, st.pins))
			                                           : _('pinned: %d of %d kept').format(st.pins_present, st.pins));
		rows.push([ _('History kept'), E('span', {}, hn),
			_('Snapshots that fibre analysis needs are pinned: kept at the size limit while they take at most half of it. They are the first snapshot, the last ones without light, the first minute after light and the first O5 snapshot.') ]);

		const pk = r.pack || {};
		let arch;
		if (!pk.exists)
			arch = _('not written yet');
		else if (pk.age_s == null)
			arch = _('%s, packed at an unknown time (the clock changed since)').format(fmtKB(Math.ceil((pk.size || 0) / 1024)));
		else
			arch = _('%s, packed %s ago').format(fmtKB(Math.ceil((pk.size || 0) / 1024)), fmtDur(pk.age_s));
		arch += ' · ' + ((+st.slow_every || 0) ? _('refreshed every %s while running').format(fmtDur(st.interval * st.slow_every * (st.pack_every || 1)))
			: _('refreshed at each download and when the logger stops'));
		rows.push([ _('Report archive'), E('span', {}, [ arch,
				(st.pack_fail && !st.stale) ? E('span', {}, [ ' ', badge('err', _('the last write failed: is /tmp full?')) ]) : '' ]),
			_('The whole log packed into one file (%s). "Download report" re-packs it first, so the download is current.').format(pk.path || '?') ]);

		/* how the last pack was made — segment reuse, the whole-archive check, the pack off the GPON island */
		if (st.pack_incremental != null && !st.stale) {
			const pn = [];
			if (+st.pack_incremental === 0)
				pn.push(badge('warn', _('segment reuse is off for this run after two failed checks')));
			else
				pn.push((+st.pack_copied_kb > 0) ? _('%s reused unchanged from the previous archive').format(fmtKB(+st.pack_copied_kb)) : _('written in full'));
			pn.push(' · ', (+st.pack_verify_fail > 0) ? badge('warn', _('archive checks failed: %d').format(+st.pack_verify_fail)) : badge('ok', _('every archive verified')));
			if (st.pack_island_released != null && +st.pack_seq > 0)
				pn.push(' · ', _('%d of %d packs ran off the GPON CPU').format(+st.pack_island_released, +st.pack_seq));
			rows.push([ _('Archive packing'), E('span', {}, pn),
				_('During incremental packing, the logger reuses unchanged compressed data from the previous archive and checks the entire new archive before replacing the old one.') ]);
		}

		rows.push([ _('Free memory'),
			_('/tmp: %s free · RAM available: %s').format(fmtKB(r.tmp_free_kb), fmtKB(r.mem_available_kb)),
			_('/tmp is RAM on this 64 MB module: every byte the log uses is a byte the driver cannot allocate.') ]);

		const warn = [];
		if (+st.latch)
			warn.push(badge('err', _('alarm latch polling is ON')), ' ',
				_('This setting clears alarms before the GPON service reports them to the OLT. Set pon_watch.main.alarm_latch back to 0.'));
		else
			warn.push(badge('ok', _('read-only')), ' ', _('clear-on-read registers, passwords and keys are never read'));
		rows.push([ _('Safety'), E('span', {}, warn),
			_('The logger only reads. It refuses the clear-on-read GTC registers and /proc files, the PLOAM password and the AES keys in every plan, and masks passwords in log lines.') ]);

		rows.push([ _('Personal data'),
			(st.personal == 1) ? badge('warn', _('included (consent given)')) : badge('ok', _('masked (no consent)')),
			_('Whether this capture keeps personal data (MAC and IP addresses, host names, the equipment ID and versions) as read, or masks it. Set it with "Include personal data" on the Logger card.') ]);

		if (!st.stale && st.missing > 0)
			rows.push([ _('Missing readings'), badge('warn', _('%d of the last snapshot\'s readings returned no data').format(st.missing)),
				_('A reading that returns nothing is recorded as MISSING. A few are normal before the drivers are fully up; many mean a driver is not answering.') ]);

		if (r.running && !st.stale && now - st.now_up > 3 * st.interval + 15)
			rows.push([ _('Warning'), badge('err', _('no update for %s: the logger may be stuck').format(fmtDur(now - st.now_up))), null ]);

		return rows;
	},

	/* ---------------------------------------------------------------- actions */
	refresh: function(agentNow) {
		this.agentTick = ((this.agentTick || 0) + 1) % 6;
		const askAgent = agentNow === true || this.agentOpen || this.agentTick === 0;
		return Promise.all([
			L.resolveDefault(gpon.callLoggerStatus(), {}),
			askAgent ? agentPage() : null
		]).then(L.bind(function(res) {
			const r = res[0], a = res[1];
			this.data = r;
			if (a)
				this.agentOpen = !!(a.open && a.open.id);
			ppt.content(this.statusNode, gpon.kvTable(this.statusRows(r)));
			/* never swap the buttons under an action in flight: its spinner would vanish and it could be clicked twice */
			if (!this.busy) {
				ppt.content(this.heroBox, this.heroNode(r));
				ppt.content(this.controlNode, this.controls(r));
			}
			/* the stepper keeps the station the user opened unless the progress moved */
			const sig = r.status ? [ r.status.state, r.status.dark_ok, r.status.light_up, r.status.o5_first_up, r.status.ready ].join() : '';
			if (sig !== this.stepSig) {
				this.stepSig = sig;
				ppt.content(this.stepBox, this.stepNode(r));
			}
			if (a && !this.busy)
				ppt.content(this.agentNode, this.agentBody(a));
			/* the monitoring card only when its state or key changed: a poll must not close its examples or drop a selection */
			const ms = (a && a.monitor) ? [ a.monitor.enabled, a.monitor.ready, a.monitor.token, a.monitor.url ].join() : '';
			if (a && ms !== this.monSig) {
				this.monSig = ms;
				ppt.content(this.monitorNode, this.monitorBody(a));
			}
		}, this));
	},

	/* after Stop: refresh every 1.5 s until the process is gone (procd allows it 20 s to pack), then once more */
	waitStopped: function() {
		const self = this;
		const tick = function() {
			return self.refresh().then(function() {
				if (self.data && self.data.running && Date.now() - self.stopping < 35000)
					return new Promise(function(res) { window.setTimeout(res, 1500); }).then(tick);
				self.stopping = 0;
				return self.refresh();
			});
		};
		return tick();
	},

	control: function(action) {
		this.busy = true;
		return gpon.callLoggerControl(action).then(L.bind(function(res) {
			this.busy = false;
			if (!res || !res.ok)
				gpon.notify(false, _('The logger action failed: %s').format((res && res.error) || _('unknown error')));
			else if (res.uci_reenabled)
				gpon.notify(true, _('The logger was switched off in its settings; it has been switched back on.'));
			if (action === 'stop' && res && res.ok) {
				this.stopping = Date.now();
				return this.waitStopped();
			}
			/* start takes effect asynchronously (procd): refresh now and again shortly */
			window.setTimeout(L.bind(this.refresh, this), 2500);
			return this.refresh();
		}, this), L.bind(function(err) {
			this.busy = false;
			gpon.notify(false, _('The logger action failed: %s').format(err.message || err));
			return this.refresh();
		}, this));
	},

	waitPacked: function(before, started) {
		return L.resolveDefault(gpon.callLoggerStatus(), {}).then(L.bind(function(r) {
			const st = r.status || {}, pk = r.pack || {};
			const elapsed = (Date.now() - started) / 1000;
			const done = (before != null) ? (+st.pack_seq > before && !st.stale)
			                              : (pk.age_s != null && pk.age_s < elapsed);
			if (done)
				return r;
			if (elapsed > 90)
				throw new Error(_('the logger did not write a new archive within 90 s'));
			return new Promise(function(resolve) { window.setTimeout(resolve, 1000); })
				.then(L.bind(this.waitPacked, this, before, started));
		}, this));
	},

	download: function(fresh) {
		const r0 = this.data || {};
		const pk0 = r0.pack || {};
		if (pk0.path && pk0.path != '/tmp/pon_report.tgz') {
			gpon.notify(false, _('The report is written to %s, which this page is not allowed to download. Copy it with scp, or set pon_watch.main.pack_file back to /tmp/pon_report.tgz.').format(pk0.path));
			return Promise.resolve();
		}
		this.busy = true;
		const wait = gpon.dialog({ title: _('Preparing the report'), body: E('p', { 'class': 'spinning' }, [ fresh ? _('Packing the current log…') : _('Reading the archive…') ]) });

		const started = Date.now();
		let p = Promise.resolve(r0);
		if (fresh)
			p = gpon.callLoggerPack().then(L.bind(function(res) {
				if (!res || !res.ok)
					throw new Error((res && res.error) || _('unknown error'));
				return (res.mode == 'signal') ? this.waitPacked(res.pack_seq, started) : gpon.callLoggerStatus();
			}, this));

		return p.then(function(r) {
			const pk = (r && r.pack) || {};
			if (!pk.exists)
				throw new Error(_('there is no report archive yet'));
			const st = (r && r.status) || {};
			let tag = st.run_dir ? String(st.run_dir).replace(/^.*\//, '') : '';
			/* the run's tag is its start by the MODULE's clock (YYYYMMDDTHHMMSSZ-<id>); a clock time sync never set (a media
			 * converter without NTP: the logger's clock_synced false) gives a wrong date, so the file is named by this
			 * browser's clock, the run's id kept. INDEX.txt's clock_synced=no says the same inside the report */
			if (st.clock_synced === false) {
				const id = (tag.match(/-([0-9a-f]+)$/) || [])[1];
				tag = new Date().toISOString().replace(/[-:]/g, '').replace(/\.[0-9]+Z$/, 'Z') + (id ? '-' + id : '');
			}
			return fs.read_direct('/tmp/pon_report.tgz', 'blob').then(function(blob) {
				const url = URL.createObjectURL(blob);
				const a = E('a', { 'href': url, 'download': tag ? 'pon_report_' + tag + '.tgz' : 'pon_report.tgz', 'style': 'display:none' });
				document.body.appendChild(a);
				a.click();
				a.remove();
				window.setTimeout(function() { URL.revokeObjectURL(url); }, 10000);
			});
		}).then(function() {
			wait.close();
		}).catch(function(err) {
			wait.close();
			gpon.notify(false, _('The report could not be downloaded: %s').format(err.message || err));
		}).then(L.bind(function() {
			this.busy = false;
			return this.refresh();
		}, this));
	},

	/* ---------------------------------------------------------------- the capture's progress (hero + stepper) */
	heroNode: function(r) {
		const self = this, st = r.status || null, now = +r.now_up || 0, running = !!r.running;
		const dl = E('button', { 'class': 'btn gpa-btn cbi-button-action important', 'click': ui.createHandlerFn(this, 'download', true) },
			[ gpon.icon('download', 18), _('Download report') ]);
		const dlOld = E('button', { 'class': 'btn gpa-btn cbi-button-neutral', 'click': ui.createHandlerFn(this, 'download', false) },
			[ _('Download without re-packing') ]);
		if (!(r.pack && r.pack.exists))
			dlOld.disabled = true;
		if (!running && !(st && st.run_dir))
			dl.disabled = true;
		if (!r.installed)
			return gpon.hero({ state: 'err', title: _('Not installed'), text: _('The logger package (gpon-pon-watch) is not installed on this module.') });
		if (!st)
			return gpon.hero({ state: 'info', icon: 'clock', title: _('No state yet: the logger has not run since boot.'),
				actions: running ? [] : [ this.runButton(r) ] });
		const v = verdictText(st, now);
		const map = { ok: 'ok', warn: 'warn', err: 'err', '': 'info' };
		if (!running)
			return gpon.hero({ state: 'info', icon: 'stop', title: _('The logger is stopped.'),
				text: v[1] + ' — ' + v[2], actions: [ this.runButton(r), dl, dlOld ] });
		return gpon.hero({ state: map[v[0]] || 'info', icon: st.ready ? 'check' : 'clock', title: v[1], text: v[2], actions: [ dl, dlOld ] });
	},

	dlTrace: function(share) {
		return callTrace('text', undefined, share === true).then(function(r) {
			if (!r || r.error)
				return gpon.notify(false, _('The recording could not be read: %s').format((r && (r.detail || r.error)) || '?'));
			gpon.saveFile(share === true ? 'omci_recording_for_sharing.txt' : 'omci_recording.txt', r.text || '', 'text/plain');
		}, function(e) {
			gpon.notify(false, _('The recording could not be read: %s').format((e && e.message) || String(e)));
		});
	},

	dlPcap: function() {
		return callPcap().then(function(r) {
			if (!r || r.error)
				return gpon.notify(false, _('The recording could not be read: %s').format((r && (r.detail || r.error)) || '?'));
			const bin = atob(r.pcap || ''), out = new Uint8Array(bin.length);
			for (let i = 0; i < bin.length; i++)
				out[i] = bin.charCodeAt(i);
			gpon.saveFile('omci_recording.pcap', out, 'application/vnd.tcpdump.pcap');
		}, function(e) {
			gpon.notify(false, _('The recording could not be read: %s').format((e && e.message) || String(e)));
		});
	},

	/* the OMCI log card: the recording's downloads, then (Expert mode) its settings form `map` */
	omciLogCard: function(map) {
		const b = function(label, fn) {
			return E('button', { 'class': 'btn gpa-btn cbi-button-action', 'click': fn }, [ gpon.icon('download', 18), label ]);
		};
		return E('section', { 'class': 'gpa-card gpa-s-info gpl-card' }, [
			E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('download', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('OMCI log') ]) ]),
			E('p', {}, [ _('The OMCI messages between the operator and the module, as the module recorded them. The files "for sharing" leave out the serial number, the LOID and the passwords.') ]),
			E('div', { 'class': 'gpl-dl' }, [
				b(_('Recording (text, in full)'), ui.createHandlerFn(this, 'dlTrace', false)),
				b(_('Recording for sharing (text)'), ui.createHandlerFn(this, 'dlTrace', true)),
				b(_('Recording for Wireshark, for sharing (pcap)'), ui.createHandlerFn(this, 'dlPcap'))
			]),
			map || ''
		]);
	},

	/* the OMCI log settings (Expert mode; THE OMCI LOG card in the header): gpon.onu, saved by the footer */
	omciLogSettings: function() {
		const m = new form.Map('gpon', null, null);
		const s = m.section(form.NamedSection, 'onu', 'gpon');
		s.anonymous = true;
		s.addremove = false;
		/* LuCI's Flag with default '1': checked REMOVES the option (absent = on), unchecked writes '0' */
		let o = s.option(form.Flag, 'omci_record', _('Record OMCI messages'));
		o.default = '1';
		o.load = function(section_id) {   /* omcid's reading: 0/no/off/false/disabled = off, anything else = on */
			const v = uci.get('gpon', section_id, 'omci_record');
			return (v == null) ? null : (/^(0|no|off|false|disabled)$/.test(String(v)) ? '0' : '1');
		};
		gpon.tip(o, gpon.keyText('gpon.onu.omci_record'));
		/* omcid's levels (7.5.1, ours the same): 0 MSG … 3 ERR (default) … 4 OFF; omcid refuses 5-7 */
		o = s.option(form.ListValue, 'omci_log_level', _('OMCI log level'));
		o.value('0', _('0 — everything'));
		o.value('1', _('1 — details'));
		o.value('2', _('2 — warnings and errors'));
		o.value('3', _('3 — errors only (default)'));
		o.value('4', _('4 — off'));
		o.default = '3';
		gpon.tip(o, gpon.keyText('gpon.onu.omci_log_level'));
		/* only while the stored serial console is on (the ONU Configuration page's switch: '1' = on); a stored choice is kept
		 * while it is off — the option is then not on the form, so a Save leaves it as it is */
		if (uci.get('gpon', 'onu', 'asc') === '1') {
			o = s.option(form.Flag, 'omci_log_to_console', _('OMCI log to the serial console'));
			gpon.tip(o, gpon.keyText('gpon.onu.omci_log_to_console'));
		}
		this.omciMap = m;
		return m.render().then(asSwitches);
	},

	/* the four moments the readiness verdict is made of (pon_watch.c readiness()): dark baseline, first light, O5, ready */
	stepNode: function(r) {
		const st = r.status || null, now = +r.now_up || 0;
		if (!r.installed || !st)
			return E('div');
		const lost = st.dark_ok && st.baseline_kept === 0;
		const left = (st.ready_at_up >= 0) ? Math.max(0, st.ready_at_up - now) : null;
		const lit = st.light_up >= 0, o5 = st.o5_first_up >= 0;
		const base = {
			id: 'base', icon: 'shield', label: _('Dark baseline'),
			state: lost ? 'err' : st.dark_ok ? 'ok' : (lit ? 'err' : (st.dark_since_up >= 0 ? 'wait' : 'unknown')),
			caption: lost ? _('lost') : st.dark_ok ? _('complete')
				: (st.dark_since_up >= 0 && !lit) ? _('%s of 5 min').format(fmtDur(now - st.dark_since_up)) : lit ? _('missing') : _('not started'),
			panel: E('p', {}, [ _('5 minutes with the fibre unplugged: what the module reports without any light. Every reading on fibre is compared with it.') ])
		};
		const fibre = {
			id: 'fibre', icon: 'light', label: _('Fibre lit'),
			state: lit ? 'ok' : (st.dark_ok ? 'wait' : 'unknown'),
			caption: lit ? _('%s ago').format(fmtDur(now - st.light_up)) : (st.dark_ok ? _('connect the fibre now') : _('waiting')),
			panel: E('p', {}, [ _('The capture counts from the first light the ONU receives.') ])
		};
		const svc = {
			id: 'o5', icon: 'globe', label: _('In service (O5)'),
			state: o5 ? 'ok' : (st.state === 'no_o5' ? 'err' : (lit ? 'wait' : 'unknown')),
			caption: o5 ? _('after %s').format(fmtDur(st.o5_first_up - st.light_up)) : (st.state === 'no_o5' ? _('not reached') : _('waiting')),
			panel: E('p', {}, [ o5 ? _('O5 lost: %d').format(st.o5_losses || 0) : _('The OLT has not registered the module yet.') ])
		};
		const ready = {
			id: 'ready', icon: 'download', label: _('Ready'),
			state: st.ready ? 'ok' : (left != null ? 'wait' : 'unknown'),
			caption: st.ready ? _('download it') : (left != null ? _('in %s').format(fmtDur(left)) : _('waiting')),
			panel: E('p', {}, [ verdictText(st, now)[2] ])
		};
		const steps = [ base, fibre, svc, ready ];
		const cur = steps.filter(function(s) { return s.state !== 'ok'; })[0] || ready;
		return gpon.stepper(steps, { label: _('Capture progress'), selected: cur.id }).node;
	},

	/* ---------------------------------------------------------------- the Logger card (actions; the consent is a LuCI form field) */
	runButton: function(r) {
		const running = !!r.running;
		if (running && this.stopping)
			return E('button', { 'class': 'btn gpa-btn cbi-button-negative', 'disabled': 'disabled' }, [ gpon.icon('stop', 18), _('Stopping…') ]);
		if (!running)
			return E('button', { 'class': 'btn gpa-btn cbi-button-positive', 'click': ui.createHandlerFn(this, 'control', 'start') },
				[ gpon.icon('play', 18), _('Start now') ]);
		const self = this;
		return E('button', { 'class': 'btn gpa-btn cbi-button-negative', 'click': ui.createHandlerFn(this, function() {
			return new Promise(function(resolve) {
				gpon.dialog({ title: _('Stop the logger?'), onClose: function() { resolve(); },
					body: E('p', {}, [ _('It packs the report one last time; no more snapshots are taken until it is started again.') ]),
					actions: [ { label: _('Cancel'), cancel: true },
						{ label: _('Stop now'), cls: 'cbi-button-negative important', fn: function(d) { resolve(self.control('stop')); d.close(); } } ] });
			});
		}) }, [ gpon.icon('stop', 18), _('Stop now') ]);
	},

	controls: function(r) {
		const st = r.status || null, running = !!r.running;
		const boot = gpon.switchCtl(!!r.boot_enabled, _('Start at boot'), L.bind(function(on) {
			return this.control(on ? 'enable' : 'disable');
		}, this));
		const state = (running && this.stopping) ? badge('warn', _('Stopping: packing the report…'))
			: running ? badge('ok', _('Running')) : badge('err', _('Stopped'));
		const meta = [];
		if (st) {
			meta.push(_('%s of %s').format(fmtKB(+st.tree_kb || 0), fmtKB(+st.cap_kb || 0)));
			const pk = r.pack || {};
			if (pk.exists && pk.age_s != null)
				meta.push(_('%s, packed %s ago').format(fmtKB(Math.ceil((pk.size || 0) / 1024)), fmtDur(pk.age_s)));
		}
		return E('div', {}, [
			E('div', { 'class': 'gpl-row' }, [ state, ' ', this.runButton(r) ]),
			E('div', { 'class': 'gpl-row' }, [ boot, gpon.tipBadge(_('Whether the logger starts by itself when the module boots. The default is yes, so that a fibre attempt is always recorded without anyone having to type a command.')) ]),
			(!r.uci_enabled) ? E('p', { 'class': 'gpl-muted' }, [ _('switched off in its settings') ]) : '',
			meta.length ? E('p', { 'class': 'gpl-muted' }, [ meta.join(' · ') ]) : ''
		]);
	},

	/* ---------------------------------------------------------------- the settings: LuCI's own form, saved by the footer */
	settings: function() {
		const m = new form.Map('pon_watch', null, null);
		const s = m.section(form.NamedSection, 'main', 'pon_watch');
		s.anonymous = true;
		s.addremove = false;
		const o = s.option(form.Flag, 'collect_personal', _('Include personal data'));
		o.default = '0';
		o.rmempty = false;
		gpon.tip(o, _('adds MAC and IP addresses, host names, and the equipment ID and versions reported by the module and the OLT to the log. The GPON serial number, the passwords and the LOID stay out even then: they would allow the subscription to be cloned.'));
		this.map = m;
		return m.render().then(asSwitches);
	},

	agentSettings: function() {
		const m = new form.Map('omci_agent', null, null);
		const s = m.section(form.NamedSection, 'main', 'omci_agent');
		s.anonymous = true;
		s.addremove = false;
		const o = s.option(form.Flag, 'enabled', _('Allow an AI agent to use this module'));
		o.default = '0';
		o.rmempty = false;
		gpon.tip(o, _('An AI agent (Claude Code, Gemini CLI, Codex …) on a computer on this network can then read the module\'s state and try changes. Changes revert unless the agent confirms them. Everything the agent reads, including the GPON serial and passwords, goes to its AI provider.'));
		this.agentMap = m;
		return m.render().then(asSwitches);
	},

	agentBody: function(a) {
		const kids = [];
		if (!a || a.enabled == null)
			return E('p', { 'class': 'gpl-muted' }, [ _('The agent API is not installed on this module.') ]);
		if (!a.enabled) {
			kids.push(E('p', { 'class': 'gpl-muted' }, [ _('Off. Switch it on and press Save & Apply: the text for the agent then appears here.') ]));
			return E('div', {}, kids);
		}
		/* the text holds the agent's own login, which can change the module: a login that may only read gets page's answer,
		 * without it (keys false) */
		const shown = a.keys !== false;
		if (shown) {
			const pre = E('pre', { 'class': 'gpl-prompt' }, [ a.prompt || '' ]);
			kids.push(E('div', { 'class': 'gpl-row gpl-row-top' }, [ E('span', {}, [ _('Paste this into the AI agent:') ]), copyButton(a.prompt || '', pre) ]), pre);
		}
		else
			kids.push(E('p', { 'class': 'gpl-muted' }, [ _('The text for the agent holds its login: it is shown only to a user who may change settings.') ]));
		const lg = a.login || {};
		if (lg.ready === true && lg.off_in_s != null)
			kids.push(E('p', shown ? { 'class': 'gpl-muted', 'title': _('The password in the text above works only for this module\'s agent access, and stops working when access is switched off.') }
				: { 'class': 'gpl-muted' }, [ _('Switches itself off in %s if the agent stops using it.').format(fmtDur(+lg.off_in_s)) ]));
		const op = a.open;
		if (op && op.id) {
			const ch = (op.changes || []).map(function(c) {
				return E('li', {}, [ E('code', {}, [ String(c.target || '?') ]),
					(c.old != null || c.new != null) ? ' ' + String(c.old == null ? '—' : c.old) + ' → ' + String(c['new'] == null ? '—' : c['new']) : '',
					/* an option no program reads (the module's option registry): the trial changes nothing */
					(c.effect === 'none') ? ' — ' + _('no program reads this option') : '' ]);
			});
			/* the journal's open experiment drawn by THE trial bar (gpon.trialBar: until when, Keep now / Undo now) */
			kids.push(gpon.trialBar(gpon.trialOf(op, function() { return true; }), { title: _('Change on trial') + ' ' + op.id, list: ch,
				onDone: L.bind(function() { return this.refresh(true); }, this) }));
		}
		const hist = (a.history || []).slice(-5).reverse();
		if (hist.length)
			kids.push(gpon.details(_('Recent agent actions'), E('ul', { 'class': 'gpl-list' }, hist.map(function(h) {
				const n = (h.changes || []).length;
				const what = (h.kind === 'run') ? _('command') : (h.kind === 'action') ? String(h.action || _('action'))
					: N_(n, '%d change', '%d changes').format(n);
				/* how it ended, who closed it (by_close: timer / boot / switch; a person's own Keep / Undo needs no words) and what the
				 * timer saw meanwhile */
				const end = { kept: _('kept'), reverted: _('undone'), done: _('done'), failed: _('failed') }[h.outcome] || String(h.outcome || '');
				const by = { timer: _('by its timer'), boot: _('at boot'), 'switch': _('when agent access was switched off') }[h.by_close] || '';
				/* better: the line held, and for a router-side change the router's own DHCP / PPPoE request was answered */
				const seen = { held: _('the connection held'), better: _('the connection held and the router got its address answer'), worse: _('the connection got worse'),
					'no-effect': _('no program reads this option') }[h.verdict] || '';
				return E('li', {}, [ [ String(h.id || ''), what, [ end, by ].filter(Boolean).join(' '), seen ].filter(Boolean).join(' · ')
					+ (h.why ? ' — ' + h.why : '') ]);
			}))));
		return E('div', {}, kids);
	},

	monitorSettings: function() {
		const m = new form.Map('omci_agent', null, null);
		const s = m.section(form.NamedSection, 'main', 'omci_agent');
		s.anonymous = true;
		s.addremove = false;
		const o = s.option(form.Flag, 'monitor', _('Allow read-only monitoring'));
		o.default = '0';
		o.rmempty = false;
		gpon.tip(o, _('For Home Assistant, Prometheus or a script on a computer in this network: a key that can only read the module\'s status (the PON state, the optical levels, the router link, the services). It cannot change anything.'));
		this.monMap = m;
		return m.render().then(asSwitches);
	},

	monitorBody: function(a) {
		const mo = a && a.monitor;
		if (!mo || mo.enabled == null)
			return E('p', { 'class': 'gpl-muted' }, [ _('This module\'s agent API has no monitoring key.') ]);
		if (!mo.enabled)
			return E('p', { 'class': 'gpl-muted' }, [ _('Off. Switch it on and press Save & Apply: the key then appears here.') ]);
		if (a.keys === false)
			return E('p', { 'class': 'gpl-muted' }, [ _('The key is shown only to a user who may change settings.') ]);
		if (!mo.ready || !mo.token)
			return E('p', { 'class': 'gpl-muted' }, [ _('The key is being made: it appears here in a few seconds.') ]);
		/* the two calls of `omng agent help monitor` with this module's values: log in (the key), then read */
		const url = String(mo.url || ''), user = String(mo.user || ''), key = String(mo.token);
		/* a space after the JSON's commas (an unescaped '","' is always between two members): the Home Assistant example can fold there */
		const login = JSON.stringify({ jsonrpc: '2.0', id: 1, method: 'call',
			params: [ '00000000000000000000000000000000', 'session', 'login', { username: user, password: key } ] }).split('","').join('", "');
		const call = '{"jsonrpc":"2.0", "id":2, "method":"call", "params":["\'"$S"\'", "' + String(mo.object || 'omci.monitor') + '", "' +
			String(mo.method || 'telemetry') + '", {}]}';
		const curl = 'S=$(curl -s ' + url + ' -d \'' + login + '\' | sed -n \'s/.*"ubus_rpc_session": *"\\([0-9a-f]*\\)".*/\\1/p\'); ' +
			'curl -s ' + url + ' -d \'' + call + '\'';
		/* the error counters (errors: totals since the module booted — total_increasing takes the restart at a reboot) and
		 * the laser temperature as template sensors over the one reading's attributes: still one login and one call a minute */
		const attr = function(sec, key) {
			return '(state_attr(\'sensor.gpon_receive_power\', \'' + sec + '\') or {}).get(\'' + key + '\')';
		};
		const tsensor = function(name, sec, key, extra) {
			return [ '      - name: "' + name + '"', '        state: "{{ ' + attr(sec, key) + ' }}"',
				'        availability: "{{ ' + attr(sec, key) + ' is number }}"' ].concat(extra);
		};
		const counter = [ '        state_class: total_increasing' ];
		/* the command folded at lone spaces (YAML's >- joins its lines with one space again): no line to scroll sideways */
		const fold = function(s, ind, w) {
			const out = [];
			let from = 0, cut = -1;                 /* the line starts at `from`; `cut` = the last lone space seen */
			const at = function(i) {                /* the line has grown past w at i: end it at the space before, if it has one */
				if (i - from > w && cut > from) {
					out.push(ind + s.slice(from, cut));
					from = cut + 1;
				}
			};
			for (let i = s.indexOf(' '); i >= 0; i = s.indexOf(' ', i + 1)) {
				if (s[i - 1] === ' ' || s[i + 1] === ' ')
					continue;
				at(i);
				cut = i;
			}
			at(s.length);
			return out.concat([ ind + s.slice(from) ]);
		};
		const yaml = [ 'command_line:', '  - sensor:', '      name: "GPON receive power"', '      command: >-' ].concat(fold(curl, '        ', 100), [
			'      scan_interval: 60', '      unit_of_measurement: "dBm"', '      value_template: "{{ value_json.result[1].optic.rx_dbm }}"',
			'      json_attributes_path: "$.result[1]"',
			'      json_attributes: [unit, pon, optic, link, errors, services, omcid, persona]',
			'template:', '  - sensor:',
			'      # downstream errors since the module started: they only go up, and start again from 0 after a reboot' ].concat(
			tsensor('GPON BIP errors', 'errors', 'bip', counter),
			tsensor('GPON FEC corrected codewords', 'errors', 'fec_corrected_codewords', counter),
			tsensor('GPON FEC uncorrectable codewords', 'errors', 'fec_uncorrectable_codewords', counter),
			tsensor('GPON HEC uncorrected frames', 'errors', 'hec_uncorrected', counter),
			tsensor('GPON laser temperature', 'optic', 'laser_temp_c', [ '        unit_of_measurement: "°C"',
				'        device_class: temperature', '        state_class: measurement' ]))).join('\n');
		const keyNode = E('code', { 'class': 'gpl-key' }, [ key ]);
		const curlPre = E('pre', { 'class': 'gpl-prompt' }, [ curl ]);
		const yamlPre = E('pre', { 'class': 'gpl-prompt gpl-nowrap' }, [ yaml ]);   /* YAML's indentation is its meaning: never wrapped */
		const row = function(label, value, extra) {
			return E('div', { 'class': 'gpl-kv' }, [ E('div', { 'class': 'gpl-kv-l' }, [ label ]), E('div', { 'class': 'gpl-kv-v' }, [ value, extra || '' ]) ]);
		};
		return E('div', { 'class': 'gpl-mon' }, [
			row(_('Address'), E('code', {}, [ url ])),
			row(_('User'), E('code', {}, [ user ])),
			row(_('Key'), keyNode, copyButton(key, keyNode)),
			gpon.details(_('Examples'), [
				E('div', { 'class': 'gpl-row gpl-row-top' }, [ E('span', {}, [ _('One reading, from a shell:') ]), copyButton(curl, curlPre) ]), curlPre,
				E('div', { 'class': 'gpl-row gpl-row-top' }, [ E('strong', {}, [ _('Home Assistant') ]), copyButton(yaml, yamlPre) ]),
				E('p', { 'class': 'gpl-muted' }, [ _('A command-line sensor in configuration.yaml: the receive power, with the rest of the reading as its attributes.') ]),
				yamlPre
			]),
			E('p', { 'class': 'gpl-muted' }, [ _('Once a minute is often enough. For a new key, switch it off, press Save & Apply, then switch it on again.') ])
		]);
	},

	/* ---------------------------------------------------------------- page */

	render: function(data) {
		gpon.injectStyle();
		gpon.injectAssistStyle();
		injectLoggerStyle();
		const r = data[0] || {}, a = data[1] || {}, expert = data[2] === true;
		this.data = r;
		this.agentOpen = !!(a.open && a.open.id);
		this.heroBox = E('div', {}, [ this.heroNode(r) ]);
		this.stepBox = E('div', { 'class': 'gpl-steps' }, [ this.stepNode(r) ]);
		this.controlNode = E('div', {}, this.controls(r));
		this.agentNode = E('div', {}, [ this.agentBody(a) ]);
		this.monitorNode = E('div', {}, [ this.monitorBody(a) ]);
		this.monSig = (a && a.monitor) ? [ a.monitor.enabled, a.monitor.ready, a.monitor.token, a.monitor.url ].join() : '';
		this.statusNode = E('div', {}, gpon.kvTable(this.statusRows(r)));
		/* nothing is asked while the tab is hidden; what an action follows (Stop until the process is gone, a fresh archive) reads
		 * by itself */
		gpon.pollShown(L.bind(this.refresh, this), 5, this.statusNode);

		const P = function(text) { return E('p', {}, [ text ]); };

		return Promise.all([
			(r && r.installed) ? this.settings() : Promise.resolve(''),
			(a && a.enabled != null) ? this.agentSettings() : Promise.resolve(''),
			(a && a.monitor && a.monitor.enabled != null) ? this.monitorSettings() : Promise.resolve(''),
			(expert && uci.get('gpon', 'onu')) ? this.omciLogSettings() : Promise.resolve('')
		]).then(L.bind(function(maps) {
			if (!maps.some(Boolean))
				this.handleSave = this.handleSaveApply = this.handleReset = null;
			return E('div', { 'class': 'cbi-map gpl' }, [
				E('h2', {}, [ _('PON Logger') ]),
				E('div', { 'class': 'cbi-map-descr' }, [ _('Records what the GPON side does, so that a connection problem can be diagnosed afterwards.') ]),
				E('p', { 'class': 'gpl-privacy' }, [
					/* the default stated at the top — the details in the tooltip */
					gpon.icon('shield', 18), ' ', E('strong', {}, [ _('All personal information is removed or anonymised by default.') ]), ' ',
					gpon.tipBadge(_('Unless you enable "Include personal data" below, only the manufacturer part of each MAC address is kept, and IP addresses, host names and the equipment ID and versions reported by the module and the OLT are masked. Vendor IDs, the port layout and the services the OLT sets up are kept. The GPON serial number (except its maker code), passwords, LOID and encryption keys are never recorded, even with that option enabled.'))
				]),
				this.heroBox,
				this.stepBox,
				E('div', { 'class': 'gpl-cards' }, [
					E('section', { 'class': 'gpa-card gpa-s-info gpl-card' }, [
						E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('code', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('Logger') ]) ]),
						this.controlNode,
						maps[0]
					]),
					E('section', { 'class': 'gpa-card gpa-s-info gpl-card' }, [
						E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('agent', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('AI agent access') ]) ]),
						maps[1],
						this.agentNode
					]),
					(a && a.enabled != null) ? E('section', { 'class': 'gpa-card gpa-s-info gpl-card' }, [
						E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('graph', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('Monitoring') ]) ]),
						maps[2],
						this.monitorNode
					]) : '',
					this.omciLogCard(maps[3]),
					ppr.folded({ cls: 'gpl-card' })   /* its reads only when the owner opens it */
				]),
				gpon.details(_('All readings'), this.statusNode),
				/* the report explains itself (README.md + INDEX.txt at the archive root) */
				gpon.details(_('How the logger works'), [
					P(_('Every 5 seconds the logger records the fibre state, optical levels, alarms and new log lines. Every minute it also records counters, settings, driver tables and the OLT\'s OMCI messages. Without "Include personal data", each message keeps its type and the service settings it carries, and its identity and address values are masked.')),
					P(_('Each report starts with README.md, a guide for people and AI assistants, and INDEX.txt, a summary of runs and the fibre timeline. For help, give the downloaded file to an AI assistant or attach it to a forum post, and describe the problem, what you did and when, the operator, connection type and router. Before sharing, check the personal-data line in INDEX.txt: post publicly only a report made with "Include personal data" off. Share any other report, or one made by an older firmware, only privately.')),
					P(_('Download the report before unplugging the module. The recording is lost when power is removed. The logger is read-only. It never changes driver settings or reads registers or files that clear alarms on access. It never collects the GPON serial number (except its maker code), passwords, LOID or encryption keys.'))
				])
			]);
		}, this));
	}
});
