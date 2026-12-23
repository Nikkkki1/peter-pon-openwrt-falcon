// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require form';
'require uci';
'require ui';
'require fs';
'require network';
'require tools.gpon as gpon';
'require tools.gpon_svg as gsvg';
'require tools.pp_models as ppm';
'require tools.pp_fidelity as ppfid';
'require tools.pp_theme as ppt';


function T(o, text) { return gpon.tip(o, text); }
/* an option's help text (part i, or every part): the module's table, gpon_keys.h GPON_KEY_GUIDE — one home for the text
 * this page shows and the AI-agent reference reads; translated at run time (msgids: msgids/gpon_keytext.js) */
function K(key, i) { return gpon.keyText(key, i); }


/* ONU-MODE BEGIN */
const ONU_MODE = {
	"nSerial": { "simple": "basic" },
	"omci_loid": { "simple": "basic" },
	"omci_lpwd": { "simple": "basic" },
	"ploam_password_fmt": { "simple": "basic" },
	"ploam_password": { "simple": "basic" },
	"persona": { "simple": "ident" },
	"vendor_id": { "simple": "ident" },
	"equipment_id": { "simple": "ident" },
	"ont_version": { "simple": "ident" },
	"omcid_version": { "simple": "ident" },
	"omcid_version2": { "simple": "ident" },
	"omcc_version": { "simple": "ident" },
	"_ident_iphost": { "simple": "ident" },
	"uni_type": { "simple": "ident" },
	"uvlan": {},
	"_uvlan_status": {},
	"tvlan": {},
	"_tvlan_status": {},
	"_mgmt_status": {},
	"vlandebug": {},
	"olt_fw_download": {},
	"olt_image_sink": {},
	"olt_fw_guard": {},
	"pon_load_sweep": {},
	"start_offset_learn": {},
	"power_saving": {},
	"power_level": {},
	"disable_rx_los_status": {},
	"lan_policer": {},
	"lan_policer_cir": {},
	"lan_policer_cbs": {},
	"host_shaper": {},
	"host_shaper_rate": {},
	"host_shaper_burst": {},
	"lldp_mndp": {},
	"asc": {},
	"allow_host_boot_env": { "uci": "sfp_eeprom.default" },
	"chip_write": { "uci": "sfp_eeprom.default" },
	"a0_vendor_name": { "uci": "sfp_eeprom.default" },
	"a0_vendor_oui": { "uci": "sfp_eeprom.default" },
	"a0_vendor_pn": { "uci": "sfp_eeprom.default" },
	"a0_vendor_rev": { "uci": "sfp_eeprom.default" },
	"a0_vendor_sn": { "uci": "sfp_eeprom.default" },
	"a0_date_code": { "uci": "sfp_eeprom.default" },
	"write_protect": { "uci": "sfp_eeprom.default" },
	"failsafe_delay": {},
	"line": {},
	"totalrebootwait": {},
	"totalreboottry": {},
	"total_lct_try": {},
	"total_lct_wait": {},
	"trackip1": {},
	"trackip2": {},
	"disable_sigstatus": {},
	"los_restore": {},
	"los_restore_window": {},
	"rebootlog": {},
	"rebootdirect": {},
	"rebootwait": {}
};
/* ONU-MODE END */

/* is the stored value of option `name` one of its defaults (the module's option table, gpon.keyDef; absent / '' = null)? A list value is a default
 * only while it is empty; false for an option without a row */
function onuDefault(name) {
	const r = ONU_MODE[name];
	if (!r)
		return false;
	const at = (r.uci || 'gpon.onu').split('.');
	const v = uci.get(at[0], at[1], name);
	if (Array.isArray(v))
		return v.length === 0;
	return gpon.keyDef((r.uci || 'gpon.onu') + '.' + name).indexOf((v == null || v === '') ? null : String(v)) >= 0;
}

/* the Simple-mode tab of option `name`: its own (ONU_MODE simple), 'set' for an expert option that is not at its default, or
 * '_hidden' (notes and buttons without a row, and expert options at their default) */
function simpleTab(name) {
	const r = ONU_MODE[name];
	if (r && r.simple)
		return r.simple;
	if (String(name).charAt(0) === '_')
		return '_hidden';
	return onuDefault(name) ? '_hidden' : 'set';
}

/* Simple mode, after every render of the map (the first one and the one after each Save): the '_hidden' pane leaves the tab
 * group (its menu entry is removed; the pane moves into an undisplayed box INSIDE the map, so LuCI's form still finds,
 * validates and saves its fields), and a tab is active. */
function simpleHide(mapEl) {
	const pane = mapEl.querySelector('[data-tab="_hidden"][data-tab-title]');
	if (!pane)
		return;
	const group = pane.parentNode;
	const menu = group.previousElementSibling;
	const li = menu ? menu.querySelector('li[data-tab="_hidden"]') : null;
	if (li)
		li.remove();
	pane.removeAttribute('data-tab-title');
	pane.setAttribute('data-tab-active', 'false');
	const box = E('div', { 'class': 'gpon-simple-hidden', 'style': 'display:none', 'aria-hidden': 'true' });
	group.parentNode.insertBefore(box, group.nextSibling);
	box.appendChild(pane);
	if (menu && !menu.querySelector('li.cbi-tab')) {
		const first = Array.prototype.filter.call(menu.querySelectorAll('li[data-tab]'), function(l) { return l.style.display !== 'none'; })[0];
		if (first) {
			first.classList.add('cbi-tab');
			first.classList.remove('cbi-tab-disabled');
			group.querySelectorAll(':scope > [data-tab]').forEach(function(p) {
				p.setAttribute('data-tab-active', p.getAttribute('data-tab') === first.getAttribute('data-tab') ? 'true' : 'false');
			});
		}
	}
}

