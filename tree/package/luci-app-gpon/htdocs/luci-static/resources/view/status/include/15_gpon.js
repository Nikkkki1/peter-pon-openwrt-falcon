// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require tools.gpon as gpon';
'require tools.gpon_svg as gsvg';
'require tools.pp_live as live';
'require tools.pp_metrics as ppm';
'require tools.pp_theme as ppt';
'require tools.pp_widgets as ppw';
'require rpc';


const IDS = [ 'pon.state', 'pon.prev_state', 'pon.los', 'optic.rx_nw', 'optic.tx_nw', 'optic.tx_on', 'optic.laser_c100', 'soc.die_c100',
	'uni.link', 'uni.duplex', 'uni.rx_kbps', 'uni.tx_kbps',
	/* the shared fibre's bars (ppw.fibreBar's ids) */
	'pon.tree_us_mean_pm', 'pon.tree_us_max_pm', 'pon.tree_us_class', 'pon.us_grant_kbps', 'pon.tree_ds_pm', 'pon.tree_ds_max_pm',
	'pon.own_ds_kbps', 'pon.mc_ds_kbps', 'pon.sweep_state', 'pon.ds_cap_kbps' ];
const callClockSync = rpc.declare({ object: 'luci.gpon', method: 'clock_sync', params: [ 'epoch' ] });
const RX_LO = -36, RX_HI = -5;
const DETAILS_MS = 60000, HELD_MS = 10000;    /* `status` is asked again: sooner while the PON line is held down */

/* stock's router-oriented boxes, by the msgids luci-mod-status gives them (30_network.js, 40_dhcp.js). They are looked up through
 * an alias of _() on purpose: the strings belong to luci-mod-status's catalogue, and a copy in ours would be a second
 * translation that could differ from the title the box really has. */
const tr = _;
const ROUTER_BOXES = [ 'Network', 'DHCP Leases' ];
/* stock's "Port status" box (luci-mod-status 29_ports.js) lists the router-style ports board.json names
 * `lan` / `wan`; this board's network is `lct` (the vendor userland finds it by that name), so the box is EMPTY here — and fed
 * lct0 it would count management traffic only (the data path never crosses Linux). It is hidden while it holds no port; this
 * card's "Link to your router" row carries the lane's mode and duplex, and "Traffic" the real port counters. */
const PORTS_BOX = 'Port status';

