// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require rpc';
'require fs';
'require ui';
'require tools.pp_theme as ppt';
'require tools.gpon as gpon';
'require tools.pp_slotjob as ppj';


const callResetPlan = rpc.declare({ object: 'luci.gpon', method: 'unit_env_reset_plan', params: [ 'other_slot' ] });
const callResetGo = rpc.declare({ object: 'luci.gpon', method: 'unit_env_reset', params: [ 'confirm', 'other_slot' ], nobatch: true });
const callResetCancel = rpc.declare({ object: 'luci.gpon', method: 'unit_env_reset_cancel', params: [ 'confirm' ], nobatch: true });
const callRestorePlan = rpc.declare({ object: 'luci.gpon', method: 'unit_env_restore_plan', nobatch: true });
const callRestoreReport = rpc.declare({ object: 'luci.gpon', method: 'unit_env_restore_report' });

const OWN = { load: 1, render: 1, handleFirstboot: 1, handleRestore: 1, handleSysupgrade: 1 };

/* LuCI's flash view's prototype, loaded without letting its instance render itself (see the header) */
let stockP = null;
function stockView() {
	if (!stockP) {
		const init = view.prototype.__init__;
		view.prototype.__init__ = function() {};
		stockP = L.require('view.system.flash').then(function(inst) {
			view.prototype.__init__ = init;
			return Object.getPrototypeOf(inst);
		}, function(e) {
			view.prototype.__init__ = init;
			throw e;
		});
	}
	return stockP;
}

function btn(label, fn, cls, o) {
	return E('button', Object.assign({ 'type': 'button', 'class': 'btn cbi-button ' + (cls || ''), 'click': fn }, o || {}), [ label ]);
}

function resetRefusal(c) {
	switch (c) {
	case 'ram_boot': return _('This firmware runs from RAM: there are no settings in flash to reset.');
	case 'boot_unknown':
	case 'slot_unknown': return _('The running flash image could not be determined, so nothing can be reset.');
	case 'switch_pending': return _('The module is set to start the other image next (a firmware change is pending). Finish or undo that first.');
	case 'no_overlay': return _('This firmware has no settings partition to erase.');
	case 'marker_other_slot': return _('A reset is already pending for the other image.');
	case 'marker_invalid': return _('A pending reset is recorded in the boot loader settings, but it cannot be read.');
	case 'no_other_slot': return _('There is no other image to erase.');
	case 'running_retired': return _('A flash test retired the image running now, so the other image cannot be erased.');
	case 'calibration_missing':
	case 'calibration_invalid': return _('This module\'s laser calibration is missing or damaged: nothing is reset.');
	case 'a2_invalid': return _('The stored SFP EEPROM data is in a form this firmware cannot reset.');
	case 'env_unreadable': return _('The boot loader settings could not be read.');
	case 'reset_half_done': return _('The reset has already started; it can no longer be cancelled.');
	case 'plan_too_big': return _('The boot loader settings would not fit after the reset.');
	}
	return _('The reset is not possible (%s).').format(c);
}

function detail(why) {
	return why ? gpon.details(_('Technical details'), [ E('p', { 'class': 'gpa-small' }, [ why ]) ]) : '';
}

function rpcError(r) {
	const e = (r && r.error) || 'failed';
	if (e === 'unsupported')
		return _('This firmware\'s tools do not have this function.');
	return _('The module could not do it (%s).').format(e);
}

