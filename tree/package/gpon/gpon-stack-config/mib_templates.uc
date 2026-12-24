// SPDX-License-Identifier: GPL-2.0-only
// mib_templates.uc PLUGIN DIR — run by the host's ucode at build time: the list the pages offer of the templates in DIR, as
// luci.gpon's own block (MIB-TEMPLATES in PLUGIN) makes it on the unit, where reading 36 files takes seconds at every start.
import { readfile, lsdir } from 'fs';

const src = readfile(ARGV[0]) ?? '', dir = ARGV[1];
const from = index(src, 'const MIB_AUTO'), to = index(src, 'function mib_templates()');
if (from < 0 || to < from)
	die('mib_templates.uc: no MIB-TEMPLATES block in ' + ARGV[0]);

const parse = call(loadstring(substr(src, from, to - from) + '\nreturn mib_tpl_parse;'));
const list = [];
for (let n in sort(filter(lsdir(dir) ?? [], (n) => match(n, /\.ini$/)))) {
	const r = parse(n, readfile(dir + '/' + n) ?? '');
	if (r)
		push(list, r);
}
if (!length(list))
	die('mib_templates.uc: no template in ' + dir);
printf('%J', list);