return view.extend({
	load: function() {
		const sfpJson = L.resolveDefault(fs.read('/var/run/omci-ng/sfp_i2c.json').then(JSON.parse), null);
		return Promise.all([
			gpon.loadSettings(),
			L.resolveDefault(gpon.callIpHost(), null),
			L.resolveDefault(gpon.callApplyCaps(), {}),
			sfpJson,                                                    /* what the router reads */
			L.resolveDefault(network.getNetwork('mgmt'), null),   /* the managed mgmt interface, to show its live address */
			L.resolveDefault(gpon.callServices(), null),               /* whether each local VLAN setting is in force */
			gpon.loadKeyForms(),                                        /* the registry's forms every field validates by */
			gpon.profileGet(null),
			L.resolveDefault(gpon.callOmcidState(), null),              /* the PLOAM state (the route strip's Authentication) */
			L.resolveDefault(gpon.callAgentPage(), null),               /* an imported profile on trial (the journal's open one) */
			sfpJson.then(function(j) {
				const ea = (j && j.sfp_i2c && Array.isArray(j.sfp_i2c.eeprom_addr)) ? j.sfp_i2c.eeprom_addr : null;
				return (ea && ea[0] !== 0xFF) ? null : gpon.stickId();
			}),
			/* the address the LOS restore leaves (monitor.json los.restore_address: the monitor's own copy of it) */
			L.resolveDefault(fs.read('/var/run/omci-ng/monitor.json').then(JSON.parse), null)
		]);
	},

	render: function(data) {
		if (!data[0])
			return gpon.settingsNotice(this);
		const caps = data[2] || {};
		const eff = function(key, trigger) { return gpon.applyEffect(caps, key, trigger); };
		const restarts = function(key) { return eff(key) === 'reregister'; };   /* omcid re-registers in-process */
		const omcidRunning = !!(caps.omcid && caps.omcid.running);
		const effSerial = (data[3] && data[3].identity && data[3].identity.gpon_sn) || null;
		const pers = (data[7] && data[7].persona) || null;
		const persFam = (pers && pers.family) || {};
		const persBase = (pers && pers.base) || {};
		/* the base's label (else its name) */
		const persName = (pers && pers.name) ? String(pers.label || pers.name) : null;
		/* the devices the chooser handed back on this page (a model picked and not saved yet: its label on the button) */
		const picked = {};
		const rowOfUci = function(uciKey) { return gpon.identityRowOf(pers, uciKey); };
		const customProfiles = uci.sections('gpon', 'profile').map(function(x) {
			return { name: x['.name'], label: x.label != null ? String(x.label) : x['.name'], base: x.base != null ? String(x.base) : 'auto' };
		});
		let m, s, o;

		/* what the Service Map says about each local VLAN setting — in force or not, and whether an operator service carries
		 * it. The words come from the structured fields (placed / carried), in the page's language; omcid's own sentence (`why`,
		 * English) is the hover detail. Only the icon is coloured: the text keeps the theme's colour (the contrast gate). */
		const svcMap = data[5];
		const svcLocal = (svcMap && !svcMap.error && svcMap.local) ? svcMap.local : null;
		const ICON_OF = { ok: [ 'check', 'var(--success-color-high,#2e7d32)' ], warn: [ 'alert', 'var(--warn-color-high,#ef6c00)' ],
			err: [ 'cross', 'var(--error-color-high,#c62828)' ], wait: [ 'clock', 'currentColor' ] };
		const stLine = function(kind, text, detail, lead) {
			const ic = ICON_OF[kind] || ICON_OF.wait;
			return E('div', { 'style': 'display:flex; gap:.45em; align-items:flex-start; margin:.15em 0', 'title': detail || '' }, [
				E('span', { 'style': 'color:' + ic[1] + '; flex:0 0 auto; line-height:0; padding-top:.15em' }, [ gpon.icon(ic[0], 16) ]),
				E('span', {}, lead ? [ E('strong', {}, [ lead ]), ' ', text ] : [ text ]) ]);
		};
		const placedLine = function(st, lead) {
			if (!st)
				return stLine('wait', _('Takes effect once the OLT has set up the services.'), null, lead);
			if (st.placed !== true)
				return /^waiting/.test(st.why || '') ? stLine('wait', _('Waiting for the OLT to set up the line.'), st.why, lead)
					: stLine('err', _('Not in force.'), st.why, lead);
			if (st.carried === 'yes')
				return stLine('ok', _('In force: an operator service carries it.'), st.why, lead);
			if (st.carried === 'no')
				return stLine('warn', _('In force, but no operator service carries this VLAN: its frames reach no service.'), st.why, lead);
			return stLine('ok', _('In force.'), st.why, lead);
		};
		const refusedLines = function(opt) {
			return ((svcLocal && Array.isArray(svcLocal.refused)) ? svcLocal.refused : []).filter(function(r) { return r && r.option === opt; })
				.map(function(r) { return stLine('err', _('Not used: "%s".').format(r.text || ''), r.why); });
		};
		const vidWord = function(v) { return (v === 'untagged' || v === 'u') ? _('untagged') : (v === 'none') ? _('not delivered') : _('VLAN %d').format(+v); };

		m = new form.Map('gpon', _('GPON ONU Configuration'), gpon.isExpert()
			? _('What the OLT checks and reads, how services reach the router and how to maintain the module. Each setting shows when changes take effect after "Save & Apply".')
			: _('What the operator needs to let this module connect. Each setting shows when changes take effect after "Save & Apply".'));
		m.chain('sfp_eeprom');   /* allow_host_boot_env (Advanced tab) is sfp_eeprom.default, not gpon.onu */
		this.map = m;

		/* the mode switch above the tabs, and in Simple mode the hidden pane taken out — after EVERY render of the
		   map (Save re-renders it, form.js Map.save → renderContents) */
		const expert = gpon.isExpert();
		const rc = m.renderContents;
		const effects = E('div', { 'class': 'gpon-apply-notice', 'aria-live': 'polite' });
		let redraw = null;
		/* the route strip — created once, put back after each re-render (as the notice); its stages open LuCI's own tabs */
		let mapEl = null, tabbed = false;
		const strip = gpon.route({ simple: !expert, onStage: function(id) { if (mapEl) gpon.openTab(mapEl, id); } });
		m.renderContents = function() {
			return rc.apply(this, arguments).then(function(el) {
				if (!expert)
					simpleHide(el);
				const descr = el.querySelector(':scope > .cbi-map-descr');
				const sw = gpon.modeSwitch(expert, function() { return !!el.querySelector('[data-changed="true"]'); });
				el.insertBefore(sw, descr ? descr.nextSibling : el.firstChild);
				el.insertBefore(strip.node, sw.nextSibling);
				el.insertBefore(effects, strip.node.nextSibling);
				mapEl = el;
				if (!tabbed) {
					tabbed = true;
					if (window.location.hash === '#ident')
						gpon.openTab(el, 'ident');
					/* (and the address changed to #ident while this page is open) */
					/* (the page's own listener: ppt.on drops it once another page is shown — a bare addEventListener stayed on
					   window after every in-page visit, holding the whole view) */
					ppt.on(window, 'hashchange', function() { if (window.location.hash === '#ident' && mapEl) gpon.openTab(mapEl, 'ident'); }, { node: el });
					strip.current(gpon.onTab(el, function(name) { strip.current(name); }));
				}
				else {
					const li = el.querySelector('.cbi-tabmenu > li.cbi-tab[data-tab]');
					strip.current(li ? li.getAttribute('data-tab') : null);
				}
				if (redraw)
					redraw();
				else
					redraw = gpon.applyNoticeWatch(m, caps, el, effects);
				return el;
			});
		};

		s = m.section(form.NamedSection, 'onu', 'gpon');
		s.anonymous = true;
		s.addremove = false;

		/* "What the OLT sees" (was "Identity") — every value the OLT reads, in both modes; its description is the tab's one
		 * line. (No "Connection type" tab any more: Simple mode's shape question is on this tab.) */
		const identDescr = _('What the OLT reads from this module. It decides which services the OLT sets up.');
		if (expert) {
			s.tab('basic', _('Authentication'));
			s.tab('ident', _('What the OLT sees'), identDescr);
			const mcv = String(uci.get('gpon', 'onu', 'mc_vlan') || '').trim();
			const mcWhat = (mcv === 'u') ? _('untagged (no VLAN)') : /^[0-9]+$/.test(mcv) ? _('VLAN %d').format(+mcv) : null;
			/* (a sentence of its own for "off": a negation does not fit into "reaches the router %s" in every language) */
			const mcLine = (mcv === 'x') ? _('TV does not reach the router (turned off).') : mcWhat ? _('TV reaches the router %s.').format(mcWhat) : null;
			/* with no TV choice set the line is a
			 * pointer to where it is made — one sentence, no claim about what this line's OLT set up */
			s.tab('vlan', _('Delivery'), E('span', {}, [ _('What the router receives. The OLT does not see these settings.'),
				E('span', { 'class': 'gpon-tv-line', 'style': 'display:block; margin-top:.3em' }, mcLine
					? [ mcLine + ' ', E('a', { 'href': L.url('admin/gpon/connection') }, _('Change it on the Connection page')) ]
					: [ E('a', { 'href': L.url('admin/gpon/connection') }, _('How TV reaches the router is chosen on the Connection page.')) ]) ]));
			s.tab('advanced', _('Advanced'), E('a', { 'href': L.url('admin/gpon/connection') + '#gpc-lr' },
				[ _('The last-resort settings are on the Connection page.') ]));
			s.tab('sfp', _('Module EEPROM'));
			s.tab('maint', _('Automatic Maintenance'));
		}
		else {
			/* Simple: every taboption() below lands in the tab simpleTab() picks; the calls themselves are unchanged */
			s.tab('basic', _('Authentication'));
			s.tab('ident', _('What the OLT sees'), identDescr);
			s.tab('set', _('Set on this unit'), _('Settings that differ from their defaults. Expert mode shows each one on its own tab.'));
			s.tab('_hidden', '-');
			const taboption = s.taboption;
			s.taboption = function(tab, cls, name) {
				const args = Array.prototype.slice.call(arguments);
				args[0] = simpleTab(name);
				return taboption.apply(this, args);
			};
		}

		/* ---------------------------------------------------------------- authentication */
		o = s.taboption('basic', form.Value, 'nSerial', _('GPON SN'), _('The serial number the OLT checks to recognise the module.'));
		o.placeholder = effSerial || 'HWTC1234ABCD';
		o.validate = gpon.vKey('gpon.onu.nSerial');
		T(o, K('gpon.onu.nSerial') + '\n' +
			gpon.applyText(caps, 'gpon.onu.nSerial'));

		const loidEffect = (restarts('gpon.onu.omci_loid') || restarts('gpon.onu.omci_lpwd')) ? gpon.omcidRestartText() : '';
		o = s.taboption('basic', form.Value, 'omci_loid', _('LOID'), _('Logical ONU ID, for OLTs that authenticate by LOID.'));
		o.validate = gpon.vKey('gpon.onu.omci_loid');
		T(o, K('gpon.onu.omci_loid') + '\n' + loidEffect);

		o = s.taboption('basic', form.Value, 'omci_lpwd', _('LOID Password'), _('The password (check code) that belongs to the LOID.'));
		o.validate = gpon.vKey('gpon.onu.omci_lpwd');
		T(o, K('gpon.onu.omci_lpwd') + '\n' + loidEffect);

		/* the PLOAM password and its notation (OURS: gpon.onu.ploam_password_fmt — absent = text, 'hex'; config_onu co_pure.h). The
		   ONU sends exactly 10 bytes; the line under the field shows them as the user types (gpon.js PLOAM-PURE = config_onu's
		   rules, one vector file). The format is stored as the option's absence for text (rmempty), so an older file reads the
		   same, and a stored value the selector does not offer is saved as text. */
		o = s.taboption('basic', form.ListValue, 'ploam_password_fmt', _('PLOAM Password Format'), _('How the PLOAM password below is written.'));
		const pwFmt = o;
		o.value('', _('Text (up to 10 characters)'));
		o.value('hex', _('Hex (20 hex digits)'));
		T(o, K('gpon.onu.ploam_password_fmt') + '\n' +
			gpon.applyText(caps, 'gpon.onu.ploam_password_fmt'));

		o = s.taboption('basic', form.Value, 'ploam_password', _('PLOAM Password'), _('Registration password checked by some OLTs during activation.'));
		const pwOpt = o;
		o.validate = gpon.vKey('gpon.onu.ploam_password', function(section_id) {
			return { 'gpon.onu.ploam_password_fmt': pwFmt.formvalue(section_id) };
		});
		/* the 10 bytes under the field, from the two widgets' current values */
		const ploamPreview = function(section_id, fmt, value) {
			const r = gpon.ploamBytes(fmt === 'hex' ? 'hex' : 'text', value);
			if (r.bytes)
				return [ _('Bytes sent to the OLT:') + ' ', E('code', {}, [ gpon.ploamHex(r.bytes, ' ') ]) ];
			return [ r.empty ? _('No password: 10 bytes of 0x00.') : '\u2014' ];   /* invalid: the field says why */
		};
		const ploamRefresh = function(section_id) {
			const el = document.querySelector('[data-ploam-preview="' + section_id + '"]');
			if (!el)
				return;
			while (el.firstChild)
				el.removeChild(el.firstChild);
			ploamPreview(section_id, pwFmt.formvalue(section_id), pwOpt.formvalue(section_id)).forEach(function(n) {
				el.appendChild(typeof n === 'string' ? document.createTextNode(n) : n);
			});
		};
		o.renderWidget = function(section_id, option_index, cfgvalue) {
			const w = form.Value.prototype.renderWidget.apply(this, arguments);
			/* a readout, not help text: no description class (bootstrap gives that a '?' icon); the theme's own colour, dimmed */
			const line = E('div', { 'data-ploam-preview': section_id, 'aria-live': 'polite',
				'style': 'margin:.35em 0 0; font-size:90%; opacity:.85; overflow-wrap:anywhere' },
				ploamPreview(section_id, uci.get('gpon', section_id, 'ploam_password_fmt'), cfgvalue));
			const box = E('div', {}, [ w, line ]);
			box.addEventListener('input', function() { ploamRefresh(section_id); });
			box.addEventListener('widget-change', function() { ploamRefresh(section_id); });
			return box;
		};
		/* a change of format keeps the password: the 10 bytes of the old notation are written in the new one (to hex always, to
		   text when they are printable characters + 0x00 padding; hex bytes that are not, typed short enough to pass as text, as
		   the 20 digits, which Text refuses); any other value stays as typed, and the field says why */
		const fmtWas = {};
		pwFmt.onchange = function(ev, section_id, value) {
			const was = (section_id in fmtWas) ? fmtWas[section_id] : (this.cfgvalue(section_id) || '');
			fmtWas[section_id] = value;
			const el = pwOpt.getUIElement(section_id);
			if (el) {
				const r = gpon.ploamBytes(was === 'hex' ? 'hex' : 'text', el.getValue());
				if (r.bytes && value === 'hex')
					el.setValue(gpon.ploamHex(r.bytes, ''));
				else if (r.bytes && gpon.ploamNotation(r.bytes).fmt === 'text')
					el.setValue(gpon.ploamNotation(r.bytes).value);
				else if (r.bytes && !gpon.ploamBytes('text', el.getValue()).error)
					el.setValue(gpon.ploamHex(r.bytes, ''));   /* hex bytes Text cannot hold, typed short ("0x1234") — kept as typed,
					                                              Text would take its 6 characters: the 20 digits instead, which Text refuses */
				el.triggerValidation();
			}
			ploamRefresh(section_id);
		};
		T(o, K('gpon.onu.ploam_password', 0) + '\n' +
			gpon.applyText(caps, 'gpon.onu.ploam_password') + '\n' +
			K('gpon.onu.ploam_password', 1));


		const trial = gpon.trialOf(data[9]);
		const hhmm = function(d) { return d.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' }); };
		/* the route strip's three stages from what the page read (omcid_state, services, profile_get), and — only while the
		 * line is not complete — the same three read again at +3, +6, +12, +24 and +48 s, stopping at the first complete answer */
		const lineOf = function(st, svc, pg) {
			return gpon.lineStages({ ploam: st ? st.ploam_state : null, running: pg ? !!pg.running : !!(st && st.running), persona: pg ? pg.persona : null,
				brief: gsvg.laneBrief(svc), expert: expert, trial: !!trial,
				creds: { password: !!uci.get('gpon', 'onu', 'ploam_password'), loid: !!uci.get('gpon', 'onu', 'omci_loid') } });
		};
		const line0 = lineOf(data[8], data[5], data[7]);
		strip.update(line0);
		if (line0.follow) {
			let pgHeld = data[7];                                       /* (the persona held: profile_get answers "unchanged") */
			strip.watching(true);
			gpon.followUntil(function() {
				return Promise.all([ L.resolveDefault(gpon.callOmcidState(), null), L.resolveDefault(gpon.callServices(), null),
					gpon.profileGet(pgHeld) ]).then(function(r) {
					pgHeld = r[2];
					const ln = lineOf(r[0], r[1], r[2]);
					strip.update(ln);
					return ln;
				});
			}, function(ln) { return !ln.follow; }, { node: strip.node, onEnd: function() { strip.watching(false); } });
		}

		const COMMON_OPTS = [ 'vendor_id', 'equipment_id', 'ont_version', 'omcid_version', 'omcid_version2', 'omcc_version' ];
		/* the value the OLT reads now (a row's in_force), '' without omcid's answer */
		const inForce = function(opt) { const c = rowOfUci('gpon.onu.' + opt); return (c && c.in_force && c.in_force.value != null) ? String(c.in_force.value) : ''; };
		const rowValue = function(sid, opt) { const v = s.formvalue(sid, opt); return (v != null) ? String(v) : String(uci.get('gpon', sid, opt) || ''); };

		const keyNames = String((data[6] && data[6]['gpon.onu.persona']) || '').replace(/^enum:/, '').split('|')
			.filter(function(n) { return n && n !== 'auto' && n !== 'generic'; });
		const genText = persFam.maker ? _('A generic %s ONT', 'the serial number\'s maker').format(String(persFam.maker))
			: _('A generic ONT of the serial number\'s maker');
		/* the closed state: the saved choice's name, and one quiet line — the model Automatic picks, how well the module knows it (its mark and source), a trial, or a name
		 * the library lacks */
		const persText = function(v) {
			if (!v)
				return _('Automatic (recommended)');
			if (v === 'generic')
				return genText;
			if (picked[v])
				return String(picked[v].label || v);
			const cp = customProfiles.filter(function(p) { return p.name === v; })[0];
			if (cp)
				return cp.label;
			return (pers && pers.name === v && persName) ? persName : String(v);
		};
		const persSub = function(v) {
			if (!v)
				return (pers && persBase.by === 'identity' && persName) ? _('Picks %s from the Vendor ID and Equipment ID.').format(persName) : null;
			if (v === 'generic')
				return null;
			if (persBase.option && persBase.option.rejected && String(persBase.option.value || '') === v)
				return _('Not a model this firmware has: the module chooses from the identity.');
			if (customProfiles.some(function(p) { return p.name === v; }))
				return _('A custom profile of this module');
			const inForceNow = !picked[v] && pers && pers.name === v;
			if (inForceNow && trial)
				return trial.until ? _('On trial until %s.').format(hhmm(trial.until)) : _('On trial — it is kept if the line stays up, else undone.');
			return ppfid.brief(inForceNow ? pers.fidelity : picked[v] ? ppfid.of(picked[v]) : null);
		};
		const ovBox = E('div', { 'class': 'gpon-overrides', 'aria-live': 'polite' });
		let ovAsk = 0;
		const drawOverrides = function(sid, val) {
			const seq = ++ovAsk;
			const saved = String(uci.get('gpon', sid, 'persona') || '');
			if (String(val || '') === saved) {
				ppt.content(ovBox, gpon.overridesNote({ persona: pers, link: expert }) || []);
				return;
			}
			const set = { 'gpon.onu.persona': String(val || '') };
			COMMON_OPTS.forEach(function(k) {
				const v = rowValue(sid, k);
				if (v !== String(uci.get('gpon', sid, k) || ''))
					set['gpon.onu.' + k] = v;
			});
			ppt.content(ovBox, []);
			L.resolveDefault(gpon.callProfilePreview(set), null).then(function(r) {
				if (seq === ovAsk && r && r.ok === true && r.persona)
					ppt.content(ovBox, gpon.overridesNote({ list: gpon.cellsReplacing(r.persona) }) || []);
			});
		};
		o = s.taboption('ident', form.Value, 'persona', _('The operator\'s ONT model'),
			_('Automatic picks the model from the Vendor ID and Equipment ID below.'));
		o.rmempty = true;
		o.validate = gpon.vKey('gpon.onu.persona');
		o.renderWidget = function(sid, option_index, cfgvalue) {
			const hf = new ui.Hiddenfield((cfgvalue == null) ? '' : String(cfgvalue), { id: this.cbid(sid) });
			const input = hf.render();
			let pb = null;
			const draw = function() { pb.set(persText(input.value), persSub(input.value)); };
			pb = gpon.pickButton({ label: _('The operator\'s ONT model'), onOpen: function(button) {
				ppm.open({ mode: 'choose', value: String(input.value || ''), persona: pers, names: keyNames, opener: button,
					profiles: customProfiles,
					ctx: { vid: rowValue(sid, 'vendor_id') || inForce('vendor_id'), eid: rowValue(sid, 'equipment_id') || inForce('equipment_id'),
						family: (persFam.by === 'serial') ? persFam.name : null },
					onUse: function(r) {
						if (r.device)
							picked[r.value] = r.device;
						if (r.value != null && String(r.value) !== String(input.value)) {
							input.value = String(r.value);
							input.setAttribute('data-changed', 'true');
							input.dispatchEvent(new CustomEvent('widget-change', { bubbles: true }));
						}
						draw();
					} });
			} });
			pb.node.setAttribute('data-pick', 'gpon.onu.persona');
			pb.node.appendChild(input);
			/* the line goes after the widget inside the field, never around it (a wrapper broke openwrt-2020's width rule) */
			pb.node.appendChild(ovBox);
			draw();
			drawOverrides(sid, input.value);
			return pb.node;
		};
		o.onchange = function(ev, sid, val) { drawOverrides(sid, val); };
		T(o, K('gpon.onu.persona') + '\n' +
			gpon.applyText(caps, 'gpon.onu.persona'));

		const cellOpt = function(o) {
			const cell = rowOfUci('gpon.onu.' + o.option) || { name: gpon.optionName(o.option), overridable: true, common: true,
				store: 'unit', place: { store: 'unit', uci: 'gpon.onu.' + o.option } };
			o.title = String(cell.name || gpon.optionName(o.option));
			gpon.cellCoord(o, cell, expert);
			o.rmempty = true;
			o.renderWidget = function(sid, option_index, cfgvalue) {
				return gpon.cellRow(cell, { home: true, head: false, expert: expert, id: this.cbid(sid),
					value: (cfgvalue == null) ? null : String(cfgvalue), validate: L.bind(this.validate, this, sid) });
			};
		};
		o = s.taboption('ident', form.Value, 'vendor_id');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.vendor_id');
		T(o, K('gpon.onu.vendor_id') + '\n' + gpon.applyText(caps, 'gpon.onu.vendor_id'));

		o = s.taboption('ident', form.Value, 'equipment_id');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.equipment_id');
		T(o, K('gpon.onu.equipment_id') + '\n' + gpon.applyText(caps, 'gpon.onu.equipment_id'));

		o = s.taboption('ident', form.Value, 'ont_version');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.ont_version');
		T(o, K('gpon.onu.ont_version') + '\n' + gpon.applyText(caps, 'gpon.onu.ont_version'));

		o = s.taboption('ident', form.Value, 'omcid_version');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.omcid_version');
		T(o, K('gpon.onu.omcid_version') + '\n' + gpon.applyText(caps, 'gpon.onu.omcid_version'));

		o = s.taboption('ident', form.Value, 'omcid_version2');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.omcid_version2');
		T(o, K('gpon.onu.omcid_version2') + '\n' + gpon.applyText(caps, 'gpon.onu.omcid_version2'));

		o = s.taboption('ident', form.Value, 'omcc_version');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.omcc_version');
		T(o, K('gpon.onu.omcc_version') + '\n' + gpon.applyText(caps, 'gpon.onu.omcc_version'));

		const ipRow = rowOfUci('network.host_dev.macaddr');
		const ipNow = data[1] || {};
		o = s.taboption('ident', form.DummyValue, '_ident_iphost', ipRow ? ipRow.name : null);
		if (!ipRow)
			o.render = function() { return E('div', { 'hidden': '', 'data-name': '_ident_iphost' }); };
		o.renderWidget = function(sid) {
			const none = (ipNow.present === true && ipNow.mac) ? null : (ipNow.present === false) ? _('hidden from the OLT') : _('not known now');
			return gpon.cellRow(Object.assign({}, ipRow, { in_force: none ? null : { value: String(ipNow.mac), from: 'unit' } }),
				{ home: false, head: false, expert: expert, id: this.cbid(sid), none: none,
					link: { href: L.url('admin/network/network'), text: _('Change it on Network › Interfaces › Devices') } });
		};
		T(o, K('network.host_dev.macaddr'));

		/* form.js renders only a STRING description, so a line with a link is added after the option renders */
		const below = function(o, make) {
			const prev = o.render;
			o.render = function() {
				return Promise.resolve(prev.apply(this, arguments)).then(function(el) {
					const f = (el && el.querySelector) ? (el.querySelector('.cbi-value-field') || el) : null;
					if (f)
						f.appendChild(make());
					return el;
				});
			};
		};

		const uniRow = rowOfUci('gpon.onu.uni_type');
		const uniModel = (uniRow && uniRow.model && uniRow.model.state === 'value') ? String(uniRow.model.value) : null;
		const UNI_WORDS = { pptp: _('a fibre box with a separate router (PPTP)'), veip: _('a router with the fibre box built in (VEIP)') };
		o = s.taboption('ident', form.ListValue, 'uni_type', _('The operator\'s ONT is:'));
		o.widget = 'radio';
		o.orientation = 'vertical';
		o.value('pptp', UNI_WORDS.pptp);
		o.value('veip', UNI_WORDS.veip);
		o.default = (uniModel === 'veip') ? 'veip' : 'pptp';
		o.rmempty = true;
		below(o, function() {
			return E('div', { 'class': 'cbi-value-description gpon-uni-model' }, [ _('Model:') + ' ' +
				(uniModel ? (UNI_WORDS[uniModel] || uniModel) : (uniRow && uniRow.model) ? gpon.cellSourceText(uniRow.model)
					: _('not known now')) ]);
		});
		T(o, K('gpon.onu.uni_type') + '\n' +
			gpon.applyText(caps, 'gpon.onu.uni_type'));

		o = s.taboption('ident', form.DummyValue, '_ident_how');
		o.render = function() {
			return expert ? E('div', { 'class': 'cbi-value', 'data-name': '_ident_how' }, [ gpon.identityHow() ])
				: E('div', { 'hidden': '', 'data-name': '_ident_how' });
		};

		o = s.taboption('vlan', form.Value, 'uvlan', _('PVID'), _('VLAN tag added to untagged frames from the router (0-4094, or "u").'));
		o.validate = gpon.vKey('gpon.onu.uvlan');
		/* with the field empty the module decides — the OLT's rule when it reaches a service, else R9 */
		T(o, K('gpon.onu.uvlan') +
			((eff('gpon.onu.uvlan') === 'live') ? '\n' + _('Applied immediately on Save & Apply.') : ''));

		/* whether the saved PVID is in force (the Service Map's local.untag) — shown only while one is saved */
		o = s.taboption('vlan', form.DummyValue, '_uvlan_status', _('PVID status'));
		o.depends({ uvlan: /./ });
		o.renderWidget = function(section_id) {
			return E('div', { 'id': this.cbid(section_id) }, [ placedLine(svcLocal ? svcLocal.untag : null) ].concat(refusedLines('uvlan')));
		};

		o = s.taboption('vlan', form.Value, 'tvlan', _('VLAN Translation'), _('Map router-side VLANs to operator VLANs, e.g. 2:41,3:43,4:u,5:44@5'));
		below(o, function() {
			return E('div', { 'class': 'cbi-value-description gpon-also' }, [ _('Also set per service on GPON › Connection, from the ✎ at each service\'s router end.') + ' ',
				E('a', { 'href': L.url('admin/gpon/connection') }, [ _('Open the Connection page') ]) ]);
		});
		o.placeholder = '2:41,3:43,4:u,5:44@5';
		o.validate = gpon.vKey('gpon.onu.tvlan');
		T(o, K('gpon.onu.tvlan') +
			((eff('gpon.onu.tvlan') === 'live') ? '\n' + _('Applied immediately on Save & Apply.') : ''));

		/* each saved pair, in force or not (local.tvlan[]), and the text that was not used (local.refused[]) */
		o = s.taboption('vlan', form.DummyValue, '_tvlan_status', _('VLAN Translation status'));
		o.depends({ tvlan: /./ });
		o.renderWidget = function(section_id) {
			const pairs = (svcLocal && Array.isArray(svcLocal.tvlan)) ? svcLocal.tvlan : null;
			const rows = pairs ? pairs.map(function(t) {
				return placedLine(t, '%s → %s'.format(vidWord(t.router_vid), vidWord(t.olt_vid)) + ':');
			}) : [ placedLine(null) ];
			return E('div', { 'id': this.cbid(section_id) }, rows.concat(refusedLines('tvlan')));
		};


		o = s.taboption('vlan', form.DummyValue, '_mgmt_status', _('Management VLAN status'));
		o.render = function() {           /* (no field to depend on any more: drawn only while a VID is stored) */
			return /[0-9]/.test(String(uci.get('gpon', 'onu', 'mgmt_vlan') || '')) ? form.DummyValue.prototype.render.apply(this, arguments)
				: E('div', { 'style': 'display:none' });
		};
		o.renderWidget = function(section_id) {
			const net = data[4];
			const addr = net ? net.getIPAddr() : null;
			const kids = [];
			/* in force or not (local.mgmt_placed / mgmt_why), then the DHCP address on it */
			if (svcLocal && svcLocal.mgmt_placed === false)
				kids.push(/^waiting/.test(svcLocal.mgmt_why || '') ? stLine('wait', _('Waiting for the OLT to set up the line.'), svcLocal.mgmt_why)
					: stLine('err', _('Not in force.'), svcLocal.mgmt_why));
			kids.push(addr ? stLine('ok', _('Has address %s — the management VLAN is up.').format(addr.split('/')[0]))
				: stLine('err', _('No address yet. The operator may withhold internet until this VLAN gets one. Check the line is up and the VLAN is correct.')));
			return E('div', { 'id': this.cbid(section_id) }, kids.concat(refusedLines('mgmt_vlan')));
		};

		/* ---------------------------------------------------------------- advanced */
		o = s.taboption('advanced', form.ListValue, 'olt_fw_download', _('Firmware From the Operator'), _('What the module does when the OLT sends a firmware update. It is never installed.'));
		o.value('pretend', _('Download and keep it, never install it'));
		o.value('refuse', _('Refuse the download'));
		o.default = 'pretend';
		o.retain = true;
		T(o, K('gpon.onu.olt_fw_download') + '\n' +
			gpon.applyText(caps, 'gpon.onu.olt_fw_download'));

		o = s.taboption('advanced', form.Value, 'olt_image_sink', _('Send Firmware Copy To'), _('Where a firmware from the OLT is sent while it arrives, e.g. tcp://192.168.1.10:9000. Empty: not sent.'));
		o.rmempty = true;
		o.validate = gpon.vKey('gpon.onu.olt_image_sink');
		T(o, K('gpon.onu.olt_image_sink'));

		o = s.taboption('advanced', form.Flag, 'olt_fw_guard', _('Firmware protection'), _('Extra safety net against firmware from the operator'));
		o.enabled = '1';
		o.disabled = '0';
		o.default = '1';
		o.rmempty = true;
		T(o, K('gpon.onu.olt_fw_guard'));

		/* the shared fibre's downstream, all homes together (totals only): mod_onu's sweep, applied live by config_onu's knob; a
		 * sweep its safety check switched off stays off until this is switched off and on again (or the module restarts) */
		o = s.taboption('advanced', form.Flag, 'pon_load_sweep', _('Measure the whole fibre'), _('Measure total downstream traffic for all homes on this fibre'));
		o.enabled = '1';
		o.disabled = '0';
		o.default = '0';
		o.rmempty = true;
		T(o, K('gpon.onu.pon_load_sweep'));

		/* the one switch that backs out the remembered timing and the maker's usual one (config_onu's boot step,
		 * omcid's keeper: common/omng_soe.h) — on by default; taken at the next start */
		o = s.taboption('advanced', form.Flag, 'start_offset_learn', _('Remember the upstream timing'), _('Start with the timing that worked with this OLT. Taken at the next boot.'));
		o.enabled = '1';
		o.disabled = '0';
		o.default = '1';
		o.rmempty = true;
		T(o, K('gpon.onu.start_offset_learn'));

		/* what the module does with the power-saving mode the OLT sets (ME 336): omcid reads gpon.onu.power_saving at its start and
		 * reload and applies a change at once (never: the driver told to stay awake; olt: the mode the OLT set). The two choices
		 * are the option's own texts (the module's table, parts 0 and 1), so the page holds no wording of its own */
		o = s.taboption('advanced', form.ListValue, 'power_saving', _('Power saving'));
		o.value('never', K('gpon.onu.power_saving', 0));
		o.value('olt', K('gpon.onu.power_saving', 1));
		o.default = 'never';
		o.rmempty = true;

		/* what the module does with the OLT's transmit power-level requests: mod_onu's power_level, applied live by config_onu's
		 * knob (co_knob_power_level). Stored absent = olt (follow the OLT, the original firmware's), 'normal' =
		 * the laser stays at full power. The help is the option's own text (the module's table) */
		o = s.taboption('advanced', form.Flag, 'power_level', _('Ignore the OLT\'s transmit power level'), K('gpon.onu.power_level'));
		o.enabled = 'normal';
		o.disabled = 'olt';
		o.default = 'olt';
		o.rmempty = true;


		o = s.taboption('advanced', form.Flag, 'disable_rx_los_status', _('LAN Always Enabled'), _('Keep the LAN link up whatever the fibre state. Applied immediately, no reboot.'));
		T(o, K('gpon.onu.disable_rx_los_status'));

		o = s.taboption('advanced', form.Flag, 'lan_policer', _('Limit LAN Traffic to the Module'), _('Limit what the LAN sends to the module itself (this web page, SSH). Off by default; applied immediately.'));
		T(o, K('gpon.onu.lan_policer'));

		o = s.taboption('advanced', form.Value, 'lan_policer_cir', _('Limit: Committed Rate'), _('Empty = 8000000, the original firmware\'s value (about 1,000 frames per second).'));
		o.depends('lan_policer', '1');
		o.placeholder = '8000000';
		o.validate = gpon.vKey('gpon.onu.lan_policer_cir');
		T(o, K('gpon.onu.lan_policer_cir'));

		o = s.taboption('advanced', form.Value, 'lan_policer_cbs', _('Limit: Burst Size'), _('Empty = 240000, the original firmware\'s value.'));
		o.depends('lan_policer', '1');
		o.placeholder = '240000';
		o.validate = gpon.vKey('gpon.onu.lan_policer_cbs');
		T(o, K('gpon.onu.lan_policer_cbs'));

		o = s.taboption('advanced', form.Flag, 'host_shaper', _('Limit Operator Traffic to the Module'), _('Limit what the operator sends to the module\'s own address (its management, e.g. TR-069). Off by default; applied immediately.'));
		T(o, K('gpon.onu.host_shaper'));

		o = s.taboption('advanced', form.Value, 'host_shaper_rate', _('Limit: Rate (kbit/s)'), _('Empty = 512, the original firmware\'s limit.'));
		o.depends('host_shaper', '1');
		o.placeholder = '512';
		o.validate = gpon.vKey('gpon.onu.host_shaper_rate');
		T(o, K('gpon.onu.host_shaper_rate'));

		o = s.taboption('advanced', form.Value, 'host_shaper_burst', _('Limit: Burst (bytes)'), _('Empty = 2048, the original firmware\'s value.'));
		o.depends('host_shaper', '1');
		o.placeholder = '2048';
		o.validate = gpon.vKey('gpon.onu.host_shaper_burst');
		T(o, K('gpon.onu.host_shaper_burst'));

		/* the module's LLDP / MNDP announcements on the host link, transmit only; /etc/init.d/lldp_mndp is the
		   option's one reader (its reload trigger on a gpon commit starts or stops the sender). Only '1' switches it on; absent or
		   '0' = off. The help, its "applied on Save & Apply" included, is the option table's */
		o = s.taboption('advanced', form.Flag, 'lldp_mndp', _('Announce the Module to the Router (LLDP, MNDP)'));
		T(o, K('gpon.onu.lldp_mndp'));

		o = s.taboption('advanced', form.Flag, 'asc', _('Serial Console (ASC0)'), _('Warning — the console uses SFP signal pins. On the MA5671A, a host may interpret console signals as TX_FAULT. On the G-010S-A, the console uses module-present and TX_DISABLE, so a router may not detect the module. U-Boot reads this setting at boot.'));
		T(o, K('gpon.onu.asc'));

		o = s.taboption('advanced', form.Flag, 'allow_host_boot_env', _('Host May Change Boot Settings'), (eff('sfp_eeprom.default.allow_host_boot_env') === 'live')
			? _('Let the host router\'s EEPROM commands change U-Boot settings. Off by default; applied immediately.')
			: _('Let the host router\'s EEPROM commands change U-Boot settings. Off by default; reboot to apply.'));
		o.uciconfig = 'sfp_eeprom';
		o.ucisection = 'default';
		o.load = function(section_id) {   /* sfp_i2c also accepts true/on/yes: show those as checked */
			const v = uci.get('sfp_eeprom', 'default', 'allow_host_boot_env');
			return (v === '1' || v === 'true' || v === 'on' || v === 'yes') ? '1' : '0';
		};
		T(o, K('sfp_eeprom.default.allow_host_boot_env') + '\n' +
			((eff('sfp_eeprom.default.allow_host_boot_env') === 'live') ? _('Applied immediately on Save & Apply.') : _('Applies after a reboot.')));

		const sfpDoc = (data[3] && data[3].sfp_i2c) || {};
		/* the BACKEND's word on who answers the router at A0h — sfp_i2c.json eeprom_addr[0] (0x80 or more: the
		 * emulated A0h is OFF, the module's own EEPROM chip serves A0h), else stick_id's EEPROM verdict 'chip' when the daemon has
		 * not published yet. Then the A0h fields and the bit rate cannot reach the router: read-only, one note, and no "the router
		 * reads now" line (the instance read is the emulated one, which the router does not read) */
		const a0Addr = Array.isArray(sfpDoc.eeprom_addr) ? sfpDoc.eeprom_addr[0] : null;
		/* the A0h bank as the EEPROM engine answers now (sfp_i2c.json eeprom_addr: 0xFF off = another device serves A0h;
		 * 0x80 | 0x50 = listening, not yet decided — the fields still reach the router once it serves) */
		const a0ByChip = (typeof a0Addr === 'number') ? a0Addr === 0xFF : gpon.stickEeprom(data[10]) === 'chip';
		const a0Listen = (typeof a0Addr === 'number') && a0Addr !== 0xFF && (a0Addr & 0x80) !== 0;
		const sidDoc = (a0ByChip && data[10] && data[10].stick_id) || null;
		const chipValid = (sidDoc && sidDoc.eeprom && typeof sidDoc.eeprom.chip_valid === 'boolean') ? sidDoc.eeprom.chip_valid : null;
		/* both checksums of the chip's content right (true / false), null when not read */
		const chipCcOk = (sidDoc && sidDoc.eeprom && typeof sidDoc.eeprom.chip_cc_ok === 'boolean') ? sidDoc.eeprom.chip_cc_ok : null;
		const chipOf = function(k) { return String((sidDoc && sidDoc.user_set && sidDoc.user_set[k]) || '').trim(); };
		const chipHas = { a0_vendor_name: chipOf('chip_vendor'), a0_vendor_oui: chipOf('chip_oui'), a0_vendor_pn: chipOf('chip_pn'),
			a0_vendor_rev: chipOf('chip_rev'), a0_vendor_sn: chipOf('chip_sn'), a0_date_code: chipOf('chip_date') };
		/* Writing the board's own chip: what the EEPROM monitor reports about it (sfp_i2c.json chip_write). Only on a board whose
		 * chip answers A0h and that the monitor says can be written: then a switch lets the owner store the six fields in the chip.
		 * Switched off, the fields show the chip's values read-only (a twin of each field); switched on, the fields themselves are
		 * editable. Every other board draws this tab exactly as before. */
		const cwOf = function(doc) {
			const c = doc && doc.sfp_i2c && doc.sfp_i2c.chip_write;
			return (c && typeof c === 'object') ? c : null;
		};
		const cw0 = a0ByChip ? cwOf(data[3]) : null;
		const cwCan = !!(cw0 && cw0.supported === true);
		/* the result line under the switch: the last write as the module reports it, drawn again by the poll below. Set in the
		 * theme's text face, as the help text above it (footstrap gives every readout in a field its monospaced face; the same
		 * idiom as gpon.js's cell rows); the mark stays */
		const cwLine = E('div', { 'class': 'gpon-chipw-line', 'aria-live': 'polite' });
		if (cwCan || cw0)
			ppt.css('gpon-chipw', [ '.cbi-value-field .gpon-chipw-line, .cbi-value-field .gpon-chipw-line *, ' +
				'.cbi-value-field .gpon-chipw-why { font-family:var(--fs-font-sans, inherit) }' ]);
		const CW_SAY = {
			target: _('The module refused the new content.'),
			no_chip: _('No chip with module data was found.'),
			second_device: _('The chip also answers at the second address (A2h).'),
			router_unlocked: _('The router has unlocked the module\'s EEPROM with its password. The chip is not written while it is unlocked.'),
			in_progress: _('The router kept the I2C bus busy. The write is tried again when the module next starts.'),
			wp_control: _('The chip\'s write protection could not be switched off.'),
			not_ready: _('The chip stopped answering during the write.'),
			nak: _('The module cannot disable this type of write protection on the chip.'),
			verify: _('The chip does not hold the values that were written.'),
			unread: _('The chip could not be read back after the write. It is checked again when the module next starts.'),
			journal: _('The record kept before a write could not be saved, so nothing was written.'),
			pending: _('An earlier write that did not finish has to be completed first.'),
			unreadable: _('The chip\'s content could not be read.'),
			engine: _('The module was not ready to write. It is tried again when the module next starts.')
		};
		CW_SAY.bus_busy = CW_SAY.in_progress;
		CW_SAY.unchanged = CW_SAY.nak;
		/* `at` is on the document's clock (updated_s, seconds since the module started): turned into the time of day here */
		const cwWhen = function(at, upd) {
			if (typeof at !== 'number' || typeof upd !== 'number' || at > upd)
				return null;
			const d = new Date(Date.now() - (upd - at) * 1000);
			return (d.toDateString() === new Date().toDateString()) ? hhmm(d) : d.toLocaleDateString() + ' ' + hhmm(d);
		};
		const cwDraw = function(c, upd) {
			let line = null;
			if (c && c.journal === 'pending')
				line = stLine('warn', _('A write did not finish. It is completed when the module next starts.'));
			else if (c && c.state === 'ok') {
				const t = cwWhen(c.at, upd);
				line = stLine('ok', _('Written into the chip.') + (t ? ' ' + t : ''));
			}
			else if (c && (c.state === 'failed' || c.state === 'refused')) {
				const w = String(c.reason == null ? '' : c.reason);
				line = stLine('err', Object.prototype.hasOwnProperty.call(CW_SAY, w) ? _('Not written: %s').format(CW_SAY[w])
					: _('Not written (the module\'s reason: %s).').format(w));
			}
			ppt.content(cwLine, line ? [ line ] : []);
		};
		cwDraw(cw0, data[3] ? data[3].updated_s : null);
		const a0Now = a0ByChip ? null : (sfpDoc.identity || null);
		const a0Orig = sfpDoc.identity_original || null;
		const a0Apply = (eff('sfp_eeprom.default.a0_vendor_name') === 'live')
			? _('The module saves the value immediately. The router sees it when it reads the module again. To trigger a read, unplug and reinsert the module or restart the router\'s SFP port.')
			: _('This module\'s EEPROM emulation does not apply these fields.');
		const a0Keep = _('A blank field keeps the current value. To restore the original value, enter it again.');
		const a0Desc = function(key) {
			if (a0ByChip)
				return null;
			if (!a0Now)
				return _('What the router reads now is unknown: the EEPROM emulation has not read the module yet.');
			const now = a0Now[key];
			let d = _('The router reads now: %s').format('<code>%h</code>'.format((now != null && now !== '') ? now : _('(empty)')));
			if (a0Orig && a0Orig[key] != null && a0Orig[key] !== now)
				d += '<br />' + _('Original: %s').format('<code>%h</code>'.format(a0Orig[key] !== '' ? a0Orig[key] : _('(empty)')));
			return d;
		};
		const A0_KEY = { a0_vendor_name: 'vendor', a0_vendor_oui: 'vendor_oui', a0_vendor_pn: 'part_number', a0_vendor_rev: 'revision',
			a0_vendor_sn: 'vendor_sn', a0_date_code: 'date_code' };
		/* the chip's own value IS the field's content — read-only, never stored, never validated (it is the chip's,
		 * whatever it holds); an empty field of a chip that was read says so. `opt` = the a0_* option whose chip value it shows */
		const chipShown = function(f, opt, tip) {
			const cv = chipHas[opt] || '';
			f.readonly = true;
			f.cfgvalue = function() { return cv; };
			f.write = function() {};
			f.remove = function() {};
			f.placeholder = (!cv && chipValid === true) ? _('(empty)') : '';
			T(f, tip);
			return f;
		};
		const a0Field = function(f, tip) {
			const cur = a0Now ? a0Now[A0_KEY[f.option]] : null;
			f.uciconfig = 'sfp_eeprom';
			f.ucisection = 'default';
			f.rmempty = true;
			f.readonly = a0ByChip;
			if (cwCan) {
				/* a chip that can be written: the field is the a0_* option, editable while the switch is on; an empty field keeps
				 * what the chip holds (its value greyed). Kept in UCI while the switch is off (retain). Its twin, shown while the
				 * switch is off, is the read-only chip value as on a chip board that cannot be written */
				const cv = chipHas[f.option] || '';
				f.readonly = false;
				f.retain = true;
				f.depends('chip_write', '1');
				f.placeholder = cv || ((chipValid === true) ? _('(empty)') : '');
				f.validate = gpon.vKey('sfp_eeprom.default.' + f.option);
				T(f, tip);
				const tw = s.taboption('sfp', form.Value, '_chip_' + f.option, f.title);
				tw.uciconfig = 'sfp_eeprom';
				tw.ucisection = 'default';
				tw.depends('chip_write', '0');
				return chipShown(tw, f.option, tip);
			}
			if (a0ByChip)
				return chipShown(f, f.option, tip);
			/* empty keeps the module's value: show that value greyed (what an empty field means), else say so */
			f.placeholder = (cur != null && cur !== '') ? cur : _('empty: keep what the module presents');
			f.validate = gpon.vKey('sfp_eeprom.default.' + f.option);
			T(f, tip + '\n' + a0Keep + '\n' + a0Apply);
			return f;
		};

		o = s.taboption('sfp', form.DummyValue, '_sfp_note');
		o.rawhtml = true;
		o.default = '<div class="alert-message ' + ((a0ByChip && chipValid === false) ? 'warning' : 'notice') + '">' + (a0ByChip
			? ((chipValid === false) ? _('The module\'s own EEPROM chip answers the router, but it holds no identity a router can use. Set "Identity Source" below to Automatic or Emulated.')
				: (chipValid === true && chipHas.a0_vendor_name && chipHas.a0_vendor_pn) ? (cwCan ? _('The module\'s own EEPROM chip gives the router its identity: vendor %s, part number %s.')
					: _('The module\'s own EEPROM chip gives the router its identity: vendor %s, part number %s. The module cannot change what the chip holds.')).format('<code>%h</code>'.format(chipHas.a0_vendor_name), '<code>%h</code>'.format(chipHas.a0_vendor_pn))
				: (chipValid === true) ? _('A physical EEPROM chip on this module answers the router for these values.')
				: _('The module\'s own EEPROM chip answers the router; the module could not read what it holds.')) +
				/* a chip whose checksum is wrong (stick_id's chip_cc_ok false; true or not read: nothing), and where the chip can be
				 * written, that storing the values corrects it */
				((chipCcOk === false) ? ' ' + _('Its checksum is wrong: a router may refuse the module for it.') +
					(cwCan ? ' ' + _('Storing the values in the chip corrects it.') : '') : '')
			: _('These fields control what the router reads from the module (SFF-8472 page A0h). Some routers and switches accept only certain SFP vendors or part numbers. Set these fields to present different values. Incorrect values can cause the router to reject the module. The OLT never reads these fields. They do not change the GPON serial or ONU identity.')) +
			(a0Listen ? '<br />' + _('The router has not yet read A0h. On the first read, the module responds only if no other device does.') : '') +
			'</div>';

		/* the switch that lets the module write the six fields into the board's own chip, and the last write's result under it.
		 * Off = the option removed (the module never writes the chip) */
		if (cwCan) {
			o = s.taboption('sfp', form.Flag, 'chip_write', _('Store these values in the module\'s chip'),
				_('The router reads these six values from the board\'s own memory chip. Enabling this setting stores them in the chip. On boards such as the Zyxel PMG3000-D20B, the boot loader reloads the chip from the U-Boot environment at every boot. The module updates that copy first. The original chip contents are saved before the first write in /etc/omci-ng/chip_a0.original.'));
			o.uciconfig = 'sfp_eeprom';
			o.ucisection = 'default';
			o.enabled = '1';
			o.disabled = '0';
			o.default = '0';
			o.rmempty = true;
			below(o, function() { return cwLine; });
			T(o, K('sfp_eeprom.default.chip_write'));
			/* the result line follows the module's status document while this tab is shown (the page has no other poll; nothing
			 * is asked while the browser tab is hidden) */
			gpon.pollShown(function() {
				if (!cwLine.isConnected || cwLine.offsetParent === null)
					return Promise.resolve();
				return L.resolveDefault(fs.read('/var/run/omci-ng/sfp_i2c.json').then(JSON.parse), null).then(function(j) {
					if (j)
						cwDraw(cwOf(j), j.updated_s);
				});
			}, 5, cwLine);
		}

		o = s.taboption('sfp', form.Value, 'a0_vendor_name', _('Vendor Name'), a0Desc('vendor'));
		a0Field(o, _('The SFP vendor name the router shows for the module (up to 16 characters).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_oui', _('Vendor OUI'), a0Desc('vendor_oui'));
		a0Field(o, _('The vendor\'s IEEE company ID (3 bytes, e.g. 00:E0:4C).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_pn', _('Part Number'), a0Desc('part_number'));
		a0Field(o, _('The part number the router shows (up to 16 characters).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_rev', _('Revision', 'SFP part revision'), a0Desc('revision'));
		a0Field(o, _('The part revision (up to 4 characters).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_sn', _('Serial Number'), a0Desc('vendor_sn'));
		a0Field(o, _('The module serial number the router shows (up to 16 characters). It identifies this unit: reports leave it out unless you allow personal data.'));
		o = s.taboption('sfp', form.Value, 'a0_date_code', _('Date Code'), a0Desc('date_code'));
		a0Field(o, _('The manufacturing date code: YYMMDD, optionally followed by a 1-2 character lot code.'));

		/* a chip that cannot be written: one line under the six fields, only when the reason is a second device on the chip (any
		 * other reason says nothing here) */
		if (cw0 && !cwCan && cw0.why_not === 'second_device') {
			o = s.taboption('sfp', form.DummyValue, '_chip_why', ' ');
			o.renderWidget = function() {
				return E('div', { 'class': 'gpon-chipw-why' }, [ _('This module\'s chip cannot be written from here: it also answers at the second address (A2h).') ]);
			};
		}

		/* the Lantiq SDK's write-protect set (A0h 0-127, A2h 0-127 except A2h 110's control bits;
		 * the user area A2h 128-247 stays writable), enforced by our TC2 engine; '1' = on, absent / '0' = off (Huawei stock); live
		 * (the daemon on an sfp_eeprom commit), never flash. sfp_i2c.json write_protect = what the driver holds now. */
		const wpNow = sfpDoc.write_protect || null;
		let wpDesc = _('Refuse router writes to the module\'s EEPROM identity and status bytes.');
		if (wpNow && wpNow.host_writes_refused != null)
			wpDesc += '<br />' + _('Router writes refused so far: %d').format(wpNow.host_writes_refused);
		o = s.taboption('sfp', form.Flag, 'write_protect', _('Write Protection'), wpDesc);
		o.uciconfig = 'sfp_eeprom';
		o.ucisection = 'default';
		o.default = '0';
		o.rmempty = true;
		T(o, K('sfp_eeprom.default.write_protect') + '\n' + a0Apply);

		/* "Re-register Now" (was "Restart omcid Now"): omcid re-registers in-process with the SAVED settings */
		o = s.taboption('advanced', form.Button, '_omcid_restart', _('Re-register Now'),
			omcidRunning ? _('The ONU re-registers with the OLT. The connection is interrupted until the OLT completes the set-up, typically within a minute.') : _('The GPON service is not running; it uses the saved settings when it starts.'));
		o.inputtitle = _('Re-register');
		o.inputstyle = 'apply';
		o.readonly = !omcidRunning;
		o.onclick = function() {
			return gpon.omcidRestartNow();
		};

		o = s.taboption('advanced', form.Value, 'failsafe_delay', _('Delay Before Registering'), _('Seconds the PON line stays down after a start, while the network port, SSH and this web interface already work: time to undo a setting. At least 5. Empty or 0 = no delay.'));
		o.placeholder = '0';
		o.validate = gpon.vKey('gpon.onu.failsafe_delay');
		T(o, K('gpon.onu.failsafe_delay'));

		o = s.taboption('advanced', form.Flag, 'line', _('Take the PON line down'), K('gpon.onu.line'));
		o.enabled = 'off';
		o.disabled = 'on';
		o.default = 'on';
		o.rmempty = true;

		/* ---------------------------------------------------------------- automatic maintenance */
		o = s.taboption('maint', form.Flag, 'vlandebug', _('Command Log'), _('Log the commands the settings service and the GPON monitor run, and their failures, to the system log.'));
		T(o, K('gpon.onu.vlandebug'));

		o = s.taboption('maint', form.Value, 'totalrebootwait', _('Checks Before Reboot'), _('5-10 recommended.'));
		o.validate = gpon.vKey('gpon.onu.totalrebootwait');
		T(o, K('gpon.onu.totalrebootwait'));

		o = s.taboption('maint', form.Value, 'totalreboottry', _('Reboot Attempts'), _('5-10 recommended.'));
		o.validate = gpon.vKey('gpon.onu.totalreboottry');
		T(o, K('gpon.onu.totalreboottry'));

		o = s.taboption('maint', form.Value, 'total_lct_try', _('LAN Port Restart Attempts'), _('5-10 recommended.'));
		o.validate = gpon.vKey('gpon.onu.total_lct_try');
		T(o, K('gpon.onu.total_lct_try'));

		o = s.taboption('maint', form.Value, 'total_lct_wait', _('Checks Before LAN Port Restart'), _('5-10 recommended.'));
		o.validate = gpon.vKey('gpon.onu.total_lct_wait');
		T(o, K('gpon.onu.total_lct_wait'));

		o = s.taboption('maint', form.Value, 'trackip1', _('Track IP 1'), _('An always-reachable LAN address, e.g. the router.'));
		o.validate = gpon.vKey('gpon.onu.trackip1');
		T(o, K('gpon.onu.trackip1'));

		o = s.taboption('maint', form.Value, 'trackip2', _('Track IP 2'), _('A second always-reachable address.'));
		o.validate = gpon.vKey('gpon.onu.trackip2');
		T(o, K('gpon.onu.trackip2'));

		o = s.taboption('maint', form.Flag, 'disable_sigstatus', _('Fibre Loss Check Off'), _('Switches off the fibre-loss check, and with it "Restore Defaults After 5 Signal Losses".'));
		T(o, K('gpon.onu.disable_sigstatus'));

		const monLos = (data[11] && data[11].monitor && data[11].monitor.los) || null;
		const rsAddr = (monLos && typeof monLos.restore_address === 'string' && monLos.restore_address !== '') ? monLos.restore_address : null;
		const rsMask = (monLos && typeof monLos.restore_netmask === 'string' && monLos.restore_netmask !== '') ? monLos.restore_netmask : null;
		o = s.taboption('maint', form.Flag, 'los_restore', _('Restore Defaults After 5 Signal Losses'), (rsAddr && rsMask)
			? _('After 5 fibre losses within the window below, restore the default settings and reboot: the module then answers on %s (netmask %s, no gateway) and the root password is removed. Off by default.').format(rsAddr, rsMask)
			: _('After 5 fibre losses within the window below, restore the default settings and reboot: the address returns to the default and the root password is removed. Off by default.'));
		T(o, K('gpon.onu.los_restore'));

		o = s.taboption('maint', form.Value, 'los_restore_window', _('Signal-Loss Window'), _('Seconds, 10-86400; default 600.'));
		o.depends('los_restore', '1');
		o.retain = true;
		o.placeholder = '600';
		o.validate = gpon.vKey('gpon.onu.los_restore_window');
		T(o, K('gpon.onu.los_restore_window'));

		o = s.taboption('maint', form.Flag, 'rebootlog', _('Save Debug Log Before Reboot'), _('Keep a debug log in /root/ across automatic reboots.'));
		T(o, K('gpon.onu.rebootlog'));

		o = s.taboption('maint', form.Flag, 'rebootdirect', _('Reboot Once'), _('Save & Apply reboots the module once, after the delay below (a delay must be set).'));
		T(o, K('gpon.onu.rebootdirect'));

		o = s.taboption('maint', form.Value, 'rebootwait', _('Reboot Delay'), _('Seconds; 60-300 recommended.'));
		o.depends('rebootdirect', '1');
		o.validate = gpon.vKey('gpon.onu.rebootwait');
		T(o, K('gpon.onu.rebootwait'));

		return m.render();
	}
});