/* the reset dialog, filled from a plan; other = the "also erase the other image" box's state */
function resetDialog(other) {
	gpon.dialog({ title: _('Reset to defaults'), body: E('p', { 'class': 'spinning' }, [ _('Reading what a reset does on this module…') ]) });
	return L.resolveDefault(callResetPlan(!!other), { error: 'rpc' }).then(function(r) {
		const d = r && r.plan && r.plan.unit_env_reset;
		if (!d) {
			gpon.dialog({ title: _('Reset to defaults'), body: E('p', {}, [ rpcError(r) ]), actions: [ { label: _('Close'), cancel: true, cls: 'cbi-button' } ] });
			return;
		}
		const lct = d.lct || {}, os = d.other_slot || {}, mk = d.marker || {}, sl = d.slot || {};
		const kids = [];
		if (mk.present && mk.this_slot) {
			kids.push(E('p', {}, [ _('A reset to defaults is already pending: it runs at the next boot of the module.') ]));
			gpon.dialog({ title: _('Reset to defaults'), body: kids,
				actions: [ { label: _('Close'), cancel: true, cls: 'cbi-button' }, { label: _('Cancel the reset'), cls: 'cbi-button cbi-button-negative', fn: function() { cancelReset(); } } ] });
			return;
		}
		kids.push(E('p', {}, [ E('strong', {}, [ _('Reset this module to factory defaults.') ]) ]));
		const li = function(t) { return E('li', { 'style': 'color:inherit' }, [ t ]); };
		kids.push(E('ul', {}, [
			li(_('Erased: every setting, the GPON identity (PLOAM password, LOID) and the network address.')),
			li(_('Kept: the laser calibration, the MAC address, the boot settings and the serial console setting.')),
			li(d.serial === 'factory' ? _('GPON serial after the reset: this module\'s factory serial.')
				: d.serial === 'kept' ? _('This module has no factory serial stored: the current GPON serial stays.')
				: _('The module will have no GPON serial: set one on ONU Configuration afterwards.')),
			li(_('After the reset the module answers on %s (netmask %s).').format(lct.address || '192.168.1.1', lct.netmask || '255.255.255.0'))
		]));
		if (os.present) {
			const n = (os.slot != null) ? os.slot : (sl.running != null ? 1 - sl.running : null);
			const box = E('input', { 'type': 'checkbox', 'id': 'ppfl-other', 'checked': other ? 'checked' : null,
				'change': function(ev) { resetDialog(ev.target.checked); } });
			kids.push(E('p', {}, [ E('label', { 'for': 'ppfl-other', 'style': 'display:inline-flex; gap:.5em; align-items:flex-start' }, [ box,
				E('span', {}, [ n != null ? _('Also erase the other flash image (image %d). It then no longer holds a fallback firmware.').format(n)
					: _('Also erase the other flash image. It then no longer holds a fallback firmware.') ]) ]) ]));
		}
		const refused = d.result === 'refused' ? d.refused : null;
		let acts;
		if (refused) {
			kids.push(E('p', { 'class': 'alert-message warning' }, [ resetRefusal(refused) ]));
			acts = [ { label: _('Close'), cancel: true, cls: 'cbi-button' } ];
		}
		else {
			kids.push(E('p', { 'class': 'alert-message warning' }, [ _('What is listed as erased is lost and cannot be recovered. The module restarts.') ]));
			acts = [ { label: _('Cancel'), cancel: true, cls: 'cbi-button' },
				{ label: _('Reset'), cls: 'cbi-button cbi-button-negative important', fn: function() { goReset(!!other, lct.address || '192.168.1.1'); } } ];
		}
		gpon.dialog({ title: _('Reset to defaults'), body: kids, actions: acts });
	});
}

function goReset(other, address) {
	gpon.dialog({ title: _('Resetting…'), body: E('p', { 'class': 'spinning' }, [ _('Recording the reset…') ]) });
	return L.resolveDefault(callResetGo('reset', other), { error: 'rpc' }).then(function(r) {
		const d = r && r.unit_env_reset;
		if (d && d.result === 'pending') {
			gpon.dialog({ title: _('Resetting…'), body: E('p', { 'class': 'spinning' }, [
				_('The module restarts, resets itself and comes back at %s in about 2 minutes.').format(address),
				/* the reset module has a new certificate: a page opened over HTTPS may wait for it in vain */
				location.protocol === 'https:' ? E('a', { 'href': 'http://' + address, 'style': 'display:block; margin-top:.6em' }, [ 'http://' + address ]) : '' ]) });
			ui.awaitReconnect(address);
			return;
		}
		const why = !d ? rpcError(r) : d.refused ? resetRefusal(d.refused) : _('The reset could not be recorded; nothing was changed.');
		gpon.dialog({ title: _('Reset to defaults'), body: [ E('p', {}, [ why ]), (d && !d.refused && d.env_write) ? detail(d.env_write.why) : '' ],
			actions: [ { label: _('Close'), cancel: true, cls: 'cbi-button' } ] });
	});
}

function cancelReset() {
	return L.resolveDefault(callResetCancel('cancel'), { error: 'rpc' }).then(function(r) {
		const d = r && r.unit_env_reset;
		ui.hideModal();
		if (d && (d.result === 'cancelled' || d.result === 'nothing'))
			gpon.notify(true, _('The pending reset was cancelled.'));
		else
			gpon.notify(false, d && d.refused ? resetRefusal(d.refused) : rpcError(r));
		window.setTimeout(function() { location.reload(); }, 1200);
	});
}

