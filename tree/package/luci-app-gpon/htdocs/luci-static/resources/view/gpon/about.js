// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require tools.gpon as gpon';
'require tools.pp_theme as ppt';
'require tools.pp_pages as ppg';



const WACKE_THREAD = 'https://www.right.com.cn/forum/thread-8220173-1-1.html';
const WACKE_GITHUB = 'https://github.com/wackejohn/OpenWrt-Ponstick';
const DANIIL_GITHUB = 'https://github.com/shteudguy';
const DISCORD = 'https://discord.gg/QAzWsfbXxh';
const LINKS = [
	[ DISCORD, 'Discord', _('the project\'s chat: questions, help and news') ],
	[ 'https://openwrt.org/', 'OpenWrt', _('the operating system this firmware is') ],
	[ WACKE_THREAD, 'right.com.cn (恩山)', _('Wacke Cao\'s firmware thread: his MA5671A, G-010S-P and G-010S-A releases') ],
	[ WACKE_GITHUB, _('Wacke Cao on GitHub'), _('his OpenWrt firmware for PON modules') ],
	[ 'https://github.com/Anime4000', _('Anime4000 on GitHub'), _('his fixes and firmwares for Lantiq and Realtek GPON modules') ],
	[ DANIIL_GITHUB, _('Daniil (shteudguy) on GitHub'), _('where he will publish his own firmware for FALC ON modules') ],
	[ 'https://hack-gpon.org/ont-huawei-ma5671a/', 'hack-gpon.org', _('the community\'s notes on the MA5671A') ],
	[ 'https://openpon.org/', _('Open PON Foundation'), _('a vendor-neutral effort for open, interoperable and privacy-respecting PON') ],
	[ 'https://forum.openwrt.org/t/support-ma5671a-sfp-gpon/48042', _('OpenWrt forum'), _('the MA5671A support thread') ]
];

const GH = 'gh', TG = 'tg', DC = 'dc';
const VIA = { gh: 'GitHub', tg: 'Telegram', dc: 'Discord' };
function THANKS() {
	return [
		[ _('Contributors'), _('for firmware dumps, OMCI recordings of their operators\' own ONTs, beta testing and reports:'), [
			[ 'JPatas' ], [ 'notjones' ], [ 'AliBabacan_0', TG ], [ 'GBember' ], [ 'micallan17', GH ], [ 'sudo' ],
			[ 'simonebortolin', GH ], [ 'spektykles' ], [ 'Thaad-QR', GH ], [ 'KYTECHNGAMING', GH ], [ 'Tersinemuhendis007', GH ] ] ],
		[ _('Beta testers'), _('for running the firmware on their own lines and sending reports:'), [
			[ 'Surveil' ], [ 'essarouri', DC, 'essarouri', 'https://essarouri.com' ], [ 'Pavel', TG, 'welder_pb' ],
			[ 'DS8', GH, 'x5abeerx' ], [ 'Abdulrahman', TG, 'NetworksGuru' ] ] ]
	];
}
/* a handle of THANKS(): a GitHub one is a link to the profile, any other the handle as text; the service's name after it */
function handle(h, via) {
	return [ via === GH ? E('a', { 'href': 'https://github.com/' + h, 'target': '_blank', 'rel': 'noopener noreferrer' }, [ '@' + h ]) : '@' + h,
		E('small', { 'class': 'ppa-via' }, [ VIA[via] ]) ];
}
/* one person of THANKS(): the name as given, a handle alone, or the name (a link to the person's page when one is given)
 * with the handle in brackets */
function who(p) {
	if (!p[1])
		return E('span', { 'class': 'ppa-who' }, [ p[0] ]);
	if (p.length === 2)
		return E('span', { 'class': 'ppa-who' }, handle(p[0], p[1]));
	return E('span', { 'class': 'ppa-who' }, [ p[3] ? E('a', { 'href': p[3], 'target': '_blank', 'rel': 'noopener noreferrer' }, [ p[0] ]) : p[0], ' (' ]
		.concat(handle(p[2], p[1]), [ ')' ]));
}