function injectStyle() {
	ppt.css('15_gpon', [
		'.ppo-w { container-type:inline-size }',
		'.cbi-section.ppo-gone { display:none !important }',
		'.ppo { display:grid; grid-template-columns:minmax(190px, 300px) minmax(0, 1fr); gap:.9em 1.8em; align-items:center; color:var(--text-color-highest, inherit) }',
		'.ppo-art { min-width:0 }',
		'.ppo-vals { display:grid; grid-template-columns:repeat(auto-fill, minmax(min(100%, 235px), 1fr)); gap:.85em 1.6em; min-width:0 }',
		'.ppo-v { min-width:0 }',
		'.ppo-l { font-size:12.5px; color:var(--pp-muted-fg, inherit); white-space:nowrap; overflow:hidden; text-overflow:ellipsis }',
		'.ppo-n { display:flex; align-items:center; gap:.45em; font-size:1.3em; font-weight:650; line-height:1.3; font-variant-numeric:tabular-nums; min-width:0 }',
		'.ppo-n > span:last-child { min-width:0; overflow:hidden; text-overflow:ellipsis; white-space:nowrap }',
		'.ppo-s { font-size:12.5px; color:var(--pp-muted-fg, inherit); white-space:nowrap; overflow:hidden; text-overflow:ellipsis }',
		'.ppo-dot { flex:none; width:9px; height:9px; border-radius:50%; background:var(--ppo-c, transparent); box-shadow:0 0 0 3px var(--ppo-halo, transparent) }',
		'.ppo-dot.none { display:none }',
		'.ppo-v[data-row="traffic"] .ppo-n > span:last-child { white-space:normal; overflow:visible }',
		'.ppo-v[data-row="fibre"] { grid-column:1 / -1 } .ppo-v[data-row="fibre"] .ppw-fib { margin-top:.4em }',
		'.ppo-ds { color:var(--ppo-ds, inherit) } .ppo-us { color:var(--ppo-us, inherit) }',
		'.ppo-bar { position:relative; height:38px; margin:.2em 0 0 }',
		'.ppo-trk { position:absolute; left:0; right:0; top:10px; height:7px; border-radius:4px; overflow:hidden; background:var(--ppo-track) }',
		'.ppo-z { position:absolute; top:0; bottom:0 }',
		'.ppo-mk { position:absolute; top:7px; width:5px; height:13px; margin-left:-2.5px; border-radius:3px; background:var(--ppo-c, currentColor); ' +
			'box-shadow:0 0 0 2px var(--ppo-bg); transition:left .6s cubic-bezier(.2,.8,.2,1) }',
		'.ppo-mk[hidden] { display:none }',
		'.ppo-tk { position:absolute; top:24px; font-size:10.5px; color:var(--pp-muted-fg, inherit); transform:translateX(-50%); white-space:nowrap; font-variant-numeric:tabular-nums }',
		'.ppo-foot { grid-column:1 / -1; display:flex; flex-wrap:wrap; align-items:center; justify-content:space-between; gap:.5em 1.2em; ' +
			'border-top:1px solid var(--border-color-medium, rgba(127,127,127,.35)); padding-top:.6em; font-size:12.5px }',
		'.ppo-brand { display:inline-flex; align-items:center; gap:.5em; flex-wrap:wrap } .ppo-brand b { font-weight:650 }',
		'.ppo-brand a { text-decoration:none; font-weight:600 }',
		'.ppo-hide { font-size:12px !important; line-height:1.3 !important; height:auto !important; padding:.25em .7em !important; white-space:normal !important }',
		'.ppo-hide[hidden] { display:none }',
		'.ppo-det { grid-column:1 / -1; font-size:12px; color:var(--pp-muted-fg, inherit); line-height:1.5; margin-top:-.3em }',
		'.ppo-det span + span::before { content:"·"; margin:0 .55em; opacity:.7 }',
		'@container (max-width: 560px) { .ppo { grid-template-columns:minmax(0, 1fr) } .ppo-art { max-width:340px } }',
		'@media (prefers-reduced-motion: reduce) { .ppo-mk { transition:none } }'
	]);
}