/* the restore's own text for the uploaded archive (unit_env_restore_plan); returns { node, block } */
function restoreText(r) {
	const d = r && r.unit_env;
	if (!d)
		return { node: E('p', { 'class': 'alert-message' }, [ _('Could not read how the restore affects boot loader settings (%s).').format((r && r.error) || '?') ]), block: false };
	const a = d.archive || {}, u = d.unit || {}, id = d.identity || {};
	const out = [];
	let block = false;
	if (id.refused) {
		block = true;
		out.push(E('p', { 'class': 'alert-message warning' }, [ _('This backup cannot be restored on this module: the module\'s stored SFP EEPROM data is in a form this firmware cannot rewrite (%s).').format(id.refused) ]));
	}
	else if (u.same)
		out.push(E('p', {}, [ E('strong', {}, [ _('From this module:') ]), ' ', _('everything is restored, the network address and the console settings included.') ]));
	else
		out.push(E('p', {}, [ E('strong', {}, [ _('From another module:') ]), ' ', _('its settings and its GPON identity are restored; this module keeps its own laser calibration and MAC address.') ]));
	if (a.snapshot === 'absent')
		out.push(E('p', {}, [ _('This backup was made by an older firmware: its files are restored, the boot loader settings stay as they are.') ]));
	else if (a.snapshot && a.snapshot !== 'present')
		out.push(E('p', {}, [ _('The boot loader section of this backup is damaged or unrecognised. The files will be restored. The boot loader settings will remain unchanged.') ]));
	if (u.conflict)
		out.push(E('p', {}, [ _('The checks disagree about which module made this backup (a recalibrated module or a replaced flash chip). It is treated as %s.')
			.format(u.same ? _('this module\'s') : _('another module\'s')) ]));
	return { node: E('div', {}, out), block: block };
}

function restoreReportNode(rep) {
	const d = rep && rep.report && rep.report.unit_env;
	if (!d)
		return '';
	const f = d.files || {}, w = d.env_write || {};
	const when = rep.mtime ? new Date(rep.mtime * 1000).toLocaleString() : null;
	const env = w.written ? _('the boot loader settings were written') : (!w.attempted ? _('the boot loader settings had nothing to change')
		: _('the boot loader settings were not written: %s').format(w.why || w.error || '?'));
	const kind = (d.result === 'ok') ? 'ok' : 'warn';
	const lines = [ E('p', {}, [ (d.unit && d.unit.same) ? _('From this module.') : _('From another module: its settings and GPON identity; this module kept its calibration and MAC address.') ]),
		E('p', {}, [ N_(f.installed || 0, '%d file restored; %s.', '%d files restored; %s.').format(f.installed || 0, env) ]) ];
	if (f.failed)
		lines.push(E('p', { 'class': 'gpa-warn' }, [ N_(f.failed, '%d file could not be restored.', '%d files could not be restored.').format(f.failed) ]));
	return gpon.details(when ? _('Last configuration restore: %s').format(when) : _('Last configuration restore'), [ gpon.notice(kind, lines) ],
		{ 'class': 'ppfl-report' });
}