function CREDITS() {
	return [
		[ 'Wacke Cao', _('for the firmwares he released for the MA5671A and its sister modules — among them 基于新版固件修改 (beta 2026.08.14), whose userland Peter-Pon started from — and his omci-utils, the base our omci-utils-ng grew from; and for testing Peter-Pon on his own fibre.'), WACKE_THREAD ],
		[ 'Daniil (shteudguy)', _('for working out the complete instruction set of the chip\'s packet engine, writing a compiler for it and a fully working layer-3 acceleration firmware for that engine, with its tooling — to be included in Peter-Pon at a later time; and for testing Peter-Pon on his own fibre: his reports found real bugs.'), DANIIL_GITHUB ],
		[ 'Optic00', _('for his careful review of the first public release — two reports that made the firmware safer, and the project\'s first pull requests, six fixes, all merged; and for testing Peter-Pon on his own fibre.'), 'https://github.com/Optic00' ],
		[ 'Anthropic', _('for creating Claude, the AI that built this firmware together with us — this project would not have been possible without it.') ],
		[ 'SpaceX AI', _('for creating Grok, and for the compute Claude runs on.') ],
		[ 'Google', _('for creating Gemini: Gemini Carbon, along with Neon agents, reviewed the code and the release with us.') ],
		[ 'OpenAI', _('for creating Astra, which joined the party late but quickly made decisive contributions.') ],
		[ _('The OpenWrt project'), _('the operating system and the web interface (LuCI) this firmware is built on.'), 'https://openwrt.org/' ],
		[ 'Anime4000', _('for his fixes and improvements to the Lantiq and Realtek GPON module firmwares, when agentic AI was not yet a thing.'), 'https://github.com/Anime4000' ],
		[ _('The people who published the sources'), _('the Lantiq GPON 4.5.0 source our drivers were ported from, and the many firmwares we found along the way: 鲜牛奶 (Fresh Milk), 色铁 and 封印帝国, whose work Wacke Cao\'s firmware builds on, T-0\'s calibration recovery, Carlitoxx\'s V1 firmware, and more.') ],
		[ 'Lantiq / Intel', _('the FALC ON chip and the GPON stack 7.5.1 whose drivers were ported here.') ],
		[ 'hack-gpon.org', _('and the OpenWrt forum — where most of what is known about these modules was first written down.'), 'https://hack-gpon.org/' ]
	];
}

