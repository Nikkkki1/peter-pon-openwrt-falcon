// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require tools.pp_theme as ppt';


function injectStyle() {
	ppt.css('ppf', [
		'.ppf-block { margin:.8em 0 0 }',
		'.ppf-block > h4 { margin:0 0 .3em }',
		'.ppf-line { margin:.25em 0; line-height:1.5 }',
		'.ppf-ask { margin:.6em 0 0 }',
		'.ppf-cmd { margin:.3em 0; white-space:pre-wrap; overflow-wrap:anywhere }',
		'.ppf-acts { display:flex; flex-wrap:wrap; gap:.4em .6em; margin:.7em 0 0 }',
		'.ppf-legend { margin:.4em 0 0 }'
	]);
}

function mark(g, l) {
	const d = { 3: ' ●●●', 2: ' ●●○', 1: ' ●○○' }[+g] || '';
	return d + ((l === 'runs' || l === 'matched') ? ' ✓' : '');
}

function legend() {
	injectStyle();
	return E('p', { 'class': 'ppf-legend gpa-small gpa-muted' }, [
		_('●●● measured on the original ONT · ●●○ read from its firmware or a recording · ●○○ partly known · ✓ runs on users\' lines') ]);
}

function n(v) { return (typeof v === 'number' && v >= 0) ? v : 0; }

function of(d) {
	if (!d || typeof d !== 'object' || !d.g)
		return null;
	return { g: d.g, l: d.l, s: d.s, k: d.k, i: d.i, p: d.p, u: d.u, z: d.z };
}

function sourceText(s) {
	switch (s) {
	case 'firmware': return _('Read from the original ONT\'s firmware. Not yet checked against a real unit.');
	case 'recording': return _('Recorded from a real unit on a line.');
	case 'display': return _('Read from a real unit\'s own display.');
	case 'text': return _('Written from the original ONT\'s MIB file. Not yet checked against a real unit.');
	case 'identity': return _('Graded on the original ONT\'s identity alone.');
	}
	return null;
}

function lineText(l) {
	if (l === 'matched') return _('Matched on a line: the OLT sent the module the same set-up as the original.');
	if (l === 'runs') return _('Runs on users\' lines.');
	return _('No line test recorded.');
}

function brief(fid) {
	if (!fid || !fid.g)
		return null;
	return mark(fid.g, fid.l).trim() + ' ' + (sourceText(fid.s) || lineText(fid.l));
}

function statement(fid) {
	if (!fid || typeof fid !== 'object' || !fid.g)
		return null;
	injectStyle();
	const k = n(fid.k), i = n(fid.i), p = n(fid.p), u = n(fid.u), z = n(fid.z), kids = [ E('h4', {}, [ _('How completely this ONT is modelled') ]) ];
	const line = function(t, key) { return E('p', { 'class': 'ppf-line', 'data-fid': key }, [ t ]); };
	const src = sourceText(fid.s);
	if (src)
		kids.push(line(src, 'source'));
	kids.push(line(_('Of the %d values the OLT uses to make decisions, %d are known, %d are inferred and %d are unknown.').format(k + i + u, k, i, u), 'values'));
	if (p > 0)
		kids.push(line(N_(p, 'The module supplies %d additional value that is specific to this unit or changes during operation.',
			'The module supplies %d additional values that are specific to this unit or change during operation.').format(p), 'own'));
	if (z > 0)
		kids.push(line(N_(z, '%d byte of its upload is sent as zero.', '%d bytes of its upload are sent as zero.').format(z), 'zero'));
	kids.push(line(lineText(fid.l), 'line'));
	const au = Array.isArray(fid.asked_unknown) ? fid.asked_unknown.filter(function(x) { return x && x.attr; }) : [];
	if (au.length)
		kids.push(line(N_(au.length, 'This line\'s OLT requested %d value that is not known.',
			'This line\'s OLT requested %d values that are not known.').format(au.length), 'asked'));
	return E('div', { 'class': 'ppf-block', 'data-grade': String(fid.g) }, kids);
}

/* one ask's sentence: where its commands run (the original ONT, by its software family, or this module); a `private` ask's output is
 * sent as a file through the form, never pasted */
function askNode(id, a, repo) {
	const where = (a.where === 'module') ? _('On this module, run:')
		: a.family ? _('On the original ONT (%s), run:').format(String(a.family)) : _('On the original ONT, run:');
	const cmds = Array.isArray(a.cmds) ? a.cmds.map(String) : [];
	const kids = [ E('p', { 'class': 'ppf-line' }, [ where ]) ];
	if (cmds.length)
		kids.push(E('pre', { 'class': 'ppf-cmd' }, [ cmds.join('\n') ]));
	if (a['private'] === true)
		kids.push(E('p', { 'class': 'ppf-line gpa-small' }, [ _('The output contains personal data. Send it as a file using "Send data from my original ONT…". Never paste it.') ]));
	if (repo && a.doc && /^[a-z0-9-]{1,64}$/.test(String(a.doc)))
		kids.push(E('p', { 'class': 'ppf-line gpa-small' }, [ E('a', { 'href': 'https://github.com/' + repo + '/blob/HEAD/docs/improve-a-model/' + a.doc + '.md',
			'target': '_blank', 'rel': 'noopener' }, [ _('How to') ]) ]));
	return E('div', { 'class': 'ppf-ask', 'data-ask': id }, kids);
}

function help(fid, asks, o) {
	if (!fid || typeof fid !== 'object')
		return null;
	o = o || {};
	const table = (asks && typeof asks === 'object') ? asks : {};
	const ids = (Array.isArray(fid.asks) ? fid.asks : []).filter(function(x) { return table[x]; }).slice(0, 3);
	if (!ids.length && fid.l === 'matched')
		return null;
	injectStyle();
	const kids = [ E('h4', {}, [ _('Help improve this model') ]) ];
	ids.forEach(function(id) { kids.push(askNode(id, table[id], o.repo)); });
	const btn = function(kind, label) {
		return E('button', { 'type': 'button', 'class': 'btn cbi-button', 'data-report': kind,
			'click': function() { if (typeof o.onReport === 'function') o.onReport(kind, this); } }, [ label ]);
	};
	kids.push(E('div', { 'class': 'ppf-acts' }, [ btn('model_works', _('Report that it works on my line…')),
		btn('model_data', _('Send data from my original ONT…')) ]));
	return E('div', { 'class': 'ppf-block', 'data-help': ids.join(' ') }, kids);
}

return baseclass.extend({
	mark: mark,
	legend: legend,
	of: of,
	brief: brief,
	statement: statement,
	help: help
});
