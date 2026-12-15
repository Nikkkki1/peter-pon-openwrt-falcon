#!/usr/bin/ucode
// SPDX-License-Identifier: GPL-2.0-only
'use strict';

if (index(ARGV, '--key') < 0 && index(ARGV, '-h') < 0 && index(ARGV, '--help') < 0)
	loadfile('/usr/share/omci-ng/assist/mem_admit.uc')()('omci_mib');

const fs = require('fs');
const LIB = getenv('OMCI_MIB_LIB') ?? '/usr/share/omci-ng/assist/mib.uc';     // the environment: tests only
const MIB = loadfile(LIB)();

let fmt = 'text', opts = {}, share = false, build_only = false, key_only = false, quiet = false, a = ARGV, i = 0;
const USAGE = 'usage: omci_mib [--json | --text | --list] [--share] [--build] [--force] [--key] [--cache PATH | --no-cache] [--quiet]\n' +
	'       (tests: [--root DIR] [--trace PATH] [--ubus-socket PATH])\n';
function usage(msg) {
	warn((msg ? 'omci_mib: ' + msg + '\n' : '') + USAGE);
	exit(3);
}
while (i < length(a)) {
	let o = a[i++];
	if (o == '--json') fmt = 'json';
	else if (o == '--text') fmt = 'text';
	else if (o == '--list') fmt = 'list';
	else if (o == '--share') share = true;
	else if (o == '--build') build_only = true;
	else if (o == '--force') opts.force = true;
	else if (o == '--key') key_only = true;
	else if (o == '--quiet') quiet = true;
	else if (o == '--no-cache') opts.cache = null;
	else if (o == '--ubus-socket') {
		if (i >= length(a) || !length(a[i])) usage(o + ' needs a path');
		opts.ubus_socket = a[i++];
	}
	else if (o == '--cache' || o == '--root' || o == '--trace') {
		if (i >= length(a) || !length(a[i])) usage(o + ' needs a path');
		opts[substr(o, 2)] = a[i++];
	}
	else if (o == '-h' || o == '--help') { print(USAGE); exit(0); }   // the help on stdout, rc 0 (it was a usage error, rc 3)
	else usage('unknown argument ' + o);
}
if (key_only && (build_only || share || opts.force)) usage('--key takes no other mode');
let self = int(fs.readlink('/proc/self') ?? '');
opts.pid = (type(self) == 'int') ? self : 0;

if (key_only) {
	let k = MIB.key(opts), c = MIB.cached(opts);
	if (k.error) { warn('omci_mib: ' + k.error + '\n'); exit(k.settling ? 5 : 2); }
	let same = !!(c && c.mib && c.mib.complete && c.mib.cache_key == k.key);
	print(sprintf('%s %s\n', k.key, same ? 'cached' : (c ? 'stale' : 'none')));
	exit(same ? 0 : 1);
}

let r = MIB.produce(opts);
let s = r.status;
if (s.busy) { if (!quiet && !build_only) warn('omci_mib: another build is running; nothing written\n'); exit(4); }
if (!build_only && !quiet) {
	let t = r.text;
	if (share) t = MIB.share(t);
	if (fmt == 'json') print(t, '\n');
	else if (fmt == 'list') print(sprintf('%J\n', MIB.list(t)));
	else print(MIB.text(t));
}
exit(s.settling ? 5 : (s.complete ? 0 : 2));