return view.extend({
	load: function() {
		const self = this;
		return stockView().then(function(stock) {
			self.stock = stock;
			/* LuCI's class bookkeeping (__id__, __base__, __name__: read-only, assigning one throws in strict mode) is not copied */
			Object.getOwnPropertyNames(stock).forEach(function(k) {
				if (k !== 'constructor' && k.indexOf('__') !== 0 && !OWN[k])
					self[k] = stock[k];
			});
			return stock.load.call(self);
		});
	},

	handleFirstboot: function(ev) {
		return resetDialog(false);
	},

	handleSysupgrade: function(storage_size, has_rootfs_data, ev) {
		const self = this, b = ev.target;
		/* LuCI's own flow with the reply of an upload already made: it asks ui.uploadFile once, first thing */
		const stockFlow = function(reply) {
			const up = ui.uploadFile;
			ui.uploadFile = function() { return Promise.resolve(reply); };
			try { return self.stock.handleSysupgrade.call(self, storage_size, has_rootfs_data, { target: b }); }
			finally { ui.uploadFile = up; }
		};
		return ui.uploadFile('/tmp/firmware.bin', b.firstChild).then(function(reply) {
			b.firstChild.data = _('Checking image…');
			gpon.dialog({ title: _('Checking image…'), body: E('p', { 'class': 'spinning' }, [ _('Reading the uploaded image…') ]) });
			return L.resolveDefault(ppj.callUpgradePlan(true, false), null).then(function(plan) {
				return ppj.upgradeDialog({ plan: plan, over: function() { return stockFlow(reply); },
					cancel: function() { return fs.remove('/tmp/firmware.bin'); }, left: function() { ppj.jobNotice(self.jobBox); } });
			}).then(function(asked) { return asked === false ? stockFlow(reply) : asked; });
		}).catch(function(e) { ui.addNotification(null, E('p', {}, [ e.message ])); })
			.finally(function() { b.firstChild.data = _('Flash image...'); });
	},

	handleRestore: function(ev) {
		const self = this;
		return ui.uploadFile('/tmp/backup.tar.gz', ev.target)
			.then(L.bind(function(btn, res) {
				btn.firstChild.data = _('Checking archive…');
				return Promise.all([ fs.exec('/bin/tar', [ '-tzf', '/tmp/backup.tar.gz' ]), L.resolveDefault(callRestorePlan(), { error: 'rpc' }) ]);
			}, this, ev.target))
			.then(L.bind(function(btn, res) {
				const list = res[0], t = restoreText(res[1]);
				if (list.code != 0) {
					ui.addNotification(null, E('p', _('The uploaded backup archive is not readable')));
					return fs.remove('/tmp/backup.tar.gz');
				}
				/* (Cancel removes the upload; Continue is LuCI's own restore step, which draws its own progress) */
				gpon.dialog({ title: _('Apply backup?'),
					body: [ t.node,
						E('p', _('The uploaded backup archive appears to be valid and contains the files listed below. Press "Continue" to restore the backup and reboot, or "Cancel" to abort the operation.')),
						E('pre', {}, [ list.stdout ]) ],
					actions: [ { label: _('Cancel'), cancel: true, fn: function() { return fs.remove('/tmp/backup.tar.gz'); } },
						{ label: _('Continue'), cls: 'cbi-button-action important', disabled: !!t.block,
							fn: function(d, e) { return self.handleRestoreConfirm(btn, e); } } ] });
			}, this, ev.target))
			.catch(function(e) { ui.addNotification(null, E('p', {}, [ e.message ])); })
			.finally(L.bind(function(btn) { btn.firstChild.data = _('Upload archive...'); }, this, ev.target));
	},

	render: function(data) {
		const top = E('div', { 'class': 'ppfl-top' }), job = this.jobBox = E('div', {});
		ppj.jobNotice(job);
		Promise.all([ L.resolveDefault(callResetPlan(false), null), L.resolveDefault(callRestoreReport(), null) ]).then(function(x) {
			const kids = [];
			const p = x[0] && x[0].plan && x[0].plan.unit_env_reset, last = x[0] && x[0].last && x[0].last.unit_env_reset;
			if (p && p.marker && p.marker.present && p.marker.this_slot) {
				const failed = last && (last.result === 'failed' || last.result === 'refused');
				kids.push(gpon.notice(failed ? 'err' : 'warn', [
					E('p', {}, [ failed ? _('A reset to defaults is pending and could not finish: %s').format(last.refused ? resetRefusal(last.refused)
						: _('the boot loader settings could not be written'))
						: _('A reset to defaults is pending: it runs at the next boot of the module.') ]),
					(failed && !last.refused && last.env_write) ? detail(last.env_write.why) : '',
					E('div', {}, [ btn(_('Cancel the reset'), function() { cancelReset(); }, 'cbi-button-negative') ]) ], { title: _('Reset to defaults') }));
			}
			kids.push(restoreReportNode(x[1]));
			kids.push(E('p', {}, [ _('A full backup of the flash, the two firmware images and which one starts:'), ' ',
				E('a', { 'href': L.url('admin/gpon/flash') }, [ _('GPON › Flash') ]) ]));
			ppt.content(top, kids);
		});
		return Promise.resolve(this.stock.render.call(this, data)).then(function(node) {
			const h = node.querySelector('h2');
			if (h && h.parentNode)
				h.parentNode.insertBefore(top, h.nextSibling);
			else
				node.insertBefore(top, node.firstChild);
			top.parentNode.insertBefore(job, top);
			/* looked up through an alias on purpose: i18n-scan must not copy LuCI's msgid into our catalogue — a second translation of
			   it would make the lookup depend on which catalogue LuCI loads first (po_work's one-translation rule), and this match
			   needs exactly the text LuCI's own view shows */
			const luciTr = _;
			const stockText = luciTr('To restore configuration files, you can upload a previously generated backup archive here. To reset the firmware to its initial state, click "Perform reset" (only possible with squashfs images).');
			node.querySelectorAll('.cbi-section-descr, .cbi-value-description, p, div').forEach(function(el) {
				if (el.childElementCount === 0 && el.textContent.trim() === stockText)
					el.textContent = _('To restore configuration files, upload a backup archive made on this page. To reset this module to its factory defaults, click "Perform reset".');
			});
			return node;
		});
	},

	/* no footer, as LuCI's own flash page (load() copies its nulls too; stated here so the page's class says it) */
	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