function injectStyle() {
	ppt.css('about', [
		'.ppa { min-width:0; max-width:1240px; margin:0 auto }',
		'.ppa-hero { position:relative; overflow:hidden; border-radius:20px; padding:1.4em 1.5em 1.2em; margin:0 0 1.4em; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.28)); ' +
			'background:linear-gradient(135deg, color-mix(in srgb, var(--ppa-ds, #0891b2) 10%, transparent), transparent 55%), var(--background-color-high, transparent) }',
		'.ppa-mark { display:block; width:100%; max-width:560px; height:auto; margin:0 0 .5em }',
		'.ppa-tag { font-size:1.2em; line-height:1.45; margin:0 0 .5em; font-weight:500 }',
		'.ppa-id { display:flex; flex-wrap:wrap; gap:.4em .6em; align-items:center; font-size:13px }',
		'.ppa-star { transform-box:fill-box; transform-origin:center; animation:ppa-tw 3.6s ease-in-out infinite }',
		'.ppa-glow { transform-box:fill-box; transform-origin:center; animation:ppa-gl 3.6s ease-in-out infinite }',
		'@keyframes ppa-tw { 0%, 100% { transform:scale(1) rotate(0deg); opacity:1 } 50% { transform:scale(.78) rotate(18deg); opacity:.82 } }',
		'@keyframes ppa-gl { 0%, 100% { opacity:.55; transform:scale(1) } 50% { opacity:.25; transform:scale(1.25) } }',
		'.ppa-paused .ppa-star, .ppa-paused .ppa-glow { animation-play-state:paused }',
		'@media (prefers-reduced-motion: reduce) { .ppa-star, .ppa-glow { animation:none } }',
		'.ppa-sec { border-radius:16px; padding:1.1em 1.25em 1em; margin:0 0 1.3em; min-width:0; box-sizing:border-box; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.28)); background:var(--background-color-high, transparent) }',
		'.ppa-sec > h3 { display:flex; align-items:center; gap:.5em; margin:0 0 .6em; padding:0; font-size:1.2em; font-weight:650; border:0; background:none }',
		'.ppa-sec > h3 .gpa-icon { color:var(--primary-color-high, #1976d2) }',
		'.ppa-sec p { line-height:1.55; margin:.35em 0 }',
		/* the layer stack */
		'.ppa-stack { display:flex; flex-direction:column; gap:5px; margin:.2em 0 .4em }',
		'.ppa-layer { display:grid; grid-template-columns:minmax(0, 13em) minmax(0, 1fr); gap:.3em 1em; align-items:baseline; padding:.6em .9em .6em 1.1em; ' +
			'border-radius:10px; position:relative; overflow:hidden; background:color-mix(in srgb, var(--ppa-c) 9%, transparent); ' +
			'border:1px solid color-mix(in srgb, var(--ppa-c) 30%, transparent) }',
		'.ppa-layer::before { content:""; position:absolute; left:0; top:0; bottom:0; width:5px; background:var(--ppa-c) }',
		'.ppa-layer b { font-weight:650; min-width:0 } .ppa-layer span { min-width:0; overflow-wrap:anywhere; font-variant-numeric:tabular-nums }',
		'.ppa-layer small { display:block; color:var(--pp-muted-fg, #5f6b7a); color:color-mix(in srgb, var(--pp-muted-fg, #5f6b7a) 70%, var(--pp-fg, #222)); font-size:12.5px; line-height:1.4; margin-top:.1em }',
		'.ppa-links { list-style:none; margin:0; padding:0; display:grid; grid-template-columns:repeat(auto-fit, minmax(min(100%, 240px), 1fr)); gap:.6em }',
		'.ppa-links li { border-radius:12px; padding:.65em .85em; border:1px solid var(--border-color-medium, rgba(127,127,127,.3)); min-width:0 }',
		'.ppa-links a { font-weight:650; text-decoration:none; display:inline-flex; align-items:center; gap:.35em; overflow-wrap:anywhere }',
		'.ppa-links li.ppa-soon { border-style:dashed } .ppa-links li.ppa-soon b { font-weight:650; color:var(--pp-fg, inherit) }',
		'.ppa-links a .gpa-icon { width:14px; height:14px } .ppa-links small { display:block; color:var(--pp-muted-fg, #5f6b7a); font-size:12.5px; margin-top:.15em }',
		'.ppa-credits { margin:.2em 0 0; padding-left:1.2em } .ppa-credits li { margin:.3em 0; line-height:1.5; color:inherit }',
		'.ppa-who { white-space:nowrap } .ppa-via { margin-left:.3em; font-size:.74em; letter-spacing:.03em }',
		'@media (max-width: 600px) { .ppa-hero { padding:1em .9em .9em } .ppa-tag { font-size:1.05em } .ppa-layer { grid-template-columns:minmax(0, 1fr) } ' +
			'.ppa-sec { padding:.9em .8em .8em } }'
	]);
}

/* the wordmark: a beam of light rising from the left, curving, ending in a four-pointed star; then the name. Colours from the tokens. */
function wordmark() {
	const NS = 'http://www.w3.org/2000/svg';
	const t = ppt.tokens();
	const beam = t.series[6], star = t.series[3];
	const svg = E('<svg xmlns="' + NS + '" class="ppa-mark" viewBox="0 0 560 128" role="img" aria-labelledby="ppa-mk-t">' +
		'<title id="ppa-mk-t">Peter-Pon</title>' +
		'<defs><linearGradient id="ppa-beam" x1="0" y1="1" x2="1" y2="0">' +
			'<stop offset="0" stop-color="' + beam + '" stop-opacity="0"/><stop offset=".55" stop-color="' + beam + '" stop-opacity=".55"/>' +
			'<stop offset="1" stop-color="' + star + '" stop-opacity="1"/></linearGradient>' +
			'<radialGradient id="ppa-halo"><stop offset="0" stop-color="' + star + '" stop-opacity=".9"/><stop offset="1" stop-color="' + star + '" stop-opacity="0"/></radialGradient></defs>' +
		/* the beam: a tapered ribbon, wide and faint at the start, a thin bright line at the star */
		'<path d="M4 118 C 40 104, 86 78, 120 52 C 136 40, 148 30, 156 22 L 158 25 C 150 34, 138 46, 124 58 C 92 86, 48 112, 10 126 Z" fill="url(#ppa-beam)"/>' +
		'<path d="M18 116 C 60 96, 110 64, 157 23" fill="none" stroke="' + star + '" stroke-width="1.4" stroke-linecap="round" stroke-opacity=".7"/>' +
		'<circle class="ppa-glow" cx="160" cy="21" r="17" fill="url(#ppa-halo)"/>' +
		'<path class="ppa-star" d="M160 6 L163.4 17.6 L175 21 L163.4 24.4 L160 36 L156.6 24.4 L145 21 L156.6 17.6 Z" fill="' + star + '"/>' +
		'<text x="190" y="84" font-size="58" font-weight="700" letter-spacing="-1" fill="' + t.fg + '" font-family="inherit">Peter-Pon</text>' +
		'</svg>');
	return ppt.coords(svg);        /* its text sits at an x position (pp_theme.js): left-to-right in any page */
}