/* ---------------------------------------------------------------- the card */
const card = {
	node: null, stick: null, rows: null, P: null, off: null, rendered: false, status: null, statusAt: 0, rev: undefined,
	hideBtn: null, down: false,

	build: function() {
		injectStyle();
		const self = this;
		this.stick = gsvg.stick({ small: true, global: true });   /* built once per document: its theme watcher too */
		/* the stick as stick_id identifies it (the device tree's model only when stick_id cannot be read), and its EEPROM */
		Promise.all([ gpon.board(), gpon.stickId() ]).then(function(r) {
			self.stick.model(gpon.stickTitle(r[1], r[0]));
			self.stick.eeprom(gpon.stickEeprom(r[1]));
		});
		const row = function(key, label) {
			const dot = E('span', { 'class': 'ppo-dot none' });
			const val = E('span', {}, [ '—' ]);
			const sub = E('div', { 'class': 'ppo-s' }, [ ' ' ]);
			const r = E('div', { 'class': 'ppo-v', 'data-row': key }, [ E('div', { 'class': 'ppo-l' }, [ label ]), E('div', { 'class': 'ppo-n' }, [ dot, val ]), sub ]);
			return { node: r, dot: dot, val: val, sub: sub };
		};
		this.rows = {
			state: row('state', _('State')),
			light: row('light', _('Receive power')),
			laser: row('laser', _('Transmit power')),
			temp: row('temp', _('Temperature')),
			link: row('link', _('Link to the router')),
			traffic: row('traffic', _('Traffic'))
		};
		/* the light bar: the ITU window as coloured zones, a marker at the reading, the window's edges as ticks */
		const pos = function(d) { return ((Math.max(RX_LO, Math.min(RX_HI, d)) - RX_LO) / (RX_HI - RX_LO) * 100).toFixed(2) + '%'; };
		const b = ppm.get('optic.rx_nw').bands;
		const zone = function(a, z, c) { return E('span', { 'class': 'ppo-z', 'style': 'left:' + pos(a) + ';right:calc(100% - ' + pos(z) + ');background:' + c }); };
		this.mk = E('span', { 'class': 'ppo-mk', 'hidden': 'hidden' });
		this.zones = [ [ RX_LO, b.loErr, 'err' ], [ b.loErr, b.loWarn, 'warn' ], [ b.loWarn, b.hiErr, 'ok' ], [ b.hiErr, RX_HI, 'err' ] ];
		this.zoneEls = this.zones.map(function(z) { return zone(z[0], z[1], 'transparent'); });
		this.bar = E('div', { 'class': 'ppo-bar', 'title': _('Normal range for this receiver: −28 to −8 dBm (ITU-T class B+). Outside it the connection may fail.') + ' ' +
			_('▼ marks the module\'s own levels, ▲ the router\'s.') }, [
			E('div', { 'class': 'ppo-trk' }, this.zoneEls), this.mk,
			E('span', { 'class': 'ppo-tk', 'style': 'left:' + pos(b.loErr) }, [ '−28' ]),
			E('span', { 'class': 'ppo-tk', 'style': 'left:' + pos(b.hiErr) }, [ '−8 dBm' ])
		]);
		this.pos = pos;
		this.rows.light.sub.replaceWith(this.bar);
		/* the levels this unit and the router act on, as notches on the bar */
		const bar = this.bar;
		gpon.lightLimits().then(function(lim) {
			gpon.lightMarks(bar, gpon.lightMarkList(lim), pos, { lo: RX_LO, hi: RX_HI, top: 10, h: 7 });
		});
		this.fib = ppw.fibreBar({ compact: true });
		this.fibRow = E('div', { 'class': 'ppo-v', 'data-row': 'fibre' }, [ E('div', { 'class': 'ppo-l' }, [ _('Shared fibre in use') ]), this.fib.node ]);
		this.brand = E('b', {}, [ 'Peter-Pon' ]);
		this.hideBtn = E('button', { 'class': 'btn cbi-button cbi-button-neutral ppo-hide', 'hidden': 'hidden',
			'title': _('Uses each box\'s own Hide button. Show brings it back.'),
			'click': function(ev) { ev.preventDefault(); self.hideRouterBoxes(); } }, [ _('Hide the router boxes') ]);
		this.det = E('div', { 'class': 'ppo-det' });
		const R = this.rows;
		this.node = E('div', { 'class': 'ppo-w' }, [ E('div', { 'class': 'ppo' }, [
			E('div', { 'class': 'ppo-art' }, [ this.stick.node ]),
			E('div', { 'class': 'ppo-vals' }, [ R.state.node, R.light.node, R.laser.node, R.temp.node, R.link.node, R.traffic.node, this.fibRow ]),
			E('div', { 'class': 'ppo-foot' }, [
				E('span', { 'class': 'ppo-brand' }, [ this.brand, '·', E('a', { 'href': L.url('admin/status/hood') }, [ _('Under the hood ›') ]) ]),
				this.hideBtn ]),
			this.det ]) ]);
		ppt.watch(function() { self.paint(); }, { global: true });
	},

	/* the live values (omci_ngd's sampler: the one source) */
	values: function() {
		const v = {};
		const P = this.P;
		IDS.forEach(function(id) {
			const l = P ? P.latest(id) : null;
			v[id] = (l && typeof l.v === 'number') ? l.v : null;
		});
		return v;
	},

	subscribe: function() {
		/* the page poller drops a subscriber when another page is shown (footstrap's SPA router keeps this module): a visit after
		 * that subscribes again */
		if (this.off && (!this.off.alive || this.off.alive()))
			return;
		this.off = null;
		const self = this;
		this.P = live.page();
		this.off = this.P.subscribe(IDS, function(P, ev) {
			if (ev.type === 'error' || ev.type === 'data')
				self.down = ev.type === 'error' && !P.latest('pon.state');   /* no answer and nothing held: omci_ngd is not running */
			if (ev.type !== 'data') {
				if (self.down && self.rendered)
					self.paint();
				return;
			}
			/* the box is hidden (stock's Hide) or gone: stop polling; load() subscribes again when stock shows the box */
			if (self.rendered && (!self.node.isConnected || self.node.offsetParent === null)) {
				self.unsubscribe();
				return;
			}
			self.paint();
		}, { every: 3000, newest: true });              /* stock's Overview refreshes every 5 s; pp_live pollEvery(); latest() only */
	},

	unsubscribe: function() {
		if (this.off) {
			this.off();
			this.off = null;
		}
	},

	release: function() {
		if (this.rev !== undefined)
			return Promise.resolve(this.rev);
		const self = this;
		return gpon.release().then(function(r) {
			self.rev = (r && r.PETERPON_REVISION) || null;
			return self.rev;
		});
	},

	/* stock's own Hide buttons on its router boxes: [{ title, btn, shown }] */
	routerBoxes: function() {
		const titles = ROUTER_BOXES.map(function(t) { return tr(t); }), out = [];
		document.querySelectorAll('.cbi-section > .cbi-title > h3').forEach(function(h3) {
			const t = h3.firstChild && h3.firstChild.nodeType === 3 ? h3.firstChild.data : null;
			const btn = h3.querySelector('[data-indicator="poll-status"]');
			if (t === null || titles.indexOf(t) < 0 || !btn)
				return;
			const sec = h3.closest('.cbi-section');
			out.push({ title: t, btn: btn, shown: btn.getAttribute('data-style') !== 'active' && !!sec && sec.style.display !== 'none' });
		});
		return out;
	},

	hideRouterBoxes: function() {
		this.routerBoxes().forEach(function(b) {
			if (b.shown)
				b.btn.click();                              /* stock's handleToggleSection: hides it and remembers it per browser */
		});
		this.paintHide();
	},

	/* stock's Port status box, hidden while it has no port (re-checked at every paint: stock re-renders its content; a port is
	   one .ifacebox in 29_ports.js) */
	hidePortsBox: function() {
		const want = tr(PORTS_BOX);
		document.querySelectorAll('.cbi-section > .cbi-title > h3').forEach(function(h3) {
			const t = h3.firstChild && h3.firstChild.nodeType === 3 ? h3.firstChild.data : null;
			const sec = t === want ? h3.closest('.cbi-section') : null;
			if (!sec)
				return;
			const body = sec.querySelector(':scope > .cbi-title ~ *');
			/* a class, not an inline style: stock's poll sets style.display = '' on every section it renders */
			sec.classList.toggle('ppo-gone', !body || !body.querySelector('.ifacebox'));
		});
	},

	paintHide: function() {
		this.hidePortsBox();
		const any = this.routerBoxes().some(function(b) { return b.shown; });
		if (any) this.hideBtn.removeAttribute('hidden');
		else this.hideBtn.setAttribute('hidden', 'hidden');
	},

	paint: function() {
		if (!this.node)
			return;
		const t = ppt.tokens(this.node), a = t.alpha, v = this.values();
		const s = this.node.style;
		[ [ 'bg', t.bg ], [ 'track', a(t.fg, t.dark ? 0.12 : 0.08) ],
		  [ 'ds', t.series[6] ], [ 'us', t.series[3] ] ].forEach(function(p) { s.setProperty('--ppo-' + p[0], p[1]); });
		const col = { ok: t.ok, warn: t.warn, err: t.err, unknown: t.faint };
		this.zoneEls.forEach(function(e, i) { e.style.background = a(col[this.zones[i][2]], t.dark ? 0.45 : 0.35); }, this);
		const put = function(r, lvl, text, sub) {
			r.dot.className = 'ppo-dot' + (lvl ? '' : ' none');
			r.dot.style.setProperty('--ppo-c', lvl ? col[lvl] : 'transparent');
			r.dot.style.setProperty('--ppo-halo', lvl ? a(col[lvl], 0.18) : 'transparent');
			if (typeof text === 'string') r.val.textContent = text;
			else { r.val.textContent = ''; r.val.appendChild(text); }
			if (sub !== undefined && r.sub) r.sub.textContent = sub || ' ';
		};
		const H = function(id) { return ppm.health(id, v[id]); };
		const worst = function(l) {
			return l.indexOf('err') >= 0 ? 'err' : l.indexOf('warn') >= 0 ? 'warn' : l.indexOf('ok') >= 0 ? 'ok' : (l.some(function(x) { return x; }) ? 'unknown' : null);
		};
		const R = this.rows, st = v['pon.state'];
		const held = (this.status && this.status.settings_held) || null;            /* the settings file could not be used at the start */
		const fs = (!held && this.status && this.status.failsafe_held) || null;    /* the delay before registering runs (or did, when status was read) */
		const wait = fs ? Math.ceil(fs.left_s - (Date.now() - this.statusAt) / 1000) : 0;
		const lineDown = !held && !fs && !!(this.status && this.status.line_down);   /* the owner's switch (gpon.onu.line) */
		R.state.node.setAttribute('data-state', this.down ? 'down' : (typeof st === 'number' ? 'O' + st : 'unknown'));   /* the probes' key */
		put(R.state, held ? 'err' : wait > 0 ? 'warn' : H('pon.state'), held ? (held.state === 'restart' ? _('Restart the module') : _('Settings file not usable'))
			: wait > 0 ? _('Waiting, %d s left').format(wait)
			: (typeof st === 'number' ? ppm.stateShort(st) + ' · ' : '') + ppm.stateWord(st, lineDown),
			held ? (held.state === 'restart' ? _('to apply the corrected settings') : gpon.heldText(held)) : wait > 0 ? _('Delay before registering') : this.down ? _('No live data: the module\'s status service is not running. Restart the module if this persists.') : ppm.stateLabel(st));
		/* light: the Connection page's words (lightQuality) */
		const rx = v['optic.rx_nw'], rl = H('optic.rx_nw'), sd = ppm.side('optic.rx_nw', rx);
		const word = rx === 0 || v['pon.los'] === 1 ? _('no light') : rl === 'ok' ? _('good') : rl === 'warn' ? _('weak but usable') :
			rl === 'err' ? (sd === 'high' ? _('very strong') : _('too weak')) : '';
		put(R.light, rl, rx === 0 || v['pon.los'] === 1 ? _('No light') : ppm.format('optic.rx_nw', rx));
		R.light.node.querySelector('.ppo-l').textContent = _('Receive power') + (word && rx !== 0 && v['pon.los'] !== 1 ? ' · ' + word : '');
		const d = ppm.dbm(rx);
		if (d === null) this.mk.setAttribute('hidden', 'hidden');
		else {
			this.mk.removeAttribute('hidden');
			this.mk.style.left = this.pos(isFinite(d) ? d : RX_LO);
			this.mk.style.setProperty('--ppo-c', col[rl] || t.fg);
		}
		const on = v['optic.tx_on'] !== null ? v['optic.tx_on'] === 1 : (typeof st === 'number' ? st >= 2 && st <= 6 : null);
		put(R.laser, on === false ? null : H('optic.tx_nw'), on === false ? _('Off') : ppm.format('optic.tx_nw', v['optic.tx_nw']),
			on === false ? _('no upstream transmission') : _('1310 nm, upstream'));
		put(R.temp, worst([ H('optic.laser_c100'), H('soc.die_c100') ]),
			ppm.format('optic.laser_c100', v['optic.laser_c100']) + ' / ' + ppm.format('soc.die_c100', v['soc.die_c100']), _('laser / chip'));
		const lk = v['uni.link'];
		put(R.link, H('uni.link'), typeof lk === 'number' ? (lk >= 2 && v['uni.duplex'] !== null ? ppm.format('uni.link', lk) + ', ' + ppm.format('uni.duplex', v['uni.duplex'])
			: ppm.format('uni.link', lk)) : '—', _('the module\'s electrical side'));
		const tr_ = E('span', {}, [ E('span', { 'class': 'ppo-ds' }, [ '↓ ' ]), ppm.format('uni.tx_kbps', v['uni.tx_kbps']), ' ',
			E('span', { 'class': 'ppo-us' }, [ '↑ ' ]), ppm.format('uni.rx_kbps', v['uni.rx_kbps']) ]);
		put(R.traffic, null, tr_, (this.P && this.P.latest('uni.tx_kbps') && this.P.latest('uni.tx_kbps').v !== null) ? _('live, from the port counters') :
			_('not measured yet'));
		this.fib.paint(v);
		this.stick.update(v);
		/* the details line: what the old table showed besides the six values */
		const S = this.status;
		while (this.det.firstChild) this.det.removeChild(this.det.firstChild);
		if (S) {
			if (held && held.state !== 'restart') this.det.appendChild(E('span', {}, [ E('a', { 'href': L.url('admin/gpon/config_onu') }, [ _('The PON line is held down: what to do') ]) ]));
			const bs = gpon.bootSettings(S.boot_settings);
			if (bs) this.det.appendChild(E('span', { 'data-boot-settings': S.boot_settings.state }, [
				E('a', { 'href': L.url('admin/gpon/connection') }, [ bs.title ]) ]));
			this.det.appendChild(E('span', {}, [ _('Automatic Reboots') + ': ' + gpon.rebootText(S) ]));
			if (S.active_bank) this.det.appendChild(E('span', {}, [ _('Active Partition') + ': ' + S.active_bank ]));
			if (S.iop_version) this.det.appendChild(E('span', {}, [ _('IOP Version') + ': ' + S.iop_version ]));
		}
		this.brand.textContent = this.rev ? 'Peter-Pon ' + this.rev : 'Peter-Pon';
		this.paintHide();
	}
};

return baseclass.extend({
	title: _('Fibre (GPON)'),

	load: function() {
		if (!card.node)
			card.build();
		card.subscribe();
		const P = card.P;
		/* the first answer of the poller (at once when it already has samples), then `status` for the details line when it is a
		 * minute old */
		if (!card.clockOffered) {
			card.clockOffered = true;
			L.resolveDefault(callClockSync(Math.round(Date.now() / 1000)), null);
		}
		return Promise.all([ P.latest('pon.state') ? null : P.tick(), card.release() ]).then(function() {
			if (card.status && Date.now() - card.statusAt < ((card.status.settings_held || card.status.failsafe_held) ? HELD_MS : DETAILS_MS))
				return null;
			return L.resolveDefault(gpon.callStatus(), null).then(function(st) {
				if (st) {
					card.status = st;
					card.statusAt = Date.now();
				}
			});
		});
	},

	render: function() {
		card.paint();
		/* the same node every poll: re-inserting it would restart the stick's animations every few seconds. Return it only when it
		 * is not in the page (the first render, or after stock's Show replaced the box's content). */
		if (card.node.isConnected)
			return null;
		card.rendered = true;
		return card.node;
	}
});
