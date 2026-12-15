// SPDX-License-Identifier: GPL-2.0-only
'use strict';
const fs = require('fs');
const BG_WAIT_S = 10, BG_EXIT = 6;            // (4); BG_EXIT = pon_watch.c TOOL_MEM_SHORT — change both or neither

return function(name) {
	fs.writefile('/proc/self/oom_score_adj', '1000');
	const lp = getenv('OMNG_HEAVY_LOCK') ?? '/var/run/omci-ng/heavy.lock';
	const bg = getenv('OMNG_MEM_BACKGROUND') == '1';
	const src = getenv('OMNG_MEMINFO') ?? '/proc/meminfo', wait = int(getenv('OMNG_MEM_WAIT_S') ?? (bg ? BG_WAIT_S : 30));
	const lock = fs.open(lp, 'a');                 // (no directory, as in a test box: no lock)
	global.OMNG_MEM_LOCK = lock;                  // held until the process exits
	if (lock) {
		for (let k = 0; !lock.lock('xn'); k++) {
			if (k == 0) warn(sprintf('%s: waiting for another omci tool to finish\n', name));
			if (k >= 240) { warn(sprintf('%s: another omci tool still runs after 120 s: running anyway\n', name)); break; }
			sleep(500);
		}
	}
	for (let t = 0; ; t++) {
		const m = match(fs.readfile(src) ?? '', /MemAvailable: *([0-9]+) kB/);
		if (!m || int(m[1]) >= 14336) return t;
		if (t == 0) warn(sprintf('%s: waiting for memory (MemAvailable %d kB, below 14336 kB)\n', name, int(m[1])));
		if (t >= wait && bg) {
			warn(sprintf('%s: not run: the unit is short of memory (MemAvailable %d kB after %d s, below 14336 kB); ' +
			             'this background run is tried again later\n', name, int(m[1]), t));
			exit(BG_EXIT);
		}
		if (t >= wait) { warn(sprintf('%s: still MemAvailable %d kB after %d s: running anyway\n', name, int(m[1]), t)); return t; }
		sleep(1000);
	}
};