return view.extend({
	load: function() {
		return Promise.all([
			gpon.release(),
			L.resolveDefault(ppg.callSoftware(), {}),
			gpon.board(),
			gpon.loadMode(),
			gpon.flashPart(),
			gpon.stickId()
		]);
	},

	/* which mode the pages are in, and where the switch is (it lives on ONU Configuration) */
	mode: function(expert) {
		return E('section', { 'class': 'ppa-sec', 'id': 'ppa-mode' }, [
			E('h3', {}, [ gpon.icon('sliders', 22), _('Simple and expert mode') ]),
			E('p', { 'data-mode': expert ? 'expert' : 'simple' }, [ expert
				? _('Expert mode is on: the menu has every page, and ONU Configuration shows every setting.')
				: _('Simple mode is on: the menu has the pages needed to get online, and ONU Configuration shows the essential settings.') ]),
			E('p', {}, [ E('a', { 'href': L.url('admin/gpon/config_onu') }, [ _('Change it on GPON → ONU Configuration ›') ]) ])
		]);
	},

	/* three verdicts kept apart (board family, EEPROM, maker) + the safety line; what anyone can set is shown apart and
	   never decides. The Hardware row above stays what THIS firmware was built for. */
	stickSection: function() {
		const box = E('div', {}, [ E('p', { 'class': 'gpa-muted' }, [ _('Reading…') ]) ]);
		gpon.stickId().then(function(r) {   /* read once per document, never polled */
			const d = r && r.stick_id;
			if (!d) {
				ppt.content(box, E('p', { 'class': 'gpa-muted' }, [ _('The module could not be identified (%s).').format((r && r.error) || '?') ]));
				return;
			}
			const b = d.board || {}, e = d.eeprom || {}, m = d.maker || {}, u = d.user_set || {};
			/* the commercial model when the document singles one out ("Huawei MA5671A"), with the board family it belongs to */
			/* a board several makers' modules are built on, with nothing on this unit that singles one out: the board's name, and
			   the models it is known from — so its owner still recognises it */
			const known = Array.isArray(b.models) ? b.models.filter(function(x) { return typeof x === 'string' && x; }) : [];
			const model = b.model, fam = model ? _('%s (board family: %s)').format(model, b.name || '?')
				: (b.name && known.length > 1) ? _('%s (the board of: %s)').format(b.name, known.join(', ')) : (b.name || '?');
			const boardText = (b.verdict === 'certain') ? _('%s — certain: the boot loader and the flash layout both match.').format(fam)
				: (b.verdict === 'likely') ? _('%s — likely: the boot loader or the flash layout matches.').format(fam)
				: (b.verdict === 'converted_layout') ? _('%s — its own boot loader, with this firmware\'s flash layout.').format(fam)
				: (b.verdict === 'conflicting') ? _('The boot loader and the flash layout point to two different modules.')
				: _('Not a module this firmware recognises.');
			const eepText = (e.verdict === 'chip') ? _('A physical EEPROM chip answers the router.')
				: (e.verdict === 'emulated') ? _('No EEPROM chip: the GPON chip emulates the SFP EEPROM.')
				: (e.verdict === 'undecided') ? _('Not decided yet: the router\'s I2C bus gave no clear answer at boot. The emulated EEPROM listens and decides on the router\'s first read.')
				: _('Not measured since boot.');
			const makerText = (m.verdict === 'factory') ? _('%s (its factory marks are in the boot loader settings).').format(m.name || m.vendor || '?')
				: (m.verdict === 'probably') ? _('Probably %s (one factory mark).').format(m.name || m.vendor || '?')
				: (m.verdict === 'conflicting') ? _('Marks of two makers: cannot tell.')
				: _('Unknown: no factory marks (also the case for a module that never ran its maker\'s firmware).');
			const rows = [ [ _('Board'), boardText ], [ _('SFP EEPROM'), eepText ], [ _('Maker'), makerText ] ];
			const kids = [ gpon.kvTable(rows) ];
			if (d.safety === 'collision')
				kids.push(gpon.notice('err', E('p', {}, [ _('Another device drove the I2C line while the emulated EEPROM answered the router. The emulation stops at once and switches that address off after repeated collisions. If this persists, send a PON Logger report.') ]),
					{ title: _('I2C bus collision') }));
			const us = [];
			if (u.nserial_vendor) us.push([ _('GPON serial vendor code'), u.nserial_vendor + (u.nserial_vendor_name ? ' (' + u.nserial_vendor_name + ')' : '') ]);
			if (u.mac_oui) us.push([ _('MAC address vendor'), u.mac_oui + (u.mac_oui_name ? ' (' + u.mac_oui_name + ')' : '') ]);
			if (u.eeprom_vendor || u.eeprom_part_number) us.push([ _('EEPROM vendor and part'), [ u.eeprom_vendor, u.eeprom_part_number ].filter(function(x) { return x; }).join(' · ') ]);
			if (u.image_name) us.push([ _('Image name'), u.image_name ]);
			if (us.length)
				kids.push(gpon.details(_('User settings excluded from module identification'), [ gpon.kvTable(us) ]));
			ppt.content(box, kids);
		});
		return E('section', { 'class': 'ppa-sec', 'id': 'ppa-stick' }, [ E('h3', {}, [ gpon.icon('search', 22), _('This module') ]), box ]);
	},

	layers: function(rel, sw, stick, flash) {
		const t = ppt.tokens(), osr = sw.openwrt || {}, pk = sw.packages || {};
		const dev = rel.PETERPON_DEVIATIONS, fix = rel.PETERPON_FIXES;
		const rows = [
			[ _('GPON web pages'), pk['luci-app-gpon'] || '—', _('luci-app-gpon: the GPON pages, the live pages, this page. The page footer shows the version of LuCI itself.') ],
			[ 'omci-utils-ng', pk['omci-utils-ng'] || '—', _('The GPON userland includes omcid, the OMCI daemon that answers the OLT as the operator\'s own device would. It also includes rewritten vendor tools (onu, optic, gtop, otop and others), status files, the live sampler, the Connection assistant and the monitor. Each intentional difference from the vendor\'s software is documented with its reason.') ],
			[ _('Vendor scripts and tables'), sw.iop_version || '—', _('The start-up scripts, MIB templates and settings from Wacke Cao\'s firmware (基于新版固件修改, beta 2026.08.14); every change made to them is written down with its reason.') ],
			[ _('GPON drivers'), _('our port of the 7.5.1 drivers'), (dev || fix) ? _('%s deviations from the original drivers and %s fixes of their bugs, each written down with its reason.').format(dev || '?', fix || '?') :
				_('Five modules: mod_onu, mod_optic, mod_onu_netdev, mod_sfp_i2c, mod_onu_led_trigger.') ],
			[ _('Linux kernel'), sw.kernel || '—', _('With the MIPS MT patches that run the SFP EEPROM firmware on a hardware thread of its own.') ],
			[ 'OpenWrt', [ osr.DISTRIB_ID, osr.DISTRIB_RELEASE, osr.DISTRIB_REVISION ].filter(function(x) { return x; }).join(' ') || osr.DISTRIB_DESCRIPTION || '—',    _('The operating system: this is OpenWrt, for the Lantiq FALC ON target.') ],
			[ _('Hardware'), stick || '—', (flash && flash.label && flash.size_mb) ? _('Lantiq FALC ON-S, MIPS 34Kc, 64 MB RAM, %d MB flash (%s), a GPON BOSA.').format(flash.size_mb, flash.label)
				: _('Lantiq FALC ON-S, MIPS 34Kc, 64 MB RAM, a GPON BOSA.') ]
		];
		return E('div', { 'class': 'ppa-stack' }, rows.map(function(r, i) {
			return E('div', { 'class': 'ppa-layer', 'style': '--ppa-c:' + t.series[(i + 1) % 8] }, [ E('b', {}, [ r[0] ]), E('span', {}, [ r[1], E('small', {}, [ r[2] ]) ]) ]);
		}));
	},

	render: function(data) {
		injectStyle();
		ppg.injectStyle();
		gpon.injectAssistStyle();
		const rel = data[0] || {}, sw = data[1] || {}, stick = gpon.stickName(data[2]), expert = data[3] === true;
		/* the hero names the stick stick_id identifies; the Hardware row below stays what THIS firmware was built for */
		const title = gpon.stickTitle(data[5], data[2]);
		const t = ppt.tokens();
		const rev = rel.PETERPON_REVISION || null, date = rel.PETERPON_BUILD_DATE || null, repo = rel.PETERPON_REPO_URL || '';
		const self = this;
		let mark = wordmark();
		const hero = E('section', { 'class': 'ppa-hero', 'style': '--ppa-ds:' + t.series[6] }, [
			mark,
			E('p', { 'class': 'ppa-tag' }, [ _('Modern OpenWrt on a GPON module that refuses to grow old.') ]),
			E('div', { 'class': 'ppa-id' }, [
				E('span', { 'class': 'ppg-tag' }, [ rev ? 'Peter-Pon ' + rev : 'Peter-Pon' ]),
				date ? E('span', { 'class': 'ppg-tag' }, [ _('built %s').format(date) ]) : '',
				E('span', { 'class': 'gpa-muted' }, [ title ? _('OpenWrt on the %s').format(title) : _('OpenWrt on a FALC ON GPON module') ])
			])
		]);
		const links = LINKS.slice();
		links.unshift(repo ? [ repo, _('Source code'), _('this firmware\'s public repository') ]
		                   : [ null, _('Source code'), _('this build names no source repository') ]);
		this.root = E('div', { 'class': 'ppa' }, [
			E('h2', {}, [ _('About Peter-Pon') ]),
			hero,
			E('section', { 'class': 'ppa-sec', 'id': 'ppa-layers' }, [ E('h3', {}, [ gpon.icon('stick', 22), _('What it is made of') ]), this.layers(rel, sw, stick, data[4]) ]),
			this.stickSection(),
			this.mode(expert),
			E('section', { 'class': 'ppa-sec', 'id': 'ppa-links' }, [ E('h3', {}, [ gpon.icon('link', 22), _('Links') ]),
				E('ul', { 'class': 'ppa-links' }, links.map(function(l) {
					return E('li', { 'class': l[0] ? null : 'ppa-soon' }, [ l[0] ? E('a', { 'href': l[0], 'target': '_blank', 'rel': 'noopener noreferrer' },
						[ l[1], gpon.icon('link', 14) ]) : E('b', {}, [ l[1] ]), E('small', {}, [ l[2] ]) ]);
				})) ]),
			E('section', { 'class': 'ppa-sec', 'id': 'ppa-credits' }, [ E('h3', {}, [ gpon.icon('person', 22), _('Credits') ]),
				E('ul', { 'class': 'ppa-credits' }, CREDITS().map(function(c) {
					return E('li', {}, [ c[2] ? E('a', { 'href': c[2], 'target': '_blank', 'rel': 'noopener noreferrer' }, [ E('b', {}, [ c[0] ]) ])
						: E('b', {}, [ c[0] ]), ' — ', c[1] ]);
				}).concat(THANKS().map(function(g) {
					const row = [ E('b', {}, [ g[0] ]), ' — ', g[1], ' ' ];
					g[2].forEach(function(p, i) { if (i) row.push(', '); row.push(who(p)); });
					return E('li', {}, row);
				}))),
				E('p', { 'class': 'gpa-small gpa-muted' }, [ _('Peter-Pon never shows its name to the OLT or the router: the OMCI identity, the serial number and the SFP EEPROM strings stay what they must be.') ]) ]),
			gpon.notice('info', [ E('p', {}, [ _('The PON Logger records what the module does and packs a report you can send.'), ' ',
				E('a', { 'href': L.url('admin/gpon/logger') }, [ _('Open the PON Logger ›') ]) ]) ], { title: _('Something wrong?') })
		]);
		const onVis = function() { self.root.classList.toggle('ppa-paused', !!document.hidden); };
		ppt.on(document, 'visibilitychange', onVis, { node: this.root });
		onVis();
		ppt.watch(function() {
			const m = wordmark();
			mark.replaceWith(m);
			mark = m;
			self.root.querySelector('.ppa-hero').style.setProperty('--ppa-ds', ppt.tokens().series[6]);
		}, { node: this.root });
		return this.root;
	},

	handleSave: null,
	handleSaveApply: null,
	handleReset: null
});
